#include "core/AppCore.h"
#include "capture/ICaptureBackend.h"
#include "core/ConfigManager.h"
#include "core/FilePicker.h"
#include "core/HotkeyManager.h"
#ifdef __linux__
#include "core/LinuxDesktopIntegration.h"
#endif

#include <QRegularExpression>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QQuickWindow>

#include <spdlog/spdlog.h>
#include <algorithm>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <QSettings>
#elif defined(__linux__)
#include <QSaveFile>
#endif

namespace fragman {

QString AppCore::saveReplayShortcut() const
{
    QString sequence = m_hotkeyManager
        ? m_hotkeyManager->displaySequence(HotkeyManager::HotkeyAction::SaveReplay)
        : HotkeyManager::defaultSequence(HotkeyManager::HotkeyAction::SaveReplay);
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
    return m_hotkeyManager && m_hotkeyManager->usesPortalShortcuts() && !m_hotkeyManager->canChangeKeys();
}

bool AppCore::shortcutsUnsupported() const
{
    return m_hotkeyManager && !m_hotkeyManager->usesPortalShortcuts() && !m_hotkeyManager->canChangeKeys();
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
    const int before = m_config->currentReplaySec();
    m_config->setValue(QStringLiteral("capture"), QStringLiteral("replayDurationSec"), clamped);
    // Starting again empties the buffer, which is for nothing while a game uses a length of its own.
    if (m_config->currentReplaySec() != before) {
        syncActiveCaptureConfig(true);
    }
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
    const QString window = QStringLiteral("window_wgc");
    if ((m_config->captureMethod() == window) != (normalized == window)) {
        m_config->setPipewireRestoreToken({});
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
    m_config->setPipewireRestoreToken({});
    m_config->setValue(QStringLiteral("capture"), QStringLiteral("monitorIndex"), clamped);
    syncActiveCaptureConfig(true);
    emit captureStateChanged();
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

    const QString command = desktopExecArgument(launchCommandPath());
    if (command.isEmpty()) {
        return;
    }
    const QString content = QStringLiteral(
        "[Desktop Entry]\n"
        "Type=Application\n"
        "Name=Fragman\n"
        "Exec=%1 --minimized\n"
        "Icon=fragman\n"
        "X-GNOME-Autostart-enabled=true\n").arg(command);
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
    emit metricsChanged();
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
}

void AppCore::browseOutputDirectory()
{
    if (!m_config) {
        return;
    }
    file_picker::open(this, m_mainWindow, {tr("Kayıt Klasörü Seç"), m_config->outputDirectory(), {}, {}},
                      [this](const QString& path) { setOutputDirectory(path); });
}

void AppCore::browseGameFolder(const QString& game)
{
    if (!m_config) {
        return;
    }
    file_picker::open(this, m_mainWindow, {tr("Kayıt Klasörü Seç"), m_config->outputDirectory(), {}, {}},
                      [this, game](const QString& path) {
                          if (!path.trimmed().isEmpty()) {
                              m_config->setGameSetting(game, QStringLiteral("folder"), QDir::cleanPath(path.trimmed()));
                          }
                      });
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

void AppCore::setHideDesktop(bool enabled)
{
    if (!m_config) {
        return;
    }
    m_config->setValue(QStringLiteral("capture"), QStringLiteral("hideDesktop"), enabled);
    updateHiddenDesktop();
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

void AppCore::setLibraryCardSize(int size)
{
    if (m_config) {
        m_config->setValue(QStringLiteral("general"), QStringLiteral("libraryCardSize"), size);
    }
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
    if (!m_hotkeyManager->canChangeKeys()) {
        if (!openSystemShortcutConfig()) {
            showOsdNotification(tr("Kısayolları sistem ayarlarından değiştirin"), QString(), QStringLiteral("info"));
        }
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

void AppCore::resetHotkey(int action)
{
    if (m_hotkeyManager && action >= 0 && action < HotkeyManager::kActionCount) {
        m_hotkeyManager->resetBinding(static_cast<HotkeyManager::HotkeyAction>(action));
    }
}

void AppCore::resetHotkeys()
{
    if (m_hotkeyManager) {
        m_hotkeyManager->resetBindings();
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

bool AppCore::openSystemShortcutConfig()
{
    return m_hotkeyManager && m_hotkeyManager->openSystemShortcutConfig();
}

}
