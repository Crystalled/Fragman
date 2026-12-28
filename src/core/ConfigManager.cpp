#include "core/ConfigManager.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QSaveFile>
#include <QStandardPaths>
#include <QThread>

#include <algorithm>
#include <cmath>
#include <utility>

namespace fragman {

namespace {
constexpr int kSchemaVersion = 1;
constexpr int kMinWindowWidth = 840;
constexpr int kMinWindowHeight = 540;
constexpr int kDefaultWindowWidth = 1180;
constexpr int kDefaultWindowHeight = 740;
constexpr int kSaveCoalesceMs = 400;
constexpr auto kOwnerOnly = QFile::ReadOwner | QFile::WriteOwner;
}

ConfigManager::ConfigManager(QString configFilePath, QObject* parent)
    : QObject(parent)
    , m_configFilePath(configFilePath.isEmpty() ? resolveDefaultConfigPath() : std::move(configFilePath))
    , m_root(defaultConfigObject())
{
    m_saveTimer.setSingleShot(true);
    connect(&m_saveTimer, &QTimer::timeout, this, [this]() { save(); });
}

ConfigManager::~ConfigManager()
{
    if (m_saveTimer.isActive()) {
        save();
    }
}

bool ConfigManager::requestSave(const QString& changeId)
{
    const bool repeated = changeId == m_lastChangeId;
    m_lastChangeId = changeId;
    const bool canDefer = QCoreApplication::instance() && QThread::currentThread() == thread();
    if (canDefer && repeated && m_lastSave.isValid() && m_lastSave.elapsed() < kSaveCoalesceMs) {
        if (!m_saveTimer.isActive()) {
            m_saveTimer.start(kSaveCoalesceMs);
        }
        return true;
    }
    return save();
}

QString ConfigManager::resolveDefaultConfigPath()
{
    QString baseDir = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    if (baseDir.isEmpty()) {
        baseDir = QDir::homePath() + QStringLiteral("/.config/Fragman");
    }
    return QDir(baseDir).filePath(QStringLiteral("config.json"));
}

QString ConfigManager::resolveDefaultOutputDirectory()
{
    QString moviesDir = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    if (moviesDir.isEmpty()) {
        moviesDir = QDir::homePath() + QStringLiteral("/Videos");
    }
    return QDir(moviesDir).filePath(QStringLiteral("Fragman"));
}

QJsonObject ConfigManager::defaultConfigObject()
{
    QJsonObject general{
        {QStringLiteral("language"), QStringLiteral("en_US")},
        {QStringLiteral("startWithSystem"), false},
        {QStringLiteral("startMinimizedToTray"), false},
        {QStringLiteral("runAsAdmin"), false},
        {QStringLiteral("autoUpdate"), true},
        {QStringLiteral("confirmBeforeDelete"), true},
        {QStringLiteral("showNews"), true},
        {QStringLiteral("keysVersion"), 2},
        {QStringLiteral("librarySourcesShown"), true},
        {QStringLiteral("startPage"), QStringLiteral("home")},
        {QStringLiteral("libraryCardSize"), 1},
        {QStringLiteral("exportUseGpuFast"), false},
    };

    QJsonObject capture{
        {QStringLiteral("replayEnabled"), false},
        {QStringLiteral("replayMode"), QStringLiteral("manual")},
        {QStringLiteral("hideDesktop"), false},
        {QStringLiteral("captureMethod"), QStringLiteral("monitor_auto")},
        {QStringLiteral("monitorIndex"), 0},
        {QStringLiteral("pipewireRestoreToken"), QString()},
        {QStringLiteral("fps"), 60},
        {QStringLiteral("outputResolution"), QStringLiteral("native")},
        {QStringLiteral("targetClipSizeMb"), 0},
        {QStringLiteral("replayDurationSec"), 30},
        {QStringLiteral("replayMaxRamMb"), 1024},
        {QStringLiteral("encoder"), QStringLiteral("auto_gpu")},
        {QStringLiteral("codec"), QStringLiteral("h264")},
        {QStringLiteral("lowVramOptimization"), true},
        {QStringLiteral("hdrEnabled"), false},
        {QStringLiteral("disableHwDecodeDuringGame"), true},
    };

    QJsonArray audioTracks{
        QJsonObject{
            {QStringLiteral("track"), 1},
            {QStringLiteral("role"), QStringLiteral("game")},
            {QStringLiteral("enabled"), true},
            {QStringLiteral("gainDb"), 0.0},
            {QStringLiteral("sourceId"), QString()},
        },
        QJsonObject{
            {QStringLiteral("track"), 2},
            {QStringLiteral("role"), QStringLiteral("chat")},
            {QStringLiteral("enabled"), true},
            {QStringLiteral("gainDb"), 0.0},
            {QStringLiteral("sourceId"), QString()},
        },
        QJsonObject{
            {QStringLiteral("track"), 3},
            {QStringLiteral("role"), QStringLiteral("mic")},
            {QStringLiteral("enabled"), true},
            {QStringLiteral("gainDb"), 0.0},
            {QStringLiteral("sourceId"), QString()},
        },
        QJsonObject{
            {QStringLiteral("track"), 4},
            {QStringLiteral("role"), QStringLiteral("system")},
            {QStringLiteral("enabled"), true},
            {QStringLiteral("gainDb"), 0.0},
            {QStringLiteral("sourceId"), QString()},
        },
    };

    QJsonObject screenshot{
        {QStringLiteral("format"), QStringLiteral("png")},
        {QStringLiteral("quality"), 92},
        {QStringLiteral("autoCopyToClipboard"), true},
    };

    QJsonObject storage{
        {QStringLiteral("outputDirectory"), resolveDefaultOutputDirectory()},
        {QStringLiteral("subfolderByGame"), false},
        {QStringLiteral("filenameTemplate"), QStringLiteral("{game}_{date}_{time}")},
        {QStringLiteral("quotaEnabled"), false},
        {QStringLiteral("quotaMaxGb"), 50},
    };

    QJsonObject appearance{
        {QStringLiteral("cornerRadius"), QStringLiteral("balanced")},
        {QStringLiteral("interfaceVersion"), 2},
        {QStringLiteral("fontFamily"), QStringLiteral("Barlow")},
        {QStringLiteral("osdEnabled"), true},
        {QStringLiteral("osdPosition"), QStringLiteral("top_right")},
        {QStringLiteral("osdDurationMs"), 2500},
        {QStringLiteral("osdSound"), QString()},
        {QStringLiteral("osdSoundPath"), QString()},
        {QStringLiteral("osdOpacityPct"), 92},
        {QStringLiteral("osdSize"), QStringLiteral("normal")},
        {QStringLiteral("osdProgressStyle"), QStringLiteral("ring")},
        {QStringLiteral("osdOnScreenshot"), true},
        {QStringLiteral("osdGlassEffect"), false},
        {QStringLiteral("osdBlur"), QStringLiteral("off")},
    };

    QJsonObject hotkeys{
        {QStringLiteral("saveReplay"), QStringLiteral("Alt+Insert")},
        {QStringLiteral("toggleReplay"), QStringLiteral("Alt+PageUp")},
        {QStringLiteral("toggleRecording"), QStringLiteral("Alt+PageDown")},
        {QStringLiteral("captureFullscreen"), QStringLiteral("Ctrl+Shift+Print")},
        {QStringLiteral("captureRegion"), QStringLiteral("Alt+Shift+S")},
        {QStringLiteral("addBookmark"), QStringLiteral("Alt+B")},
    };

    QJsonObject window{
        {QStringLiteral("width"), kDefaultWindowWidth},
        {QStringLiteral("height"), kDefaultWindowHeight},
    };

    return QJsonObject{
        {QStringLiteral("schemaVersion"), kSchemaVersion},
        {QStringLiteral("general"), general},
        {QStringLiteral("capture"), capture},
        {QStringLiteral("audio"), audioTracks},
        {QStringLiteral("screenshot"), screenshot},
        {QStringLiteral("storage"), storage},
        {QStringLiteral("appearance"), appearance},
        {QStringLiteral("hotkeys"), hotkeys},
        {QStringLiteral("window"), window},
    };
}

QJsonObject ConfigManager::mergeDefaults(const QJsonObject& existing, const QJsonObject& defaults)
{
    QJsonObject merged = existing;

    for (auto it = defaults.constBegin(); it != defaults.constEnd(); ++it) {
        const QString& key = it.key();
        const QJsonValue& defaultVal = it.value();

        if (!merged.contains(key) || merged.value(key).isNull()) {
            merged.insert(key, defaultVal);
            continue;
        }

        const QJsonValue currentVal = merged.value(key);
        if (defaultVal.isObject() && currentVal.isObject()) {
            merged.insert(key, mergeDefaults(currentVal.toObject(), defaultVal.toObject()));
        } else if (defaultVal.type() != currentVal.type()) {
            const bool bothNumbers = defaultVal.isDouble() && currentVal.isDouble();
            if (!bothNumbers) {
                merged.insert(key, defaultVal);
            }
        }
    }

    return merged;
}

bool ConfigManager::load()
{
    const QJsonObject defaults = defaultConfigObject();
    QFile file(m_configFilePath);

    m_isNew = !file.exists();
    if (m_isNew) {
        m_root = defaults;
        QJsonObject general = m_root.value(QStringLiteral("general")).toObject();
        general.insert(QStringLiteral("introSeen"), false);
        m_root.insert(QStringLiteral("general"), general);
        return save();
    }

    if (!file.open(QIODevice::ReadOnly)) {
        qWarning("ConfigManager: failed to open '%s' (%s); using defaults.",
                 qUtf8Printable(m_configFilePath),
                 qUtf8Printable(file.errorString()));
        m_root = defaults;
        return false;
    }

    const QByteArray raw = file.readAll();
    file.close();
    // Older versions left it readable for everyone.
    file.setPermissions(kOwnerOnly);

    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        qWarning("ConfigManager: invalid JSON in '%s' (%s); restoring defaults.",
                 qUtf8Printable(m_configFilePath),
                 qUtf8Printable(parseError.errorString()));
        if (!raw.trimmed().isEmpty()) {
            const QString backup = m_configFilePath + QStringLiteral(".corrupt");
            QFile::remove(backup);
            QFile::copy(m_configFilePath, backup);
        }
        m_root = defaults;
        return save();
    }

