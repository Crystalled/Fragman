#include "core/AppCore.h"
#include "capture/ICaptureBackend.h"
#include "capture/ScreenshotService.h"
#ifdef __linux__
#include "capture/LinuxObsBackend.h"
#else
#include "capture/WindowsObsBackend.h"
#endif
#include "core/ConfigManager.h"
#include "capture/AudioHistory.h"
#include "capture/AudioLevels.h"
#include "core/FilePicker.h"
#include "core/FormerName.h"
#include "core/HotkeyManager.h"
#ifdef __linux__
#include "core/LinuxDesktopIntegration.h"
#endif
#include "core/NativeOsdOverlay.h"
#include "core/Updater.h"
#include "core/Watchdog.h"
#include "core/Win32WindowChrome.h"
#include "editor/ExportQueue.h"
#include "editor/MediaEditorController.h"
#include "library/Database.h"
#include "library/FileTrash.h"
#include "library/ClipMedia.h"
#include "library/GameNames.h"
#include "library/MediaText.h"
#include "library/LibraryModel.h"
#include "library/Thumbnailer.h"

#include <QRegularExpression>
#include <QAction>
#include <QApplication>
#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QJSEngine>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPixmap>
#include <QPixmapCache>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QSet>
#include <QQuickWindow>
#include <QScreen>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QSystemTrayIcon>
#include <QWidgetAction>
#include <QThread>
#include <QTimer>
#include <QTranslator>
#include <QUrl>
#include <QWindow>
#include <QtQml>
#include <QtQml/qqmlextensionplugin.h>

#include <cmath>
#include <spdlog/sinks/rotating_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>
#include <sqlite3.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <utility>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <malloc.h>
#include <mmsystem.h>
#include <psapi.h>
#include <shellapi.h>
#include <QSettings>
#elif defined(__linux__)
#include <cerrno>
#include <csignal>
#include <QProcess>
#include <QSaveFile>
#include <unistd.h>
#ifdef __GLIBC__
#include <malloc.h>
#endif
#ifdef FRAGMAN_HAS_QT_MULTIMEDIA
#include <QSoundEffect>
#endif
#endif

Q_IMPORT_QML_PLUGIN(Fragman_UIPlugin)

static void initBundledTranslationsResource()
{
#ifdef FRAGMAN_HAS_I18N_RESOURCES
    Q_INIT_RESOURCE(fragman_i18n);
#endif
}

static void initBundledIconsResource()
{
#ifdef FRAGMAN_HAS_ICON_RESOURCES
    Q_INIT_RESOURCE(fragman_icons);
#endif
}

namespace {

std::atomic<fragman::AppCore*> g_activeLogTarget{nullptr};
std::atomic<spdlog::logger*> g_activeSpdLogger{nullptr};

qint64 readProcessMemoryBytes()
{
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS_EX2 pmc2{};
    pmc2.cb = sizeof(pmc2);
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PPROCESS_MEMORY_COUNTERS>(&pmc2), sizeof(pmc2)) &&
        pmc2.PrivateWorkingSetSize > 0) {
        return static_cast<qint64>(pmc2.PrivateWorkingSetSize);
    }
    PROCESS_MEMORY_COUNTERS pmc{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
        return static_cast<qint64>(pmc.WorkingSetSize);
    }
    return 0;
#elif defined(__linux__)
    QFile rollup(QStringLiteral("/proc/self/smaps_rollup"));
    if (rollup.open(QIODevice::ReadOnly)) {
        qint64 privateKb = 0;
        const QList<QByteArray> lines = rollup.readAll().split('\n');
        for (const QByteArray& line : lines) {
            if (line.startsWith("Private_Clean:") || line.startsWith("Private_Dirty:")) {
                privateKb += line.simplified().split(' ').value(1).toLongLong();
            }
        }
        if (privateKb > 0) {
            return privateKb * 1024;
        }
    }
    QFile statm(QStringLiteral("/proc/self/statm"));
    if (statm.open(QIODevice::ReadOnly)) {
        const QByteArray line = statm.readLine().trimmed();
        const QList<QByteArray> parts = line.split(' ');
        if (parts.size() >= 2) {
            bool ok = false;
            const qint64 pages = parts.at(1).toLongLong(&ok);
            if (ok && pages > 0) {
                return pages * static_cast<qint64>(sysconf(_SC_PAGESIZE));
            }
        }
    }
    return 0;
#else
    return 0;
#endif
}

QString formatFreeBytes(qint64 bytes)
{
    if (bytes <= 0) {
        return QStringLiteral("0 GB");
    }
    constexpr double kGb = 1024.0 * 1024.0 * 1024.0;
    constexpr double kTb = kGb * 1024.0;
    const double val = static_cast<double>(bytes);
    if (val >= kTb) {
        return QStringLiteral("%1 TB").arg(val / kTb, 0, 'f', 2);
    }
    return QStringLiteral("%1 GB").arg(val / kGb, 0, 'f', 1);
}

QString formatDisplaySaveLocation(const QString& directoryPath)
{
    const QString trimmed = directoryPath.trimmed();
    if (trimmed.isEmpty()) {
        return QStringLiteral("Fragman");
    }

    const QString clean = QDir::cleanPath(trimmed);
    const QString homeClean = QDir::cleanPath(QDir::homePath());
#ifdef _WIN32
    constexpr Qt::CaseSensitivity kPathCase = Qt::CaseInsensitive;
#else
    constexpr Qt::CaseSensitivity kPathCase = Qt::CaseSensitive;
#endif
    if (!homeClean.isEmpty() && clean.startsWith(homeClean + QLatin1Char('/'), kPathCase)) {
        const QString rel = clean.mid(homeClean.size() + 1);
        if (!rel.isEmpty()) {
            return QDir::toNativeSeparators(rel);
        }
    }

    if (clean.size() > 32) {
        const QStringList parts = clean.split(QLatin1Char('/'), Qt::SkipEmptyParts);
        if (parts.size() >= 3) {
            return QDir::toNativeSeparators(
                parts.first() + QStringLiteral("/\u2026/") + parts.at(parts.size() - 2) + QLatin1Char('/') + parts.last());
        }
    }
    return QDir::toNativeSeparators(clean);
}

#ifdef __linux__
QString readTrimmedTextFile(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return {};
    }
    return QString::fromUtf8(file.readLine()).trimmed();
}

QString lookupLinuxCpuName()
{
    QFile cpuinfo(QStringLiteral("/proc/cpuinfo"));
    if (!cpuinfo.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return {};
    }
    while (!cpuinfo.atEnd()) {
        const QString line = QString::fromUtf8(cpuinfo.readLine());
        if (line.startsWith(QStringLiteral("model name"))) {
            const int colon = line.indexOf(QLatin1Char(':'));
            if (colon >= 0) {
                const QString name = line.mid(colon + 1).simplified();
                if (!name.isEmpty()) {
                    return name;
                }
            }
        }
    }
    return {};
}

QString normalizeHexPciId(QString id)
{
    id = id.trimmed().toLower();
    if (id.startsWith(QStringLiteral("0x"))) {
        id = id.mid(2);
    }
    return id;
}

QString lookupPciIdsDeviceName(const QString& vendorHex, const QString& deviceHex)
{
    if (vendorHex.isEmpty() || deviceHex.isEmpty()) {
        return {};
    }

    QFile pciIds(QStringLiteral("/usr/share/hwdata/pci.ids"));
    if (!pciIds.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return {};
    }

    const QString vendorPrefix = vendorHex + QStringLiteral("  ");
    const QString devicePrefix = QLatin1Char('\t') + deviceHex + QStringLiteral("  ");
    bool inVendor = false;
    QString rawDeviceName;

    while (!pciIds.atEnd()) {
        const QString line = QString::fromUtf8(pciIds.readLine());
        if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) {
            continue;
        }
        if (!line.startsWith(QLatin1Char('\t'))) {
            if (inVendor) {
                break;
            }
            if (line.startsWith(vendorPrefix)) {
                inVendor = true;
            }
            continue;
        }
        if (inVendor && line.startsWith(devicePrefix)) {
            rawDeviceName = line.mid(devicePrefix.size()).simplified();
            break;
        }
    }

    if (rawDeviceName.isEmpty()) {
        return {};
    }

    QString friendly = rawDeviceName;
    const int openBracket = rawDeviceName.indexOf(QLatin1Char('['));
    const int closeBracket = rawDeviceName.indexOf(QLatin1Char(']'), openBracket + 1);
    if (openBracket >= 0 && closeBracket > openBracket + 1) {
        friendly = rawDeviceName.mid(openBracket + 1, closeBracket - openBracket - 1).simplified();
    }

    QString vendorShort;
    if (vendorHex == QStringLiteral("1002")) {
        vendorShort = QStringLiteral("AMD");
    } else if (vendorHex == QStringLiteral("10de")) {
        vendorShort = QStringLiteral("NVIDIA");
    } else if (vendorHex == QStringLiteral("8086")) {
        vendorShort = QStringLiteral("Intel");
    }

    if (!vendorShort.isEmpty() && !friendly.contains(vendorShort, Qt::CaseInsensitive)) {
        return vendorShort + QLatin1Char(' ') + friendly;
    }
    return friendly;
}

QString lookupLinuxGpuName()
{
    QDir drmDir(QStringLiteral("/sys/class/drm"));
    const QStringList entries = drmDir.entryList({QStringLiteral("card*")}, QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    QString firstGpu;
    for (const QString& entry : entries) {
        if (entry.contains(QLatin1Char('-'))) {
            continue;
        }
        const QString devDir = drmDir.filePath(entry + QStringLiteral("/device"));
        const QString pciClass = readTrimmedTextFile(devDir + QStringLiteral("/class")).toLower();
        if (!pciClass.isEmpty() && !pciClass.startsWith(QStringLiteral("0x03"))) {
            continue;
        }
        const QString vendorHex = normalizeHexPciId(readTrimmedTextFile(devDir + QStringLiteral("/vendor")));
        const QString deviceHex = normalizeHexPciId(readTrimmedTextFile(devDir + QStringLiteral("/device")));
        const QString resolved = lookupPciIdsDeviceName(vendorHex, deviceHex);
        if (resolved.isEmpty()) {
            continue;
        }
        const QString bootVga = readTrimmedTextFile(devDir + QStringLiteral("/boot_vga"));
        if (bootVga == QStringLiteral("1")) {
            return resolved;
        }
        if (firstGpu.isEmpty()) {
            firstGpu = resolved;
        }
    }
    if (!firstGpu.isEmpty()) {
        return firstGpu;
    }

    QProcess lspci;
    lspci.start(QStringLiteral("lspci"), {});
    if (lspci.waitForFinished(1500) && lspci.exitStatus() == QProcess::NormalExit && lspci.exitCode() == 0) {
        const QString output = QString::fromUtf8(lspci.readAllStandardOutput());
        for (const QString& line : output.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
            if (line.contains(QStringLiteral("VGA compatible controller:"), Qt::CaseInsensitive) ||
                line.contains(QStringLiteral("3D controller:"), Qt::CaseInsensitive) ||
                line.contains(QStringLiteral("Display controller:"), Qt::CaseInsensitive)) {
                const int firstColon = line.indexOf(QLatin1Char(':'));
                const int secondColon = (firstColon >= 0) ? line.indexOf(QLatin1Char(':'), firstColon + 1) : -1;
                if (secondColon >= 0) {
                    const QString desc = line.mid(secondColon + 1).simplified();
                    if (!desc.isEmpty()) {
                        return desc;
                    }
                }
            }
        }
    }
    return {};
}
#endif

}

namespace fragman {

namespace {

void loadBundledFonts()
{
    static bool loaded = false;
    if (std::exchange(loaded, true)) {
        return;
    }
    for (const char* name : {"Barlow-Regular", "Barlow-Medium", "Barlow-SemiBold", "Barlow-Bold",
                             "BarlowCondensed-Medium", "BarlowCondensed-SemiBold"}) {
        QFontDatabase::addApplicationFont(QStringLiteral(":/fonts/%1.ttf").arg(QLatin1String(name)));
    }
}
constexpr std::size_t kMaxLogBytes = 5ULL * 1024ULL * 1024ULL;
constexpr std::size_t kMaxLogFiles = 3;
constexpr int kIpcConnectTimeoutMs = 400;
constexpr int kIpcWriteTimeoutMs = 500;
constexpr int kMetricsRefreshIntervalMs = 4000;
}

AppCore::AppCore(QObject* parent)
    : AppCore(Options{}, parent)
{
}

AppCore::AppCore(Options options, QObject* parent)
    : QObject(parent)
    , m_options(std::move(options))
    , m_logFilePath(m_options.logFilePath.isEmpty() ? resolveDefaultLogPath() : m_options.logFilePath)
    , m_sqliteVersion(QString::fromUtf8(sqlite3_libversion()))
{
}

AppCore::~AppCore()
{
    m_shuttingDown = true;
    if (m_engine) {
        destroyUiEngine();
    }

    shutdownSubsystems();

    if (m_trayIcon) {
        m_trayIcon->hide();
        m_trayIcon.reset();
    }
    m_trayMenu.reset();

    if (m_ipcServer) {
        m_ipcServer->close();
        m_ipcServer.reset();
    }

    if (m_lockFile) {
        m_lockFile->unlock();
        m_lockFile.reset();
    }

    if (m_translator) {
        QCoreApplication::removeTranslator(m_translator.get());
        m_translator.reset();
    }

    AppCore* expected = this;
    if (g_activeLogTarget.compare_exchange_strong(expected, nullptr)) {
        g_activeSpdLogger.store(nullptr);
        qInstallMessageHandler(nullptr);
    }

    if (m_logger) {
        m_logger->info("AppCore shutdown complete (teardowns={}).", m_teardownCount);
        m_logger->flush();
        m_logger.reset();
    }
}

void AppCore::shutdownSubsystems()
{
    m_shuttingDown = true;
    m_updater.reset();
    if (m_uiTrimDebounceTimer) {
        m_uiTrimDebounceTimer->stop();
    }
    if (m_uiGcTimer) {
        m_uiGcTimer->stop();
    }
    if (m_delayedTrayTrimTimer) {
        m_delayedTrayTrimTimer->stop();
    }
    if (m_trayMaintenanceTimer) {
        m_trayMaintenanceTimer->stop();
    }
    if (m_metricsTimer) {
        m_metricsTimer->stop();
    }
    if (m_osdTimer) {
        m_osdTimer->stop();
    }
    if (m_nativeOsd) {
        m_nativeOsd->dismiss(true);
        m_nativeOsd.reset();
    }
    if (m_replayModeTimer) {
        m_replayModeTimer->stop();
    }
    if (m_gameWatchTimer) {
        m_gameWatchTimer->stop();
    }
    if (m_telemetryTimer) {
        m_telemetryTimer->stop();
    }
    if (m_replaySaveTimer) {
        m_replaySaveTimer->stop();
    }
    m_clipMedia.reset();
    m_exportQueue.reset();
    m_editorController.reset();

    m_clipModel.reset();
    m_shotModel.reset();
    m_libraryModel.reset();
    if (m_database) {
        m_database->close();
        m_database.reset();
    }
    m_thumbnailer.reset();
    m_screenshotService.reset();

    stopCaptureReconfigWorker();
    if (m_watchdog) {
        m_watchdog->stop();
        m_watchdog.reset();
    }
    if (m_hotkeyManager) {
        m_hotkeyManager->shutdown();
        m_hotkeyManager.reset();
    }
    if (m_captureBackend) {
        persistPipewireRestoreToken();
        audio_levels::stop();
        m_captureBackend->shutdown();
        m_captureBackend.reset();
    }
}

QString AppCore::resolveDefaultLogPath()
{
    QString baseDir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (baseDir.isEmpty()) {
        baseDir = QDir::homePath() + QStringLiteral("/.local/share/Fragman");
    }
    return QDir(baseDir).filePath(QStringLiteral("logs/fragman.log"));
}

bool AppCore::acquireSingleInstanceLock()
{
    const QString lockPath = QDir(QDir::tempPath()).filePath(m_options.instanceKey + QStringLiteral(".lock"));
    m_lockFile = std::make_unique<QLockFile>(lockPath);
    m_lockFile->setStaleLockTime(0);

    if (!m_lockFile->tryLock(0)) {
        m_lockFile.reset();
        notifyExistingInstance(m_options.instanceKey);
        return false;
    }

    QLocalServer::removeServer(m_options.instanceKey);
    m_ipcServer = std::make_unique<QLocalServer>(this);
    connect(m_ipcServer.get(), &QLocalServer::newConnection, this, &AppCore::handleIpcConnection);

    if (!m_ipcServer->listen(m_options.instanceKey)) {
        qWarning("AppCore: failed to listen on single-instance IPC socket '%s' (%s).",
                 qUtf8Printable(m_options.instanceKey),
                 qUtf8Printable(m_ipcServer->errorString()));
    }

    return true;
}

bool AppCore::notifyExistingInstance(const QString& instanceKey)
{
    QLocalSocket socket;
    socket.connectToServer(instanceKey);
    if (!socket.waitForConnected(kIpcConnectTimeoutMs)) {
        qWarning("AppCore: notifyExistingInstance connectToServer('%s') failed: %s",
                 qUtf8Printable(instanceKey),
                 qUtf8Printable(socket.errorString()));
        return false;
    }

    const qint64 written = socket.write("SHOW\n");
    if (written <= 0) {
        return false;
    }
    socket.flush();

    QElapsedTimer flushTimer;
    flushTimer.start();
    while (socket.bytesToWrite() > 0 && flushTimer.elapsed() < kIpcWriteTimeoutMs) {
        if (QCoreApplication::instance()) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        }
        if (socket.bytesToWrite() > 0 && !socket.waitForBytesWritten(20)) {
            if (socket.state() == QLocalSocket::UnconnectedState) {
                break;
            }
        }
        if (socket.bytesToWrite() > 0) {
            QThread::msleep(2);
        }
    }

    if (socket.bytesToWrite() > 0) {
        qWarning("AppCore: notifyExistingInstance timed out with %lld bytes remaining: %s",
                 static_cast<long long>(socket.bytesToWrite()),
                 qUtf8Printable(socket.errorString()));
        return false;
    }

    if (QCoreApplication::instance()) {
        for (int i = 0; i < 4; ++i) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        }
    }
    socket.disconnectFromServer();
    if (socket.state() != QLocalSocket::UnconnectedState) {
        socket.waitForDisconnected(50);
    }
    return true;
}

void AppCore::handleIpcConnection()
{
    if (!m_ipcServer) {
        return;
    }

    while (m_ipcServer->hasPendingConnections()) {
        QLocalSocket* client = m_ipcServer->nextPendingConnection();
        if (!client) {
            continue;
        }

        auto handled = std::make_shared<bool>(false);
        auto processData = [this, client, handled]() {
            if (*handled) {
                return;
            }
            const QByteArray data = client->readAll();
            if (data.contains("SHOW")) {
                *handled = true;
                if (m_logger) {
                    m_logger->info("Received single-instance SHOW wakeup over local IPC.");
                }
                openWindow();
                client->disconnectFromServer();
            }
        };

        connect(client, &QLocalSocket::readyRead, this, processData);
        connect(client, &QLocalSocket::readChannelFinished, this, processData);
        connect(client, &QLocalSocket::disconnected, this, [client, processData]() {
            processData();
            client->deleteLater();
        });

        if (client->bytesAvailable() > 0) {
            processData();
        }
    }
}

