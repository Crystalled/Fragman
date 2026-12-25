#pragma once

#include "capture/ICaptureBackend.h"

#include <QFont>
#include <QIcon>
#include <QElapsedTimer>
#include <QSet>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVariantList>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

class QAction;
class QLocalServer;
class QLockFile;
class QLabel;
class QMenu;
class QQmlApplicationEngine;
class QQuickWindow;
class QSystemTrayIcon;
class QTimer;
class QTranslator;

namespace spdlog {
class logger;
}

namespace fragman {

class ClipMedia;
class ConfigManager;
class Database;
class ExportQueue;
class HotkeyManager;
class ICaptureBackend;
class LibraryModel;
class MediaEditorController;
class NativeOsdOverlay;
class ScreenshotService;
class Thumbnailer;
class Updater;
class Watchdog;
class Win32WindowChrome;

class AppCore : public QObject {
    Q_OBJECT

    Q_PROPERTY(bool windowOpen READ isWindowOpen NOTIFY windowStateChanged)
    Q_PROPERTY(int engineGeneration READ engineGeneration NOTIFY engineGenerationChanged)
    Q_PROPERTY(int teardownCount READ teardownCount NOTIFY teardownCountChanged)
    Q_PROPERTY(bool trayAvailable READ trayAvailable NOTIFY trayStateChanged)
    Q_PROPERTY(QString logFilePath READ logFilePath CONSTANT)
    Q_PROPERTY(QString sqliteVersion READ sqliteVersion CONSTANT)
    Q_PROPERTY(QString statusText READ statusText NOTIFY statusTextChanged)
    Q_PROPERTY(QString statusKind READ statusKind NOTIFY statusTextChanged)
    Q_PROPERTY(QString currentLanguage READ currentLanguage NOTIFY languageChanged)

    Q_PROPERTY(bool backendAvailable READ backendAvailable NOTIFY captureStateChanged)
    Q_PROPERTY(bool replayArmed READ replayArmed NOTIFY captureStateChanged)
    Q_PROPERTY(bool recordingActive READ recordingActive NOTIFY captureStateChanged)
    Q_PROPERTY(bool watchdogHealthy READ watchdogHealthy NOTIFY watchdogStateChanged)
    Q_PROPERTY(int watchdogRecoveryCount READ watchdogRecoveryCount NOTIFY watchdogStateChanged)
    Q_PROPERTY(int hotkeyConflictCount READ hotkeyConflictCount NOTIFY hotkeysChanged)
    Q_PROPERTY(QStringList detectedEncoders READ detectedEncoders NOTIFY captureStateChanged)
    Q_PROPERTY(QStringList supportedCodecs READ supportedCodecs NOTIFY captureStateChanged)
    Q_PROPERTY(bool hasHardwareEncoder READ hasHardwareEncoder NOTIFY captureStateChanged)
    Q_PROPERTY(QString primaryGpuEncoderLabel READ primaryGpuEncoderLabel NOTIFY captureStateChanged)
    Q_PROPERTY(QString saveReplayShortcut READ saveReplayShortcut NOTIFY hotkeysChanged)
    Q_PROPERTY(QVariantList hotkeyBindingsSummary READ hotkeyBindingsSummary NOTIFY hotkeysChanged)
    Q_PROPERTY(int hotkeyCaptureAction READ hotkeyCaptureAction NOTIFY hotkeyCaptureChanged)
    Q_PROPERTY(bool hotkeyCaptureActive READ hotkeyCaptureActive NOTIFY hotkeyCaptureChanged)
    Q_PROPERTY(QString hotkeyCapturePreview READ hotkeyCapturePreview NOTIFY hotkeyCaptureChanged)
    Q_PROPERTY(bool nativeHotkeyCaptureSupported READ nativeHotkeyCaptureSupported CONSTANT)
    Q_PROPERTY(bool portalShortcutsActive READ portalShortcutsActive NOTIFY hotkeysChanged)

