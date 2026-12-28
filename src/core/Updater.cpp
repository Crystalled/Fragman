#include "core/Updater.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSettings>
#include <QTemporaryFile>
#include <QThread>
#include <QUrl>

#ifdef _WIN32
#include <windows.h>
#else
#include "core/LinuxDesktopIntegration.h"

#include <csignal>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace fragman {

using Kind = Updater::Installation::Kind;

namespace {

constexpr int kConfirmDelayMs = 8 * 1000;
constexpr int kCleanUpDelayMs = 30 * 1000;
constexpr int kTickIntervalMs = 10 * 60 * 1000;
constexpr int kFirstTickMs = 60 * 1000;
constexpr int kTransferTimeoutMs = 30 * 1000;
constexpr qint64 kCheckIntervalSecs = 24 * 60 * 60;
constexpr qint64 kRetryIntervalSecs = 60 * 60;
constexpr qint64 kMaxManifestSize = 4 * 1024 * 1024;

// The private half signs the manifests while a release is published. A build
// without a key only tells about new versions.
const char* const kPublicKey = FRAGMAN_UPDATE_PUBLIC_KEY;

bool isWritable(const QString& dir)
{
    QTemporaryFile probe(QDir(dir).filePath(QStringLiteral(".update-XXXXXX")));
    return probe.open();
}

update::Installed describe(const Updater::Installation& installation, const QByteArray& publicKey)
{
    return {installation.dir, QFileInfo(installation.image).fileName(), publicKey};
}

}

Updater::Updater(Options options, QObject* parent)
    : QObject(parent)
    , m_options(std::move(options))
{
    if (m_options.installation.dir.isEmpty()) {
        m_options.installation = Installation::detect();
    }
    if (m_options.currentVersion.isEmpty()) {
        m_options.currentVersion = QStringLiteral(FRAGMAN_VERSION);
    }
    if (m_options.releasesUrl.isEmpty()) {
        m_options.releasesUrl = QStringLiteral("https://github.com/Crystalled/Fragman/releases");
    }
    if (m_options.publicKey.isEmpty()) {
        m_options.publicKey = update::decodeKey(kPublicKey);
    }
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

Updater::Installation Updater::Installation::detect()
{
    const QString dir = QCoreApplication::applicationDirPath();
#ifdef _WIN32
    if (QFile::exists(QDir(dir).filePath(QStringLiteral("unins000.exe")))) {
        return {Kind::Files, dir, {}};
    }
#else
    if (const QString image = QFileInfo(ownAppImage()).canonicalFilePath(); !image.isEmpty()) {
        return {Kind::Image, QFileInfo(image).absolutePath(), image};
    }
    if (dir.startsWith(QStringLiteral("/opt/fragman/"))) {
        return {Kind::Package, dir, {}};
    }
#endif
    return {};
}

QString Updater::partPath() const
{
    return QDir(update::stagingDir(appDir())).filePath(QStringLiteral("download.part"));
}

QString Updater::manifestName() const
{
    return m_options.installation.kind == Kind::Files ? QStringLiteral("update-windows-x64.json")
                                                      : QStringLiteral("update-linux-x86_64.json");
}

update::Installed Updater::installed() const
{
    return describe(m_options.installation, m_options.publicKey);
}

void Updater::start()
{
    if (!isSupported()) {
        return;
    }
    if (m_options.installation.kind != Kind::Package) {
        confirmStart();
    }
    QTimer::singleShot(kFirstTickMs, this, &Updater::tick);
    m_timer.start(kTickIntervalMs);
}

void Updater::confirmStart()
{
    QTimer::singleShot(kConfirmDelayMs, this, [this]() {
        update::confirm(appDir(), m_options.currentVersion);
        if (update::isConfirmed(appDir())) {
            registerVersion();
        }
    });
    QTimer::singleShot(kCleanUpDelayMs, this, [this]() {
        if (m_state == QStringLiteral("idle")) {
            update::cleanUp(appDir());
        }
    });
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
    // An unfinished image is kept, the next attempt continues from there.
    if (!isImage()) {
        m_part.remove();
    }
    m_ranges.clear();
    m_manifest = {};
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
    const QString ready = update::readyVersion(installed(), m_options.currentVersion);
    if (!ready.isEmpty()) {
        m_newVersion = ready;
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
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Fragman/") + m_options.currentVersion);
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
    if (!isSupported() || m_state == QStringLiteral("checking") || m_state == QStringLiteral("downloading")) {
        return;
    }
    setState(QStringLiteral("checking"));
    getManifest(m_options.releasesUrl + QStringLiteral("/latest/download/") + manifestName(),
                [this](const QByteArray& json) { handleManifest(json); });
}

void Updater::getManifest(const QString& url, const std::function<void(const QByteArray&)>& handle)
{
    QNetworkReply* reply = get(url);
    connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 received, qint64) {
        if (received > kMaxManifestSize) {
            reply->abort();
        }
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, handle]() {
        if (reply->error() != QNetworkReply::NoError) {
            fail(reply->errorString());
            return;
        }
        handle(reply->readAll());
    });
}