bool AppCore::initialize()
{
    if (m_initialized) {
        return true;
    }

    m_shuttingDown = false;
    QPixmapCache::setCacheLimit(2048);

    initBundledTranslationsResource();
    setupLogger();

    m_config = std::make_unique<ConfigManager>(m_options.configFilePath);
    if (!m_config->load()) {
        if (m_logger) {
            m_logger->warn("ConfigManager fell back to in-memory defaults at '{}'.",
                           m_config->configFilePath().toStdString());
        }
    }

#ifdef _WIN32
    if (m_options.enableNativeSystemIntegration &&
        Updater::Installation::detect().kind == Updater::Installation::Kind::Files) {
        former_name::updateInstallation(QCoreApplication::applicationDirPath());
        // The installation may have moved since the entry was written.
        if (m_config->startWithSystem()) {
            setStartWithSystem(true);
        }
    }
#endif
#ifdef __linux__
    if (m_options.enableNativeSystemIntegration) {
        registerPortalAppId();
        if (m_config->startWithSystem()) {
            refreshAutostartEntry();
        }
    }
#endif

    const QString rawLang = m_config->language().trimmed();
    m_currentLanguage = (rawLang == QStringLiteral("tr_TR"))
        ? QStringLiteral("tr_TR")
        : QStringLiteral("en_US");
    applyTranslator(m_currentLanguage);
    media_text::setLanguage(m_currentLanguage);
    loadBundledFonts();
    setupApplicationTypography();
    m_lastOsdProgressStyle = m_config->osdProgressStyle();
    m_lastOsdGlassEffect = m_config->osdGlassEffect();
    connect(m_config.get(), &ConfigManager::appearanceChanged, this, [this]() {
        if (!m_config) {
            return;
        }
        const QString curStyle = m_config->osdProgressStyle();
        if (curStyle != m_lastOsdProgressStyle) {
            m_lastOsdProgressStyle = curStyle;
            emit osdProgressStyleChanged();
        }
        const bool curGlass = m_config->osdGlassEffect();
        if (curGlass != m_lastOsdGlassEffect) {
            m_lastOsdGlassEffect = curGlass;
            emit osdGlassEffectChanged();
        }
    });

    m_metricsTimer = new QTimer(this);
    m_metricsTimer->setTimerType(Qt::CoarseTimer);
    m_metricsTimer->setInterval(kMetricsRefreshIntervalMs);
    connect(m_metricsTimer, &QTimer::timeout, this, &AppCore::refreshSystemMetrics);

    m_osdTimer = new QTimer(this);
    m_osdTimer->setSingleShot(true);
    connect(m_osdTimer, &QTimer::timeout, this, &AppCore::dismissOsdNotification);

    m_replaySaveTimer = new QTimer(this);
    m_replaySaveTimer->setInterval(150);
    connect(m_replaySaveTimer, &QTimer::timeout, this, &AppCore::pollReplaySaves);

    m_telemetryTimer = new QTimer(this);
    m_telemetryTimer->setTimerType(Qt::CoarseTimer);
    m_telemetryTimer->setInterval(10000);
    connect(m_telemetryTimer, &QTimer::timeout, this, [this]() {
        logCaptureTelemetry("10s");
        checkDiskSpace();
    });

    m_gameWatchTimer = new QTimer(this);
    m_gameWatchTimer->setTimerType(Qt::CoarseTimer);
    m_gameWatchTimer->setInterval(m_options.gameWatchIntervalMs);
    connect(m_gameWatchTimer, &QTimer::timeout, this, &AppCore::watchGame);

    m_hiddenDesktopTimer = new QTimer(this);
    m_hiddenDesktopTimer->setInterval(100);
    connect(m_hiddenDesktopTimer, &QTimer::timeout, this, &AppCore::updateHiddenDesktop);

    m_gameSettingsTimer = new QTimer(this);
    m_gameSettingsTimer->setTimerType(Qt::CoarseTimer);
    m_gameSettingsTimer->setInterval(1000);
    connect(m_gameSettingsTimer, &QTimer::timeout, this, &AppCore::followGameSettings);
    connect(m_config.get(), &ConfigManager::gameSettingsChanged, this, [this]() {
        updateGameSettingsTimer();
        if (!m_config->activeGame().isEmpty()) {
            syncActiveCaptureConfig(true);
        }
        emit captureStateChanged();
    });
    updateGameSettingsTimer();

    m_uiTrimDebounceTimer = new QTimer(this);
    m_uiTrimDebounceTimer->setSingleShot(true);
    m_uiTrimDebounceTimer->setInterval(150);
    connect(m_uiTrimDebounceTimer, &QTimer::timeout, this, &AppCore::trimOpenUiMemory);

    m_uiGcTimer = new QTimer(this);
    m_uiGcTimer->setTimerType(Qt::CoarseTimer);
    m_uiGcTimer->setInterval(15000);
    connect(m_uiGcTimer, &QTimer::timeout, this, &AppCore::trimOpenUiMemory);

    m_delayedTrayTrimTimer = new QTimer(this);
    m_delayedTrayTrimTimer->setSingleShot(true);
    connect(m_delayedTrayTrimTimer, &QTimer::timeout, this, [this]() {
        if (!m_shuttingDown && !isWindowOpen()) {
            trimProcessMemory(true);
        }
    });

    m_trayMaintenanceTimer = new QTimer(this);
    m_trayMaintenanceTimer->setTimerType(Qt::CoarseTimer);
    m_trayMaintenanceTimer->setInterval(30000);
    connect(m_trayMaintenanceTimer, &QTimer::timeout, this, [this]() {
        if (!m_shuttingDown && !isWindowOpen()) {
            trimProcessMemory(true);
        }
    });

    setupCaptureSubsystem();
    setupLibrarySubsystem();
    refreshSystemMetrics();

    m_appIcon = createAppIcon();
    if (auto* app = qobject_cast<QApplication*>(QCoreApplication::instance())) {
        app->setWindowIcon(m_appIcon);
    }
    setupTrayIcon();

    if (m_options.enableNativeSystemIntegration) {
        m_nativeOsd = std::make_unique<NativeOsdOverlay>(this);
        if (!m_nativeOsd->isSupported()) {
            m_nativeOsd.reset();
        }
    }

    Updater::Options updaterOptions;
    updaterOptions.automatic = [this]() { return m_config && m_config->autoUpdate(); };
    updaterOptions.busy = [this]() { return recordingActive() || m_autoArmedByGame; };
    m_updater = std::make_unique<Updater>(std::move(updaterOptions));
    connect(m_updater.get(), &Updater::changed, this, [this]() {
        // Packages cannot update themselves, so mention a new version once.
        if (m_updater->state() == QStringLiteral("available") && m_announcedVersion != m_updater->newVersion()) {
            m_announcedVersion = m_updater->newVersion();
            showOsdNotification(tr("Sürüm %1 yayınlandı").arg(m_announcedVersion),
                                tr("Ayarlar'dan indirebilirsin."), QStringLiteral("info"));
        }
    });
    if (m_options.enableNativeSystemIntegration) {
        m_updater->start();
    }

    if (m_logger) {
        m_logger->info("AppCore initialized | SQLite {} | Backend {} | Encoders [{}] | Config '{}' | Language '{}'",
                       m_sqliteVersion.toStdString(),
                       backendAvailable() ? "available" : "unavailable",
                       m_detectedEncoders.join(QStringLiteral(", ")).toStdString(),
                       m_config->configFilePath().toStdString(),
                       m_currentLanguage.toStdString());
        m_logger->flush();
    }

    m_initialized = true;
    m_delayedTrayTrimTimer->start(3000);
    m_trayMaintenanceTimer->start(30000);
    emit languageChanged();
    emit captureStateChanged();
    emit watchdogStateChanged();
    emit hotkeysChanged();
    emit statusTextChanged();
    emit metricsChanged();
    return true;
}

void AppCore::refreshEncoderMetadata()
{
    m_detectedEncoders.clear();
    m_supportedCodecs.clear();
    m_hasHardwareEncoder = false;
    m_primaryGpuEncoderLabel.clear();

#ifdef _WIN32
    if (m_detectedCpuName.isEmpty()) {
        wchar_t cpuBuf[256]{};
        DWORD cpuBufSize = sizeof(cpuBuf);
        if (RegGetValueW(
                HKEY_LOCAL_MACHINE,
                L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
                L"ProcessorNameString",
                RRF_RT_REG_SZ,
                nullptr,
                cpuBuf,
                &cpuBufSize) == ERROR_SUCCESS) {
            m_detectedCpuName = QString::fromWCharArray(cpuBuf).simplified();
        }
    }
    if (m_detectedGpuName.isEmpty()) {
        DISPLAY_DEVICEW dd{};
        dd.cb = sizeof(dd);
        for (DWORD idx = 0; EnumDisplayDevicesW(nullptr, idx, &dd, 0); ++idx) {
            if ((dd.StateFlags & DISPLAY_DEVICE_ACTIVE) != 0) {
                const QString name = QString::fromWCharArray(dd.DeviceString).simplified();
                if (!name.isEmpty()) {
                    m_detectedGpuName = name;
                    if ((dd.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) != 0) {
                        break;
                    }
                }
            }
            dd = {};
            dd.cb = sizeof(dd);
        }
    }
#elif defined(__linux__)
    if (m_detectedCpuName.isEmpty()) {
        m_detectedCpuName = lookupLinuxCpuName();
    }
    if (m_detectedGpuName.isEmpty()) {
        m_detectedGpuName = lookupLinuxGpuName();
    }
#endif

    if (!m_captureBackend) {
        m_supportedCodecs = {QStringLiteral("h264")};
        m_recommendedEncoder = QStringLiteral("x264");
        m_recommendedCodec = QStringLiteral("h264");
        return;
    }

    const EncoderCapabilities caps = m_captureBackend->detectHardwareEncoders();
    for (const std::string& label : caps.supportedLabels()) {
        m_detectedEncoders.append(QString::fromStdString(label));
    }

    m_hasHardwareEncoder = caps.hasNvenc() || caps.hasAmf() || caps.hasQsv() || caps.hasVaapi();
    if (caps.hasNvenc()) {
        m_primaryGpuEncoderLabel = QStringLiteral("NVENC");
    } else if (caps.hasAmf()) {
        m_primaryGpuEncoderLabel = QStringLiteral("AMF");
    } else if (caps.hasQsv()) {
        m_primaryGpuEncoderLabel = QStringLiteral("QSV");
    } else if (caps.hasVaapi()) {
        m_primaryGpuEncoderLabel = QStringLiteral("VAAPI");
    }

    if (m_hasHardwareEncoder) {
        m_recommendedEncoder = QStringLiteral("auto_gpu");
        const QString gpuUpper = m_detectedGpuName.toUpper();
        const bool hwAv1Gen =
            gpuUpper.contains(QStringLiteral("RTX 40")) ||
            gpuUpper.contains(QStringLiteral("RTX 50")) ||
            gpuUpper.contains(QStringLiteral("RX 7")) ||
            gpuUpper.contains(QStringLiteral("RX 8")) ||
            gpuUpper.contains(QStringLiteral("RX 9")) ||
            gpuUpper.contains(QStringLiteral("ARC "));
        const bool capsHasAv1 =
            (caps.hasNvenc() && caps.nvencAv1) ||
            (caps.hasAmf() && caps.amfAv1) ||
            (caps.hasQsv() && caps.qsvAv1) ||
            (caps.hasVaapi() && caps.vaapiAv1);
        const bool capsHasHevc =
            (caps.hasNvenc() && caps.nvencHevc) ||
            (caps.hasAmf() && caps.amfHevc) ||
            (caps.hasQsv() && caps.qsvHevc) ||
            (caps.hasVaapi() && caps.vaapiHevc);

        if (hwAv1Gen && capsHasAv1) {
            m_recommendedCodec = QStringLiteral("av1");
        } else if (capsHasHevc) {
            m_recommendedCodec = QStringLiteral("hevc");
        } else {
            m_recommendedCodec = QStringLiteral("h264");
        }
    } else {
        m_recommendedEncoder = QStringLiteral("x264");
        m_recommendedCodec = QStringLiteral("h264");
    }

    const bool useCpu = !m_hasHardwareEncoder ||
        (m_config && (m_config->encoderPreference() == QStringLiteral("x264") ||
                      m_config->encoderPreference() == QStringLiteral("cpu_x264")));

    if (useCpu) {
        m_supportedCodecs = {QStringLiteral("h264")};
    } else if (caps.hasNvenc()) {
        if (caps.nvencH264) m_supportedCodecs << QStringLiteral("h264");
        if (caps.nvencHevc) m_supportedCodecs << QStringLiteral("hevc");
        if (caps.nvencAv1) m_supportedCodecs << QStringLiteral("av1");
    } else if (caps.hasAmf()) {
        if (caps.amfH264) m_supportedCodecs << QStringLiteral("h264");
        if (caps.amfHevc) m_supportedCodecs << QStringLiteral("hevc");
        if (caps.amfAv1) m_supportedCodecs << QStringLiteral("av1");
    } else if (caps.hasQsv()) {
        if (caps.qsvH264) m_supportedCodecs << QStringLiteral("h264");
        if (caps.qsvHevc) m_supportedCodecs << QStringLiteral("hevc");
        if (caps.qsvAv1) m_supportedCodecs << QStringLiteral("av1");
    } else if (caps.hasVaapi()) {
        if (caps.vaapiH264) m_supportedCodecs << QStringLiteral("h264");
        if (caps.vaapiHevc) m_supportedCodecs << QStringLiteral("hevc");
        if (caps.vaapiAv1) m_supportedCodecs << QStringLiteral("av1");
    }

    if (m_supportedCodecs.isEmpty()) {
        m_supportedCodecs = {QStringLiteral("h264")};
    }

    if (m_exportQueue) {
        if (useCpu) {
            m_exportQueue->setHardwareEncoderName(QString{});
        } else if (caps.hasNvenc()) {
            m_exportQueue->setHardwareEncoderName(QStringLiteral("h264_nvenc"));
        } else if (caps.hasAmf()) {
            m_exportQueue->setHardwareEncoderName(QStringLiteral("h264_amf"));
        } else if (caps.hasQsv()) {
            m_exportQueue->setHardwareEncoderName(QStringLiteral("h264_qsv"));
        } else if (caps.hasVaapi()) {
            m_exportQueue->setHardwareEncoderName(QStringLiteral("h264_vaapi"));
        } else {
            m_exportQueue->setHardwareEncoderName(QString{});
        }
    }
}

void AppCore::refreshSystemMetrics()
{
    const qint64 ramBytes = readProcessMemoryBytes();
    const double ramMb = static_cast<double>(ramBytes) / (1024.0 * 1024.0);
    const QString nextRam = (ramBytes > 0)
        ? QStringLiteral("%1 MB").arg(ramMb, 0, 'f', 1)
        : QStringLiteral("—");

    QString nextDrive = QStringLiteral("—");
    if (m_config) {
        QString probePath = m_config->outputDirectory();
        while (!probePath.isEmpty() && !QDir(probePath).exists()) {
            const QString parent = QFileInfo(probePath).absolutePath();
            if (parent == probePath) {
                break;
            }
            probePath = parent;
        }
        const QStorageInfo storage(probePath.isEmpty() ? QDir::homePath() : probePath);
        if (storage.isValid() && storage.bytesAvailable() > 0) {
            nextDrive = formatFreeBytes(storage.bytesAvailable());
        }
    }

    if (nextRam != m_formattedProcessRam || nextDrive != m_captureDriveFreeText) {
        m_formattedProcessRam = nextRam;
        m_captureDriveFreeText = nextDrive;
        emit metricsChanged();
    }
    updateGameActive();
}

void AppCore::updateGameActive()
{
    const bool active = m_captureBackend && m_captureBackend->isAvailable() &&
        m_captureBackend->getActiveWindow().isLikelyGame;
    if (m_gameActive != active) {
        m_gameActive = active;
        emit gameActiveChanged();
    }
}

bool AppCore::isGameActive() const { return m_gameActive; }

void AppCore::updateTelemetryTimerState()
{
    if (!m_telemetryTimer) {
        return;
    }
    const bool active = m_captureBackend && (m_captureBackend->isReplayArmed() || m_captureBackend->isRecording());
    if (active) {
        if (!m_telemetryTimer->isActive()) {
            m_telemetryTimer->start();
            m_gameWatchTimer->start();
            checkDiskSpace();
        }
    } else if (m_telemetryTimer->isActive()) {
        m_telemetryTimer->stop();
        m_gameWatchTimer->stop();
    }
    updateHiddenDesktop();
}

void AppCore::updateHiddenDesktop()
{
    if (!m_captureBackend || !m_config || !m_hiddenDesktopTimer) {
        return;
    }
    const bool watching = m_config->hideDesktop() && m_captureBackend->isReplayArmed();
    if (watching != m_hiddenDesktopTimer->isActive()) {
        watching ? m_hiddenDesktopTimer->start() : m_hiddenDesktopTimer->stop();
    }
    // A recording started by hand is meant to show whatever is on the screen.
    const bool mayHide = watching && !m_captureBackend->isRecording();
    const ActiveWindowInfo active = mayHide ? m_captureBackend->getActiveWindow() : ActiveWindowInfo{};
    m_captureBackend->setPictureHidden(mayHide && !active.isLikelyGame);
    if (mayHide) {
        warnAboutWindowedGame(active);
    }
}

void AppCore::warnAboutWindowedGame(const ActiveWindowInfo& active)
{
    const QString program = QString::fromStdString(active.processName).toLower();
    if (active.isLikelyGame) {
        m_fullscreenGames.insert(program);
        m_windowedGame.clear();
        return;
    }
    const bool isGame = m_fullscreenGames.contains(program) ||
        (!program.startsWith(QStringLiteral("leagueclient")) && !game_names::fromKnownProcess(program).isEmpty());
    if (!isGame || m_warnedGames.contains(program)) {
        m_windowedGame.clear();
        return;
    }
    if (m_windowedGame != program) {
        m_windowedGame = program;
        m_windowedSince.start();
        return;
    }
    // Many games open as a small window before they fill the screen.
    constexpr qint64 kPatienceMs = 8000;
    if (m_windowedSince.elapsed() < kPatienceMs) {
        return;
    }
    m_warnedGames.insert(program);
    showOsdNotification(tr("Oyun siyah kaydediliyor"), tr("Pencere modunda, tam ekrana al"), QStringLiteral("warning"));
}

namespace {

bool processRuns(unsigned long processId)
{
#ifdef _WIN32
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
    if (!process) {
        return GetLastError() == ERROR_ACCESS_DENIED;
    }
    DWORD code = 0;
    const bool runs = GetExitCodeProcess(process, &code) && code == STILL_ACTIVE;
    CloseHandle(process);
    return runs;
#else
    return ::kill(static_cast<pid_t>(processId), 0) == 0 || errno == EPERM;
#endif
}

// Raised together with the list in NewsPanel.qml.
constexpr int kNewsEdition = 1;

// Below this a recording ends while its file can still be finished.
constexpr qint64 kNoSpaceBytes = 500LL * 1024 * 1024;

QString libraryPath(const std::string& path)
{
    return QDir::cleanPath(QDir::fromNativeSeparators(QString::fromStdString(path)));
}

}

void AppCore::updateGameSettingsTimer()
{
    // Runs on without games until the settings of a removed one are no longer in use.
    if (m_config->hasGameSettings() || !m_config->activeGame().isEmpty()) {
        m_gameSettingsTimer->start();
    } else {
        m_gameSettingsTimer->stop();
    }
}

void AppCore::followGameSettings()
{
    if (!m_config || !m_captureBackend || !m_captureBackend->isAvailable() || m_captureBackend->isRecording()) {
        return;
    }
    const ActiveWindowInfo active = m_captureBackend->getActiveWindow();
    const QString game = game_names::fromWindow(
        QString::fromStdString(active.processName), QString::fromStdString(active.title), active.isLikelyGame);
    if (!game.isEmpty()) {
        m_gameProcessId = active.processId;
    } else if (m_gameProcessId != 0 && processRuns(m_gameProcessId)) {
        return;
    }
    if (game == m_config->activeGame()) {
        return;
    }
    const CaptureConfig before = m_config->toCaptureConfig();
    m_config->setActiveGame(game);
    updateGameSettingsTimer();
    const CaptureConfig after = m_config->toCaptureConfig();
    const bool sameSound = std::equal(before.audioTracks.begin(), before.audioTracks.end(), after.audioTracks.begin(),
                                      [](const auto& a, const auto& b) { return a.enabled == b.enabled; });
    if (sameSound && before.fps == after.fps && before.outputResolution == after.outputResolution &&
        before.replayDurationSec == after.replayDurationSec) {
        return;
    }
    if (m_logger) {
        m_logger->info("Using the settings of '{}'.", game.isEmpty() ? std::string("every game") : game.toStdString());
    }
    syncActiveCaptureConfig(true);
    updateTrayMenuTexts();
    emit captureStateChanged();
}