    Q_PROPERTY(QString formattedProcessRam READ formattedProcessRam NOTIFY metricsChanged)
    Q_PROPERTY(QString vramStatusLabel READ vramStatusLabel NOTIFY metricsChanged)
    Q_PROPERTY(QString captureDriveFreeText READ captureDriveFreeText NOTIFY metricsChanged)
    Q_PROPERTY(QString activeEncoderSummary READ activeEncoderSummary NOTIFY captureStateChanged)
    Q_PROPERTY(QString replayBufferSummary READ replayBufferSummary NOTIFY captureStateChanged)
    Q_PROPERTY(QString detectedHardwareSummary READ detectedHardwareSummary NOTIFY captureStateChanged)
    Q_PROPERTY(QString recommendedEncoder READ recommendedEncoder NOTIFY captureStateChanged)
    Q_PROPERTY(QString recommendedCodec READ recommendedCodec NOTIFY captureStateChanged)
    Q_PROPERTY(QString recommendedEncodingLabel READ recommendedEncodingLabel NOTIFY captureStateChanged)
    Q_PROPERTY(QString recommendedEncodingReason READ recommendedEncodingReason NOTIFY captureStateChanged)
    Q_PROPERTY(bool isUsingRecommendedEncoding READ isUsingRecommendedEncoding NOTIFY captureStateChanged)
    Q_PROPERTY(bool shouldDisableHwDecode READ shouldDisableHwDecode NOTIFY captureStateChanged)
    Q_PROPERTY(bool gameActive READ isGameActive NOTIFY gameActiveChanged)
    Q_PROPERTY(bool introPending READ introPending NOTIFY introChanged)
    Q_PROPERTY(bool newsPending READ newsPending NOTIFY introChanged)
    Q_PROPERTY(QVariantList availableAudioSources READ availableAudioSources NOTIFY audioSourcesChanged)
    Q_PROPERTY(QVariantList availableMonitors READ availableMonitors NOTIFY monitorsChanged)

    Q_PROPERTY(bool osdVisible READ isOsdVisible NOTIFY osdChanged)
    Q_PROPERTY(QString osdTitle READ osdTitle NOTIFY osdChanged)
    Q_PROPERTY(QString osdDetail READ osdDetail NOTIFY osdChanged)
    Q_PROPERTY(QString osdKind READ osdKind NOTIFY osdChanged)
    Q_PROPERTY(bool nativeOsdActive READ isNativeOsdActive NOTIFY osdChanged)
    Q_PROPERTY(QString osdProgressStyle READ osdProgressStyle NOTIFY osdProgressStyleChanged)
    Q_PROPERTY(bool osdGlassEffect READ osdGlassEffect NOTIFY osdGlassEffectChanged)

public:
    struct Options {
        // Also keeps versions from before the new name from running at the same time.
        QString instanceKey = QStringLiteral("ClipStudio_SingleInstance_v1");
        QString configFilePath;
        QString logFilePath;
        QString databasePath;
        QString thumbnailCacheDir;
        bool enableTray = true;
        bool enableNativeHotkeys = true;
        bool enableNativeSystemIntegration = true;
        bool scanLibraryOnStartup = true;
        int watchdogIntervalMs = 3000;
        int replayModePollIntervalMs = 2000;
        int autoGameDisarmTicks = 5;
        int gameWatchIntervalMs = 1000;
        std::shared_ptr<ICaptureBackend> customBackend;
        std::function<qint64(const QString&)> freeBytes;
    };

    explicit AppCore(QObject* parent = nullptr);
    explicit AppCore(Options options, QObject* parent = nullptr);
    ~AppCore() override;

    bool acquireSingleInstanceLock();
    static bool notifyExistingInstance(const QString& instanceKey = QStringLiteral("ClipStudio_SingleInstance_v1"));

    bool initialize();

    bool introPending() const;
    bool newsPending() const;
    ConfigManager* configManager() const;
    ICaptureBackend* captureBackend() const;
    HotkeyManager* hotkeyManager() const;
    Watchdog* watchdog() const;
    Database* database() const;
    Thumbnailer* thumbnailer() const;
    LibraryModel* libraryModel() const;
    ScreenshotService* screenshotService() const;
    MediaEditorController* editorController() const;
    ExportQueue* exportQueue() const;
    QQmlApplicationEngine* qmlEngine() const;
    QQuickWindow* mainWindow() const;

    bool isWindowOpen() const;
    int engineGeneration() const;
    int teardownCount() const;
    bool trayAvailable() const;
    QString logFilePath() const;
    QString sqliteVersion() const;
    QString statusText() const;
    QString statusKind() const;
    QString currentLanguage() const;