    const QJsonObject loaded = doc.object();
    m_root = mergeDefaults(loaded, defaults);
    QJsonObject appearance = m_root.value(QStringLiteral("appearance")).toObject();
    const QJsonObject loadedAppearance = loaded.value(QStringLiteral("appearance")).toObject();
    if (!loadedAppearance.contains(QStringLiteral("interfaceVersion")) &&
        appearance.value(QStringLiteral("fontFamily")).toString() == QStringLiteral("Inter")) {
        appearance.insert(QStringLiteral("fontFamily"), QStringLiteral("Barlow"));
        m_root.insert(QStringLiteral("appearance"), appearance);
    }
    QJsonObject general = m_root.value(QStringLiteral("general")).toObject();
    if (!loaded.value(QStringLiteral("general")).toObject().contains(QStringLiteral("keysVersion"))) {
        general.insert(QStringLiteral("keysVersion"), 1);
        m_root.insert(QStringLiteral("general"), general);
    }
    m_root.insert(QStringLiteral("schemaVersion"), kSchemaVersion);

    if (m_root != loaded) {
        return save();
    }
    return true;
}

bool ConfigManager::save() const
{
    if (QThread::currentThread() == thread()) {
        m_saveTimer.stop();
        m_lastSave.start();
    }

    const QFileInfo info(m_configFilePath);
    if (!QDir().mkpath(info.absolutePath())) {
        qWarning("ConfigManager: failed to create config directory '%s'.",
                 qUtf8Printable(info.absolutePath()));
        return false;
    }

    QSaveFile file(m_configFilePath);
    if (!file.open(QIODevice::WriteOnly)) {
        qWarning("ConfigManager: failed to open '%s' for writing (%s).",
                 qUtf8Printable(m_configFilePath),
                 qUtf8Printable(file.errorString()));
        return false;
    }
    file.setPermissions(kOwnerOnly);

    const QJsonDocument doc(m_root);
    const QByteArray payload = doc.toJson(QJsonDocument::Indented);
    if (file.write(payload) != payload.size()) {
        qWarning("ConfigManager: short write to '%s'.", qUtf8Printable(m_configFilePath));
        file.cancelWriting();
        return false;
    }

    if (!file.commit()) {
        qWarning("ConfigManager: commit failed for '%s' (%s).",
                 qUtf8Printable(m_configFilePath),
                 qUtf8Printable(file.errorString()));
        return false;
    }

    return true;
}