void Updater::handleManifest(const QByteArray& json)
{
    const bool files = m_options.installation.kind == Kind::Files;
    const auto manifest = files ? update::Manifest::fromJson(json) : std::nullopt;
    const auto imageManifest = files ? std::nullopt : update::ImageManifest::fromJson(json);
    if (!manifest && !imageManifest) {
        fail(QStringLiteral("the release manifest is not valid"));
        return;
    }
    const QString version = manifest ? manifest->version : imageManifest->version;
    if (!update::isNewer(version, m_options.currentVersion) || version == update::failedVersion(appDir())) {
        finish(QStringLiteral("current"));
        return;
    }
    m_newVersion = version;
    if (!isSelfUpdating() || !isWritable(appDir()) || !update::openStaging(appDir())) {
        finish(QStringLiteral("available"));
        return;
    }
    if (update::readyVersion(installed(), m_options.currentVersion) == version) {
        finish(QStringLiteral("ready"));
        return;
    }
    m_manifest = {json, {}};
    getManifest(QStringLiteral("%1/download/v%2/%3.sig").arg(m_options.releasesUrl, version, manifestName()),
                [this](const QByteArray& signature) { handleSignature(signature); });
}

void Updater::handleSignature(const QByteArray& signature)
{
    m_manifest.signature = signature;
    if (!update::isSigned(m_manifest, m_options.publicKey)) {
        fail(QStringLiteral("the release manifest is not signed by the project"));
        return;
    }
    m_progress = 0;
    setState(QStringLiteral("downloading"));
    if (isImage()) {
        prepareImage(*update::ImageManifest::fromJson(m_manifest.json));
    } else {
        prepareFiles(*update::Manifest::fromJson(m_manifest.json));
    }
}

void Updater::prepareFiles(const update::Manifest& manifest)
{
    m_pool.start([this, manifest, dir = appDir()]() {
        const QList<update::FileEntry> changed = update::changedFiles(dir, manifest, m_cancel);
        QList<update::FileEntry> missing;
        for (const update::FileEntry& entry : changed) {
            if (update::hashFile(update::stagedFilePath(dir, entry.path)) != entry.sha256) {
                missing.append(entry);
            }
        }
        QMetaObject::invokeMethod(this, [this, changed, missing]() {
            m_changed = changed;
            startDownload(update::planDownload(missing));
        }, Qt::QueuedConnection);
    });
}

void Updater::prepareImage(const update::ImageManifest& manifest)
{
    m_image = {QFileInfo(m_options.installation.image).fileName(), manifest.size, manifest.sha256, 0, 0};
    m_pool.start([this, manifest, source = m_options.installation.image, target = partPath()]() {
        const auto missing = update::assembleImage(source, target, manifest, m_cancel);
        QMetaObject::invokeMethod(this, [this, missing]() {
            if (missing) {
                startDownload(*missing);
            } else {
                fail(QStringLiteral("cannot stage the update"));
            }
        }, Qt::QueuedConnection);
    });
}

void Updater::startDownload(const QList<update::Range>& ranges)
{
    m_ranges = ranges;
    m_doneBytes = 0;
    m_totalBytes = 0;
    for (const update::Range& range : ranges) {
        m_totalBytes += range.length;
    }
    qInfo("Updater: downloading %s, %lld bytes", qUtf8Printable(m_newVersion), static_cast<long long>(m_totalBytes));
    downloadNext();
}