    bool backendAvailable() const;
    bool replayArmed() const;
    bool recordingActive() const;
    bool watchdogHealthy() const;
    int watchdogRecoveryCount() const;
    int hotkeyConflictCount() const;
    QStringList detectedEncoders() const;
    QStringList supportedCodecs() const;
    bool hasHardwareEncoder() const;
    QString primaryGpuEncoderLabel() const;
    QString saveReplayShortcut() const;
    QVariantList hotkeyBindingsSummary() const;
    int hotkeyCaptureAction() const;
    bool hotkeyCaptureActive() const;
    QString hotkeyCapturePreview() const;
    bool nativeHotkeyCaptureSupported() const;
    bool portalShortcutsActive() const;

    QString formattedProcessRam() const;
    QString vramStatusLabel() const;
    QString captureDriveFreeText() const;
    QString activeEncoderSummary() const;
    QString replayBufferSummary() const;
    QString detectedHardwareSummary() const;
    QString recommendedEncoder() const;
    QString recommendedCodec() const;
    QString recommendedEncodingLabel() const;
    QString recommendedEncodingReason() const;
    bool isUsingRecommendedEncoding() const;
    bool shouldDisableHwDecode() const;
    bool isGameActive() const;
    QVariantList availableAudioSources() const;
    QVariantList availableMonitors() const;

    bool isOsdVisible() const;
    QString osdTitle() const;
    QString osdDetail() const;
    QString osdKind() const;
    bool isNativeOsdActive() const;
    QString osdProgressStyle() const;
    bool osdGlassEffect() const;

    Q_INVOKABLE void openWindow();
    Q_INVOKABLE void requestUiTeardown();
    Q_INVOKABLE void requestUiMemoryTrim();
    Q_INVOKABLE void setLanguage(const QString& locale);
    Q_INVOKABLE QFont displayFont(int pixelSize = 26, qreal letterSpacing = -0.3) const;
    Q_INVOKABLE QFont titleFont(int pixelSize, bool medium = false) const;
    Q_INVOKABLE QFont monoFont(int pixelSize = 13, bool uppercase = false, qreal letterSpacing = 0.0, bool bold = false) const;
    Q_INVOKABLE void openConfigDirectory() const;
    Q_INVOKABLE void openLogDirectory() const;
    Q_INVOKABLE void openOutputDirectory() const;
    Q_INVOKABLE void quitApplication();
    Q_INVOKABLE void restartToUpdate();
    bool restartRequested() const { return m_restartRequested; }

    Q_INVOKABLE bool toggleReplayArm();
    Q_INVOKABLE bool saveReplayClip();
    bool saveLongReplayClip();
    Q_INVOKABLE bool toggleRecording();
    Q_INVOKABLE bool captureFullscreenScreenshot();
    Q_INVOKABLE bool captureRegionScreenshot();
    Q_INVOKABLE void rescanLibrary();

    Q_INVOKABLE void setLowVramOptimization(bool enabled);
    Q_INVOKABLE void setDisableHwDecodeDuringGame(bool enabled);
    Q_INVOKABLE void setReplayDurationSec(int seconds);
    Q_INVOKABLE void setReplayMaxRamMb(int maxRamMb);
    Q_INVOKABLE void setEncoderPreference(const QString& pref);
    Q_INVOKABLE void setVideoCodec(const QString& codec);
    Q_INVOKABLE void applyRecommendedEncoding();
    Q_INVOKABLE void setAudioTrackEnabled(int trackIndex, bool enabled);
    Q_INVOKABLE void setAudioTrackGainDb(int trackIndex, double gainDb);
    Q_INVOKABLE void setAudioTrackSourceId(int trackIndex, const QString& sourceId);
    Q_INVOKABLE void refreshAudioSources();
    Q_INVOKABLE void refreshMonitors();
    Q_INVOKABLE void setCaptureMethod(const QString& method);
    Q_INVOKABLE void setMonitorIndex(int index);
    Q_INVOKABLE void setScreenshotFormat(const QString& fmt);
    Q_INVOKABLE void setScreenshotQuality(int quality);
    Q_INVOKABLE void setScreenshotAutoCopy(bool enabled);
    Q_INVOKABLE void setCornerRadiusPreset(const QString& preset);
    Q_INVOKABLE void setDensityPreset(const QString& preset);
    Q_INVOKABLE void setFontFamily(const QString& family);
    Q_INVOKABLE void setFilenameTemplate(const QString& tmpl);
    Q_INVOKABLE void setSubfolderByGame(bool enabled);
    Q_INVOKABLE bool updateHotkey(int action, const QString& sequence);
    Q_INVOKABLE void beginHotkeyCapture(int action);
    Q_INVOKABLE void cancelHotkeyCapture();
    Q_INVOKABLE void clearHotkey(int action);
    Q_INVOKABLE void rememberWindowPlacement();
    Q_INVOKABLE bool openSystemShortcutConfig();