bool AppCore::introPending() const
{
    return m_config && !m_config->value(QStringLiteral("general"), QStringLiteral("introSeen"), true).toBool();
}

bool AppCore::newsPending() const
{
    return m_config && !introPending() &&
        m_config->value(QStringLiteral("general"), QStringLiteral("newsSeen"), 0).toInt() < kNewsEdition;
}

void AppCore::finishIntro()
{
    m_config->setValue(QStringLiteral("general"), QStringLiteral("newsSeen"), kNewsEdition);
    m_config->setValue(QStringLiteral("general"), QStringLiteral("introSeen"), true);
    emit introChanged();
}

void AppCore::finishNews()
{
    m_config->setValue(QStringLiteral("general"), QStringLiteral("newsSeen"), kNewsEdition);
    emit introChanged();
}

qint64 AppCore::freeDiskBytes() const
{
    if (!m_config) {
        return -1;
    }
    if (m_options.freeBytes) {
        return m_options.freeBytes(m_config->outputDirectory());
    }
    const QStorageInfo storage(m_config->outputDirectory());
    return storage.isValid() ? storage.bytesAvailable() : -1;
}

QString AppCore::gameInFront() const
{
    const ActiveWindowInfo active = m_captureBackend->getActiveWindow();
    return game_names::fromWindow(
        QString::fromStdString(active.processName), QString::fromStdString(active.title), active.isLikelyGame);
}

void AppCore::watchGame()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (const QString game = gameInFront(); !game.isEmpty()) {
        m_seenGames.append({now, game});
    }
    qint64 keepFrom = now - m_config->currentReplaySec() * 2000LL;
    if (m_captureBackend->isRecording()) {
        keepFrom = std::min(keepFrom, m_recordingSinceMs);
    }
    while (!m_seenGames.isEmpty() && m_seenGames.first().first < keepFrom) {
        m_seenGames.removeFirst();
    }
}

QString AppCore::gameSince(qint64 fromMs) const
{
    QHash<QString, int> times;
    QString longest = gameInFront();
    if (!longest.isEmpty()) {
        times[longest] = 1;
    }
    for (const auto& [seenAtMs, game] : m_seenGames) {
        if (seenAtMs >= fromMs && ++times[game] > times.value(longest)) {
            longest = game;
        }
    }
    return longest;
}

void AppCore::checkDiskSpace()
{
    if (!m_config) {
        return;
    }
    const qint64 freeBytes = freeDiskBytes();
    if (freeBytes < 0) {
        return;
    }
    if (freeBytes < kNoSpaceBytes && m_captureBackend && m_captureBackend->isRecording()) {
        toggleRecording();
        return;
    }
    constexpr double kLowGb = 5.0;
    constexpr double kVeryLowGb = 1.0;
    const double freeGb = static_cast<double>(freeBytes) / (1024.0 * 1024.0 * 1024.0);
    if (freeGb > kLowGb + 1.0) {
        m_warnedFreeGb = 0.0;
        return;
    }
    const double level = freeGb < kVeryLowGb ? kVeryLowGb : (freeGb < kLowGb ? kLowGb : 0.0);
    if (level <= 0.0 || (m_warnedFreeGb > 0.0 && m_warnedFreeGb <= level)) {
        return;
    }
    m_warnedFreeGb = level;
    showOsdNotification(
        tr("Disk alanı azalıyor"),
        tr("%1 GB boş alan kaldı").arg(QLocale(currentLanguage()).toString(freeGb, 'f', 1)),
        QStringLiteral("warning"));
}

void AppCore::logCaptureTelemetry(const char* trigger)
{
    if (!m_logger || !m_captureBackend) {
        return;
    }

    if (trigger && std::strcmp(trigger, "10s") == 0 &&
        !m_captureBackend->isReplayArmed() &&
        !m_captureBackend->isRecording() &&
        !m_reconfigInFlight.load(std::memory_order_acquire)) {
        updateTelemetryTimerState();
        return;
    }

    const CaptureHealthSnapshot snap = m_captureBackend->healthSnapshot();
    const char* methodLabel = "monitor_auto";
    switch (snap.activeCaptureMethod) {
    case CaptureMethod::GameCaptureSignedHook:
        methodLabel = "game_capture";
        break;
    case CaptureMethod::WindowWgc:
        methodLabel = "window_wgc";
        break;
    case CaptureMethod::DxgiOrWgcMonitor:
    default:
        methodLabel = "monitor_auto";
        break;
    }

    // The regular check only writes when frames were lost or the capture runs in another way than before.
    const std::uint64_t problems = snap.laggedFrames + snap.droppedFrames;
    const std::string setup = snap.activeEncoderId + '|' + snap.activeVideoSourceId + '|' + methodLabel;
    const bool unchanged = problems <= m_loggedFrameProblems && setup == m_loggedCaptureSetup;
    m_loggedFrameProblems = problems;
    m_loggedCaptureSetup = setup;
    if (unchanged && trigger && std::strcmp(trigger, "10s") == 0) {
        return;
    }

    const double avgFrameMs = static_cast<double>(snap.averageFrameTimeNs) / 1000000.0;
    const int watchdogMs = m_watchdog ? m_watchdog->lastCheckDurationMs() : 0;
    m_logger->info(
        "Capture telemetry [{}] | encoder={} | source={} | method={} | avg_frame_ms={:.2f} | lagged={}/{} | dropped={} | audio_enc={} | watchdog_ms={}",
        trigger ? trigger : "tick",
        snap.activeEncoderId.empty() ? "none" : snap.activeEncoderId,
        snap.activeVideoSourceId.empty() ? "none" : snap.activeVideoSourceId,
        methodLabel,
        avgFrameMs,
        snap.laggedFrames,
        snap.totalVideoFrames,
        snap.droppedFrames,
        snap.activeAudioEncoders,
        watchdogMs);
    m_logger->flush();
}

void AppCore::setupCaptureSubsystem()
{
    m_captureBackend = m_options.customBackend
        ? m_options.customBackend
#ifdef __linux__
        : std::make_shared<LinuxObsBackend>();
#else
        : std::make_shared<WindowsObsBackend>();
#endif

    const CaptureConfig cfg = m_config->toCaptureConfig();
    m_captureBackend->initialize(cfg);
    refreshEncoderMetadata();

    m_screenshotService = std::make_unique<ScreenshotService>(m_config.get(), m_captureBackend.get(), this);

    m_hotkeyManager = std::make_unique<HotkeyManager>(m_config.get(), this);
    m_hotkeyManager->initialize(m_options.enableNativeHotkeys);
    connect(m_hotkeyManager.get(), &HotkeyManager::bindingsChanged, this, &AppCore::hotkeysChanged);
    m_longReplayShortcut = m_hotkeyManager->binding(HotkeyManager::HotkeyAction::SaveLongReplay).valid;
    connect(m_hotkeyManager.get(), &HotkeyManager::bindingsChanged, this, &AppCore::followLongReplayShortcut);
    connect(m_hotkeyManager.get(), &HotkeyManager::conflictsChanged, this, &AppCore::hotkeysChanged);
    connect(m_hotkeyManager.get(), &HotkeyManager::captureStateChanged, this, &AppCore::hotkeyCaptureChanged);
    connect(m_hotkeyManager.get(), &HotkeyManager::actionTriggered, this, [this](HotkeyManager::HotkeyAction action) {
        switch (action) {
        case HotkeyManager::HotkeyAction::SaveReplay:
            saveReplayClip();
            break;
        case HotkeyManager::HotkeyAction::SaveLongReplay:
            saveLongReplayClip();
            break;
        case HotkeyManager::HotkeyAction::ToggleReplay:
            toggleReplayArm();
            break;
        case HotkeyManager::HotkeyAction::ToggleRecording:
            toggleRecording();
            break;
        case HotkeyManager::HotkeyAction::CaptureFullscreen:
            captureFullscreenScreenshot();
            break;
        case HotkeyManager::HotkeyAction::CaptureRegion:
            captureRegionScreenshot();
            break;
        case HotkeyManager::HotkeyAction::AddBookmark:
            if (m_editorController && m_editorController->isVideo()) {
                const qint64 bmMs = m_editorController->currentPlaybackMs();
                m_editorController->addBookmark(bmMs);
                showOsdNotification(tr("Yer imi eklendi"), QString(), QStringLiteral("bookmark"));
            }
            break;
        }
    });

    m_watchdog = std::make_unique<Watchdog>(m_captureBackend.get(), m_options.watchdogIntervalMs, this);
    connect(m_watchdog.get(), &Watchdog::recoveryStarted, this, [this](const QString& reason) {
        if (m_logger) {
            m_logger->warn("Watchdog recovery started: {}", reason.toStdString());
        }
        m_replayBeforeRecovery = m_captureBackend && m_captureBackend->isReplayArmed();
        m_recordingBeforeRecovery = m_captureBackend && m_captureBackend->isRecording();
        updateTrayMenuTexts();
        emit watchdogStateChanged();
        emit statusTextChanged();
    });
    connect(m_watchdog.get(), &Watchdog::recoveryCompleted, this, [this](bool ok, int total) {
        if (m_logger) {
            m_logger->info("Watchdog recovery {} (totalRecoveries={}).", ok ? "succeeded" : "failed", total);
        }
        persistPipewireRestoreToken();
        if (!ok && m_captureBackend && !m_shuttingDown) {
            if (m_recordingBeforeRecovery && !m_captureBackend->isRecording()) {
                reportCaptureError(tr("Kayıt yarıda kesildi"));
            }
            if (m_replayBeforeRecovery && !m_captureBackend->isReplayArmed()) {
                scheduleReplayRearm(0);
            }
        }
        retryDeferredReplayArm();
        updateTelemetryTimerState();
        updateTrayMenuTexts();
        emit watchdogStateChanged();
        emit captureStateChanged();
        emit statusTextChanged();
    });
    connect(m_watchdog.get(), &Watchdog::healthChanged, this, [this](bool) {
        updateTrayMenuTexts();
        emit watchdogStateChanged();
        emit statusTextChanged();
    });
    m_watchdog->start();

    m_replayModeTimer = new QTimer(this);
    m_replayModeTimer->setTimerType(Qt::CoarseTimer);
    connect(m_replayModeTimer, &QTimer::timeout, this, &AppCore::pollAutoGameReplay);

    refreshAudioSources();
    refreshMonitors();
    m_restoreReplayPending = m_config && m_config->replayMode() == QStringLiteral("manual") &&
        m_config->value(QStringLiteral("capture"), QStringLiteral("replayEnabled"), false).toBool();
    applyReplayModePolicy();
}

void AppCore::setupLibrarySubsystem()
{
    QString dbPath = m_options.databasePath;
    if (dbPath.isEmpty()) {
        if (!m_options.configFilePath.isEmpty()) {
            dbPath = QDir(QFileInfo(m_options.configFilePath).absolutePath()).filePath(QStringLiteral("library.db"));
        } else {
            QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
            if (dataDir.isEmpty()) {
                dataDir = QDir::homePath() + QStringLiteral("/.local/share/Fragman");
            }
            dbPath = QDir(dataDir).filePath(QStringLiteral("library.db"));
        }
    }

    QString thumbDir = m_options.thumbnailCacheDir;
    if (thumbDir.isEmpty()) {
        if (!m_options.configFilePath.isEmpty()) {
            thumbDir = QDir(QFileInfo(m_options.configFilePath).absolutePath()).filePath(QStringLiteral("thumbnails"));
        } else {
            QString cacheDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
            if (cacheDir.isEmpty()) {
                cacheDir = QDir::homePath() + QStringLiteral("/.cache/Fragman");
            }
            thumbDir = QDir(cacheDir).filePath(QStringLiteral("thumbnails"));
        }
    }

    m_database = std::make_unique<Database>();
    if (!m_database->open(dbPath) && m_logger) {
        m_logger->error("Failed to open SQLite catalog at '{}'.", dbPath.toStdString());
    }

    m_thumbnailer = std::make_unique<Thumbnailer>(thumbDir, this);
    m_libraryModel = std::make_unique<LibraryModel>(m_database.get(), m_thumbnailer.get(), this);
    m_clipModel = std::make_unique<LibraryModel>(m_database.get(), m_thumbnailer.get(), this);
    m_clipModel->setTypeFilter(QStringLiteral("video"));
    m_clipModel->follow(m_libraryModel.get());
    m_shotModel = std::make_unique<LibraryModel>(m_database.get(), m_thumbnailer.get(), this);
    m_shotModel->setTypeFilter(QStringLiteral("screenshot"));
    m_shotModel->follow(m_libraryModel.get());
    m_editorController = std::make_unique<MediaEditorController>(
        m_database.get(), m_libraryModel.get(), m_thumbnailer.get(), m_config.get(), this);
    m_exportQueue = std::make_unique<ExportQueue>(
        m_database.get(), m_libraryModel.get(), m_thumbnailer.get(), m_config.get(), this);

    if (m_primaryGpuEncoderLabel == QStringLiteral("NVENC")) {
        m_exportQueue->setHardwareEncoderName(QStringLiteral("h264_nvenc"));
    } else if (m_primaryGpuEncoderLabel == QStringLiteral("AMF")) {
        m_exportQueue->setHardwareEncoderName(QStringLiteral("h264_amf"));
    } else if (m_primaryGpuEncoderLabel == QStringLiteral("QSV")) {
        m_exportQueue->setHardwareEncoderName(QStringLiteral("h264_qsv"));
    } else if (m_primaryGpuEncoderLabel == QStringLiteral("VAAPI")) {
        m_exportQueue->setHardwareEncoderName(QStringLiteral("h264_vaapi"));
    }

    connect(m_exportQueue.get(), &ExportQueue::jobCompleted, this, [this](int jobId, const QString&) {
        enforceStorageQuota();
        refreshSystemMetrics();
        showOsdNotification(
            m_clipMedia && m_clipMedia->ownsJob(jobId) ? tr("Klip panoya kopyalandı") : tr("Dışa aktarma tamamlandı"),
            QString(),
            QStringLiteral("success"));
    });
    connect(m_exportQueue.get(), &ExportQueue::jobFailed, this, [this](int, const QString& err) {
        showOsdNotification(tr("Dışa aktarma hatası"), err, QStringLiteral("error"));
    });
    m_clipMedia = std::make_unique<ClipMedia>(
        m_database.get(), m_exportQueue.get(), m_libraryModel.get(),
        QFileInfo(thumbDir).dir().filePath(QStringLiteral("waveforms")), this);

    if (m_options.scanLibraryOnStartup && m_config && m_database->isOpen()) {
        m_database->scanDirectory(m_config->outputDirectory(), m_config->subfolderByGame());
        m_database->pruneMissingFiles();
    }
    m_libraryModel->reload();
    enforceStorageQuota();
    if (m_database && m_database->isOpen()) {
        m_database->shrinkMemory(true);
    }
}

void AppCore::setupLogger()
{
    const QFileInfo logInfo(m_logFilePath);
    QDir().mkpath(logInfo.absolutePath());

    try {
        auto fileSink = std::make_shared<spdlog::sinks::rotating_file_sink_mt>(
            m_logFilePath.toStdString(), kMaxLogBytes, kMaxLogFiles);
        auto consoleSink = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();

        std::vector<spdlog::sink_ptr> sinks{fileSink, consoleSink};
        m_logger = std::make_shared<spdlog::logger>("fragman", sinks.begin(), sinks.end());
        spdlog::set_default_logger(m_logger);
        m_logger->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%l] %v");
#ifdef NDEBUG
        m_logger->set_level(spdlog::level::info);
#else
        m_logger->set_level(spdlog::level::debug);
#endif
        m_logger->flush_on(spdlog::level::warn);

        g_activeSpdLogger.store(m_logger.get());
        g_activeLogTarget.store(this);
        qInstallMessageHandler(&AppCore::qtMessageHandler);
    } catch (const spdlog::spdlog_ex& ex) {
        qWarning("AppCore: failed to initialize spdlog (%s).", ex.what());
    }
}

void AppCore::qtMessageHandler(QtMsgType type, const QMessageLogContext& context, const QString& msg)
{
    spdlog::logger* logger = g_activeSpdLogger.load();
    if (!logger) {
        return;
    }

    const QByteArray utf8 = msg.toUtf8();
    const char* file = context.file ? context.file : "";

    switch (type) {
    case QtDebugMsg:
        logger->debug("[Qt] {} ({}:{})", utf8.constData(), file, context.line);
        break;
    case QtInfoMsg:
        logger->info("[Qt] {}", utf8.constData());
        break;
    case QtWarningMsg:
        logger->warn("[Qt] {} ({}:{})", utf8.constData(), file, context.line);
        break;
    case QtCriticalMsg:
    case QtFatalMsg:
        logger->error("[Qt] {} ({}:{})", utf8.constData(), file, context.line);
        logger->flush();
        break;
    }
}

void AppCore::setupApplicationTypography() const
{
    auto* guiApp = qobject_cast<QGuiApplication*>(QCoreApplication::instance());
    if (!guiApp) {
        return;
    }

    QFont appFont = guiApp->font();
    const QString configuredFamily = m_config
        ? m_config->fontFamily()
        : QStringLiteral("Barlow");
    appFont.setFamilies({configuredFamily, QStringLiteral("Segoe UI"), QStringLiteral("Noto Sans"), QStringLiteral("Sans Serif")});
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
    appFont.setFeature(QFont::Tag("calt"), 1);
    appFont.setFeature(QFont::Tag("kern"), 1);
    appFont.setFeature(QFont::Tag("liga"), 1);
    appFont.setFeature(QFont::Tag("ss03"), 1);
#endif
    guiApp->setFont(appFont);
}

QFont AppCore::titleFont(int pixelSize, bool medium) const
{
    QFont font;
    font.setFamilies({
        QStringLiteral("Barlow Condensed"),
        QStringLiteral("Segoe UI"),
        QStringLiteral("Noto Sans"),
        QStringLiteral("Sans Serif"),
    });
    font.setPixelSize(std::max(8, pixelSize));
    font.setWeight(medium ? QFont::Medium : QFont::DemiBold);
    return font;
}

