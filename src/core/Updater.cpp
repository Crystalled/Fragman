#include "core/Updater.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSettings>
#include <QTemporaryFile>
#include <QUrl>

#ifdef _WIN32
#include <windows.h>
#endif

namespace clipstudio {

namespace {

constexpr int kConfirmDelayMs = 8 * 1000;
constexpr int kCleanUpDelayMs = 30 * 1000;
constexpr int kTickIntervalMs = 10 * 60 * 1000;
constexpr int kFirstTickMs = 60 * 1000;
constexpr int kTransferTimeoutMs = 30 * 1000;
constexpr qint64 kCheckIntervalSecs = 24 * 60 * 60;
constexpr qint64 kRetryIntervalSecs = 60 * 60;
constexpr qint64 kMaxManifestSize = 4 * 1024 * 1024;

bool isWritable(const QString& dir)
{
    QTemporaryFile probe(QDir(dir).filePath(QStringLiteral(".update-XXXXXX")));
    return probe.open();
}

}

Updater::Updater(Options options, QObject* parent)
    : QObject(parent)
    , m_options(std::move(options))
{
    if (m_options.appDir.isEmpty()) {
        m_options.appDir = QCoreApplication::applicationDirPath();
    }
    if (m_options.currentVersion.isEmpty()) {
        m_options.currentVersion = QStringLiteral(CLIPSTUDIO_VERSION);
    }
    if (m_options.releasesUrl.isEmpty()) {
        m_options.releasesUrl = qEnvironmentVariable("CLIPSTUDIO_RELEASES_URL",
            QStringLiteral("https://github.com/Crystalled/ClipStudio/releases"));
    }
    m_supported = isInstalledCopy(m_options.appDir);
    m_part.setFileName(partPath());
    m_pool.setMaxThreadCount(1);
    m_pool.setThreadPriority(QThread::LowestPriority);
    m_timer.setTimerType(Qt::VeryCoarseTimer);
    connect(&m_timer, &QTimer::timeout, this, &Updater::tick);
}

Updater::~Updater()
{
    m_cancel = true;
    m_network.reset();
    m_pool.clear();
    m_pool.waitForDone();
}

bool Updater::isInstalledCopy(const QString& appDir)
{
#ifdef _WIN32
    return QFile::exists(QDir(appDir).filePath(QStringLiteral("unins000.exe")));
#else
    Q_UNUSED(appDir);
    return false;
#endif
}

QString Updater::partPath() const
{
    return QDir(update::stagingDir(m_options.appDir)).filePath(QStringLiteral("download.part"));
}

void Updater::start()
{
    if (!m_supported) {
        return;
    }
    QTimer::singleShot(kConfirmDelayMs, this, [this]() {
        update::confirm(m_options.appDir, m_options.currentVersion);
        if (update::isConfirmed(m_options.appDir)) {
            registerVersion();
        }
    });
    QTimer::singleShot(kCleanUpDelayMs, this, [this]() {
        if (m_state == QStringLiteral("idle")) {
            update::cleanUp(m_options.appDir);
        }
    });
    QTimer::singleShot(kFirstTickMs, this, &Updater::tick);
    m_timer.start(kTickIntervalMs);
}

void Updater::tick()
{
    if (m_options.automatic && !m_options.automatic()) {
        return;
    }
    if (m_options.busy && m_options.busy()) {
        return;
    }
    if (!m_nextCheck.isValid() || QDateTime::currentDateTimeUtc() >= m_nextCheck) {
        check();
    }
}

void Updater::setState(const QString& state)
{
    m_state = state;
    emit changed();
}

void Updater::finish(const QString& state)
{
    m_part.close();
    m_part.remove();
    m_ranges.clear();
    if (m_network) {
        m_network.release()->deleteLater();
    }
    const qint64 delay = state == QStringLiteral("error") ? kRetryIntervalSecs : kCheckIntervalSecs;
    m_nextCheck = QDateTime::currentDateTimeUtc().addSecs(delay);
    setState(state);
}

void Updater::fail(const QString& reason)
{
    qWarning("Updater: %s", qUtf8Printable(reason));
    const QString ready = update::readyVersion(m_options.appDir, m_options.currentVersion);
    if (!ready.isEmpty()) {
        m_manifest.version = ready;
    }
    finish(ready.isEmpty() ? QStringLiteral("error") : QStringLiteral("ready"));
}

QNetworkReply* Updater::get(const QString& url, const update::Range* range)
{
    if (!m_network) {
        m_network = std::make_unique<QNetworkAccessManager>();
        m_network->setTransferTimeout(kTransferTimeoutMs);
    }
    QNetworkRequest request{QUrl(url)};
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("ClipStudio/") + m_options.currentVersion);
    request.setRawHeader("Accept-Encoding", "identity");
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    if (range) {
        request.setRawHeader("Range", QByteArrayLiteral("bytes=") + QByteArray::number(range->offset) + '-' +
            QByteArray::number(range->offset + range->length - 1));
    }
    QNetworkReply* reply = m_network->get(request);
    connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
    return reply;
}