QString ConfigManager::configFilePath() const
{
    return m_configFilePath;
}

QString ConfigManager::language() const
{
    return value(QStringLiteral("general"), QStringLiteral("language"), QStringLiteral("en_US")).toString();
}

bool ConfigManager::startWithSystem() const
{
    return value(QStringLiteral("general"), QStringLiteral("startWithSystem"), false).toBool();
}

bool ConfigManager::startMinimizedToTray() const
{
    return value(QStringLiteral("general"), QStringLiteral("startMinimizedToTray"), false).toBool();
}

bool ConfigManager::runAsAdmin() const
{
    return value(QStringLiteral("general"), QStringLiteral("runAsAdmin"), false).toBool();
}

bool ConfigManager::autoUpdate() const
{
    return value(QStringLiteral("general"), QStringLiteral("autoUpdate"), true).toBool();
}

bool ConfigManager::confirmBeforeDelete() const
{
    return value(QStringLiteral("general"), QStringLiteral("confirmBeforeDelete"), true).toBool();
}

bool ConfigManager::showNews() const
{
    return value(QStringLiteral("general"), QStringLiteral("showNews"), true).toBool();
}

bool ConfigManager::librarySourcesShown() const
{
    return value(QStringLiteral("general"), QStringLiteral("librarySourcesShown"), true).toBool();
}

void ConfigManager::setLibrarySourcesShown(bool shown)
{
    setValue(QStringLiteral("general"), QStringLiteral("librarySourcesShown"), shown);
}

QString ConfigManager::markupTool() const
{
    return value(QStringLiteral("general"), QStringLiteral("markupTool"), QStringLiteral("pen")).toString();
}