    Q_INVOKABLE int enforceStorageQuota();
    int enforceStorageQuotaBytes(qint64 maxBytes);
    Q_INVOKABLE void showOsdNotification(
        const QString& title,
        const QString& detail,
        const QString& kind = QStringLiteral("info"));
    Q_INVOKABLE void dismissOsdNotification();

    Q_INVOKABLE void setStartWithSystem(bool enabled);
    Q_INVOKABLE void setStartMinimizedToTray(bool enabled);
    Q_INVOKABLE bool setRunAsAdmin(bool enabled);
    Q_INVOKABLE void setAutoUpdate(bool enabled);
    Q_INVOKABLE void setConfirmBeforeDelete(bool enabled);
    Q_INVOKABLE void setReplayMode(const QString& mode);
    Q_INVOKABLE void setCaptureFps(int fps);
    Q_INVOKABLE void setOutputResolution(const QString& resolution);
    Q_INVOKABLE void setTargetClipSizeMb(int sizeMb);
    Q_INVOKABLE void setHdrEnabled(bool enabled);
    Q_INVOKABLE void setOutputDirectory(const QString& directoryPath);
    Q_INVOKABLE void browseOutputDirectory();
    Q_INVOKABLE void finishIntro();
    Q_INVOKABLE void finishNews();
    Q_INVOKABLE void setQuotaEnabled(bool enabled);
    Q_INVOKABLE void setQuotaMaxGb(int maxGb);
    Q_INVOKABLE void setOsdEnabled(bool enabled);
    Q_INVOKABLE void setOsdPosition(const QString& position);
    Q_INVOKABLE void setOsdDurationMs(int durationMs);
    Q_INVOKABLE void setOsdSound(const QString& sound);
    Q_INVOKABLE void setOsdSoundPath(const QString& filePath);
    Q_INVOKABLE void setOsdOpacityPct(int opacityPct);
    Q_INVOKABLE void setOsdSize(const QString& sizePreset);
    Q_INVOKABLE void setOsdProgressStyle(const QString& style);
    Q_INVOKABLE void setHideDesktop(bool enabled);
    Q_INVOKABLE void setOsdOnScreenshot(bool enabled);
    Q_INVOKABLE void setOsdGlassEffect(bool enabled);
    Q_INVOKABLE void setOsdBlur(const QString& level);
    Q_INVOKABLE void browseOsdSoundFile();
    Q_INVOKABLE void testOsdNotification();
    Q_INVOKABLE void testOsdShowcase();
    Q_INVOKABLE void setExportUseGpuFast(bool useGpuFast);
    Q_INVOKABLE void setStartPage(const QString& page);
    // Loudness of the game, chat, microphone and system tracks since the last call, 0 to 1.
    Q_INVOKABLE QList<qreal> takeAudioLevels() const;
    Q_INVOKABLE void stopAudioLevels() const;
    Q_INVOKABLE void setLibraryCardSize(int size);

signals:
    void windowStateChanged();
    void engineGenerationChanged();
    void teardownCountChanged();
    void trayStateChanged();
    void statusTextChanged();
    void languageChanged();
    void captureStateChanged();
    void watchdogStateChanged();
    void hotkeysChanged();
    void hotkeyCaptureChanged();
    // The space bar was let go or the window lost the keyboard.
    void spaceReleased();
    void introChanged();
    void metricsChanged();
    void gameActiveChanged();
    void osdChanged();
    void osdProgressStyleChanged();
    void osdGlassEffectChanged();
    void audioSourcesChanged();
    void monitorsChanged();
    void screenshotSaved(const QString& filePath);
    void navigateBackRequested();
    void navigateForwardRequested();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void playOsdSound();
    void checkDiskSpace();
    qint64 freeDiskBytes() const;
    QString gameInFront() const;
    void watchGame();
    // The game that was in front the longest since then, also when the desktop is in front now.
    QString gameSince(qint64 fromMs) const;
    void updateHiddenDesktop();
    void warnAboutWindowedGame(const ActiveWindowInfo& active);
    // Switches to the settings of the game in front and back once that game is closed.
    void followGameSettings();
    void updateGameSettingsTimer();
    void setupLogger();
    void setupApplicationTypography() const;
    void setupCaptureSubsystem();
    void setupLibrarySubsystem();
    void setupTrayIcon();
    void updateTrayMenuTexts();
    void destroyUiEngine();
    void trimOpenUiMemory();
    void trimProcessMemory(bool compactHeaps);
    void applyTranslator(const QString& locale);
    void handleIpcConnection();
    void shutdownSubsystems();
    void refreshEncoderMetadata();
    void refreshSystemMetrics();
    void persistPipewireRestoreToken();
    void syncActiveCaptureConfig(bool rearmReplayIfActive);
    void stopCaptureReconfigWorker();
    void applyReplayModePolicy();
    void retryDeferredReplayArm();
    void pollAutoGameReplay();
    void logCaptureTelemetry(const char* trigger);
    void updateTelemetryTimerState();
    bool saveClip(bool longReplay);
    void followLongReplayShortcut();
    // Programs heard since the moment, as stored in the library.
    QString audioProgramsSince(qint64 fromMs, const QString& game) const;
    QVariantMap startPlacement() const;
    void announceReplaySaved();
    void rememberReplayGame(int seconds);
    void applyReplayGames();
    void updateGameActive();
    void pollReplaySaves();
    void reportCaptureError(const QString& title);
    void scheduleReplayRearm(int attempt);
#ifdef __linux__
    void writeAutostartEntry(bool enabled);
    void refreshAutostartEntry();
#endif
    bool recordCapturedScreenshot(
        const QString& filePath,
        const QString& gameName,
        const QString& windowTitle,
        int width,
        int height,
        qint64 fileSizeBytes);

