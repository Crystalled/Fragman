#include "core/AppCore.h"
#include "capture/ICaptureBackend.h"
#include "capture/ScreenshotService.h"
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
#include "core/ProblemReport.h"
#include "core/Updater.h"
#include "core/WindowKeys.h"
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

#include <QApplication>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QProcess>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QLocale>
#include <QFile>
#include <QRegularExpression>
#include <QSysInfo>
#include <QFontDatabase>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QMenu>
#include <QPixmapCache>
#include <QQmlApplicationEngine>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QSystemTrayIcon>
#include <QThread>
#include <QTimer>
#include <QTranslator>
#include <QUrl>
#include <QtQml/qqmlextensionplugin.h>

#include <spdlog/sinks/rotating_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>
#include <sqlite3.h>
#include <atomic>
#include <utility>

#ifdef Q_OS_UNIX
#include <unistd.h>
#endif
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <psapi.h>
#endif

Q_IMPORT_QML_PLUGIN(Fragman_UIPlugin)

static void initBundledTranslationsResource()
{
#ifdef FRAGMAN_HAS_I18N_RESOURCES
    Q_INIT_RESOURCE(fragman_i18n);
#endif
}

namespace {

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

std::atomic<fragman::AppCore*> g_activeLogTarget{nullptr};
std::atomic<spdlog::logger*> g_activeSpdLogger{nullptr};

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
    m_shotEngine.reset();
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