void Updater::check()
{
    if (!m_supported || m_state == QStringLiteral("checking") || m_state == QStringLiteral("downloading")) {
        return;
    }
    setState(QStringLiteral("checking"));
    QNetworkReply* reply = get(m_options.releasesUrl + QStringLiteral("/latest/download/update-windows-x64.json"));
    connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 received, qint64) {
        if (received > kMaxManifestSize) {
            reply->abort();
        }
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        if (reply->error() != QNetworkReply::NoError) {
            fail(reply->errorString());
            return;
        }
        handleManifest(reply->readAll());
    });
}

void Updater::handleManifest(const QByteArray& json)
{
    std::optional<update::Manifest> manifest = update::Manifest::fromJson(json);
    if (!manifest) {
        fail(QStringLiteral("the release manifest is not valid"));
        return;
    }
    if (!update::isNewer(manifest->version, m_options.currentVersion) ||
        manifest->version == update::failedVersion(m_options.appDir)) {
        finish(QStringLiteral("current"));
        return;
    }
    m_manifest = std::move(*manifest);
    if (!isWritable(m_options.appDir)) {
        finish(QStringLiteral("available"));
        return;
    }
    if (update::readyVersion(m_options.appDir, m_options.currentVersion) == m_manifest.version) {
        finish(QStringLiteral("ready"));
        return;
    }

    m_progress = 0;
    setState(QStringLiteral("downloading"));
    m_pool.start([this, manifest = m_manifest, appDir = m_options.appDir]() {
        const QList<update::FileEntry> changed = update::changedFiles(appDir, manifest, m_cancel);
        QList<update::FileEntry> missing;
        for (const update::FileEntry& entry : changed) {
            if (update::hashFile(update::stagedFilePath(appDir, entry.path)) != entry.sha256) {
                missing.append(entry);
            }
        }
        QMetaObject::invokeMethod(this, [this, changed, missing]() { handlePlan(changed, missing); }, Qt::QueuedConnection);
    });
}

void Updater::handlePlan(const QList<update::FileEntry>& changed, const QList<update::FileEntry>& missing)
{
    m_changed = changed;
    m_ranges = update::planDownload(missing);
    m_doneBytes = 0;
    m_totalBytes = 0;
    for (const update::Range& range : std::as_const(m_ranges)) {
        m_totalBytes += range.length;
    }
    qInfo("Updater: downloading %s, %lld files, %lld bytes", qUtf8Printable(m_manifest.version),
          static_cast<long long>(missing.size()), static_cast<long long>(m_totalBytes));
    downloadNext();
}

void Updater::downloadNext()
{
    if (m_ranges.isEmpty()) {
        if (!update::markReady(m_options.appDir, m_options.currentVersion, m_manifest, m_changed)) {
            fail(QStringLiteral("cannot stage the update"));
            return;
        }
        qInfo("Updater: %s is ready", qUtf8Printable(m_manifest.version));
        finish(QStringLiteral("ready"));
        return;
    }

    const update::Range range = m_ranges.takeFirst();
    QDir().mkpath(update::stagingDir(m_options.appDir));
    if (!m_part.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        fail(m_part.errorString());
        return;
    }
    QNetworkReply* reply = get(QStringLiteral("%1/download/v%2/update-windows-x64.pack")
                                   .arg(m_options.releasesUrl, m_manifest.version), &range);
    const auto save = [this, reply, range]() {
        const QByteArray data = reply->readAll();
        if (m_part.size() + data.size() > range.length || m_part.write(data) != data.size()) {
            reply->abort();
            return;
        }
        const int progress = static_cast<int>((m_doneBytes + m_part.pos()) * 100 / qMax<qint64>(1, m_totalBytes));
        if (progress != m_progress) {
            m_progress = progress;
            emit changed();
        }
    };
    connect(reply, &QNetworkReply::readyRead, this, save);
    connect(reply, &QNetworkReply::finished, this, [this, reply, range, save]() {
        if (reply->error() == QNetworkReply::NoError) {
            save();
        }
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const qint64 received = m_part.pos();
        m_part.close();
        if (reply->error() != QNetworkReply::NoError || status != 206 || received != range.length) {
            fail(QStringLiteral("download failed (HTTP %1, %2)").arg(status).arg(reply->errorString()));
            return;
        }
        m_doneBytes += range.length;
        handleRange(range);
    });
}