void ConfigManager::setMarkupTool(const QString& tool)
{
    setValue(QStringLiteral("general"), QStringLiteral("markupTool"), tool);
}

QString ConfigManager::markupColor() const
{
    return value(QStringLiteral("general"), QStringLiteral("markupColor"), QStringLiteral("#ffd84a")).toString();
}

void ConfigManager::setMarkupColor(const QString& color)
{
    setValue(QStringLiteral("general"), QStringLiteral("markupColor"), color);
}

QString ConfigManager::startPage() const
{
    const QString page = value(QStringLiteral("general"), QStringLiteral("startPage")).toString();
    return page == QStringLiteral("clips") ? page : QStringLiteral("home");
}

int ConfigManager::libraryCardSize() const
{
    return std::clamp(value(QStringLiteral("general"), QStringLiteral("libraryCardSize"), 1).toInt(), 0, 2);
}

bool ConfigManager::exportUseGpuFast() const
{
    return value(QStringLiteral("general"), QStringLiteral("exportUseGpuFast"), false).toBool();
}

QString ConfigManager::cornerRadiusPreset() const
{
    return value(QStringLiteral("appearance"), QStringLiteral("cornerRadius"), QStringLiteral("balanced")).toString();
}

QString ConfigManager::fontFamily() const
{
    const QString family = value(QStringLiteral("appearance"), QStringLiteral("fontFamily"), QStringLiteral("Barlow"))
                               .toString()
                               .trimmed();
    return family.isEmpty() ? QStringLiteral("Barlow") : family;
}

bool ConfigManager::osdEnabled() const
{
    return value(QStringLiteral("appearance"), QStringLiteral("osdEnabled"), true).toBool();
}

QString ConfigManager::osdPosition() const
{
    return value(QStringLiteral("appearance"), QStringLiteral("osdPosition"), QStringLiteral("top_right")).toString();
}

int ConfigManager::osdDurationMs() const
{
    return std::clamp(value(QStringLiteral("appearance"), QStringLiteral("osdDurationMs"), 2500).toInt(), 800, 10000);
}

QString ConfigManager::osdSound() const
{
    const QString sound = value(QStringLiteral("appearance"), QStringLiteral("osdSound"), QString()).toString();
    static const QStringList known{
        QStringLiteral("off"), QStringLiteral("chime"), QStringLiteral("drop"), QStringLiteral("tap"), QStringLiteral("file")};
    if (known.contains(sound)) {
        return sound;
    }
    // Never picked here: a file chosen in an earlier version stays in use.
    return osdSoundPath().isEmpty() ? QStringLiteral("off") : QStringLiteral("file");
}

QString ConfigManager::osdSoundPath() const
{
    return value(QStringLiteral("appearance"), QStringLiteral("osdSoundPath"), QString()).toString();
}

int ConfigManager::osdOpacityPct() const
{
    return std::clamp(value(QStringLiteral("appearance"), QStringLiteral("osdOpacityPct"), 92).toInt(), 40, 100);
}

QString ConfigManager::osdSize() const
{
    const QString preset = value(QStringLiteral("appearance"), QStringLiteral("osdSize"), QStringLiteral("normal"))
                               .toString()
                               .trimmed()
                               .toLower();
    if (preset == QStringLiteral("small") || preset == QStringLiteral("large")) {
        return preset;
    }
    return QStringLiteral("normal");
}

QString ConfigManager::osdProgressStyle() const
{
    return normalizeOsdProgressStyle(
        value(QStringLiteral("appearance"), QStringLiteral("osdProgressStyle"), QStringLiteral("ring")).toString());
}

QString ConfigManager::normalizeOsdProgressStyle(const QString& style)
{
    return style.trimmed().toLower() == QStringLiteral("bar") ? QStringLiteral("bar") : QStringLiteral("ring");
}

bool ConfigManager::osdOnScreenshot() const
{
    return value(QStringLiteral("appearance"), QStringLiteral("osdOnScreenshot"), true).toBool();
}

QString ConfigManager::normalizeOsdBlur(const QString& level)
{
    const QString norm = level.trimmed().toLower();
    if (norm == QStringLiteral("light") || norm == QStringLiteral("strong")) {
        return norm;
    }
    return QStringLiteral("off");
}

QString ConfigManager::osdBlur() const
{
    return normalizeOsdBlur(
        value(QStringLiteral("appearance"), QStringLiteral("osdBlur"), QStringLiteral("off")).toString());
}

bool ConfigManager::osdGlassEffect() const
{
    return value(QStringLiteral("appearance"), QStringLiteral("osdGlassEffect"), false).toBool();
}

QString ConfigManager::outputDirectoryText() const
{
    return QDir::toNativeSeparators(outputDirectory());
}

QString ConfigManager::outputDirectory() const
{
    return value(QStringLiteral("storage"), QStringLiteral("outputDirectory"), resolveDefaultOutputDirectory()).toString();
}