QFont AppCore::displayFont(int pixelSize, qreal letterSpacing) const
{
    QFont font;
    const QString configuredFamily = m_config
        ? m_config->fontFamily()
        : QStringLiteral("Barlow");
    font.setFamilies({
        configuredFamily,
        QStringLiteral("Barlow"),
        QStringLiteral("Segoe UI"),
        QStringLiteral("Noto Sans"),
        QStringLiteral("Sans Serif"),
    });
    font.setPixelSize(pixelSize > 0 ? pixelSize : 26);
    font.setWeight(QFont::Bold);
    font.setCapitalization(QFont::MixedCase);
    if (!qFuzzyIsNull(letterSpacing)) {
        font.setLetterSpacing(QFont::AbsoluteSpacing, letterSpacing);
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
    font.setFeature(QFont::Tag("kern"), 1);
#endif
    return font;
}

QFont AppCore::monoFont(int pixelSize, bool uppercase, qreal letterSpacing, bool bold) const
{
    QFont font;
    font.setFamilies({
        QStringLiteral("Consolas"),
        QStringLiteral("JetBrains Mono"),
        QStringLiteral("Cascadia Mono"),
        QStringLiteral("DejaVu Sans Mono"),
        QStringLiteral("monospace"),
    });
    font.setPixelSize(pixelSize > 0 ? pixelSize : 13);
    font.setStyleHint(QFont::Monospace);
    if (bold) {
        font.setWeight(QFont::Bold);
    }
    if (uppercase) {
        font.setCapitalization(QFont::AllUppercase);
    }
    if (letterSpacing > 0.0) {
        font.setLetterSpacing(QFont::AbsoluteSpacing, letterSpacing);
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
    font.setFeature(QFont::Tag("tnum"), 1);
#endif
    return font;
}

QIcon AppCore::createAppIcon()
{
    initBundledIconsResource();

    QIcon icon;
    constexpr std::array<int, 7> iconSizes{16, 24, 32, 48, 64, 128, 256};
    for (const int sz : iconSizes) {
        const QPixmap pm(QStringLiteral(":/icons/fragman_%1.png").arg(sz));
        if (!pm.isNull()) {
            icon.addPixmap(pm);
        }
    }
    if (!icon.isNull()) {
        return icon;
    }

    constexpr std::array<int, 5> fallbackSizes{16, 24, 32, 48, 64};

    for (const int sz : fallbackSizes) {
        QPixmap pm(sz, sz);
        pm.fill(Qt::transparent);

        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);

        const qreal radius = sz * 0.22;
        const QRectF outer(0.5, 0.5, sz - 1.0, sz - 1.0);
        p.setPen(QPen(QColor(QStringLiteral("#242728")), 1.0));
        p.setBrush(QColor(QStringLiteral("#0d0d0d")));
        p.drawRoundedRect(outer, radius, radius);

        const qreal ringInset = sz * 0.27;
        const QRectF ringRect(ringInset, ringInset, sz - (ringInset * 2.0), sz - (ringInset * 2.0));
        p.setPen(QPen(QColor(QStringLiteral("#ffffff")), std::max(1.5, sz * 0.08)));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(ringRect);

        const qreal dotRadius = std::max(2.0, sz * 0.11);
        const QPointF dotCenter(sz * 0.72, sz * 0.28);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(QStringLiteral("#59d499")));
        p.drawEllipse(dotCenter, dotRadius, dotRadius);

        icon.addPixmap(pm);
    }

    return icon;
}

void AppCore::setupTrayIcon()
{
    if (!m_options.enableTray || !QSystemTrayIcon::isSystemTrayAvailable()) {
        m_trayAvailable = false;
        if (m_logger) {
            m_logger->info("System tray unavailable or disabled in current environment.");
        }
        emit trayStateChanged();
        return;
    }

    m_trayMenu = std::make_unique<QMenu>();
#ifdef _WIN32
    // Linux desktops draw the menu themselves.
    m_trayMenu->setObjectName(QStringLiteral("trayMenu"));
    m_trayMenu->setWindowFlags(m_trayMenu->windowFlags() | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
    m_trayMenu->setAttribute(Qt::WA_TranslucentBackground);
    m_trayMenu->setStyleSheet(QStringLiteral(
        "QMenu { background: #121214; border: 1px solid #3D3D42; border-radius: 6px; padding: 6px;"
        " font-family: 'Barlow', 'Segoe UI'; font-size: 14px; font-weight: 500; }"
        "QMenu::item { color: #FFFFFF; min-width: 210px; padding: 8px 12px; border-radius: 3px; }"
        "QMenu::item:selected { background: #2C2C30; }"
        "QMenu::item:disabled { color: #6C6C72; background: transparent; }"
        "QMenu::separator { height: 1px; background: #232326; margin: 5px 6px; }"));
    m_trayStatus = new QLabel;
    m_trayStatus->setObjectName(QStringLiteral("trayStatus"));
    m_trayStatus->setContentsMargins(12, 6, 12, 8);
    auto* header = new QWidgetAction(m_trayMenu.get());
    header->setDefaultWidget(m_trayStatus);
    m_trayMenu->addAction(header);
#endif
    m_openAction = m_trayMenu->addAction(QString());
    m_trayMenu->addSeparator();
    m_saveReplayAction = m_trayMenu->addAction(QString());
    m_saveLongReplayAction = m_trayMenu->addAction(QString());
    m_toggleRecordAction = m_trayMenu->addAction(QString());
    m_toggleReplayAction = m_trayMenu->addAction(QString());
    m_trayMenu->addSeparator();
    m_captureFullscreenAction = m_trayMenu->addAction(QString());
    m_captureRegionAction = m_trayMenu->addAction(QString());
    m_trayMenu->addSeparator();
    m_openFolderAction = m_trayMenu->addAction(QString());
    m_openSettingsAction = m_trayMenu->addAction(QString());
    m_trayMenu->addSeparator();
    m_updateAction = m_trayMenu->addAction(QString());
    m_quitAction = m_trayMenu->addAction(QString());

    connect(m_openAction, &QAction::triggered, this, &AppCore::openWindow);
    connect(m_captureFullscreenAction, &QAction::triggered, this, &AppCore::captureFullscreenScreenshot);
    connect(m_captureRegionAction, &QAction::triggered, this, &AppCore::captureRegionScreenshot);
    connect(m_toggleReplayAction, &QAction::triggered, this, &AppCore::toggleReplayArm);
    connect(m_saveReplayAction, &QAction::triggered, this, &AppCore::saveReplayClip);
    connect(m_saveLongReplayAction, &QAction::triggered, this, &AppCore::saveLongReplayClip);
    connect(m_toggleRecordAction, &QAction::triggered, this, &AppCore::toggleRecording);
    connect(m_openFolderAction, &QAction::triggered, this, &AppCore::openOutputDirectory);
    connect(m_openSettingsAction, &QAction::triggered, this, [this]() {
        openWindow();
        if (m_mainWindow) {
            QMetaObject::invokeMethod(m_mainWindow.data(), "switchToTab", Q_ARG(QVariant, 2));
        }
    });
    connect(m_updateAction, &QAction::triggered, this, &AppCore::restartToUpdate);
    connect(m_quitAction, &QAction::triggered, this, &AppCore::quitApplication);
    connect(m_trayMenu.get(), &QMenu::aboutToShow, this, &AppCore::updateTrayMenuTexts);

    m_trayIcon = std::make_unique<QSystemTrayIcon>(m_appIcon);
    m_trayIcon->setContextMenu(m_trayMenu.get());
    m_trayIcon->setToolTip(QStringLiteral("Fragman"));

    connect(m_trayIcon.get(), &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) {
            openWindow();
        }
    });

    m_trayIcon->show();
    m_trayAvailable = true;
    updateTrayMenuTexts();
    emit trayStateChanged();
}

void AppCore::updateTrayMenuTexts()
{
    if (!m_trayIcon) {
        return;
    }

    const bool avail = backendAvailable();
    const bool armed = replayArmed();
    const bool rec = recordingActive();
    const int durationSec = m_config ? m_config->currentReplaySec() : 60;
    const auto withShortcut = [this](const QString& text, HotkeyManager::HotkeyAction action) {
#ifdef _WIN32
        const QString sequence = m_hotkeyManager ? m_hotkeyManager->bindingSequence(action) : QString();
        return sequence.isEmpty() ? text : text + QLatin1Char('\t') + sequence;
#else
        Q_UNUSED(action);
        return text;
#endif
    };

    if (m_trayStatus) {
        const bool healthy = !m_watchdog || m_watchdog->isHealthy();
        const QString color = !healthy || rec ? QStringLiteral("#FF4B4B")
            : (armed ? QStringLiteral("#FFD84A") : QStringLiteral("#8C8C92"));
        const QString text = !healthy ? statusText()
            : (rec ? tr("Kayıt sürüyor") : (armed ? tr("Son %1 saniye hazır").arg(durationSec) : tr("Anlık tekrar kapalı")));
        m_trayStatus->setText(QStringLiteral("<div style='font-family:\"Barlow Condensed\";font-size:22px;font-weight:600;"
                                             "color:#FFFFFF'>Fragman</div><div style='margin-top:4px;font-size:13px;color:%1'>%2</div>")
                                  .arg(color, text.toHtmlEscaped()));
    }
    m_openAction->setText(tr("Fragman’ı aç"));
    m_saveReplayAction->setText(withShortcut(tr("Son %1 saniyeyi kaydet").arg(durationSec), HotkeyManager::HotkeyAction::SaveReplay));
    m_saveReplayAction->setEnabled(avail && armed);
    m_saveLongReplayAction->setText(
        withShortcut(tr("Son %1 saniyeyi kaydet").arg(durationSec * 2), HotkeyManager::HotkeyAction::SaveLongReplay));
    m_saveLongReplayAction->setEnabled(avail && armed);
    m_saveLongReplayAction->setVisible(m_longReplayShortcut);
    m_toggleRecordAction->setText(withShortcut(rec ? tr("Kaydı durdur") : tr("Kaydı başlat"),
                                               HotkeyManager::HotkeyAction::ToggleRecording));
    m_toggleRecordAction->setEnabled(avail);
    m_toggleReplayAction->setText(withShortcut(armed ? tr("Anlık tekrarı kapat") : tr("Anlık tekrarı aç"),
                                               HotkeyManager::HotkeyAction::ToggleReplay));
    m_toggleReplayAction->setEnabled(avail);
    m_captureFullscreenAction->setText(withShortcut(tr("Ekran görüntüsü al"), HotkeyManager::HotkeyAction::CaptureFullscreen));
    m_captureRegionAction->setText(withShortcut(tr("Alan seçip yakala"), HotkeyManager::HotkeyAction::CaptureRegion));
    m_openFolderAction->setText(tr("Klip klasörünü aç"));
    m_openSettingsAction->setText(tr("Ayarlar"));
    m_updateAction->setText(tr("Güncelle ve yeniden başlat"));
    m_updateAction->setVisible(m_updater && m_updater->state() == QStringLiteral("ready"));
    m_quitAction->setText(tr("Çıkış"));
    m_trayIcon->setToolTip(QStringLiteral("Fragman — %1").arg(statusText()));
}

ConfigManager* AppCore::configManager() const { return m_config.get(); }
ICaptureBackend* AppCore::captureBackend() const { return m_captureBackend.get(); }
HotkeyManager* AppCore::hotkeyManager() const { return m_hotkeyManager.get(); }
Watchdog* AppCore::watchdog() const { return m_watchdog.get(); }
Database* AppCore::database() const { return m_database.get(); }
Thumbnailer* AppCore::thumbnailer() const { return m_thumbnailer.get(); }
LibraryModel* AppCore::libraryModel() const { return m_libraryModel.get(); }
ScreenshotService* AppCore::screenshotService() const { return m_screenshotService.get(); }
MediaEditorController* AppCore::editorController() const { return m_editorController.get(); }
ExportQueue* AppCore::exportQueue() const { return m_exportQueue.get(); }
QQmlApplicationEngine* AppCore::qmlEngine() const { return m_engine.get(); }
QQuickWindow* AppCore::mainWindow() const { return m_mainWindow.data(); }

bool AppCore::isWindowOpen() const { return m_engine != nullptr && !m_mainWindow.isNull(); }
int AppCore::engineGeneration() const { return m_engineGeneration; }
int AppCore::teardownCount() const { return m_teardownCount; }
bool AppCore::trayAvailable() const { return m_trayAvailable; }
QString AppCore::logFilePath() const { return m_logFilePath; }
QString AppCore::sqliteVersion() const { return m_sqliteVersion; }

QString AppCore::statusKind() const
{
    if (m_watchdog && !m_watchdog->isHealthy()) {
        return QStringLiteral("recovering");
    }
    if (recordingActive()) {
        return QStringLiteral("recording");
    }
    if (replayArmed()) {
        return QStringLiteral("armed");
    }
    return QStringLiteral("ready");
}

QString AppCore::statusText() const
{
    if (m_watchdog && !m_watchdog->isHealthy()) {
        return tr("Yeniden Bağlanıyor");
    }
    if (recordingActive()) {
        return tr("Kayıtta");
    }
    if (replayArmed()) {
        return tr("Anlık Tekrar");
    }
    return tr("Hazır");
}

QString AppCore::currentLanguage() const { return m_currentLanguage; }
bool AppCore::backendAvailable() const { return m_captureBackend && m_captureBackend->isAvailable(); }
bool AppCore::replayArmed() const { return m_captureBackend && m_captureBackend->isReplayArmed(); }
bool AppCore::recordingActive() const { return m_captureBackend && m_captureBackend->isRecording(); }
bool AppCore::watchdogHealthy() const { return !m_watchdog || m_watchdog->isHealthy(); }
int AppCore::watchdogRecoveryCount() const { return m_watchdog ? m_watchdog->recoveryCount() : 0; }
int AppCore::hotkeyConflictCount() const { return m_hotkeyManager ? m_hotkeyManager->conflictCount() : 0; }
QStringList AppCore::detectedEncoders() const { return m_detectedEncoders; }
QStringList AppCore::supportedCodecs() const { return m_supportedCodecs; }
bool AppCore::hasHardwareEncoder() const { return m_hasHardwareEncoder; }
QString AppCore::primaryGpuEncoderLabel() const { return m_primaryGpuEncoderLabel; }

QString AppCore::saveReplayShortcut() const
{
    QString sequence = m_hotkeyManager
        ? m_hotkeyManager->bindingSequence(HotkeyManager::HotkeyAction::SaveReplay)
        : QStringLiteral("Alt+F10");
#ifndef _WIN32
    sequence.replace(QStringLiteral("Win+"), QStringLiteral("Meta+"));
#endif
    return sequence;
}

QVariantList AppCore::hotkeyBindingsSummary() const
{
    QVariantList rows = m_hotkeyManager ? m_hotkeyManager->bindingsSummary() : QVariantList{};
#ifndef _WIN32
    const QString key = QStringLiteral("displaySequence");
    for (QVariant& entry : rows) {
        QVariantMap row = entry.toMap();
        row[key] = row.value(key).toString().replace(QStringLiteral("Win+"), QStringLiteral("Meta+"));
        entry = row;
    }
#endif
    return rows;
}

int AppCore::hotkeyCaptureAction() const
{
    return (m_hotkeyManager && m_hotkeyManager->isCapturing())
        ? static_cast<int>(m_hotkeyManager->captureAction())
        : -1;
}

bool AppCore::hotkeyCaptureActive() const
{
    return m_hotkeyManager && m_hotkeyManager->isCapturing();
}

QString AppCore::hotkeyCapturePreview() const
{
    return m_hotkeyManager ? m_hotkeyManager->capturePreview() : QString{};
}

bool AppCore::nativeHotkeyCaptureSupported() const
{
    return m_hotkeyManager && m_hotkeyManager->nativeCaptureSupported();
}

bool AppCore::portalShortcutsActive() const
{
    return m_hotkeyManager && m_hotkeyManager->usesPortalShortcuts();
}

QString AppCore::formattedProcessRam() const { return m_formattedProcessRam; }

QString AppCore::vramStatusLabel() const
{
    if (!replayArmed() && !recordingActive()) {
        return tr("Beklemede");
    }
    if (m_config && m_config->lowVramOptimization()) {
        return tr("Verimli");
    }
    return tr("Standart");
}

QString AppCore::captureDriveFreeText() const { return m_captureDriveFreeText; }

QString AppCore::activeEncoderSummary() const
{
    const QString codec = m_config ? m_config->videoCodec().toUpper() : QStringLiteral("H264");
    const QString prettyCodec = (codec == QStringLiteral("H264")) ? QStringLiteral("H.264") : codec;
    const bool useGpu = m_hasHardwareEncoder &&
        (!m_config || (m_config->encoderPreference() != QStringLiteral("x264") &&
                       m_config->encoderPreference() != QStringLiteral("cpu_x264")));
    if (useGpu && !m_primaryGpuEncoderLabel.isEmpty()) {
        return QStringLiteral("%1 · %2").arg(m_primaryGpuEncoderLabel, prettyCodec);
    }
    return QStringLiteral("x264 · H.264");
}

QString AppCore::replayBufferSummary() const
{
    if (replayArmed() && m_config) {
        return tr("%1 sn · Bellek Sınırı: %2 MB")
            .arg(m_config->currentReplaySec())
            .arg(m_config->replayMaxRamMb());
    }
    return tr("Kapalı");
}

QString AppCore::detectedHardwareSummary() const
{
    if (!m_detectedGpuName.isEmpty() && !m_detectedCpuName.isEmpty()) {
        return QStringLiteral("%1  ·  %2").arg(m_detectedGpuName, m_detectedCpuName);
    }
    if (!m_detectedGpuName.isEmpty()) {
        return m_detectedGpuName;
    }
    if (!m_detectedCpuName.isEmpty()) {
        return m_detectedCpuName;
    }
    return tr("Sistem donanımı algılandı");
}

QString AppCore::recommendedEncoder() const { return m_recommendedEncoder; }
QString AppCore::recommendedCodec() const { return m_recommendedCodec; }

QString AppCore::recommendedEncodingLabel() const
{
    const QString prettyCodec = (m_recommendedCodec == QStringLiteral("h264"))
        ? QStringLiteral("H.264")
        : m_recommendedCodec.toUpper();
    if (m_recommendedEncoder == QStringLiteral("auto_gpu") && !m_primaryGpuEncoderLabel.isEmpty()) {
        return QStringLiteral("%1 · %2").arg(m_primaryGpuEncoderLabel, prettyCodec);
    }
    return QStringLiteral("CPU · %1").arg(prettyCodec);
}

QString AppCore::recommendedEncodingReason() const
{
    if (m_recommendedEncoder == QStringLiteral("auto_gpu")) {
        if (m_recommendedCodec == QStringLiteral("av1")) {
            return tr("Ekran kartınız donanım destekli AV1 sunuyor; en küçük boyutta en yüksek kaliteyi sağlar.");
        }
        if (m_recommendedCodec == QStringLiteral("hevc")) {
            return tr("Ekran kartınızda en az yükle yüksek sıkıştırma verimliliği sağlar.");
        }
        return tr("Donanım kodlayıcısı ile işlemci yükünü azaltır ve en geniş uyumluluğu sunar.");
    }
    return tr("Donanım kodlayıcısı bulunamadı; işlemciyle kodlama önerilir.");
}

bool AppCore::isUsingRecommendedEncoding() const
{
    if (!m_config) {
        return false;
    }
    const QString curEnc = (m_config->encoderPreference() == QStringLiteral("x264") ||
                            m_config->encoderPreference() == QStringLiteral("cpu_x264"))
        ? QStringLiteral("x264")
        : QStringLiteral("auto_gpu");
    return curEnc == m_recommendedEncoder &&
        m_config->videoCodec().toLower() == m_recommendedCodec;
}

bool AppCore::shouldDisableHwDecode() const
{
    if (!m_config || !m_config->disableHwDecodeDuringGame()) {
        return false;
    }
    if (replayArmed() || recordingActive()) {
        return true;
    }
    return m_captureBackend && m_captureBackend->getActiveWindow().isLikelyGame;
}

bool AppCore::isOsdVisible() const { return m_osdVisible; }
QString AppCore::osdTitle() const { return m_osdTitle; }
QString AppCore::osdDetail() const { return m_osdDetail; }
QString AppCore::osdKind() const { return m_osdKind; }

bool AppCore::isNativeOsdActive() const
{
    return m_nativeOsd && m_nativeOsd->isSupported();
}

QString AppCore::osdProgressStyle() const
{
    return m_config ? m_config->osdProgressStyle() : QStringLiteral("ring");
}

bool AppCore::osdGlassEffect() const
{
    return m_config ? m_config->osdGlassEffect() : false;
}