    static QIcon createAppIcon();
    static QString resolveDefaultLogPath();
    static void qtMessageHandler(QtMsgType type, const QMessageLogContext& context, const QString& msg);

    Options m_options;
    QString m_logFilePath;
    QString m_sqliteVersion;
    QString m_currentLanguage = QStringLiteral("en_US");

    std::shared_ptr<spdlog::logger> m_logger;
    std::unique_ptr<ConfigManager> m_config;
    std::shared_ptr<ICaptureBackend> m_captureBackend;
    std::unique_ptr<HotkeyManager> m_hotkeyManager;
    std::unique_ptr<Watchdog> m_watchdog;
    std::unique_ptr<Database> m_database;
    std::unique_ptr<Thumbnailer> m_thumbnailer;
    std::unique_ptr<LibraryModel> m_libraryModel;
    std::unique_ptr<LibraryModel> m_clipModel;
    std::unique_ptr<LibraryModel> m_shotModel;
    std::unique_ptr<ScreenshotService> m_screenshotService;
    std::unique_ptr<MediaEditorController> m_editorController;
    std::unique_ptr<ExportQueue> m_exportQueue;
    std::unique_ptr<ClipMedia> m_clipMedia;
    std::unique_ptr<Updater> m_updater;

    QStringList m_detectedEncoders;
    QStringList m_supportedCodecs{QStringLiteral("h264")};
    bool m_hasHardwareEncoder = false;
    QString m_primaryGpuEncoderLabel;
    QString m_detectedCpuName;
    QString m_detectedGpuName;
    QString m_recommendedEncoder = QStringLiteral("auto_gpu");
    QString m_recommendedCodec = QStringLiteral("h264");
    QString m_formattedProcessRam = QStringLiteral("0 MB");
    QString m_captureDriveFreeText = QStringLiteral("—");
    QTimer* m_metricsTimer = nullptr;
    QTimer* m_osdTimer = nullptr;
    QByteArray m_osdSoundData;
    QTimer* m_replayModeTimer = nullptr;
    QTimer* m_replaySaveTimer = nullptr;
    QElapsedTimer m_replaySaveClock;
    std::uint64_t m_replaySavesCompletedSeen = 0;
    std::uint64_t m_replaySavesFailedSeen = 0;
    struct SavedReplay {
        qint64 sinceMs = 0;
        QString path;
        QString game;
        QString audioPrograms;
    };
    QList<SavedReplay> m_savedReplays;
    bool m_gameActive = false;
    int m_pendingReplaySaves = 0;
    qint64 m_recordingSinceMs = 0;
    QList<std::pair<qint64, QString>> m_seenGames;
    QTimer* m_gameWatchTimer = nullptr;
    bool m_longReplayShortcut = false;
    quint64 m_replayRearmGeneration = 0;
    bool m_replayBeforeRecovery = false;
    bool m_recordingBeforeRecovery = false;
    QTimer* m_telemetryTimer = nullptr;
    QTimer* m_hiddenDesktopTimer = nullptr;
    QTimer* m_gameSettingsTimer = nullptr;
    unsigned long m_gameProcessId = 0;
    QSet<QString> m_fullscreenGames;
    QSet<QString> m_warnedGames;
    QString m_windowedGame;
    QElapsedTimer m_windowedSince;
    std::uint64_t m_loggedFrameProblems = 0;
    std::string m_loggedCaptureSetup;
    double m_warnedFreeGb = 0.0;
    QTimer* m_uiTrimDebounceTimer = nullptr;
    QTimer* m_uiGcTimer = nullptr;
    QTimer* m_delayedTrayTrimTimer = nullptr;
    QTimer* m_trayMaintenanceTimer = nullptr;
    QVariantList m_availableAudioSources;
    QVariantList m_availableMonitors;
    bool m_autoArmedByGame = false;
    bool m_restoreReplayPending = false;
    int m_autoGameMissTicks = 0;
    bool m_osdVisible = false;
    QString m_osdTitle;
    QString m_osdDetail;
    QString m_osdKind = QStringLiteral("info");
    QString m_lastOsdProgressStyle = QStringLiteral("ring");
    bool m_lastOsdGlassEffect = false;
    quint64 m_osdShowcaseGeneration = 0;