void Updater::downloadNext()
{
    if (m_ranges.isEmpty()) {
        if (isImage()) {
            finishImage();
            return;
        }
        if (!update::markReady(appDir(), m_options.currentVersion, m_manifest, m_changed)) {
            fail(QStringLiteral("cannot stage the update"));
            return;
        }
        qInfo("Updater: %s is ready", qUtf8Printable(m_newVersion));
        finish(QStringLiteral("ready"));
        return;
    }

    // Image parts go straight to their place in the assembled file.
    const update::Range range = m_ranges.takeFirst();
    const qint64 start = isImage() ? range.offset : 0;
    const QIODevice::OpenMode mode = isImage() ? QIODevice::ReadWrite : QIODevice::WriteOnly | QIODevice::Truncate;
    if (!m_part.open(mode) || !m_part.seek(start)) {
        fail(m_part.errorString());
        return;
    }
    const QString asset = isImage() ? QStringLiteral("Fragman-x86_64.AppImage") : QStringLiteral("update-windows-x64.pack");
    QNetworkReply* reply = get(QStringLiteral("%1/download/v%2/%3").arg(m_options.releasesUrl, m_newVersion, asset), &range);
    const auto save = [this, reply, range, start]() {
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray data = reply->readAll();
        if (data.isEmpty()) {
            return;
        }
        if (status != 206 || m_part.pos() - start + data.size() > range.length || m_part.write(data) != data.size()) {
            reply->abort();
            return;
        }
        const int progress = static_cast<int>((m_doneBytes + m_part.pos() - start) * 100 / qMax<qint64>(1, m_totalBytes));
        if (progress != m_progress) {
            m_progress = progress;
            emit changed();
        }
    };
    connect(reply, &QNetworkReply::readyRead, this, save);
    connect(reply, &QNetworkReply::finished, this, [this, reply, range, start, save]() {
        if (reply->error() == QNetworkReply::NoError) {
            save();
        }
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const qint64 received = m_part.pos() - start;
        const bool written = m_part.flush();
        m_part.close();
        if (reply->error() != QNetworkReply::NoError || status != 206 || received != range.length || !written) {
            fail(QStringLiteral("download failed (HTTP %1, %2)").arg(status).arg(reply->errorString()));
            return;
        }
        m_doneBytes += range.length;
        if (isImage()) {
            downloadNext();
        } else {
            handleRange(range);
        }
    });
}

void Updater::finishImage()
{
    m_pool.start([this, entry = m_image, path = partPath(), current = m_options.installation.image,
                  target = update::stagedFilePath(appDir(), m_image.path)]() {
        const bool intact = update::hashFile(path) == entry.sha256;
        if (!intact) {
            QFile::remove(path);
        }
        const bool staged = intact && QDir().mkpath(QFileInfo(target).absolutePath()) &&
            (!QFile::exists(target) || QFile::remove(target)) && QFile::rename(path, target) &&
            QFile::setPermissions(target, QFile::permissions(current));
        QMetaObject::invokeMethod(this, [this, entry, intact, staged]() {
            if (!intact) {
                fail(QStringLiteral("a downloaded file is damaged"));
            } else if (!staged || !update::markReady(appDir(), m_options.currentVersion, m_manifest, {entry})) {
                fail(QStringLiteral("cannot stage the update"));
            } else {
                qInfo("Updater: %s is ready", qUtf8Printable(m_newVersion));
                finish(QStringLiteral("ready"));
            }
        }, Qt::QueuedConnection);
    });
}