void AppCore::showOsdNotification(const QString& title, const QString& detail, const QString& kind)
{
    if (m_config && !m_config->osdEnabled()) {
        return;
    }

    const int durationMs = m_config ? m_config->osdDurationMs() : 2500;
    m_osdTitle = title;
    m_osdDetail = detail;
    m_osdKind = kind.isEmpty() ? QStringLiteral("info") : kind;
    m_osdVisible = true;
    emit osdChanged();

    if (m_osdTimer) {
        m_osdTimer->start(durationMs);
    }

    if (isNativeOsdActive()) {
        NativeOsdOverlay::ToastSpec spec;
        spec.title = m_osdTitle;
        spec.detail = m_osdDetail;
        spec.kind = m_osdKind;
        spec.progressStyle = m_config ? m_config->osdProgressStyle() : QStringLiteral("ring");
        spec.glassEffect = m_config ? m_config->osdGlassEffect() : false;
        spec.blurLevel = m_config ? m_config->osdBlur() : QStringLiteral("off");
        spec.position = m_config ? m_config->osdPosition() : QStringLiteral("top_right");
        spec.durationMs = durationMs;
        spec.opacityPercent = m_config ? m_config->osdOpacityPct() : 92;
        spec.sizePreset = m_config ? m_config->osdSize() : QStringLiteral("normal");
        spec.fontFamily = m_config ? m_config->fontFamily() : QStringLiteral("Segoe UI");
        m_nativeOsd->showToast(spec);
    }

    playOsdSound();
}