bool ConfigManager::subfolderByGame() const
{
    return value(QStringLiteral("storage"), QStringLiteral("subfolderByGame"), false).toBool();
}

QString ConfigManager::filenameTemplate() const
{
    return value(QStringLiteral("storage"), QStringLiteral("filenameTemplate"), QStringLiteral("{game}_{date}_{time}")).toString();
}

bool ConfigManager::quotaEnabled() const
{
    return value(QStringLiteral("storage"), QStringLiteral("quotaEnabled"), false).toBool();
}

int ConfigManager::quotaMaxGb() const
{
    return std::clamp(value(QStringLiteral("storage"), QStringLiteral("quotaMaxGb"), 50).toInt(), 0, 100);
}

int ConfigManager::windowWidth() const
{
    const int width = value(QStringLiteral("window"), QStringLiteral("width"), kDefaultWindowWidth).toInt();
    return std::max(width, kMinWindowWidth);
}

int ConfigManager::windowHeight() const
{
    const int height = value(QStringLiteral("window"), QStringLiteral("height"), kDefaultWindowHeight).toInt();
    return std::max(height, kMinWindowHeight);
}

std::optional<QPoint> ConfigManager::windowPosition() const
{
    const QVariant x = value(QStringLiteral("window"), QStringLiteral("x"), {});
    const QVariant y = value(QStringLiteral("window"), QStringLiteral("y"), {});
    return x.isValid() && y.isValid() ? std::optional<QPoint>({x.toInt(), y.toInt()}) : std::nullopt;
}

bool ConfigManager::windowMaximized() const
{
    return value(QStringLiteral("window"), QStringLiteral("maximized"), false).toBool();
}

void ConfigManager::setWindowPlacement(const QPoint& position, bool maximized)
{
    if (!maximized) {
        setValue(QStringLiteral("window"), QStringLiteral("x"), position.x());
        setValue(QStringLiteral("window"), QStringLiteral("y"), position.y());
    }
    setValue(QStringLiteral("window"), QStringLiteral("maximized"), maximized);
}

int ConfigManager::playerVolume() const
{
    return std::clamp(value(QStringLiteral("playback"), QStringLiteral("volume"), 100).toInt(), 0, 100);
}

void ConfigManager::setPlayerVolume(int volume)
{
    if (volume != playerVolume()) {
        setValue(QStringLiteral("playback"), QStringLiteral("volume"), std::clamp(volume, 0, 100));
        emit playerVolumeChanged();
    }
}

QString ConfigManager::replayMode() const
{
    return value(QStringLiteral("capture"), QStringLiteral("replayMode"), QStringLiteral("manual")).toString();
}

QString ConfigManager::captureMethod() const
{
    return value(QStringLiteral("capture"), QStringLiteral("captureMethod"), QStringLiteral("monitor_auto")).toString();
}

int ConfigManager::monitorIndex() const
{
    return std::max(0, value(QStringLiteral("capture"), QStringLiteral("monitorIndex"), 0).toInt());
}

QString ConfigManager::pipewireRestoreToken() const
{
    return value(QStringLiteral("capture"), QStringLiteral("pipewireRestoreToken"), QString()).toString().trimmed();
}

void ConfigManager::setPipewireRestoreToken(const QString& token)
{
    setValue(QStringLiteral("capture"), QStringLiteral("pipewireRestoreToken"), token.trimmed());
}

int ConfigManager::captureFps() const
{
    return std::clamp(value(QStringLiteral("capture"), QStringLiteral("fps"), 60).toInt(), 15, 240);
}

QString ConfigManager::outputResolution() const
{
    const QString raw = value(QStringLiteral("capture"), QStringLiteral("outputResolution"), QStringLiteral("native"))
        .toString()
        .trimmed()
        .toLower();
    if (raw == QStringLiteral("1080p") || raw == QStringLiteral("720p")) {
        return raw;
    }
    return QStringLiteral("native");
}

int ConfigManager::targetClipSizeMb() const
{
    const int val = value(QStringLiteral("capture"), QStringLiteral("targetClipSizeMb"), 0).toInt();
    if (val == 10 || val == 20 || val == 50) {
        return val;
    }
    return 0;
}

int ConfigManager::replayDurationSec() const
{
    return std::clamp(value(QStringLiteral("capture"), QStringLiteral("replayDurationSec"), 30).toInt(), 5, 600);
}

int ConfigManager::replayMaxRamMb() const
{
    return std::clamp(value(QStringLiteral("capture"), QStringLiteral("replayMaxRamMb"), 1024).toInt(), 64, 16384);
}

bool ConfigManager::lowVramOptimization() const
{
    return value(QStringLiteral("capture"), QStringLiteral("lowVramOptimization"), true).toBool();
}

bool ConfigManager::hdrEnabled() const
{
    return value(QStringLiteral("capture"), QStringLiteral("hdrEnabled"), false).toBool();
}