    std::unique_ptr<QLockFile> m_lockFile;
    std::unique_ptr<QLocalServer> m_ipcServer;
    std::unique_ptr<QTranslator> m_translator;
    std::unique_ptr<QTranslator> m_qtTranslator;
    std::unique_ptr<QQmlApplicationEngine> m_engine;

    QPointer<QQuickWindow> m_mainWindow;
    std::unique_ptr<Win32WindowChrome> m_windowChrome;
    std::unique_ptr<NativeOsdOverlay> m_nativeOsd;
    QIcon m_appIcon;
    std::unique_ptr<QSystemTrayIcon> m_trayIcon;
    std::unique_ptr<QMenu> m_trayMenu;
    QAction* m_openAction = nullptr;
    QLabel* m_trayStatus = nullptr;
    QAction* m_toggleReplayAction = nullptr;
    QAction* m_saveReplayAction = nullptr;
    QAction* m_saveLongReplayAction = nullptr;
    QAction* m_toggleRecordAction = nullptr;
    QAction* m_captureFullscreenAction = nullptr;
    QAction* m_captureRegionAction = nullptr;
    QAction* m_openFolderAction = nullptr;
    QAction* m_openSettingsAction = nullptr;
    QAction* m_updateAction = nullptr;
    QAction* m_quitAction = nullptr;

    std::mutex m_reconfigMutex;
    std::condition_variable m_reconfigCv;
    std::thread m_reconfigThread;
    bool m_reconfigStop = false;
    bool m_reconfigExited = true;
    bool m_reconfigPending = false;
    bool m_reconfigNeedsRearm = false;
    bool m_reconfigWantReplay = false;
    std::atomic<bool> m_reconfigInFlight{false};
    std::chrono::steady_clock::time_point m_reconfigNotBefore{};
    CaptureConfig m_pendingCaptureCfg;
    int m_pendingReplaySec = 30;
    int m_pendingReplayRamMb = 512;

    int m_engineGeneration = 0;
    int m_teardownCount = 0;
    bool m_trayAvailable = false;
    bool m_teardownPending = false;
    bool m_reopenAfterTeardown = false;
    bool m_wasFullscreen = false;
    bool m_initialized = false;
    bool m_shuttingDown = false;
    bool m_restartRequested = false;
    QString m_announcedVersion;
};

}