void AppCore::playOsdSound()
{
    if (!m_config || !m_options.enableNativeSystemIntegration) {
        return;
    }
    const QString choice = m_config->osdSound();
    if (choice == QStringLiteral("off")) {
        return;
    }
    const bool ownFile = choice == QStringLiteral("file");
    const QString path = ownFile ? m_config->osdSoundPath() : QStringLiteral(":/sounds/%1.wav").arg(choice);
    if (path.isEmpty() || !QFileInfo::exists(path)) {
        return;
    }
#ifdef _WIN32
    if (ownFile) {
        PlaySoundW(reinterpret_cast<LPCWSTR>(path.utf16()), nullptr, SND_FILENAME | SND_ASYNC | SND_NODEFAULT);
        return;
    }
    // Windows reads the bytes while it plays, so they stay until the sound before is stopped.
    QFile file(path);
    if (file.open(QIODevice::ReadOnly)) {
        PlaySoundW(nullptr, nullptr, 0);
        m_osdSoundData = file.readAll();
        PlaySoundW(reinterpret_cast<LPCWSTR>(m_osdSoundData.constData()), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
    }
#elif defined(__linux__)
#ifdef FRAGMAN_HAS_QT_MULTIMEDIA
    auto* effect = findChild<QSoundEffect*>(QStringLiteral("fragman_osd_sound"));
    if (!effect) {
        effect = new QSoundEffect(this);
        effect->setObjectName(QStringLiteral("fragman_osd_sound"));
    }
    effect->setSource(ownFile ? QUrl::fromLocalFile(path) : QUrl(QStringLiteral("qrc") + path));
    effect->play();
#else
    QString playable = path;
    if (!ownFile) {
        const QDir cache(QStandardPaths::writableLocation(QStandardPaths::CacheLocation));
        cache.mkpath(QStringLiteral("."));
        playable = cache.filePath(choice + QStringLiteral(".wav"));
        if (!QFileInfo::exists(playable)) {
            QFile::copy(path, playable);
        }
    }
    if (!QProcess::startDetached(QStringLiteral("pw-play"), {playable})) {
        QProcess::startDetached(QStringLiteral("paplay"), {playable});
    }
#endif
#endif
}

void AppCore::dismissOsdNotification()
{
    if (m_nativeOsd) {
        m_nativeOsd->dismiss(false);
    }
    if (!m_osdVisible) {
        return;
    }
    m_osdVisible = false;
    if (m_osdTimer) {
        m_osdTimer->stop();
    }
    emit osdChanged();
}

int AppCore::enforceStorageQuota()
{
    if (!m_config || !m_config->quotaEnabled() || m_config->quotaMaxGb() <= 0) {
        return 0;
    }
    const qint64 maxBytes = static_cast<qint64>(m_config->quotaMaxGb()) * 1024LL * 1024LL * 1024LL;
    return enforceStorageQuotaBytes(maxBytes);
}

int AppCore::enforceStorageQuotaBytes(qint64 maxBytes)
{
    if (!m_database || !m_database->isOpen() || maxBytes <= 0) {
        return 0;
    }

    qint64 totalBytes = m_database->totalSizeBytes();
    if (totalBytes <= maxBytes) {
        return 0;
    }

    const QList<MediaItem> candidates = m_database->oldestNonFavoriteMedia();
    QSet<qint64> missing;
    for (const MediaItem& item : candidates) {
        if (!QFileInfo::exists(item.filePath)) {
            missing.insert(item.id);
            totalBytes -= std::max<qint64>(0, item.fileSizeBytes);
        }
    }
    MediaQuery favorites;
    favorites.typeFilter = QStringLiteral("favorites");
    for (const MediaItem& item : m_database->queryMedia(favorites)) {
        if (!QFileInfo::exists(item.filePath)) {
            totalBytes -= std::max<qint64>(0, item.fileSizeBytes);
        }
    }

    QList<qint64> idsToDelete;
    for (const MediaItem& item : candidates) {
        if (totalBytes <= maxBytes) {
            break;
        }
        if (missing.contains(item.id)) {
            continue;
        }
        if (!file_trash::discard(item.filePath)) {
            if (m_logger) {
                m_logger->warn("Folder quota could not delete '{}'.", item.filePath.toStdString());
            }
            continue;
        }
        if (m_thumbnailer) {
            m_thumbnailer->discard(item.id);
        }
        if (!item.thumbnailPath.isEmpty()) {
            QFile::remove(item.thumbnailPath);
        }
        idsToDelete.append(item.id);
        totalBytes -= std::max<qint64>(0, item.fileSizeBytes);
    }

    if (idsToDelete.isEmpty()) {
        return 0;
    }

    const int removed = m_database->deleteMediaBatch(idsToDelete);
    if (removed > 0) {
        if (m_libraryModel) {
            m_libraryModel->reload();
        }
        refreshSystemMetrics();
        if (m_logger) {
            m_logger->info("Folder quota pruned {} non-favorite items (target <= {} bytes).", removed, maxBytes);
        }
    }
    return removed;
}

bool AppCore::recordCapturedScreenshot(
    const QString& filePath,
    const QString& gameName,
    const QString& windowTitle,
    int width,
    int height,
    qint64 fileSizeBytes)
{
    if (!m_database || !m_database->isOpen()) {
        return false;
    }

    MediaItem item;
    item.filePath = filePath;
    item.fileName = QFileInfo(filePath).fileName();
    item.mediaType = QStringLiteral("screenshot");
    item.gameName = game_names::fromWindow(gameName, windowTitle, false);
    if (item.gameName.isEmpty()) {
        item.gameName = game_names::fromProcess(gameName);
    }
    item.windowTitle = windowTitle;
    item.createdAtMs = QDateTime::currentMSecsSinceEpoch();
    item.fileSizeBytes = fileSizeBytes;
    item.width = width;
    item.height = height;

    const qint64 id = m_database->upsertMedia(item);
    if (id <= 0) {
        return false;
    }

    if (m_thumbnailer) {
        m_thumbnailer->requestThumbnail(id, filePath, item.mediaType);
    }
    if (m_libraryModel) {
        m_libraryModel->reload();
    }
    enforceStorageQuota();
    emit screenshotSaved(filePath);
    return true;
}

bool AppCore::captureFullscreenScreenshot()
{
    if (!m_screenshotService) {
        return false;
    }

    const ScreenshotService::CaptureResult res = m_screenshotService->captureFullscreen();
    if (!res.ok) {
        if (m_logger && !res.cancelled) {
            m_logger->warn("Fullscreen screenshot failed: {}", res.errorMessage.toStdString());
        }
        return false;
    }

    recordCapturedScreenshot(res.filePath, res.gameName, res.windowTitle, res.width, res.height, res.fileSizeBytes);
    refreshSystemMetrics();
    if (!m_config || m_config->osdOnScreenshot()) {
        showOsdNotification(
            tr("Ekran görüntüsü kaydedildi"),
            QString(),
            QStringLiteral("screenshot"));
    }
    if (m_logger) {
        m_logger->info("Fullscreen screenshot saved ({}x{}) -> '{}'.",
                       res.width, res.height, res.filePath.toStdString());
    }
    return true;
}

bool AppCore::captureRegionScreenshot()
{
    if (!m_screenshotService) {
        return false;
    }

    const ScreenshotService::CaptureResult res = m_screenshotService->captureRegion();
    if (!res.ok) {
        if (m_logger && !res.cancelled) {
            m_logger->warn("Region screenshot failed: {}", res.errorMessage.toStdString());
        }
        return false;
    }

    recordCapturedScreenshot(res.filePath, res.gameName, res.windowTitle, res.width, res.height, res.fileSizeBytes);
    refreshSystemMetrics();
    if (!m_config || m_config->osdOnScreenshot()) {
        showOsdNotification(
            tr("Seçili alan kaydedildi"),
            QString(),
            QStringLiteral("screenshot"));
    }
    if (m_logger) {
        m_logger->info("Region screenshot saved ({}x{}) -> '{}'.",
                       res.width, res.height, res.filePath.toStdString());
    }
    return true;
}

void AppCore::rescanLibrary()
{
    if (!m_database || !m_database->isOpen() || !m_config) {
        return;
    }
    m_database->scanDirectory(m_config->outputDirectory(), m_config->subfolderByGame());
    m_database->pruneMissingFiles();
    applyReplayGames();
    if (m_libraryModel) {
        m_libraryModel->reload();
    }
    refreshSystemMetrics();
}

QString AppCore::audioProgramsSince(qint64 fromMs, const QString& game) const
{
    const auto tracks = audio_history::between(fromMs, QDateTime::currentMSecsSinceEpoch());
    if (tracks.empty()) {
        return {};
    }
    QJsonObject stored;
    for (const auto& [track, programs] : tracks) {
        QStringList names;
        for (const std::string& program : programs) {
            names.append(game_names::programLabel(QString::fromStdString(program)));
        }
        names.removeDuplicates();
        if (track == "Game Audio" && names.size() == 1 && !game.isEmpty()) {
            names = QStringList{game};
        }
        stored.insert(QString::fromStdString(track), QJsonArray::fromStringList(names));
    }
    return QString::fromUtf8(QJsonDocument(stored).toJson(QJsonDocument::Compact));
}

void AppCore::rememberReplayGame(int seconds)
{
    constexpr qint64 kFileTimeToleranceMs = 1000;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const QString game = gameSince(now - seconds * 1000LL);
    m_captureBackend->setGameName(game.toStdString());
    m_savedReplays.append({now - kFileTimeToleranceMs, QString(), game, audioProgramsSince(now - seconds * 1000LL, game)});
}

void AppCore::applyReplayGames()
{
    constexpr qint64 kKeepMs = 120000;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (auto it = m_savedReplays.rbegin(); it != m_savedReplays.rend(); ++it) {
        // Once is enough, the game may be changed by hand afterwards.
        if (!it->path.isEmpty() && !it->game.isEmpty() && m_database->setGameOfFile(it->path, it->game)) {
            it->path.clear();
        }
        m_database->assignAudioPrograms(it->sinceMs, it->sinceMs + kKeepMs, it->audioPrograms);
    }
    m_savedReplays.removeIf([now](const SavedReplay& saved) { return now - saved.sinceMs > kKeepMs; });
}

bool AppCore::toggleReplayArm()
{
    if (!m_captureBackend || !m_captureBackend->isAvailable()) {
        return false;
    }
    if (m_options.enableNativeSystemIntegration &&
        ((m_watchdog && m_watchdog->isRecovering()) || m_reconfigInFlight.load(std::memory_order_acquire))) {
        showOsdNotification(
            tr("Anlık Tekrar hazırlanıyor"),
            QString(),
            QStringLiteral("info"));
        return false;
    }

    m_restoreReplayPending = false;
    ++m_replayRearmGeneration;
    bool ok = true;
    if (m_captureBackend->isReplayArmed()) {
        logCaptureTelemetry("stop");
        m_captureBackend->disarmReplay();
        persistPipewireRestoreToken();
        m_autoArmedByGame = false;
        m_autoGameMissTicks = 0;
        if (m_logger) {
            m_logger->info("Replay buffer disarmed (idle 0 MB VRAM).");
        }
        updateTelemetryTimerState();
        showOsdNotification(
            tr("Anlık Tekrar kapalı"),
            QString(),
            QStringLiteral("replay_off"));
    } else {
        const int sec = m_config ? m_config->currentReplaySec() : 60;
        const int ramMb = m_config ? m_config->replayMaxRamMb() : 1024;
        ok = m_captureBackend->armReplay(sec, ramMb);
        persistPipewireRestoreToken();
        updateTelemetryTimerState();
        if (m_logger) {
            m_logger->info("Replay buffer arm {} ({}s, {} MB RAM).", ok ? "succeeded" : "failed", sec, ramMb);
        }
        if (ok) {
            logCaptureTelemetry("start");
            showOsdNotification(
                tr("Anlık Tekrar açık"),
                QString(),
                QStringLiteral("replay"));
        } else {
            showOsdNotification(
                tr("Anlık Tekrar başlatılamadı"),
                QString(),
                QStringLiteral("error"));
        }
    }

    if (m_config) {
        m_config->setValue(QStringLiteral("capture"), QStringLiteral("replayEnabled"), m_captureBackend->isReplayArmed());
    }

    updateTrayMenuTexts();
    emit captureStateChanged();
    emit statusTextChanged();
    emit metricsChanged();
    return ok;
}

bool AppCore::saveReplayClip()
{
    return saveClip(false);
}

bool AppCore::saveLongReplayClip()
{
    return saveClip(true);
}

bool AppCore::saveClip(bool longReplay)
{
    if (!m_captureBackend || !m_captureBackend->isReplayArmed()) {
        return false;
    }
    if (m_options.enableNativeSystemIntegration &&
        ((m_watchdog && m_watchdog->isRecovering()) || m_reconfigInFlight.load(std::memory_order_acquire))) {
        return false;
    }

    if (const qint64 freeBytes = freeDiskBytes(); freeBytes >= 0 && freeBytes < kNoSpaceBytes) {
        showOsdNotification(tr("Klip kaydedilemedi"), tr("Diskte yer kalmadı"), QStringLiteral("error"));
        return false;
    }

    const CaptureHealthSnapshot before = m_captureBackend->healthSnapshot();
    rememberReplayGame((m_config ? m_config->currentReplaySec() : 60) * (longReplay ? 2 : 1));
    const bool ok = longReplay ? m_captureBackend->saveLongReplay() : m_captureBackend->saveReplay();
    if (m_logger) {
        m_logger->info("Save replay trigger {}.", ok ? "succeeded" : "failed");
    }
    if (!ok) {
        reportCaptureError(tr("Klip kaydedilemedi"));
        return false;
    }
    m_savedReplays.last().path = libraryPath(m_captureBackend->lastOutputPath());
#ifdef __linux__
    if (!m_options.customBackend) {
        if (m_pendingReplaySaves == 0) {
            m_replaySavesCompletedSeen = before.replaySavesCompleted;
            m_replaySavesFailedSeen = before.replaySavesFailed;
        }
        ++m_pendingReplaySaves;
        m_replaySaveClock.start();
        m_replaySaveTimer->start();
        return true;
    }
#else
    Q_UNUSED(before);
#endif
    announceReplaySaved();
    return true;
}

void AppCore::announceReplaySaved()
{
#ifdef __linux__
    const int settleMs = m_options.customBackend ? 1200 : 0;
#else
    constexpr int settleMs = 1200;
#endif
    QTimer::singleShot(settleMs, this, [this]() {
        rescanLibrary();
        enforceStorageQuota();
    });
    const QString saveLocation = formatDisplaySaveLocation(
        m_config ? m_config->outputDirectory() : QString{});
    showOsdNotification(
        tr("Klip kaydedildi"),
        tr("%1 konumuna kaydedildi").arg(saveLocation),
        QStringLiteral("clip"));
}

void AppCore::pollReplaySaves()
{
    if (!m_captureBackend || m_shuttingDown) {
        m_replaySaveTimer->stop();
        return;
    }
    const CaptureHealthSnapshot snap = m_captureBackend->healthSnapshot();
    const auto completed = static_cast<int>(snap.replaySavesCompleted - m_replaySavesCompletedSeen);
    const auto failed = static_cast<int>(snap.replaySavesFailed - m_replaySavesFailedSeen);
    m_replaySavesCompletedSeen = snap.replaySavesCompleted;
    m_replaySavesFailedSeen = snap.replaySavesFailed;

    if (completed > 0) {
        announceReplaySaved();
    }
    if (failed > 0) {
        reportCaptureError(tr("Klip kaydedilemedi"));
    }
    m_pendingReplaySaves = std::max(0, m_pendingReplaySaves - completed - failed);
    constexpr qint64 kGiveUpMs = 35000;
    if (m_pendingReplaySaves > 0 && m_replaySaveClock.elapsed() > kGiveUpMs) {
        m_pendingReplaySaves = 0;
        rescanLibrary();
    }
    if (m_pendingReplaySaves == 0) {
        m_replaySaveTimer->stop();
    }
}

void AppCore::reportCaptureError(const QString& title)
{
    const std::string reason = m_captureBackend ? m_captureBackend->healthSnapshot().lastError : std::string{};
    if (m_logger) {
        m_logger->error("Capture error: {}", reason.empty() ? "no details from the backend" : reason);
    }
    const QString outputDir = m_config ? m_config->outputDirectory() : QString{};
    const QStorageInfo storage(outputDir);
    constexpr qint64 kLowSpaceBytes = 200ll * 1024 * 1024;
    const bool storageProblem = !QFileInfo(outputDir).isWritable() ||
        (storage.isValid() && storage.bytesAvailable() < kLowSpaceBytes);
    showOsdNotification(
        title,
        storageProblem ? tr("Kayıt klasörünü ve boş alanı kontrol edin") : QString(),
        QStringLiteral("error"));
}

void AppCore::scheduleReplayRearm(int attempt)
{
    static constexpr std::array<int, 3> kDelaysMs{3000, 10000, 30000};
    if (attempt >= static_cast<int>(kDelaysMs.size())) {
        if (m_logger) {
            m_logger->error("Replay buffer could not be restored after a capture failure.");
        }
        showOsdNotification(tr("Anlık Tekrar başlatılamadı"), QString(), QStringLiteral("error"));
        return;
    }
    const quint64 generation = ++m_replayRearmGeneration;
    QTimer::singleShot(kDelaysMs[static_cast<std::size_t>(attempt)], this, [this, attempt, generation]() {
        if (generation != m_replayRearmGeneration || m_shuttingDown || !m_config || !m_captureBackend ||
            m_captureBackend->isReplayArmed() || m_config->replayMode() == QStringLiteral("auto_game")) {
            return;
        }
        if (m_config->replayMode() == QStringLiteral("manual")) {
            m_restoreReplayPending = true;
        }
        applyReplayModePolicy();
        if (!m_captureBackend->isReplayArmed()) {
            scheduleReplayRearm(attempt + 1);
        }
    });
}

bool AppCore::toggleRecording()
{
    if (!m_captureBackend || !m_captureBackend->isAvailable()) {
        return false;
    }
    if (m_options.enableNativeSystemIntegration &&
        ((m_watchdog && m_watchdog->isRecovering()) || m_reconfigInFlight.load(std::memory_order_acquire))) {
        return false;
    }

    bool ok = true;
    if (m_captureBackend->isRecording()) {
        logCaptureTelemetry("stop");
        const bool broken = m_captureBackend->healthSnapshot().state == CaptureHealth::EncoderError;
        const QString game = gameSince(m_recordingSinceMs);
        const QString audioPrograms = audioProgramsSince(m_recordingSinceMs, game);
        const qint64 stoppedAtMs = QDateTime::currentMSecsSinceEpoch();
        m_captureBackend->stopRecording();
        constexpr qint64 kFileTimeToleranceMs = 1000;
        m_savedReplays.append({stoppedAtMs - kFileTimeToleranceMs, libraryPath(m_captureBackend->lastOutputPath()),
                               game, audioPrograms});
        persistPipewireRestoreToken();
        updateTelemetryTimerState();
        QTimer::singleShot(1200, this, [this]() {
            rescanLibrary();
            enforceStorageQuota();
        });
        if (const qint64 freeBytes = freeDiskBytes(); freeBytes >= 0 && freeBytes < kNoSpaceBytes) {
            showOsdNotification(
                tr("Disk doldu, kayıt durdu"), tr("Buraya kadarki kısım kaydedildi"), QStringLiteral("error"));
        } else if (broken) {
            reportCaptureError(tr("Kayıt yarıda kesildi"));
        } else {
            showOsdNotification(
                tr("Video kaydedildi"),
                QString(),
                QStringLiteral("clip"));
        }
        if (m_logger) {
            m_logger->info("Recording stopped.");
        }
    } else {
        if (const qint64 freeBytes = freeDiskBytes(); freeBytes >= 0 && freeBytes < kNoSpaceBytes) {
            showOsdNotification(tr("Kayıt başlatılamadı"), tr("Diskte yer kalmadı"), QStringLiteral("error"));
            return false;
        }
        m_recordingSinceMs = QDateTime::currentMSecsSinceEpoch();
        m_captureBackend->setGameName(gameInFront().toStdString());
        ok = m_captureBackend->startRecording();
        persistPipewireRestoreToken();
        updateTelemetryTimerState();
        if (ok) {
            showOsdNotification(tr("Kayıt başladı"), QString(), QStringLiteral("record"));
            logCaptureTelemetry("start");
        } else {
            reportCaptureError(tr("Kayıt başlatılamadı"));
        }
        if (m_logger) {
            m_logger->info("Recording start {}.", ok ? "succeeded" : "failed");
        }
    }

    updateTrayMenuTexts();
    emit captureStateChanged();
    emit statusTextChanged();
    emit metricsChanged();
    return ok;
}

void AppCore::stopCaptureReconfigWorker()
{
    {
        std::lock_guard<std::mutex> lock(m_reconfigMutex);
        m_reconfigStop = true;
        m_reconfigPending = false;
        m_reconfigNeedsRearm = false;
        m_reconfigWantReplay = false;
    }
    m_reconfigCv.notify_all();
    if (m_reconfigThread.joinable()) {
        bool exited = false;
        {
            std::unique_lock<std::mutex> ul(m_reconfigMutex);
            exited = m_reconfigCv.wait_for(
                ul,
                std::chrono::seconds(2),
                [this]() { return m_reconfigExited; });
        }
        if (exited) {
            m_reconfigThread.join();
        } else {
            m_reconfigThread.detach();
        }
    }
    m_reconfigInFlight.store(false, std::memory_order_release);
}

void AppCore::persistPipewireRestoreToken()
{
#ifdef __linux__
    if (!m_captureBackend || !m_config) {
        return;
    }
    const QString token = QString::fromStdString(m_captureBackend->pipewireRestoreToken()).trimmed();
    if (!token.isEmpty() && m_config->pipewireRestoreToken() != token) {
        m_config->setPipewireRestoreToken(token);
    }
#endif
}

void AppCore::syncActiveCaptureConfig(bool rearmReplayIfActive)
{
    if (!m_captureBackend || !m_config) {
        return;
    }
    const CaptureConfig cfg = m_config->toCaptureConfig();

    if (!m_options.enableNativeSystemIntegration) {
        if (!rearmReplayIfActive || !m_captureBackend->isReplayArmed() || m_captureBackend->isRecording()) {
            m_captureBackend->initialize(cfg);
            persistPipewireRestoreToken();
            return;
        }
        m_captureBackend->initialize(cfg);
        m_captureBackend->disarmReplay();
        if (m_captureBackend->armReplay(m_config->currentReplaySec(), m_config->replayMaxRamMb())) {
            logCaptureTelemetry("rearm");
        }
        persistPipewireRestoreToken();
        updateTelemetryTimerState();
        return;
    }

    const bool replayActiveOrExpected =
        m_captureBackend->isReplayArmed() ||
        m_reconfigInFlight.load(std::memory_order_acquire);
    const auto now = std::chrono::steady_clock::now();
    const auto debounceDelay = rearmReplayIfActive
        ? std::chrono::milliseconds(200)
        : std::chrono::milliseconds(0);

    {
        std::lock_guard<std::mutex> lock(m_reconfigMutex);
        m_pendingCaptureCfg = cfg;
        m_pendingReplaySec = m_config->currentReplaySec();
        m_pendingReplayRamMb = m_config->replayMaxRamMb();
        m_reconfigNeedsRearm = m_reconfigNeedsRearm || rearmReplayIfActive;
        m_reconfigWantReplay = m_reconfigWantReplay || replayActiveOrExpected;
        m_reconfigPending = true;
        m_reconfigNotBefore = now + debounceDelay;

        if (!m_reconfigThread.joinable() && !m_reconfigStop) {
            m_reconfigExited = false;
            m_reconfigThread = std::thread([this]() {
                struct ExitSignal {
                    AppCore* self;
                    ~ExitSignal()
                    {
                        {
                            std::lock_guard<std::mutex> lk(self->m_reconfigMutex);
                            self->m_reconfigExited = true;
                        }
                        self->m_reconfigCv.notify_all();
                    }
                } exitSignal{this};
                while (true) {
                    CaptureConfig jobCfg;
                    int jobSec = 30;
                    int jobRamMb = 512;
                    bool jobNeedsRearm = false;
                    bool jobWantReplay = false;
                    {
                        std::unique_lock<std::mutex> ul(m_reconfigMutex);
                        while (!m_reconfigStop) {
                            if (!m_reconfigPending) {
                                m_reconfigCv.wait(ul);
                                continue;
                            }
                            const auto cur = std::chrono::steady_clock::now();
                            if (cur < m_reconfigNotBefore) {
                                m_reconfigCv.wait_until(ul, m_reconfigNotBefore);
                                continue;
                            }
                            break;
                        }
                        if (m_reconfigStop) {
                            break;
                        }
                        jobCfg = m_pendingCaptureCfg;
                        jobSec = m_pendingReplaySec;
                        jobRamMb = m_pendingReplayRamMb;
                        jobNeedsRearm = m_reconfigNeedsRearm;
                        jobWantReplay = m_reconfigWantReplay;
                        m_reconfigPending = false;
                        m_reconfigNeedsRearm = false;
                    }

                    auto backend = m_captureBackend;
                    if (!backend || m_shuttingDown) {
                        continue;
                    }

                    m_reconfigInFlight.store(true, std::memory_order_release);
                    if (m_watchdog) {
                        m_watchdog->setReconfiguring(true);
                    }

                    const bool isRecordingNow = backend->isRecording();
                    const bool shouldRearmReplay = jobNeedsRearm && !isRecordingNow &&
                        (backend->isReplayArmed() || jobWantReplay);

                    bool didRearm = false;
                    bool rearmOk = false;
                    if (shouldRearmReplay) {
                        backend->disarmReplay();
                        backend->initialize(jobCfg);

                        bool superseded = false;
                        {
                            std::lock_guard<std::mutex> lk(m_reconfigMutex);
                            superseded = m_reconfigPending || m_reconfigStop;
                            if (superseded && !m_reconfigStop) {
                                m_reconfigNeedsRearm = true;
                                m_reconfigWantReplay = true;
                            }
                        }
                        if (!superseded && !m_shuttingDown) {
                            didRearm = true;
                            rearmOk = backend->armReplay(jobSec, jobRamMb);
                        }
                    } else {
                        backend->initialize(jobCfg);
                    }

                    bool morePending = false;
                    {
                        std::lock_guard<std::mutex> lk(m_reconfigMutex);
                        morePending = m_reconfigPending && !m_reconfigStop;
                        if (!morePending) {
                            m_reconfigWantReplay = false;
                            m_reconfigInFlight.store(false, std::memory_order_release);
                        }
                    }

                    if (!morePending) {
                        QMetaObject::invokeMethod(this, [this, didRearm, rearmOk]() {
                            if (m_shuttingDown) {
                                return;
                            }
                            persistPipewireRestoreToken();
                            if (m_watchdog && !m_reconfigInFlight.load(std::memory_order_acquire)) {
                                m_watchdog->resetHealthBaseline();
                                m_watchdog->setReconfiguring(false);
                            }
                            if (didRearm && rearmOk) {
                                logCaptureTelemetry("rearm");
                            }
                            retryDeferredReplayArm();
                            updateTelemetryTimerState();
                            emit captureStateChanged();
                            emit statusTextChanged();
                            emit metricsChanged();
                        }, Qt::QueuedConnection);
                    }
                }
            });
        }
    }
    m_reconfigCv.notify_one();
}

void AppCore::setLowVramOptimization(bool enabled)
{
    if (!m_config || m_config->lowVramOptimization() == enabled) {
        return;
    }

    m_config->setValue(QStringLiteral("capture"), QStringLiteral("lowVramOptimization"), enabled);
    syncActiveCaptureConfig(true);
    emit metricsChanged();
    if (m_logger) {
        m_logger->info("Low VRAM optimization {}.", enabled ? "enabled" : "disabled");
    }
}

void AppCore::setDisableHwDecodeDuringGame(bool enabled)
{
    if (!m_config) {
        return;
    }
    m_config->setValue(QStringLiteral("capture"), QStringLiteral("disableHwDecodeDuringGame"), enabled);
    emit captureStateChanged();
}

void AppCore::setReplayDurationSec(int seconds)
{
    if (!m_config) {
        return;
    }
    const int clamped = std::clamp(seconds, 5, 600);
    if (m_config->replayDurationSec() == clamped) {
        return;
    }
    m_config->setValue(QStringLiteral("capture"), QStringLiteral("replayDurationSec"), clamped);
    syncActiveCaptureConfig(true);
    updateTrayMenuTexts();
    emit captureStateChanged();
}

void AppCore::setReplayMaxRamMb(int maxRamMb)
{
    if (!m_config) {
        return;
    }
    const int clamped = std::clamp(maxRamMb, 64, 16384);
    if (m_config->replayMaxRamMb() == clamped) {
        return;
    }
    m_config->setValue(QStringLiteral("capture"), QStringLiteral("replayMaxRamMb"), clamped);
    syncActiveCaptureConfig(true);
    emit captureStateChanged();
}

void AppCore::setEncoderPreference(const QString& pref)
{
    if (!m_config) {
        return;
    }
    const QString normalized = (pref == QStringLiteral("x264") || pref == QStringLiteral("cpu_x264"))
        ? QStringLiteral("x264")
        : QStringLiteral("auto_gpu");
    if (m_config->encoderPreference() == normalized) {
        return;
    }
    m_config->setValue(QStringLiteral("capture"), QStringLiteral("encoder"), normalized);
    refreshEncoderMetadata();
    if (!m_supportedCodecs.contains(m_config->videoCodec())) {
        m_config->setValue(QStringLiteral("capture"), QStringLiteral("codec"), m_supportedCodecs.first());
    }
    syncActiveCaptureConfig(true);
    emit captureStateChanged();
}

void AppCore::setVideoCodec(const QString& codec)
{
    if (!m_config) {
        return;
    }
    const QString lower = codec.toLower();
    if (!m_supportedCodecs.contains(lower) || m_config->videoCodec() == lower) {
        return;
    }
    m_config->setValue(QStringLiteral("capture"), QStringLiteral("codec"), lower);
    syncActiveCaptureConfig(true);
    emit captureStateChanged();
}

void AppCore::applyRecommendedEncoding()
{
    if (!m_config || isUsingRecommendedEncoding()) {
        return;
    }
    m_config->setValue(QStringLiteral("capture"), QStringLiteral("encoder"), m_recommendedEncoder);
    refreshEncoderMetadata();
    const QString targetCodec = m_supportedCodecs.contains(m_recommendedCodec)
        ? m_recommendedCodec
        : m_supportedCodecs.first();
    m_config->setValue(QStringLiteral("capture"), QStringLiteral("codec"), targetCodec);
    syncActiveCaptureConfig(true);
    emit captureStateChanged();
}

void AppCore::setAudioTrackEnabled(int trackIndex, bool enabled)
{
    if (!m_config) {
        return;
    }
    const QVariantList tracks = m_config->audioTracks();
    if (trackIndex < 0 || trackIndex >= tracks.size()) {
        return;
    }
    if (tracks.at(trackIndex).toMap().value(QStringLiteral("enabled")).toBool() == enabled) {
        return;
    }
    // A track that is already part of the capture is muted in place, which keeps the replay buffer.
    const bool restart = !m_captureBackend || !m_captureBackend->hasLiveAudioTrack(trackIndex);
    if (m_config->setAudioTrackEnabled(trackIndex, enabled)) {
        syncActiveCaptureConfig(restart);
        emit captureStateChanged();
    }
}

void AppCore::setAudioTrackGainDb(int trackIndex, double gainDb)
{
    if (!m_config) {
        return;
    }
    if (m_config->setAudioTrackGainDb(trackIndex, gainDb)) {
        syncActiveCaptureConfig(false);
        emit captureStateChanged();
    }
}

void AppCore::setAudioTrackSourceId(int trackIndex, const QString& sourceId)
{
    if (!m_config) {
        return;
    }
    const QVariantList tracks = m_config->audioTracks();
    if (trackIndex < 0 || trackIndex >= tracks.size()) {
        return;
    }
    if (tracks.at(trackIndex).toMap().value(QStringLiteral("sourceId")).toString() == sourceId.trimmed()) {
        return;
    }
    if (m_config->setAudioTrackSourceId(trackIndex, sourceId)) {
        syncActiveCaptureConfig(true);
        emit captureStateChanged();
    }
}

QVariantList AppCore::availableAudioSources() const
{
    return m_availableAudioSources;
}

QVariantList AppCore::availableMonitors() const
{
    return m_availableMonitors;
}

void AppCore::refreshMonitors()
{
    QVariantList next;
    if (m_captureBackend) {
        const std::vector<MonitorInfo> monitors = m_captureBackend->enumerateMonitors();
        next.reserve(static_cast<qsizetype>(monitors.size()));
        for (const MonitorInfo& m : monitors) {
            QVariantMap entry;
            entry.insert(QStringLiteral("index"), m.index);
            entry.insert(QStringLiteral("id"), QString::fromStdString(m.id));
            entry.insert(QStringLiteral("name"), QString::fromStdString(m.name));
            entry.insert(QStringLiteral("width"), m.width);
            entry.insert(QStringLiteral("height"), m.height);
            entry.insert(QStringLiteral("primary"), m.primary);
            next.append(entry);
        }
    }
    if (next != m_availableMonitors) {
        m_availableMonitors = std::move(next);
        emit monitorsChanged();
    }
}

void AppCore::setCaptureMethod(const QString& method)
{
    if (!m_config) {
        return;
    }
    const QString lower = method.trimmed().toLower();
    const QString normalized = (lower == QStringLiteral("game_capture") || lower == QStringLiteral("window_wgc"))
        ? lower
        : QStringLiteral("monitor_auto");
    if (m_config->captureMethod() == normalized) {
        return;
    }
    m_config->setValue(QStringLiteral("capture"), QStringLiteral("captureMethod"), normalized);
    syncActiveCaptureConfig(true);
    emit captureStateChanged();
}

void AppCore::setMonitorIndex(int index)
{
    if (!m_config) {
        return;
    }
    const int clamped = std::max(0, index);
    if (m_config->monitorIndex() == clamped) {
        return;
    }
    m_config->setValue(QStringLiteral("capture"), QStringLiteral("monitorIndex"), clamped);
    syncActiveCaptureConfig(true);
    emit captureStateChanged();
}

void AppCore::refreshAudioSources()
{
    QVariantList next;
    QSet<QString> activeDeviceIds;
    if (m_captureBackend) {
        const std::vector<AudioSourceInfo> sources = m_captureBackend->enumerateAudioSources();
        next.reserve(static_cast<qsizetype>(sources.size()));
        for (const AudioSourceInfo& s : sources) {
            if (!s.present || s.id.empty()) {
                continue;
            }
            const QString idStr = QString::fromStdString(s.id);
            if (!s.isProcessLoopback) {
                activeDeviceIds.insert(idStr);
            }
            QVariantMap entry;
            entry.insert(QStringLiteral("id"), idStr);
            entry.insert(QStringLiteral("name"), QString::fromStdString(s.name));
            entry.insert(QStringLiteral("isInput"), s.isInput);
            entry.insert(QStringLiteral("isProcessLoopback"), s.isProcessLoopback);
            entry.insert(QStringLiteral("isDefault"), s.isDefault);
            next.append(entry);
        }
    }

    if (m_config && !activeDeviceIds.isEmpty()) {
        bool healedAny = false;
        const QVariantList tracks = m_config->audioTracks();
        for (int i = 0; i < tracks.size(); ++i) {
            const QString savedId = tracks.at(i).toMap().value(QStringLiteral("sourceId")).toString().trimmed();
            if (savedId.startsWith(QStringLiteral("{0.0.")) && !activeDeviceIds.contains(savedId)) {
                if (m_config->setAudioTrackSourceId(i, QString())) {
                    healedAny = true;
                    if (m_logger) {
                        m_logger->info(
                            "Audio track {} saved device '{}' is no longer active; reset to Default.",
                            i,
                            savedId.toStdString());
                    }
                }
            }
        }
        if (healedAny) {
            syncActiveCaptureConfig(true);
            emit captureStateChanged();
        }
    }

    if (next != m_availableAudioSources) {
        m_availableAudioSources = std::move(next);
        emit audioSourcesChanged();
    }
}

void AppCore::setScreenshotFormat(const QString& fmt)
{
    if (!m_config) {
        return;
    }
    const QString lower = fmt.toLower();
    const QString normalized = (lower == QStringLiteral("webp") || lower == QStringLiteral("jpg"))
        ? lower
        : QStringLiteral("png");
    m_config->setValue(QStringLiteral("screenshot"), QStringLiteral("format"), normalized);
}

void AppCore::setScreenshotQuality(int quality)
{
    if (!m_config) {
        return;
    }
    m_config->setValue(QStringLiteral("screenshot"), QStringLiteral("quality"), std::clamp(quality, 10, 100));
}

void AppCore::setScreenshotAutoCopy(bool enabled)
{
    if (!m_config) {
        return;
    }
    m_config->setValue(QStringLiteral("screenshot"), QStringLiteral("autoCopyToClipboard"), enabled);
}

void AppCore::setCornerRadiusPreset(const QString& preset)
{
    if (!m_config) {
        return;
    }
    const QString normalized = (preset == QStringLiteral("sharp") || preset == QStringLiteral("soft"))
        ? preset
        : QStringLiteral("balanced");
    m_config->setValue(QStringLiteral("appearance"), QStringLiteral("cornerRadius"), normalized);
}

void AppCore::setDensityPreset(const QString& preset)
{
    if (!m_config) {
        return;
    }
    const QString normalized = (preset == QStringLiteral("compact"))
        ? QStringLiteral("compact")
        : QStringLiteral("comfortable");
    m_config->setValue(QStringLiteral("appearance"), QStringLiteral("density"), normalized);
}

void AppCore::setFontFamily(const QString& family)
{
    if (!m_config) {
        return;
    }
    const QString cleaned = family.trimmed();
    const QString effective = cleaned.isEmpty() ? QStringLiteral("Barlow") : cleaned;
    m_config->setValue(QStringLiteral("appearance"), QStringLiteral("fontFamily"), effective);
    setupApplicationTypography();
}

void AppCore::setFilenameTemplate(const QString& tmpl)
{
    if (!m_config) {
        return;
    }
    const QString cleaned = tmpl.trimmed();
    const QString effective = cleaned.isEmpty() ? QStringLiteral("{game}_{date}_{time}") : cleaned;
    m_config->setValue(QStringLiteral("storage"), QStringLiteral("filenameTemplate"), effective);
    syncActiveCaptureConfig(false);
}

void AppCore::setSubfolderByGame(bool enabled)
{
    if (!m_config) {
        return;
    }
    m_config->setValue(QStringLiteral("storage"), QStringLiteral("subfolderByGame"), enabled);
    syncActiveCaptureConfig(false);
}

#ifdef __linux__
void AppCore::writeAutostartEntry(bool enabled)
{
    QString configHome = qEnvironmentVariable("XDG_CONFIG_HOME");
    if (configHome.isEmpty()) {
        configHome = QDir::homePath() + QStringLiteral("/.config");
    }
    const QString autostartDir = QDir(configHome).filePath(QStringLiteral("autostart"));
    const QString desktopPath = QDir(autostartDir).filePath(QStringLiteral("fragman.desktop"));
    QFile::remove(QDir(autostartDir).filePath(QStringLiteral("clipstudio.desktop")));
    if (!enabled) {
        QFile::remove(desktopPath);
        return;
    }

    const QString content = QStringLiteral(
        "[Desktop Entry]\n"
        "Type=Application\n"
        "Name=Fragman\n"
        "Exec=%1 --minimized\n"
        "Icon=fragman\n"
        "X-GNOME-Autostart-enabled=true\n").arg(desktopExecArgument(launchCommandPath()));
    QFile current(desktopPath);
    if (current.open(QIODevice::ReadOnly) && current.readAll() == content.toUtf8()) {
        return;
    }
    current.close();
    QDir().mkpath(autostartDir);
    QSaveFile file(desktopPath);
    if (!file.open(QIODevice::WriteOnly) || file.write(content.toUtf8()) < 0 || !file.commit()) {
        if (m_logger) {
            m_logger->warn("Could not write autostart entry '{}'.", desktopPath.toStdString());
        }
    }
}

void AppCore::refreshAutostartEntry()
{
    QString configHome = qEnvironmentVariable("XDG_CONFIG_HOME");
    if (configHome.isEmpty()) {
        configHome = QDir::homePath() + QStringLiteral("/.config");
    }
    const QDir autostart(QDir(configHome).filePath(QStringLiteral("autostart")));
    if (autostart.exists(QStringLiteral("clipstudio.desktop"))) {
        writeAutostartEntry(true);
        return;
    }
    QFile entry(autostart.filePath(QStringLiteral("fragman.desktop")));
    if (!entry.open(QIODevice::ReadOnly)) {
        return;
    }
    static const QRegularExpression execRe(
        QStringLiteral("^Exec=\"?(/.+?)\"? --minimized$"), QRegularExpression::MultilineOption);
    const QRegularExpressionMatch match = execRe.match(QString::fromUtf8(entry.readAll()));
    entry.close();
    if (match.hasMatch() &&
        !QFileInfo::exists(match.captured(1).replace(QStringLiteral("%%"), QStringLiteral("%")))) {
        writeAutostartEntry(true);
    }
}
#endif

void AppCore::setStartWithSystem(bool enabled)
{
    if (!m_config) {
        return;
    }
    m_config->setValue(QStringLiteral("general"), QStringLiteral("startWithSystem"), enabled);
#ifdef _WIN32
    if (m_options.enableNativeSystemIntegration) {
        QSettings runKey(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"), QSettings::NativeFormat);
        runKey.remove(QStringLiteral("ClipStudio"));
        if (enabled) {
            const QString exePath = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
            runKey.setValue(QStringLiteral("Fragman"), QStringLiteral("\"%1\" --minimized").arg(exePath));
        } else {
            runKey.remove(QStringLiteral("Fragman"));
        }
    }
#elif defined(__linux__)
    if (m_options.enableNativeSystemIntegration) {
        writeAutostartEntry(enabled);
    }
#endif
}

void AppCore::setStartMinimizedToTray(bool enabled)
{
    if (!m_config) {
        return;
    }
    m_config->setValue(QStringLiteral("general"), QStringLiteral("startMinimizedToTray"), enabled);
}

bool AppCore::setRunAsAdmin(bool enabled)
{
    if (!m_config) {
        return false;
    }
#ifdef _WIN32
    if (m_options.enableNativeSystemIntegration) {
        const QString exePath = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
        // The task keeps its former name, so that switching this off also removes one made by an older version.
        const QString args = enabled
            ? QStringLiteral("/Create /F /TN \"ClipStudioElevatedAutostart\" /SC ONLOGON /RL HIGHEST /TR \"\\\"%1\\\" --minimized\"").arg(exePath)
            : QStringLiteral("/Delete /F /TN \"ClipStudioElevatedAutostart\"");

        const std::wstring argsW = args.toStdWString();
        SHELLEXECUTEINFOW sei{};
        sei.cbSize = sizeof(sei);
        sei.fMask = SEE_MASK_NOCLOSEPROCESS;
        sei.lpVerb = L"runas";
        sei.lpFile = L"schtasks.exe";
        sei.lpParameters = argsW.c_str();
        sei.nShow = SW_HIDE;

        if (!ShellExecuteExW(&sei)) {
            emit m_config->generalChanged();
            return false;
        }
        DWORD exitCode = 1;
        if (sei.hProcess) {
            WaitForSingleObject(sei.hProcess, 15000);
            GetExitCodeProcess(sei.hProcess, &exitCode);
            CloseHandle(sei.hProcess);
        }
        if (enabled && exitCode != 0) {
            emit m_config->generalChanged();
            return false;
        }
    }
#endif
    m_config->setValue(QStringLiteral("general"), QStringLiteral("runAsAdmin"), enabled);
    return true;
}

void AppCore::setAutoUpdate(bool enabled)
{
    if (!m_config) {
        return;
    }
    m_config->setValue(QStringLiteral("general"), QStringLiteral("autoUpdate"), enabled);
}

void AppCore::setConfirmBeforeDelete(bool enabled)
{
    if (!m_config) {
        return;
    }
    m_config->setValue(QStringLiteral("general"), QStringLiteral("confirmBeforeDelete"), enabled);
}

void AppCore::setReplayMode(const QString& mode)
{
    if (!m_config) {
        return;
    }
    const QString lower = mode.trimmed().toLower();
    const QString normalized = (lower == QStringLiteral("auto_game") || lower == QStringLiteral("always"))
        ? lower
        : QStringLiteral("manual");
    m_config->setValue(QStringLiteral("capture"), QStringLiteral("replayMode"), normalized);
    syncActiveCaptureConfig(false);
    applyReplayModePolicy();
    updateTrayMenuTexts();
    emit captureStateChanged();
    emit statusTextChanged();
    emit metricsChanged();
}

void AppCore::applyReplayModePolicy()
{
    if (!m_config || !m_captureBackend) {
        return;
    }

    const QString mode = m_config->replayMode();
    if (mode == QStringLiteral("always")) {
        if (m_replayModeTimer) {
            m_replayModeTimer->stop();
        }
        m_autoArmedByGame = false;
        m_autoGameMissTicks = 0;
        if (m_options.enableNativeSystemIntegration &&
            ((m_watchdog && m_watchdog->isRecovering()) || m_reconfigInFlight.load(std::memory_order_acquire))) {
            return;
        }
        if (m_captureBackend->isAvailable() && !m_captureBackend->isReplayArmed()) {
            const int sec = m_config->currentReplaySec();
            const int ramMb = m_config->replayMaxRamMb();
            if (m_captureBackend->armReplay(sec, ramMb)) {
                persistPipewireRestoreToken();
                updateTelemetryTimerState();
                logCaptureTelemetry("start");
                updateTrayMenuTexts();
                emit captureStateChanged();
                emit statusTextChanged();
                emit metricsChanged();
            }
        }
    } else if (mode == QStringLiteral("auto_game")) {
        m_autoGameMissTicks = 0;
        if (m_replayModeTimer) {
            m_replayModeTimer->start(std::max(50, m_options.replayModePollIntervalMs));
        }
        pollAutoGameReplay();
    } else {
        if (m_replayModeTimer) {
            m_replayModeTimer->stop();
        }
        m_autoArmedByGame = false;
        m_autoGameMissTicks = 0;
        if (!m_restoreReplayPending) {
            return;
        }
        if (m_options.enableNativeSystemIntegration &&
            ((m_watchdog && m_watchdog->isRecovering()) || m_reconfigInFlight.load(std::memory_order_acquire))) {
            return;
        }
        m_restoreReplayPending = false;
        if (m_captureBackend->isAvailable() && !m_captureBackend->isReplayArmed()) {
            const int sec = m_config->currentReplaySec();
            const int ramMb = m_config->replayMaxRamMb();
            const bool ok = m_captureBackend->armReplay(sec, ramMb);
            persistPipewireRestoreToken();
            if (m_logger) {
                m_logger->info("Restoring replay buffer from last session {} ({}s, {} MB RAM).",
                               ok ? "succeeded" : "failed", sec, ramMb);
            }
            if (ok) {
                updateTelemetryTimerState();
                logCaptureTelemetry("start");
                updateTrayMenuTexts();
                emit captureStateChanged();
                emit statusTextChanged();
                emit metricsChanged();
            }
        }
    }
}

void AppCore::retryDeferredReplayArm()
{
    if (!m_config || !m_captureBackend || m_shuttingDown) {
        return;
    }
    const QString mode = m_config->replayMode();
    if ((mode == QStringLiteral("manual") && m_restoreReplayPending) ||
        (mode == QStringLiteral("always") && !m_captureBackend->isReplayArmed())) {
        applyReplayModePolicy();
    }
}

void AppCore::pollAutoGameReplay()
{
    if (!m_config || !m_captureBackend || !m_captureBackend->isAvailable()) {
        return;
    }
    if (m_config->replayMode() != QStringLiteral("auto_game")) {
        if (m_replayModeTimer) {
            m_replayModeTimer->stop();
        }
        return;
    }

    if (m_gameSettingsTimer && m_gameSettingsTimer->isActive()) {
        followGameSettings();
    }
    const ActiveWindowInfo active = m_captureBackend->getActiveWindow();
    if (active.isLikelyGame) {
        m_autoGameMissTicks = 0;
        if (!m_captureBackend->isReplayArmed()) {
            if (m_captureBackend->armReplay(m_config->currentReplaySec(), m_config->replayMaxRamMb())) {
                persistPipewireRestoreToken();
                m_autoArmedByGame = true;
                updateTelemetryTimerState();
                if (m_logger) {
                    m_logger->info("Auto-game replay armed for '{}'.",
                                   active.processName.empty() ? active.title : active.processName);
                }
                logCaptureTelemetry("start");
                showOsdNotification(
                    tr("Anlık Tekrar açık"),
                    QString(),
                    QStringLiteral("replay"));
                updateTrayMenuTexts();
                emit captureStateChanged();
                emit statusTextChanged();
                emit metricsChanged();
            }
        }
        return;
    }

    if (m_autoArmedByGame && m_captureBackend->isReplayArmed() && !m_captureBackend->isRecording()) {
        ++m_autoGameMissTicks;
        const int threshold = std::max(1, m_options.autoGameDisarmTicks);
        if (m_autoGameMissTicks >= threshold) {
            logCaptureTelemetry("stop");
            m_captureBackend->disarmReplay();
            persistPipewireRestoreToken();
            m_autoArmedByGame = false;
            m_autoGameMissTicks = 0;
            updateTelemetryTimerState();
            if (m_logger) {
                m_logger->info("Auto-game replay disarmed after {} idle ticks (0 MB VRAM).", threshold);
            }
            showOsdNotification(
                tr("Anlık Tekrar kapalı"),
                QString(),
                QStringLiteral("replay_off"));
            updateTrayMenuTexts();
            emit captureStateChanged();
            emit statusTextChanged();
            emit metricsChanged();
        }
    }
}

void AppCore::setCaptureFps(int fps)
{
    if (!m_config) {
        return;
    }
    const int clamped = std::clamp(fps, 15, 240);
    if (m_config->captureFps() == clamped) {
        return;
    }
    m_config->setValue(QStringLiteral("capture"), QStringLiteral("fps"), clamped);
    syncActiveCaptureConfig(true);
    emit captureStateChanged();
}

void AppCore::setOutputResolution(const QString& resolution)
{
    if (!m_config) {
        return;
    }
    const QString lower = resolution.trimmed().toLower();
    const QString normalized = (lower == QStringLiteral("1080p") || lower == QStringLiteral("720p"))
        ? lower
        : QStringLiteral("native");
    if (m_config->outputResolution() == normalized) {
        return;
    }
    m_config->setValue(QStringLiteral("capture"), QStringLiteral("outputResolution"), normalized);
    syncActiveCaptureConfig(true);
    emit captureStateChanged();
}

void AppCore::setTargetClipSizeMb(int sizeMb)
{
    if (!m_config) {
        return;
    }
    const int normalized = (sizeMb == 10 || sizeMb == 20 || sizeMb == 50) ? sizeMb : 0;
    if (m_config->targetClipSizeMb() == normalized) {
        return;
    }
    m_config->setValue(QStringLiteral("capture"), QStringLiteral("targetClipSizeMb"), normalized);
    syncActiveCaptureConfig(true);
    emit captureStateChanged();
}

void AppCore::setHdrEnabled(bool enabled)
{
    if (!m_config || m_config->hdrEnabled() == enabled) {
        return;
    }
    m_config->setValue(QStringLiteral("capture"), QStringLiteral("hdrEnabled"), enabled);
    syncActiveCaptureConfig(true);
    emit captureStateChanged();
}

void AppCore::setOutputDirectory(const QString& directoryPath)
{
    if (!m_config || directoryPath.trimmed().isEmpty()) {
        return;
    }
    const QString cleanPath = QDir::cleanPath(directoryPath.trimmed());
    QDir().mkpath(cleanPath);
    m_config->setValue(QStringLiteral("storage"), QStringLiteral("outputDirectory"), cleanPath);
    syncActiveCaptureConfig(true);
    rescanLibrary();
    enforceStorageQuota();
}

void AppCore::browseOutputDirectory()
{
    if (!m_config) {
        return;
    }
    file_picker::open(this, m_mainWindow, {tr("Kayıt Klasörü Seç"), m_config->outputDirectory(), {}, {}},
                      [this](const QString& path) { setOutputDirectory(path); });
}

void AppCore::setQuotaEnabled(bool enabled)
{
    if (!m_config) {
        return;
    }
    m_config->setValue(QStringLiteral("storage"), QStringLiteral("quotaEnabled"), enabled);
    if (enabled) {
        enforceStorageQuota();
    }
}

void AppCore::setQuotaMaxGb(int maxGb)
{
    if (!m_config) {
        return;
    }
    const int clamped = std::clamp(maxGb, 0, 100);
    m_config->setValue(QStringLiteral("storage"), QStringLiteral("quotaMaxGb"), clamped);
    if (clamped > 0) {
        enforceStorageQuota();
    }
}

void AppCore::setOsdEnabled(bool enabled)
{
    if (!m_config) {
        return;
    }
    m_config->setValue(QStringLiteral("appearance"), QStringLiteral("osdEnabled"), enabled);
    if (!enabled) {
        dismissOsdNotification();
    }
}

void AppCore::setOsdPosition(const QString& position)
{
    if (!m_config) {
        return;
    }
    const QString lower = position.trimmed().toLower();
    const QString normalized = (lower == QStringLiteral("top_left") ||
                                lower == QStringLiteral("bottom_left") ||
                                lower == QStringLiteral("bottom_right"))
        ? lower
        : QStringLiteral("top_right");
    m_config->setValue(QStringLiteral("appearance"), QStringLiteral("osdPosition"), normalized);
}

void AppCore::setOsdDurationMs(int durationMs)
{
    if (!m_config) {
        return;
    }
    m_config->setValue(QStringLiteral("appearance"), QStringLiteral("osdDurationMs"), std::clamp(durationMs, 800, 10000));
}

void AppCore::setOsdSoundPath(const QString& filePath)
{
    if (!m_config) {
        return;
    }
    m_config->setValue(QStringLiteral("appearance"), QStringLiteral("osdSoundPath"), filePath.trimmed());
    setOsdSound(filePath.trimmed().isEmpty() ? QStringLiteral("off") : QStringLiteral("file"));
}

void AppCore::setOsdSound(const QString& sound)
{
    if (!m_config) {
        return;
    }
    if (sound == QStringLiteral("file") && m_config->osdSoundPath().isEmpty()) {
        browseOsdSoundFile();
        return;
    }
    m_config->setValue(QStringLiteral("appearance"), QStringLiteral("osdSound"), sound);
    playOsdSound();
}

void AppCore::setOsdOpacityPct(int opacityPct)
{
    if (!m_config) {
        return;
    }
    m_config->setValue(QStringLiteral("appearance"), QStringLiteral("osdOpacityPct"), std::clamp(opacityPct, 40, 100));
}

void AppCore::setOsdSize(const QString& sizePreset)
{
    if (!m_config) {
        return;
    }
    const QString lower = sizePreset.trimmed().toLower();
    const QString normalized = (lower == QStringLiteral("small") || lower == QStringLiteral("large"))
        ? lower
        : QStringLiteral("normal");
    m_config->setValue(QStringLiteral("appearance"), QStringLiteral("osdSize"), normalized);
}

void AppCore::setOsdProgressStyle(const QString& style)
{
    if (!m_config) {
        return;
    }
    m_config->setValue(QStringLiteral("appearance"), QStringLiteral("osdProgressStyle"), ConfigManager::normalizeOsdProgressStyle(style));
}

void AppCore::setHideDesktop(bool enabled)
{
    if (!m_config) {
        return;
    }
    m_config->setValue(QStringLiteral("capture"), QStringLiteral("hideDesktop"), enabled);
    updateHiddenDesktop();
}

void AppCore::setOsdOnScreenshot(bool enabled)
{
    if (!m_config) {
        return;
    }
    m_config->setValue(QStringLiteral("appearance"), QStringLiteral("osdOnScreenshot"), enabled);
}

void AppCore::setOsdBlur(const QString& level)
{
    if (!m_config) {
        return;
    }
    m_config->setValue(QStringLiteral("appearance"), QStringLiteral("osdBlur"), ConfigManager::normalizeOsdBlur(level));
}

void AppCore::setOsdGlassEffect(bool enabled)
{
    if (!m_config) {
        return;
    }
    m_config->setValue(QStringLiteral("appearance"), QStringLiteral("osdGlassEffect"), enabled);
}

void AppCore::browseOsdSoundFile()
{
    if (!m_config) {
        return;
    }
    file_picker::open(this, m_mainWindow,
                      {tr("Bildirim Sesi Seç (.wav)"), m_config->osdSoundPath(), tr("Ses dosyaları"), QStringLiteral("*.wav")},
                      [this](const QString& path) { setOsdSoundPath(path); });
}

void AppCore::testOsdNotification()
{
    ++m_osdShowcaseGeneration;
    const int sec = m_config ? m_config->currentReplaySec() : 60;
    showOsdNotification(
        tr("Anlık Tekrar açık"),
        tr("Son %1 sn").arg(sec),
        QStringLiteral("replay"));
}

void AppCore::testOsdShowcase()
{
    struct Sample {
        QString title;
        QString detail;
        QString kind;
    };
    const QList<Sample> samples{
        {tr("Klip kaydedildi"), tr("Son %1 sn").arg(60) + QStringLiteral(" · Valorant.mp4"), QStringLiteral("clip")},
        {tr("Ekran görüntüsü kaydedildi"), QStringLiteral("2560×1440 · PNG"), QStringLiteral("screenshot")},
        {tr("Kayıt başladı"), QStringLiteral("NVENC HEVC · 60 FPS"), QStringLiteral("record")},
        {tr("Yer imi eklendi"), QString(), QStringLiteral("bookmark")},
        {tr("Dışa aktarma tamamlandı"), QString(), QStringLiteral("success")},
        {tr("Disk alanı azalıyor"), tr("%1 GB boş alan kaldı").arg(12), QStringLiteral("warning")},
        {tr("Dışa aktarma hatası"), tr("Kodlayıcı başlatılamadı"), QStringLiteral("error")},
        {tr("Anlık Tekrar kapalı"), QString(), QStringLiteral("replay_off")},
    };

    const quint64 generation = ++m_osdShowcaseGeneration;
    constexpr int kStepMs = 1700;
    for (int i = 0; i < samples.size(); ++i) {
        const Sample sample = samples.at(i);
        QTimer::singleShot(i * kStepMs, this, [this, generation, sample]() {
            if (generation != m_osdShowcaseGeneration) {
                return;
            }
            showOsdNotification(sample.title, sample.detail, sample.kind);
        });
    }
}

void AppCore::setExportUseGpuFast(bool useGpuFast)
{
    if (!m_config) {
        return;
    }
    m_config->setValue(QStringLiteral("general"), QStringLiteral("exportUseGpuFast"), useGpuFast);
}

void AppCore::setStartPage(const QString& page)
{
    if (m_config) {
        m_config->setValue(QStringLiteral("general"), QStringLiteral("startPage"), page);
    }
}

QList<qreal> AppCore::takeAudioLevels() const
{
    const std::array<float, 4> peaks = audio_levels::takePeaks();
    QList<qreal> levels;
    for (const float peak : peaks) {
        // -60 dB to 0 dB spread evenly, close to how loudness is heard.
        levels.append(peak > 0.001f ? std::clamp(1.0 + std::log10(static_cast<double>(peak)) / 3.0, 0.0, 1.0) : 0.0);
    }
    return levels;
}

void AppCore::stopAudioLevels() const
{
    audio_levels::stop();
}

void AppCore::setLibraryCardSize(int size)
{
    if (m_config) {
        m_config->setValue(QStringLiteral("general"), QStringLiteral("libraryCardSize"), size);
    }
}

bool AppCore::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_mainWindow && !hotkeyCaptureActive()) {
        if (event->type() == QEvent::MouseButtonPress) {
            const auto* me = static_cast<const QMouseEvent*>(event);
            if (me->button() == Qt::BackButton) {
                emit navigateBackRequested();
                return true;
            }
            if (me->button() == Qt::ForwardButton) {
                emit navigateForwardRequested();
                return true;
            }
        } else if (event->type() == QEvent::MouseButtonRelease) {
            const auto* me = static_cast<const QMouseEvent*>(event);
            if (me->button() == Qt::BackButton || me->button() == Qt::ForwardButton) {
                return true;
            }
        } else if (event->type() == QEvent::KeyRelease) {
            const auto* ke = static_cast<const QKeyEvent*>(event);
            if (ke->key() == Qt::Key_Space && !ke->isAutoRepeat()) {
                emit spaceReleased();
            }
        } else if (event->type() == QEvent::FocusOut) {
            emit spaceReleased();
        } else if (event->type() == QEvent::KeyPress) {
            const auto* ke = static_cast<const QKeyEvent*>(event);
            if (ke->key() == Qt::Key_Back) {
                emit navigateBackRequested();
                return true;
            }
            if (ke->key() == Qt::Key_Forward) {
                emit navigateForwardRequested();
                return true;
            }
        }
    }
    return QObject::eventFilter(watched, event);
}