void Updater::handleRange(const update::Range& range)
{
    m_pool.start([this, range, dir = appDir(), path = partPath()]() {
        QFile part(path);
        bool ok = part.open(QIODevice::ReadOnly);
        for (const update::FileEntry& entry : range.files) {
            ok = ok && !m_cancel && part.seek(entry.offset - range.offset) &&
                update::extractFile(part.read(entry.length), entry, update::stagedFilePath(dir, entry.path));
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
        if (!location.isEmpty() && QDir(location) == QDir(appDir())) {
            key.setValue(QStringLiteral("DisplayVersion"), m_options.currentVersion);
        }
    }
#endif
}

namespace {

constexpr int kPollMs = 200;
constexpr int kStartTimeoutMs = 60 * 1000;

#ifdef _WIN32
using Process = HANDLE;
const Process kNoProcess = nullptr;

Process launch(const QStringList& arguments)
{
    const QString exe = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
    std::wstring command = QStringLiteral("\"%1\" %2").arg(exe, arguments.join(QLatin1Char(' '))).toStdWString();
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(exe.toStdWString().c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr,
                        &startup, &process)) {
        return kNoProcess;
    }
    AllowSetForegroundWindow(process.dwProcessId);
    CloseHandle(process.hThread);
    return process.hProcess;
}

bool hasExited(Process process, bool* crashed)
{
    if (WaitForSingleObject(process, 0) != WAIT_OBJECT_0) {
        return false;
    }
    DWORD exitCode = 0;
    GetExitCodeProcess(process, &exitCode);
    *crashed = exitCode != 0;
    return true;
}

void release(Process process)
{
    CloseHandle(process);
}
#else
using Process = pid_t;
const Process kNoProcess = -1;

Process launch(const QStringList& arguments)
{
    const QByteArray program = QFile::encodeName(launchCommandPath());
    // Without FUSE the AppImage was started with an option the new process needs too.
    if (qEnvironmentVariable("APPDIR").contains(QStringLiteral("/appimage_extracted_"))) {
        qputenv("APPIMAGE_EXTRACT_AND_RUN", "1");
    }
    QList<QByteArray> values{program};
    for (const QString& argument : arguments) {
        values.append(argument.toLocal8Bit());
    }
    QList<char*> argv;
    for (QByteArray& value : values) {
        argv.append(value.data());
    }
    argv.append(nullptr);
    pid_t pid = kNoProcess;
    return posix_spawn(&pid, program.constData(), nullptr, nullptr, argv.data(), environ) == 0 ? pid : kNoProcess;
}

bool hasExited(Process process, bool* crashed)
{
    int status = 0;
    if (waitpid(process, &status, WNOHANG) != process) {
        return false;
    }
    // Being told to stop, for example at logout, is not a crash.
    const int signal = WIFSIGNALED(status) ? WTERMSIG(status) : 0;
    *crashed = signal != 0 ? signal != SIGTERM && signal != SIGINT && signal != SIGHUP : WEXITSTATUS(status) != 0;
    return true;
}

void release(Process) {}
#endif

bool startsUp(Process process, const QString& appDir)
{
    if (process == kNoProcess) {
        return false;
    }
    for (int waited = 0; waited < kStartTimeoutMs && !update::isConfirmed(appDir); waited += kPollMs) {
        bool crashed = false;
        if (hasExited(process, &crashed)) {
            return !crashed || update::isConfirmed(appDir);
        }
        QThread::msleep(kPollMs);
    }
    return true;
}

}

bool hasPendingUpdate()
{
    const Updater::Installation installation = Updater::Installation::detect();
    const QString version = QStringLiteral(FRAGMAN_VERSION);
    return (installation.kind == Kind::Files || installation.kind == Kind::Image) &&
        (update::wasInterrupted(installation.dir, version) ||
         !update::readyVersion(describe(installation, update::decodeKey(kPublicKey)), version).isEmpty()) &&
        isWritable(installation.dir);
}

void applyPendingUpdate(const QStringList& arguments)
{
    const update::Installed installed = describe(Updater::Installation::detect(), update::decodeKey(kPublicKey));
    const QString& appDir = installed.dir;
    const QString version = QStringLiteral(FRAGMAN_VERSION);
    if (update::wasInterrupted(appDir, version)) {
        update::rollback(installed, false);
    } else if (update::apply(installed, version)) {
#ifdef _WIN32
        // A broken build must not leave a system error dialog on screen.
        const UINT mode = SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
#endif
        const Process process = launch(arguments);
#ifdef _WIN32
        SetErrorMode(mode);
#endif
        const bool ok = startsUp(process, appDir);
        if (process != kNoProcess) {
            release(process);
        }
        if (ok) {
            return;
        }
        update::rollback(installed, true);
    }
    launchApplication(arguments);
}

void launchApplication(const QStringList& arguments)
{
    const Process process = launch(arguments);
    if (process != kNoProcess) {
        release(process);
    }
}

}