bool ConfigManager::hideDesktop() const
{
    return value(QStringLiteral("capture"), QStringLiteral("hideDesktop"), false).toBool();
}

QJsonObject ConfigManager::activeGameSettings() const
{
    return m_root.value(QStringLiteral("games")).toObject().value(m_activeGame).toObject();
}

int ConfigManager::currentReplaySec() const
{
    return std::clamp(activeGameSettings().value(QStringLiteral("replayDurationSec")).toInt(replayDurationSec()), 5, 600);
}

QString ConfigManager::currentOutputDirectory() const
{
    const QString folder = activeGameSettings().value(QStringLiteral("folder")).toString();
    return !folder.isEmpty() && QDir().mkpath(folder) ? folder : outputDirectory();
}

QStringList ConfigManager::gameFolders() const
{
    QStringList folders;
    const QJsonObject games = m_root.value(QStringLiteral("games")).toObject();
    for (const QJsonValue& game : games) {
        const QString folder = game.toObject().value(QStringLiteral("folder")).toString();
        if (!folder.isEmpty() && !folders.contains(folder)) {
            folders.append(folder);
        }
    }
    return folders;
}

bool ConfigManager::hasGameSettings() const
{
    return !m_root.value(QStringLiteral("games")).toObject().isEmpty();
}

QVariantList ConfigManager::gameSettings() const
{
    QVariantList list;
    const QJsonObject games = m_root.value(QStringLiteral("games")).toObject();
    for (auto it = games.constBegin(); it != games.constEnd(); ++it) {
        QVariantMap entry = it.value().toObject().toVariantMap();
        entry.insert(QStringLiteral("game"), it.key());
        list.append(entry);
    }
    return list;
}

void ConfigManager::storeGames(const QJsonObject& games)
{
    m_root.insert(QStringLiteral("games"), games);
    requestSave(QStringLiteral("games"));
    emit gameSettingsChanged();
    emit captureChanged();
}

void ConfigManager::addGame(const QString& game)
{
    QJsonObject games = m_root.value(QStringLiteral("games")).toObject();
    if (game.isEmpty() || games.contains(game)) {
        return;
    }
    games.insert(game, QJsonObject());
    storeGames(games);
}

void ConfigManager::removeGame(const QString& game)
{
    QJsonObject games = m_root.value(QStringLiteral("games")).toObject();
    if (!games.contains(game)) {
        return;
    }
    games.remove(game);
    storeGames(games);
}

void ConfigManager::setGameSetting(const QString& game, const QString& key, const QVariant& value)
{
    QJsonObject games = m_root.value(QStringLiteral("games")).toObject();
    QJsonObject settings = games.value(game).toObject();
    const QJsonValue next = value.isValid() ? QJsonValue::fromVariant(value) : QJsonValue(QJsonValue::Undefined);
    if (!games.contains(game) || settings.value(key) == next) {
        return;
    }
    if (next.isUndefined()) {
        settings.remove(key);
    } else {
        settings.insert(key, next);
    }
    games.insert(game, settings);
    storeGames(games);
}

void ConfigManager::setActiveGame(const QString& game)
{
    if (m_activeGame != game) {
        m_activeGame = game;
        emit captureChanged();
    }
}

bool ConfigManager::disableHwDecodeDuringGame() const
{
    return value(QStringLiteral("capture"), QStringLiteral("disableHwDecodeDuringGame"), true).toBool();
}

QString ConfigManager::encoderPreference() const
{
    return value(QStringLiteral("capture"), QStringLiteral("encoder"), QStringLiteral("auto_gpu")).toString();
}

QString ConfigManager::videoCodec() const
{
    return value(QStringLiteral("capture"), QStringLiteral("codec"), QStringLiteral("h264")).toString();
}

QVariantList ConfigManager::audioTracks() const
{
    QVariantList list;
    const QJsonArray arr = m_root.value(QStringLiteral("audio")).toArray();
    list.reserve(arr.size());
    for (int i = 0; i < arr.size(); ++i) {
        const QJsonObject obj = arr.at(i).toObject();
        QVariantMap item;
        item.insert(QStringLiteral("index"), i);
        item.insert(QStringLiteral("role"), obj.value(QStringLiteral("role")).toString());
        item.insert(QStringLiteral("enabled"), obj.value(QStringLiteral("enabled")).toBool(true));
        item.insert(QStringLiteral("gainDb"), obj.value(QStringLiteral("gainDb")).toDouble(0.0));
        item.insert(QStringLiteral("sourceId"), obj.value(QStringLiteral("sourceId")).toString());
        list.append(item);
    }
    return list;
}