bool AppCore::updateHotkey(int action, const QString& sequence)
{
    if (!m_hotkeyManager || action < 0 || action >= HotkeyManager::kActionCount) {
        return false;
    }
    return m_hotkeyManager->setBinding(static_cast<HotkeyManager::HotkeyAction>(action), sequence);
}

void AppCore::beginHotkeyCapture(int action)
{
    if (!m_hotkeyManager || action < 0 || action >= HotkeyManager::kActionCount) {
        return;
    }
    m_hotkeyManager->beginCapture(static_cast<HotkeyManager::HotkeyAction>(action));
}

void AppCore::cancelHotkeyCapture()
{
    if (m_hotkeyManager) {
        m_hotkeyManager->cancelCapture();
    }
}

void AppCore::clearHotkey(int action)
{
    if (m_hotkeyManager && action >= 0 && action < HotkeyManager::kActionCount) {
        m_hotkeyManager->clearBinding(static_cast<HotkeyManager::HotkeyAction>(action));
    }
}

void AppCore::followLongReplayShortcut()
{
    const bool wanted = m_hotkeyManager->binding(HotkeyManager::HotkeyAction::SaveLongReplay).valid;
    if (wanted == m_longReplayShortcut) {
        return;
    }
    // The longer buffer is only kept in memory while something can save it.
    m_longReplayShortcut = wanted;
    syncActiveCaptureConfig(true);
    updateTrayMenuTexts();
}