void Updater::handleRange(const update::Range& range)
{
    m_pool.start([this, range, appDir = m_options.appDir, path = partPath()]() {
        QFile part(path);
        bool ok = part.open(QIODevice::ReadOnly);
        for (const update::FileEntry& entry : range.files) {
            ok = ok && !m_cancel && part.seek(entry.offset - range.offset) &&
                update::extractFile(part.read(entry.length), entry, update::stagedFilePath(appDir, entry.path));
        }
        part.close();
        QMetaObject::invokeMethod(this, [this, ok]() {
            if (ok) {
                downloadNext();
            } else {
                fail(QStringLiteral("a downloaded file is damaged"));
            }
        }, Qt::QueuedConnection);
    });
}

void Updater::openReleasePage() const
{
    QDesktopServices::openUrl(QUrl(m_options.releasesUrl + QStringLiteral("/latest")));
}

// Keeps the version shown in Windows' list of installed apps correct.
void Updater::registerVersion() const
{
#ifdef _WIN32
    for (const QString& root : {QStringLiteral("HKEY_CURRENT_USER"), QStringLiteral("HKEY_LOCAL_MACHINE")}) {
        QSettings key(root + QStringLiteral("\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\"
                                            "{6F1C2B8E-4E7A-4C55-9D1E-3A2B7C9E5F41}_is1"), QSettings::Registry64Format);
        const QString location = key.value(QStringLiteral("InstallLocation")).toString();
        if (!location.isEmpty() && QDir(location) == QDir(m_options.appDir)) {
            key.setValue(QStringLiteral("DisplayVersion"), m_options.currentVersion);
        }
    }
#endif
}

#ifdef _WIN32
namespace {

constexpr DWORD kPollMs = 200;
constexpr DWORD kStartTimeoutMs = 60 * 1000;

HANDLE launch(const QString& arguments)
{
    const QString exe = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
    std::wstring command = QStringLiteral("\"%1\" %2").arg(exe, arguments).toStdWString();
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(exe.toStdWString().c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr,
                        &startup, &process)) {
        return nullptr;
    }
    AllowSetForegroundWindow(process.dwProcessId);
    CloseHandle(process.hThread);
    return process.hProcess;
}

bool startsUp(HANDLE process, const QString& appDir)
{
    if (!process) {
        return false;
    }
    for (DWORD waited = 0; waited < kStartTimeoutMs; waited += kPollMs) {
        if (WaitForSingleObject(process, kPollMs) == WAIT_OBJECT_0) {
            DWORD exitCode = 0;
            GetExitCodeProcess(process, &exitCode);
            return exitCode == 0 || update::isConfirmed(appDir);
        }
        if (update::isConfirmed(appDir)) {
            break;
        }
    }
    return true;
}

}

bool hasPendingUpdate()
{
    const QString appDir = QCoreApplication::applicationDirPath();
    const QString version = QStringLiteral(CLIPSTUDIO_VERSION);
    return Updater::isInstalledCopy(appDir) &&
        (update::wasInterrupted(appDir, version) || !update::readyVersion(appDir, version).isEmpty()) &&
        isWritable(appDir);
}

void applyPendingUpdate(const QString& arguments)
{
    const QString appDir = QCoreApplication::applicationDirPath();
    const QString version = QStringLiteral(CLIPSTUDIO_VERSION);
    if (update::wasInterrupted(appDir, version)) {
        update::rollback(appDir, false);
    } else if (update::apply(appDir, version)) {
        // A broken build must not leave a system error dialog on screen.
        const UINT mode = SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
        HANDLE process = launch(arguments);
        SetErrorMode(mode);
        const bool ok = startsUp(process, appDir);
        if (process) {
            CloseHandle(process);
        }
        if (ok) {
            return;
        }
        update::rollback(appDir, true);
    }
    launchApplication(arguments);
}

void launchApplication(const QString& arguments)
{
    if (HANDLE process = launch(arguments)) {
        CloseHandle(process);
    }
}
#endif

}