bool ConfigManager::setAudioTrackEnabled(int trackIndex, bool enabled)
{
    QJsonArray arr = m_root.value(QStringLiteral("audio")).toArray();
    if (trackIndex < 0 || trackIndex >= arr.size()) {
        return false;
    }

    QJsonObject obj = arr.at(trackIndex).toObject();
    if (obj.value(QStringLiteral("enabled")).toBool() == enabled) {
        return true;
    }

    obj.insert(QStringLiteral("enabled"), enabled);
    arr[trackIndex] = obj;
    m_root.insert(QStringLiteral("audio"), arr);

    const bool saved = requestSave(QStringLiteral("audio/enabled/%1").arg(trackIndex));
    emit audioChanged();
    emit configChanged(QStringLiteral("audio"), QStringLiteral("track_%1").arg(trackIndex));
    return saved;
}

bool ConfigManager::setAudioTrackGainDb(int trackIndex, double gainDb)
{
    QJsonArray arr = m_root.value(QStringLiteral("audio")).toArray();
    if (trackIndex < 0 || trackIndex >= arr.size()) {
        return false;
    }

    const double clamped = std::clamp(gainDb, -24.0, 12.0);
    QJsonObject obj = arr.at(trackIndex).toObject();
    if (std::abs(obj.value(QStringLiteral("gainDb")).toDouble(0.0) - clamped) < 0.01) {
        return true;
    }

    obj.insert(QStringLiteral("gainDb"), clamped);
    arr[trackIndex] = obj;
    m_root.insert(QStringLiteral("audio"), arr);

    const bool saved = requestSave(QStringLiteral("audio/gain/%1").arg(trackIndex));
    emit audioChanged();
    emit configChanged(QStringLiteral("audio"), QStringLiteral("track_%1").arg(trackIndex));
    return saved;
}

bool ConfigManager::setAudioTrackSourceId(int trackIndex, const QString& sourceId)
{
    QJsonArray arr = m_root.value(QStringLiteral("audio")).toArray();
    if (trackIndex < 0 || trackIndex >= arr.size()) {
        return false;
    }

    const QString trimmed = sourceId.trimmed();
    QJsonObject obj = arr.at(trackIndex).toObject();
    if (obj.value(QStringLiteral("sourceId")).toString() == trimmed) {
        return true;
    }

    obj.insert(QStringLiteral("sourceId"), trimmed);
    arr[trackIndex] = obj;
    m_root.insert(QStringLiteral("audio"), arr);

    const bool saved = requestSave(QStringLiteral("audio/source/%1").arg(trackIndex));
    emit audioChanged();
    emit configChanged(QStringLiteral("audio"), QStringLiteral("track_%1").arg(trackIndex));
    return saved;
}

QString ConfigManager::screenshotFormat() const
{
    return value(QStringLiteral("screenshot"), QStringLiteral("format"), QStringLiteral("png")).toString().toLower();
}

int ConfigManager::screenshotQuality() const
{
    return std::clamp(value(QStringLiteral("screenshot"), QStringLiteral("quality"), 92).toInt(), 10, 100);
}

bool ConfigManager::screenshotAutoCopy() const
{
    return value(QStringLiteral("screenshot"), QStringLiteral("autoCopyToClipboard"), true).toBool();
}