void AppCore::rememberWindowPlacement()
{
    if (!m_config || !m_mainWindow || m_mainWindow->width() <= 0 || m_mainWindow->height() <= 0 ||
        (m_mainWindow->windowStates() & (Qt::WindowMinimized | Qt::WindowFullScreen))) {
        return;
    }
    const bool maximized = m_mainWindow->windowStates() & Qt::WindowMaximized;
    if (!maximized) {
        m_config->setWindowSize(m_mainWindow->width(), m_mainWindow->height());
    }
    m_config->setWindowPlacement(m_mainWindow->position(), maximized);
}

QVariantMap AppCore::startPlacement() const
{
    const QScreen* primary = QGuiApplication::primaryScreen();
    if (!m_config || !primary) {
        return {};
    }
    const QSize size(m_config->windowWidth(), m_config->windowHeight());
    if (const auto saved = m_config->windowPosition()) {
        // The title bar has to be within reach, a monitor can be gone since the last time.
        const QRect titleBar(*saved, QSize(size.width(), 40));
        for (const QScreen* screen : QGuiApplication::screens()) {
            const QRect visible = screen->availableGeometry().intersected(titleBar);
            if (visible.width() >= 160 && visible.height() >= 30) {
                return {{QStringLiteral("x"), saved->x()}, {QStringLiteral("y"), saved->y()}};
            }
        }
    }
    const QRect area = primary->availableGeometry();
    return {{QStringLiteral("x"), area.x() + std::max(0, (area.width() - size.width()) / 2)},
            {QStringLiteral("y"), area.y() + std::max(0, (area.height() - size.height()) / 2)}};
}

bool AppCore::openSystemShortcutConfig()
{
    return m_hotkeyManager && m_hotkeyManager->openSystemShortcutConfig();
}

void AppCore::openWindow()
{
    if (!m_initialized) {
        initialize();
    }

    if (m_delayedTrayTrimTimer) {
        m_delayedTrayTrimTimer->stop();
    }
    if (m_trayMaintenanceTimer) {
        m_trayMaintenanceTimer->stop();
    }

    if (m_teardownPending) {
        m_reopenAfterTeardown = true;
        return;
    }

    if (m_engine && m_mainWindow) {
        if (m_mainWindow->windowStates() & Qt::WindowMinimized) {
            m_mainWindow->setWindowStates(m_mainWindow->windowStates() & ~Qt::WindowMinimized);
        }
        m_mainWindow->show();
        m_mainWindow->raise();
        m_mainWindow->requestActivate();
        refreshSystemMetrics();
        if (m_metricsTimer && !m_metricsTimer->isActive()) {
            m_metricsTimer->start();
        }
        if (m_uiGcTimer && !m_uiGcTimer->isActive()) {
            m_uiGcTimer->start();
        }
        return;
    }

    refreshSystemMetrics();
    refreshMonitors();

    auto engine = std::make_unique<QQmlApplicationEngine>();
    QJSEngine::setObjectOwnership(this, QJSEngine::CppOwnership);
    if (m_config) {
        QJSEngine::setObjectOwnership(m_config.get(), QJSEngine::CppOwnership);
        engine->rootContext()->setContextProperty(QStringLiteral("configManager"), m_config.get());
    }
    if (m_libraryModel) {
        QJSEngine::setObjectOwnership(m_libraryModel.get(), QJSEngine::CppOwnership);
        engine->rootContext()->setContextProperty(QStringLiteral("libraryModel"), m_libraryModel.get());
    }
    if (m_editorController) {
        QJSEngine::setObjectOwnership(m_editorController.get(), QJSEngine::CppOwnership);
        engine->rootContext()->setContextProperty(QStringLiteral("editorController"), m_editorController.get());
    }
    if (m_exportQueue) {
        QJSEngine::setObjectOwnership(m_exportQueue.get(), QJSEngine::CppOwnership);
        engine->rootContext()->setContextProperty(QStringLiteral("exportQueue"), m_exportQueue.get());
    }
    if (m_updater) {
        QJSEngine::setObjectOwnership(m_updater.get(), QJSEngine::CppOwnership);
        engine->rootContext()->setContextProperty(QStringLiteral("updater"), m_updater.get());
    }
    if (m_clipModel && m_shotModel && m_clipMedia) {
        QJSEngine::setObjectOwnership(m_clipModel.get(), QJSEngine::CppOwnership);
        QJSEngine::setObjectOwnership(m_shotModel.get(), QJSEngine::CppOwnership);
        QJSEngine::setObjectOwnership(m_clipMedia.get(), QJSEngine::CppOwnership);
        engine->rootContext()->setContextProperty(QStringLiteral("clipModel"), m_clipModel.get());
        engine->rootContext()->setContextProperty(QStringLiteral("shotModel"), m_shotModel.get());
        engine->rootContext()->setContextProperty(QStringLiteral("clipMedia"), m_clipMedia.get());
    }
    engine->rootContext()->setContextProperty(QStringLiteral("appCore"), this);
    engine->addImageProvider(QStringLiteral("backdrop"), new BackdropProvider);

    engine->setInitialProperties(startPlacement());
    engine->loadFromModule(QStringLiteral("Fragman.UI"), QStringLiteral("Main"));

    QQuickWindow* rootWindow = nullptr;
    for (QObject* rootObj : engine->rootObjects()) {
        if (auto* win = qobject_cast<QQuickWindow*>(rootObj)) {
            rootWindow = win;
            break;
        }
    }

    if (!rootWindow) {
        if (m_logger) {
            m_logger->error("Failed to load Fragman.UI/Main QML module.");
        }
        engine.reset();
        return;
    }

    rootWindow->setPersistentGraphics(false);
    rootWindow->setPersistentSceneGraph(false);
    rootWindow->setIcon(m_appIcon);

    m_windowChrome = std::make_unique<Win32WindowChrome>();
    if (m_windowChrome->attach(rootWindow) && m_logger) {
        m_logger->info("Win32 frameless DWM chrome attached (rounded corners + native snap).");
    }

    m_engine = std::move(engine);
    m_mainWindow = rootWindow;
    m_wasFullscreen = false;
    rootWindow->installEventFilter(this);
    ++m_engineGeneration;

    if (m_config && m_config->windowMaximized()) {
        m_mainWindow->showMaximized();
    }
    m_mainWindow->raise();
    m_mainWindow->requestActivate();

    if (m_metricsTimer) {
        m_metricsTimer->start();
    }
    if (m_uiGcTimer) {
        m_uiGcTimer->start();
    }

    connect(rootWindow, &QWindow::visibilityChanged, this, [this](QWindow::Visibility vis) {
        if (m_shuttingDown) {
            return;
        }
        const bool nowFullscreen = (vis == QWindow::FullScreen);
        if (m_windowChrome && nowFullscreen != m_wasFullscreen) {
            m_wasFullscreen = nowFullscreen;
            m_windowChrome->syncWindowState(nowFullscreen);
        } else {
            m_wasFullscreen = nowFullscreen;
        }
        if (vis == QWindow::Minimized) {
            if (m_metricsTimer) {
                m_metricsTimer->stop();
            }
            if (m_uiGcTimer) {
                m_uiGcTimer->stop();
            }
            if (m_mainWindow) {
                m_mainWindow->releaseResources();
            }
            if (m_engine) {
                m_engine->trimComponentCache();
                m_engine->collectGarbage();
            }
            QPixmapCache::clear();
            if (m_database && m_database->isOpen()) {
                m_database->shrinkMemory(true);
            }
            trimProcessMemory(false);
        } else if (vis == QWindow::Hidden) {
            if (m_metricsTimer) {
                m_metricsTimer->stop();
            }
            if (m_uiGcTimer) {
                m_uiGcTimer->stop();
            }
        } else {
            refreshSystemMetrics();
            if (m_metricsTimer && !m_metricsTimer->isActive()) {
                m_metricsTimer->start();
            }
            if (m_uiGcTimer && !m_uiGcTimer->isActive()) {
                m_uiGcTimer->start();
            }
        }
    });

    if (m_uiTrimDebounceTimer) {
        m_uiTrimDebounceTimer->start(1500);
    }

    updateTrayMenuTexts();
    emit engineGenerationChanged();
    emit windowStateChanged();

    if (m_logger) {
        m_logger->info("QQmlApplicationEngine created (generation={}).", m_engineGeneration);
    }
}

void AppCore::requestUiMemoryTrim()
{
    if (m_shuttingDown || !m_engine || !m_uiTrimDebounceTimer) {
        return;
    }
    m_uiTrimDebounceTimer->start(150);
}

void AppCore::trimOpenUiMemory()
{
    if (m_shuttingDown || !m_engine) {
        return;
    }
    m_engine->trimComponentCache();
    m_engine->collectGarbage();
    QPixmapCache::clear();
    if (m_database && m_database->isOpen()) {
        m_database->shrinkMemory(false);
    }
#ifdef _WIN32
    _heapmin();
    if (HANDLE h = GetProcessHeap()) {
        HeapCompact(h, 0);
    }
    if (!(m_editorController && m_editorController->hasMedia())) {
        EmptyWorkingSet(GetCurrentProcess());
    }
#elif defined(__linux__) && defined(__GLIBC__)
    malloc_trim(0);
#endif
    refreshSystemMetrics();
}

void AppCore::trimProcessMemory(bool compactHeaps)
{
    QPixmapCache::clear();
    if (m_database && m_database->isOpen()) {
        m_database->shrinkMemory(true);
    }
#ifdef _WIN32
    if (compactHeaps) {
        _heapmin();
        if (HANDLE h = GetProcessHeap()) {
            HeapCompact(h, 0);
        }
    }
    EmptyWorkingSet(GetCurrentProcess());
#elif defined(__linux__) && defined(__GLIBC__)
    if (compactHeaps) {
        malloc_trim(0);
    }
#else
    Q_UNUSED(compactHeaps);
#endif
}

void AppCore::requestUiTeardown()
{
    if (!m_engine || m_teardownPending) {
        return;
    }

    m_teardownPending = true;
    QTimer::singleShot(0, this, &AppCore::destroyUiEngine);
}

void AppCore::destroyUiEngine()
{
    m_teardownPending = false;
    cancelHotkeyCapture();
    if (m_metricsTimer) {
        m_metricsTimer->stop();
    }
    if (m_uiGcTimer) {
        m_uiGcTimer->stop();
    }
    if (m_uiTrimDebounceTimer) {
        m_uiTrimDebounceTimer->stop();
    }
    if (m_editorController) {
        m_editorController->closeMedia();
    }
    if (!m_engine) {
        if (m_reopenAfterTeardown) {
            m_reopenAfterTeardown = false;
            openWindow();
        }
        return;
    }

    if (m_windowChrome) {
        m_windowChrome->detach();
        m_windowChrome.reset();
    }

    std::unique_ptr<QQmlApplicationEngine> engine = std::move(m_engine);
    if (m_mainWindow) {
        if (m_mainWindow->isVisible()) {
            rememberWindowPlacement();
        }
        m_mainWindow->removeEventFilter(this);
    }
    m_mainWindow.clear();
    m_wasFullscreen = false;

    const QList<QObject*> roots = engine->rootObjects();
    for (QObject* obj : roots) {
        if (auto* win = qobject_cast<QQuickWindow*>(obj)) {
            win->close();
            win->releaseResources();
        }
    }

    engine->clearComponentCache();
    engine->collectGarbage();
    engine.reset();

    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

    trimProcessMemory(true);
    if (!m_shuttingDown && !m_reopenAfterTeardown) {
        if (m_delayedTrayTrimTimer) {
            m_delayedTrayTrimTimer->start(1500);
        }
        if (m_trayMaintenanceTimer) {
            m_trayMaintenanceTimer->start(30000);
        }
    }

    ++m_teardownCount;
    updateTrayMenuTexts();
    emit teardownCountChanged();
    emit windowStateChanged();

    if (m_logger) {
        m_logger->info("QQmlApplicationEngine destroyed completely (generation={}, teardowns={}).",
                       m_engineGeneration,
                       m_teardownCount);
        m_logger->flush();
    }

    if (m_reopenAfterTeardown) {
        m_reopenAfterTeardown = false;
        openWindow();
    }
}

void AppCore::applyTranslator(const QString& locale)
{
    if (m_translator) {
        QCoreApplication::removeTranslator(m_translator.get());
        m_translator.reset();
    }
    if (m_qtTranslator) {
        QCoreApplication::removeTranslator(m_qtTranslator.get());
        m_qtTranslator.reset();
    }

    if (locale == QStringLiteral("tr_TR")) {
        auto qtTranslator = std::make_unique<QTranslator>();
        const QString qtDir = QCoreApplication::applicationDirPath() + QStringLiteral("/translations");
        if (qtTranslator->load(QStringLiteral("qt_tr"), qtDir)) {
            QCoreApplication::installTranslator(qtTranslator.get());
            m_qtTranslator = std::move(qtTranslator);
        }
        return;
    }

    auto translator = std::make_unique<QTranslator>();
    const QString resourcePath = QStringLiteral(":/i18n/%1.qm").arg(locale);
    if (translator->load(resourcePath)) {
        QCoreApplication::installTranslator(translator.get());
        m_translator = std::move(translator);
    } else if (m_logger) {
        m_logger->warn("Failed to load translation resource '{}'.", resourcePath.toStdString());
    }
}

void AppCore::setLanguage(const QString& locale)
{
    const QString normalized = (locale == QStringLiteral("tr_TR"))
        ? QStringLiteral("tr_TR")
        : QStringLiteral("en_US");

    if (m_currentLanguage == normalized && (normalized == QStringLiteral("tr_TR") || m_translator != nullptr)) {
        return;
    }

    m_currentLanguage = normalized;
    applyTranslator(m_currentLanguage);
    media_text::setLanguage(m_currentLanguage);
    for (LibraryModel* model : {m_libraryModel.get(), m_clipModel.get(), m_shotModel.get()}) {
        if (model) {
            model->refreshTexts();
        }
    }
    if (m_editorController) {
        m_editorController->refreshCurrent();
    }

    if (m_config) {
        m_config->setValue(QStringLiteral("general"), QStringLiteral("language"), m_currentLanguage);
    }

    if (m_engine) {
        m_engine->retranslate();
    }

    updateTrayMenuTexts();
    emit languageChanged();
    emit hotkeysChanged();
    emit statusTextChanged();
    emit metricsChanged();
    emit captureStateChanged();

    if (m_logger) {
        m_logger->info("Active UI language switched to '{}'.", m_currentLanguage.toStdString());
    }
}

void AppCore::openConfigDirectory() const
{
    if (!m_config) {
        return;
    }
    const QFileInfo info(m_config->configFilePath());
    QDesktopServices::openUrl(QUrl::fromLocalFile(info.absolutePath()));
}

void AppCore::openLogDirectory() const
{
    const QFileInfo info(m_logFilePath);
    QDesktopServices::openUrl(QUrl::fromLocalFile(info.absolutePath()));
}

void AppCore::openOutputDirectory() const
{
    if (!m_config) {
        return;
    }
    const QString outDir = m_config->outputDirectory();
    QDir().mkpath(outDir);
    QDesktopServices::openUrl(QUrl::fromLocalFile(outDir));
}

void AppCore::restartToUpdate()
{
    if (recordingActive() || (m_exportQueue && m_exportQueue->isBusy())) {
        showOsdNotification(tr("Güncelleme bekliyor"), tr("Önce kaydı veya dışa aktarmayı bitir."), QStringLiteral("info"));
        return;
    }
    m_restartRequested = true;
    QTimer::singleShot(0, this, &AppCore::quitApplication);
}

void AppCore::quitApplication()
{
    m_shuttingDown = true;
    if (m_engine) {
        destroyUiEngine();
    }
    shutdownSubsystems();
    if (m_config) {
        m_config->save();
    }
    if (m_logger) {
        m_logger->info("Application exit requested.");
        m_logger->flush();
    }
    QCoreApplication::quit();
}

}
