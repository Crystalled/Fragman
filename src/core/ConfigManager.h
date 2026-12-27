#pragma once

#include "capture/ICaptureBackend.h"

#include <QElapsedTimer>
#include <QJsonObject>
#include <QObject>
#include <QPoint>
#include <QString>
#include <QTimer>
#include <QVariant>
#include <QVariantList>

#include <optional>

namespace fragman {

class ConfigManager : public QObject {
    Q_OBJECT

    Q_PROPERTY(bool startWithSystem READ startWithSystem NOTIFY generalChanged)
    Q_PROPERTY(bool startMinimizedToTray READ startMinimizedToTray NOTIFY generalChanged)
    Q_PROPERTY(bool runAsAdmin READ runAsAdmin NOTIFY generalChanged)
    Q_PROPERTY(bool autoUpdate READ autoUpdate NOTIFY generalChanged)
    Q_PROPERTY(bool confirmBeforeDelete READ confirmBeforeDelete NOTIFY generalChanged)
    Q_PROPERTY(bool showNews READ showNews NOTIFY generalChanged)
    Q_PROPERTY(bool librarySourcesShown READ librarySourcesShown WRITE setLibrarySourcesShown NOTIFY generalChanged)
    Q_PROPERTY(QString markupTool READ markupTool WRITE setMarkupTool NOTIFY generalChanged)
    Q_PROPERTY(QString markupColor READ markupColor WRITE setMarkupColor NOTIFY generalChanged)
    Q_PROPERTY(QString startPage READ startPage NOTIFY generalChanged)
    Q_PROPERTY(int libraryCardSize READ libraryCardSize NOTIFY generalChanged)
    Q_PROPERTY(bool exportUseGpuFast READ exportUseGpuFast NOTIFY generalChanged)
    Q_PROPERTY(QString cornerRadiusPreset READ cornerRadiusPreset NOTIFY appearanceChanged)
    Q_PROPERTY(QString fontFamily READ fontFamily NOTIFY appearanceChanged)
    Q_PROPERTY(bool osdEnabled READ osdEnabled NOTIFY appearanceChanged)
    Q_PROPERTY(QString osdPosition READ osdPosition NOTIFY appearanceChanged)
    Q_PROPERTY(int osdDurationMs READ osdDurationMs NOTIFY appearanceChanged)
    Q_PROPERTY(QString osdSound READ osdSound NOTIFY appearanceChanged)
    Q_PROPERTY(QString osdSoundPath READ osdSoundPath NOTIFY appearanceChanged)
    Q_PROPERTY(int osdOpacityPct READ osdOpacityPct NOTIFY appearanceChanged)
    Q_PROPERTY(QString osdSize READ osdSize NOTIFY appearanceChanged)
    Q_PROPERTY(QString osdProgressStyle READ osdProgressStyle NOTIFY appearanceChanged)
    Q_PROPERTY(bool osdOnScreenshot READ osdOnScreenshot NOTIFY appearanceChanged)
    Q_PROPERTY(bool osdGlassEffect READ osdGlassEffect NOTIFY appearanceChanged)
    Q_PROPERTY(QString osdBlur READ osdBlur NOTIFY appearanceChanged)
    Q_PROPERTY(QString outputDirectory READ outputDirectory NOTIFY storageChanged)
    Q_PROPERTY(QString outputDirectoryText READ outputDirectoryText NOTIFY storageChanged)
    Q_PROPERTY(bool subfolderByGame READ subfolderByGame NOTIFY storageChanged)
    Q_PROPERTY(QString filenameTemplate READ filenameTemplate NOTIFY storageChanged)
    Q_PROPERTY(bool quotaEnabled READ quotaEnabled NOTIFY storageChanged)
    Q_PROPERTY(int quotaMaxGb READ quotaMaxGb NOTIFY storageChanged)
    Q_PROPERTY(int windowWidth READ windowWidth NOTIFY windowGeometryChanged)
    Q_PROPERTY(int windowHeight READ windowHeight NOTIFY windowGeometryChanged)
    Q_PROPERTY(int playerVolume READ playerVolume WRITE setPlayerVolume NOTIFY playerVolumeChanged)

    Q_PROPERTY(bool hideDesktop READ hideDesktop NOTIFY captureChanged)
    Q_PROPERTY(QString replayMode READ replayMode NOTIFY captureChanged)
    Q_PROPERTY(QString captureMethod READ captureMethod NOTIFY captureChanged)
    Q_PROPERTY(int monitorIndex READ monitorIndex NOTIFY captureChanged)
    Q_PROPERTY(int captureFps READ captureFps NOTIFY captureChanged)
    Q_PROPERTY(QString outputResolution READ outputResolution NOTIFY captureChanged)
    Q_PROPERTY(int targetClipSizeMb READ targetClipSizeMb NOTIFY captureChanged)
    Q_PROPERTY(int replayDurationSec READ replayDurationSec NOTIFY captureChanged)
    // What is in use right now: the settings of the running game, otherwise the general ones.
    Q_PROPERTY(int currentReplaySec READ currentReplaySec NOTIFY captureChanged)
    Q_PROPERTY(QString activeGame READ activeGame NOTIFY captureChanged)
    Q_PROPERTY(QVariantList gameSettings READ gameSettings NOTIFY gameSettingsChanged)
    Q_PROPERTY(int replayMaxRamMb READ replayMaxRamMb NOTIFY captureChanged)
    Q_PROPERTY(bool lowVramOptimization READ lowVramOptimization NOTIFY captureChanged)
    Q_PROPERTY(bool hdrEnabled READ hdrEnabled NOTIFY captureChanged)
    Q_PROPERTY(bool disableHwDecodeDuringGame READ disableHwDecodeDuringGame NOTIFY captureChanged)
    Q_PROPERTY(QString encoderPreference READ encoderPreference NOTIFY captureChanged)
    Q_PROPERTY(QString videoCodec READ videoCodec NOTIFY captureChanged)
    Q_PROPERTY(QVariantList audioTracks READ audioTracks NOTIFY audioChanged)
    Q_PROPERTY(QString screenshotFormat READ screenshotFormat NOTIFY screenshotChanged)
    Q_PROPERTY(int screenshotQuality READ screenshotQuality NOTIFY screenshotChanged)
    Q_PROPERTY(bool screenshotAutoCopy READ screenshotAutoCopy NOTIFY screenshotChanged)

public:
    static QString resolveDefaultConfigPath();
    explicit ConfigManager(QString configFilePath = {}, QObject* parent = nullptr);
    ~ConfigManager() override;