CaptureConfig ConfigManager::toCaptureConfig() const
{
    CaptureConfig cfg;
    cfg.outputDirectory = currentOutputDirectory().toStdString();
    cfg.filenameTemplate = value(QStringLiteral("storage"), QStringLiteral("filenameTemplate"), QStringLiteral("{game}_{date}_{time}")).toString().toStdString();
    // A folder picked for one game needs no folder of the game inside.
    cfg.subfolderByGame = subfolderByGame() && currentOutputDirectory() == outputDirectory();
    const QString capMethod = captureMethod().toLower();
    if (capMethod == QStringLiteral("game_capture")) {
        cfg.method = CaptureMethod::GameCaptureSignedHook;
    } else if (capMethod == QStringLiteral("window_wgc")) {
        cfg.method = CaptureMethod::WindowWgc;
    } else {
        cfg.method = CaptureMethod::DxgiOrWgcMonitor;
    }
    cfg.monitorIndex = monitorIndex();
    cfg.pipewireRestoreToken = pipewireRestoreToken().toStdString();

    const QString enc = encoderPreference();
    cfg.encoderPreference = (enc == QStringLiteral("x264") || enc == QStringLiteral("cpu_x264"))
        ? EncoderPreference::CpuX264
        : EncoderPreference::AutoGpu;

    const QString cdc = videoCodec().toLower();
    if (cdc == QStringLiteral("av1")) {
        cfg.codec = VideoCodec::Av1;
    } else if (cdc == QStringLiteral("hevc") || cdc == QStringLiteral("h265")) {
        cfg.codec = VideoCodec::Hevc;
    } else {
        cfg.codec = VideoCodec::H264;
    }

    cfg.lowVramOptimization = lowVramOptimization();
    cfg.hdrEnabled = hdrEnabled();
    const QJsonObject game = activeGameSettings();
    cfg.fps = std::clamp(game.value(QStringLiteral("fps")).toInt(captureFps()), 15, 240);
    const QString outRes = game.value(QStringLiteral("outputResolution")).toString(outputResolution());
    if (outRes == QStringLiteral("720p")) {
        cfg.outputResolution = OutputResolution::P720;
    } else if (outRes == QStringLiteral("1080p")) {
        cfg.outputResolution = OutputResolution::P1080;
    } else {
        cfg.outputResolution = OutputResolution::Native;
    }
    cfg.targetClipSizeMb = targetClipSizeMb();
    cfg.replayDurationSec = currentReplaySec();
    // Missing until the shortcuts are loaded for the first time, which gives it a key.
    cfg.longReplay = !value(QStringLiteral("hotkeys"), QStringLiteral("saveLongReplay"), QStringLiteral("default")).toString().isEmpty();
    cfg.replayMaxRamMb = replayMaxRamMb();
    cfg.useHybridMp4 = true;

    const QJsonArray audioArr = m_root.value(QStringLiteral("audio")).toArray();
    for (int i = 0; i < std::min<int>(audioArr.size(), 4); ++i) {
        const QJsonObject obj = audioArr.at(i).toObject();
        auto& track = cfg.audioTracks[static_cast<std::size_t>(i)];
        track.trackIndex = i;
        track.enabled = obj.value(QStringLiteral("enabled")).toBool(track.enabled);
        track.gainDb = obj.value(QStringLiteral("gainDb")).toDouble(0.0);
        track.deviceOrProcessId = obj.value(QStringLiteral("sourceId")).toString().toStdString();
        const QString role = obj.value(QStringLiteral("role")).toString();
        if (role == QStringLiteral("chat")) {
            track.role = AudioTrackRole::Chat;
        } else if (role == QStringLiteral("mic")) {
            track.role = AudioTrackRole::Microphone;
        } else if (role == QStringLiteral("system")) {
            track.role = AudioTrackRole::System;
        } else {
            track.role = AudioTrackRole::Game;
        }
        track.enabled = game.value(track.role == AudioTrackRole::Game ? QStringLiteral("gameSound") : role).toBool(track.enabled);
        track.gainDb = std::clamp(game.value(role + QStringLiteral("Gain")).toDouble(track.gainDb), -24.0, 12.0);
    }

    return cfg;
}

QVariant ConfigManager::value(const QString& section, const QString& key, const QVariant& defaultValue) const
{
    const QJsonValue sectionVal = m_root.value(section);
    if (!sectionVal.isObject()) {
        return defaultValue;
    }
    const QJsonObject sectionObj = sectionVal.toObject();
    if (!sectionObj.contains(key)) {
        return defaultValue;
    }
    return sectionObj.value(key).toVariant();
}

bool ConfigManager::setValue(const QString& section, const QString& key, const QVariant& val)
{
    QJsonObject sectionObj = m_root.value(section).toObject();
    const QJsonValue jsonVal = QJsonValue::fromVariant(val);
    if (sectionObj.value(key) == jsonVal) {
        return true;
    }

    sectionObj.insert(key, jsonVal);
    m_root.insert(section, sectionObj);

    const bool saved = requestSave(section + QLatin1Char('/') + key);
    emitSectionSignals(section, key);
    emit configChanged(section, key);
    return saved;
}

bool ConfigManager::setWindowSize(int width, int height)
{
    const int clampedW = std::max(width, kMinWindowWidth);
    const int clampedH = std::max(height, kMinWindowHeight);

    QJsonObject windowObj = m_root.value(QStringLiteral("window")).toObject();
    if (windowObj.value(QStringLiteral("width")).toInt() == clampedW &&
        windowObj.value(QStringLiteral("height")).toInt() == clampedH) {
        return true;
    }

    windowObj.insert(QStringLiteral("width"), clampedW);
    windowObj.insert(QStringLiteral("height"), clampedH);
    m_root.insert(QStringLiteral("window"), windowObj);

    const bool saved = requestSave(QStringLiteral("window/size"));
    emit windowGeometryChanged();
    emit configChanged(QStringLiteral("window"), QStringLiteral("size"));
    return saved;
}

void ConfigManager::emitSectionSignals(const QString& section, const QString& key)
{
    if (section == QStringLiteral("general")) {
        if (key == QStringLiteral("language")) {
            emit languageChanged();
        }
        emit generalChanged();
    } else if (section == QStringLiteral("appearance")) {
        emit appearanceChanged();
    } else if (section == QStringLiteral("storage")) {
        emit storageChanged();
    } else if (section == QStringLiteral("window")) {
        emit windowGeometryChanged();
    } else if (section == QStringLiteral("capture")) {
        emit captureChanged();
    } else if (section == QStringLiteral("screenshot")) {
        emit screenshotChanged();
    } else if (section == QStringLiteral("hotkeys")) {
        emit hotkeysChanged();
    }
}

}