    m_formerLockFile.reset();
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
    m_scanCancel = true;
    if (m_scanThread.joinable()) {
        m_scanThread.join();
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
    m_audioRefreshPool.waitForDone();

    const bool workerEnded = stopCaptureReconfigWorker();
    const bool recoveryEnded = !m_watchdog || m_watchdog->stop();
    if (!workerEnded || !recoveryEnded) {
        // Still uses what would be destroyed from here on. Everything of the user is saved by now.
        if (m_config) {
            m_config->save();
        }
        if (m_logger) {
            m_logger->error("The graphics driver does not answer, ending without cleaning up.");
            m_logger->flush();
        }
        std::_Exit(0);
    }
    if (m_watchdog) {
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

namespace {

// Where only this user can write. The shared temporary folder is what is left without a session.
QString instancePath(const QString& key)
{
#ifdef Q_OS_UNIX
    const QString folder = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    const QFileInfo info(folder);
    if (!folder.isEmpty() && info.isDir() && info.ownerId() == ::getuid()) {
        return QDir(folder).filePath(key);
    }
    return QDir(QDir::tempPath()).filePath(key + QLatin1Char('_') + QString::number(::getuid()));
#else
    return key;
#endif
}

QString lockPathFor(const QString& key)
{
#ifdef Q_OS_UNIX
    return instancePath(key) + QStringLiteral(".lock");
#else
    return QDir(QDir::tempPath()).filePath(key + QStringLiteral(".lock"));
#endif
}

}

bool AppCore::acquireSingleInstanceLock()
{
    const auto alreadyRuns = [this] {
        notifyExistingInstance(m_options.instanceKey, "SHOW " + m_options.activationToken);
        return false;
    };
#ifdef Q_OS_UNIX
    // Versions up to 0.2.3 look here.
    const QString formerPath = QDir(QDir::tempPath()).filePath(m_options.instanceKey + QStringLiteral(".lock"));
    if (const QFileInfo former(formerPath); !former.exists() || former.ownerId() == ::getuid()) {
        m_formerLockFile = std::make_unique<QLockFile>(formerPath);
        m_formerLockFile->setStaleLockTime(0);
        if (!m_formerLockFile->tryLock(0)) {
            const bool taken = m_formerLockFile->error() == QLockFile::LockFailedError;
            m_formerLockFile.reset();
            if (taken) {
                return alreadyRuns();
            }
        }
    }
#endif
    m_lockFile = std::make_unique<QLockFile>(lockPathFor(m_options.instanceKey));
    m_lockFile->setStaleLockTime(0);

    if (!m_lockFile->tryLock(0)) {
        m_lockFile.reset();
        m_formerLockFile.reset();
        return alreadyRuns();
    }

    const QString socketPath = instancePath(m_options.instanceKey);
    QLocalServer::removeServer(socketPath);
    m_ipcServer = std::make_unique<QLocalServer>(this);
    m_ipcServer->setSocketOptions(QLocalServer::UserAccessOption);
    connect(m_ipcServer.get(), &QLocalServer::newConnection, this, &AppCore::handleIpcConnection);

    if (!m_ipcServer->listen(socketPath)) {
        qWarning("AppCore: failed to listen on single-instance IPC socket '%s' (%s).",
                 qUtf8Printable(socketPath),
                 qUtf8Printable(m_ipcServer->errorString()));
    }

    return true;
}

bool AppCore::requestAction(const QString& name)
{
    for (int i = 0; i < HotkeyManager::kActionCount; ++i) {
        if (HotkeyManager::configKeyForAction(static_cast<HotkeyManager::HotkeyAction>(i)) == name) {
            return notifyExistingInstance(Options{}.instanceKey, "DO " + name.toUtf8());
        }
    }
    return false;
}

bool AppCore::notifyExistingInstance(const QString& instanceKey, const QByteArray& message)
{
    QLocalSocket socket;
    socket.connectToServer(instancePath(instanceKey));
    bool connected = socket.waitForConnected(kIpcConnectTimeoutMs);
#ifdef Q_OS_UNIX
    const QString former = QDir(QDir::tempPath()).filePath(instanceKey);
    if (!connected && QFileInfo(former).ownerId() == ::getuid()) {
        socket.connectToServer(former);
        connected = socket.waitForConnected(kIpcConnectTimeoutMs);
    }
#endif
    if (!connected) {
        qWarning("AppCore: notifyExistingInstance connectToServer('%s') failed: %s",
                 qUtf8Printable(instanceKey),
                 qUtf8Printable(socket.errorString()));
        return false;
    }

    const qint64 written = socket.write(message + '\n');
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
            if (data.startsWith("DO ")) {
                *handled = true;
                const QString name = QString::fromUtf8(data.mid(3)).trimmed();
                client->disconnectFromServer();
                for (int i = 0; m_hotkeyManager && i < HotkeyManager::kActionCount; ++i) {
                    const auto action = static_cast<HotkeyManager::HotkeyAction>(i);
                    if (HotkeyManager::configKeyForAction(action) == name) {
                        m_hotkeyManager->triggerAction(action);
                    }
                }
                return;
            }
            if (data.contains("SHOW")) {
                *handled = true;
                if (m_logger) {
                    m_logger->info("Received single-instance SHOW wakeup over local IPC.");
                }
#ifdef __linux__
                // Wayland raises the window only with the token given to the second launch.
                const QByteArray token = data.mid(data.indexOf("SHOW") + 4).trimmed();
                if (!token.isEmpty()) {
                    qputenv("XDG_ACTIVATION_TOKEN", token);
                }
#endif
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

    m_windowKeys = std::make_unique<WindowKeys>(m_config.get());

    if (m_config->isNew() && m_options.enableNativeSystemIntegration) {
        const QStringList languages = QLocale::system().uiLanguages();
        if (!languages.isEmpty() && languages.first().startsWith(QStringLiteral("tr"))) {
            m_config->setValue(QStringLiteral("general"), QStringLiteral("language"), QStringLiteral("tr_TR"));
        }
#ifdef _WIN32
        // Games are only recognized reliably here.
        m_config->setValue(QStringLiteral("capture"), QStringLiteral("replayMode"), QStringLiteral("auto_game"));
#endif
    }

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
        persistPipewireRestoreToken();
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
    m_gameConfig = m_config->toCaptureConfig();
    connect(m_config.get(), &ConfigManager::gameSettingsChanged, this, [this]() {
        updateGameSettingsTimer();
        applyGameSettings();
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
    emit hotkeysChanged();
    emit metricsChanged();
    return true;
}

void AppCore::refreshSystemMetrics()
{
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

    if (nextDrive != m_captureDriveFreeText) {
        m_captureDriveFreeText = nextDrive;
        emit metricsChanged();
    }
    updateGameActive();
}

void AppCore::setupLogger()
{
    const QFileInfo logInfo(m_logFilePath);
    QDir().mkpath(logInfo.absolutePath());

    // Window titles and paths are nobody else's business.
    static constexpr auto kOwnerOnly = QFile::ReadOwner | QFile::WriteOwner;
    const QString names = logInfo.completeBaseName() + QStringLiteral("*.") + logInfo.suffix();
    for (const QFileInfo& old : logInfo.dir().entryInfoList({names}, QDir::Files)) {
        QFile::setPermissions(old.filePath(), kOwnerOnly);
    }
    spdlog::file_event_handlers events;
    events.after_open = [path = m_logFilePath](const spdlog::filename_t&, std::FILE*) {
        QFile::setPermissions(path, kOwnerOnly);
    };

    try {
        auto fileSink = std::make_shared<spdlog::sinks::rotating_file_sink_mt>(
            m_logFilePath.toLocal8Bit().toStdString(), kMaxLogBytes, kMaxLogFiles, false, events);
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
int AppCore::engineGeneration() const { return m_engineGeneration; }
int AppCore::teardownCount() const { return m_teardownCount; }
QString AppCore::sqliteVersion() const { return m_sqliteVersion; }
QString AppCore::captureDriveFreeText() const { return m_captureDriveFreeText; }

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

QString AppCore::systemSummary() const
{
    QStringList parts{QSysInfo::prettyProductName()};
#ifdef __linux__
    parts << qEnvironmentVariable("XDG_CURRENT_DESKTOP") << qEnvironmentVariable("XDG_SESSION_TYPE");
#endif
    parts << m_detectedGpuName << m_detectedCpuName;
    if (m_config) {
        parts << m_config->encoderPreference() + QLatin1Char('/') + m_config->videoCodec() << m_config->captureMethod()
              << (m_config->hdrEnabled() ? QStringLiteral("HDR on") : QStringLiteral("HDR off"));
    }
    parts.removeAll(QString());
    return parts.join(QStringLiteral(", "));
}

QString AppCore::recentLog() const
{
    if (m_logger) {
        m_logger->flush();
    }
    constexpr qint64 kTailBytes = 24 * 1024;
    QFile file(m_logFilePath);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    const bool cut = file.size() > kTailBytes && file.seek(file.size() - kTailBytes);
    QByteArray tail = file.readAll();
    if (cut) {
        tail.remove(0, tail.indexOf('\n') + 1);
    }
    return problem_report::withoutPersonal(
        QString::fromUtf8(tail).remove(QLatin1Char('\r')), QDir::homePath(), QFileInfo(QDir::homePath()).fileName());
}

QString AppCore::problemReport(const QString& what) const
{
    return QStringList{QStringLiteral("Fragman ") + QCoreApplication::applicationVersion(), systemSummary(), what, recentLog()}
        .filter(QRegularExpression(QStringLiteral("."))).join(QStringLiteral("\n\n"));
}

void AppCore::openProblemReport(const QString& what) const
{
    QDesktopServices::openUrl(
        problem_report::issueUrl(what, QCoreApplication::applicationVersion(), systemSummary(), recentLog()));
}

QString AppCore::reportMailAddress() const { return QString::fromLatin1(problem_report::kMailAddress); }

bool AppCore::mailProblemReport(const QString& what) const
{
    const QUrl url = problem_report::mailUrl(
        reportMailAddress(), what, QCoreApplication::applicationVersion(), systemSummary(), recentLog());
#ifdef Q_OS_LINUX
    // Qt starts xdg-email, which encodes the text a second time and never says that there is no mail program.
    const QString opener = QStandardPaths::findExecutable(QStringLiteral("xdg-open"));
    if (!opener.isEmpty()) {
        QProcess handler;
        handler.setProcessEnvironment(Thumbnailer::childEnvironment(opener));
        handler.start(QStringLiteral("xdg-mime"), {QStringLiteral("query"), QStringLiteral("default"), QStringLiteral("x-scheme-handler/mailto")});
        if (handler.waitForFinished(3000) && handler.exitCode() == 0 && handler.readAllStandardOutput().trimmed().isEmpty()) {
            return false;
        }
        QProcess mail;
        mail.setProgram(opener);
        mail.setArguments({QString::fromLatin1(url.toEncoded())});
        mail.setProcessEnvironment(Thumbnailer::childEnvironment(opener));
        return mail.startDetached();
    }
#endif
    return QDesktopServices::openUrl(url);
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
    if (m_screenshotService && m_screenshotService->busy()) {
        // It runs its own event loop, which has to end before the service can go.
        m_screenshotService->cancel();
        QTimer::singleShot(30, this, &AppCore::quitApplication);
        return;
    }
    m_shuttingDown = true;
    m_shotEngine.reset();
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