    bool load();
    // Whether the last load found no file, which means the app runs for the first time.
    bool isNew() const { return m_isNew; }
    bool save() const;

    QString configFilePath() const;
    QString language() const;
    bool startWithSystem() const;
    bool startMinimizedToTray() const;
    bool runAsAdmin() const;
    bool autoUpdate() const;
    bool confirmBeforeDelete() const;
    bool showNews() const;
    bool librarySourcesShown() const;
    void setLibrarySourcesShown(bool shown);
    // What was drawn with last.
    QString markupTool() const;
    void setMarkupTool(const QString& tool);
    QString markupColor() const;
    void setMarkupColor(const QString& color);
    QString startPage() const;
    int libraryCardSize() const;
    bool exportUseGpuFast() const;
    QString cornerRadiusPreset() const;
    QString fontFamily() const;
    bool osdEnabled() const;
    QString osdPosition() const;
    int osdDurationMs() const;
    // off, one of the sounds that come with the app (chime, drop, tap) or file for osdSoundPath.
    QString osdSound() const;
    QString osdSoundPath() const;
    int osdOpacityPct() const;
    QString osdSize() const;
    QString osdProgressStyle() const;
    bool osdOnScreenshot() const;
    bool osdGlassEffect() const;
    QString osdBlur() const;

    static QString normalizeOsdProgressStyle(const QString& style);
    static QString normalizeOsdBlur(const QString& level);
    QString outputDirectory() const;
    QString outputDirectoryText() const;
    bool subfolderByGame() const;
    QString filenameTemplate() const;
    bool quotaEnabled() const;
    int quotaMaxGb() const;
    int windowWidth() const;
    int windowHeight() const;
    // Empty until the window was closed once.
    std::optional<QPoint> windowPosition() const;
    bool windowMaximized() const;
    void setWindowPlacement(const QPoint& position, bool maximized);
    int playerVolume() const;
    void setPlayerVolume(int volume);

    bool hideDesktop() const;
    int currentReplaySec() const;
    // Where clips and recordings go right now; the general folder when the one of the game is out of reach.
    QString currentOutputDirectory() const;
    QStringList gameFolders() const;
    QString activeGame() const { return m_activeGame; }
    QVariantList gameSettings() const;
    bool hasGameSettings() const;
    Q_INVOKABLE void addGame(const QString& game);
    Q_INVOKABLE void removeGame(const QString& game);
    // An undefined value goes back to the general setting.
    Q_INVOKABLE void setGameSetting(const QString& game, const QString& key, const QVariant& value);
    void setActiveGame(const QString& game);
    QString replayMode() const;
    QString captureMethod() const;
    int monitorIndex() const;
    QString pipewireRestoreToken() const;
    void setPipewireRestoreToken(const QString& token);
    int captureFps() const;
    QString outputResolution() const;
    int targetClipSizeMb() const;
    int replayDurationSec() const;
    int replayMaxRamMb() const;
    bool lowVramOptimization() const;
    bool hdrEnabled() const;
    bool disableHwDecodeDuringGame() const;
    QString encoderPreference() const;
    QString videoCodec() const;
    QVariantList audioTracks() const;
    bool setAudioTrackEnabled(int trackIndex, bool enabled);
    bool setAudioTrackGainDb(int trackIndex, double gainDb);
    bool setAudioTrackSourceId(int trackIndex, const QString& sourceId);
    QString screenshotFormat() const;
    int screenshotQuality() const;
    bool screenshotAutoCopy() const;

    CaptureConfig toCaptureConfig() const;

    QVariant value(const QString& section, const QString& key, const QVariant& defaultValue = {}) const;
    bool setValue(const QString& section, const QString& key, const QVariant& value);
    Q_INVOKABLE bool setWindowSize(int width, int height);

    const QJsonObject& rootObject() const { return m_root; }
    static QJsonObject defaultConfigObject();

signals:
    void languageChanged();
    void generalChanged();
    void appearanceChanged();
    void storageChanged();
    void windowGeometryChanged();
    void captureChanged();
    void audioChanged();
    void screenshotChanged();
    void hotkeysChanged();
    void gameSettingsChanged();
    void playerVolumeChanged();
    void configChanged(const QString& section, const QString& key);

private:
    bool requestSave(const QString& changeId);
    void storeGames(const QJsonObject& games);
    QJsonObject activeGameSettings() const;
    QString m_lastChangeId;
    QString m_activeGame;
    static QString resolveDefaultOutputDirectory();
    static QJsonObject mergeDefaults(const QJsonObject& existing, const QJsonObject& defaults);
    void emitSectionSignals(const QString& section, const QString& key);

    QString m_configFilePath;
    bool m_isNew = false;
    QJsonObject m_root;
    mutable QTimer m_saveTimer;
    mutable QElapsedTimer m_lastSave;
};

}
