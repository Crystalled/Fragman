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
#include "core/HotkeyManager.h"
#include "core/ShortcutInhibitor.h"
#include "core/Watchdog.h"
#include "editor/MediaEditorController.h"
#include "library/GameNames.h"

#include <QQuickWindow>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QStorageInfo>
#include <QTimer>

#include <cmath>
#include <spdlog/spdlog.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <utility>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__linux__)
#include <cerrno>
#include <csignal>
#include <unistd.h>
#endif

namespace fragman {

namespace {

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

// Below this a recording ends while its file can still be finished.
constexpr qint64 kNoSpaceBytes = 500LL * 1024 * 1024;

QString libraryPath(const std::string& path)
{
    return QDir::cleanPath(QDir::fromNativeSeparators(QString::fromStdString(path)));
}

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
        (!game_names::isLobby(program) && !game_names::fromKnownProcess(program).isEmpty());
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
    const QString program = QString::fromStdString(active.processName);
    const QString game = game_names::isLobby(program)
        ? QString()
        : game_names::fromWindow(program, QString::fromStdString(active.title), active.isLikelyGame);
    if (!game.isEmpty()) {
        m_gameProcessId = active.processId;
    } else if (m_gameProcessId != 0 && processRuns(m_gameProcessId)) {
        return;
    }
    if (game == m_config->activeGame()) {
        m_gameClosed.invalidate();
        return;
    }
    if (game.isEmpty() && m_captureBackend->isReplayArmed()) {
        // Other settings start the buffer again, so the end of the game stays savable for as long as a clip is.
        if (!m_gameClosed.isValid()) {
            m_gameClosed.start();
        }
        if (m_gameClosed.elapsed() < m_config->currentReplaySec() * 1000LL) {
            return;
        }
    }
    m_gameClosed.invalidate();
    m_gameConfig = m_config->toCaptureConfig();
    m_config->setActiveGame(game);
    updateGameSettingsTimer();
    applyGameSettings();
}

void AppCore::applyGameSettings()
{
    const CaptureConfig before = m_gameConfig;
    m_gameConfig = m_config->toCaptureConfig();
    const CaptureConfig& after = m_gameConfig;
    const auto same = [&](auto member) {
        return std::equal(before.audioTracks.begin(), before.audioTracks.end(), after.audioTracks.begin(),
                          [member](const auto& a, const auto& b) { return a.*member == b.*member; });
    };
    const bool restart = !same(&AudioTrackConfig::enabled) || before.fps != after.fps ||
        before.outputResolution != after.outputResolution || before.replayDurationSec != after.replayDurationSec ||
        before.outputDirectory != after.outputDirectory;
    if (!restart && same(&AudioTrackConfig::gainDb)) {
        return;
    }
    if (m_logger) {
        const QString game = m_config->activeGame();
        m_logger->info("Using the settings of '{}'.", game.isEmpty() ? std::string("every game") : game.toStdString());
    }
    // A volume alone changes without emptying the buffer.
    syncActiveCaptureConfig(restart);
    updateTrayMenuTexts();
    emit captureStateChanged();
}

qint64 AppCore::freeDiskBytes() const
{
    if (!m_config) {
        return -1;
    }
    if (m_options.freeBytes) {
        return m_options.freeBytes(m_config->currentOutputDirectory());
    }
    const QStorageInfo storage(m_config->currentOutputDirectory());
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
    if (!m_captureBackend->isRecording() && !m_reconfigInFlight.load(std::memory_order_acquire) &&
        m_captureBackend->hdrSwitched()) {
        syncActiveCaptureConfig(true);
    }
    if (m_captureBackend->sharingRefused()) {
        stopRefusedCapture();
    }
    m_captureBackend->dropOldReplay();
    qint64 keepFrom = now - m_config->currentReplaySec() * 2000LL;
    if (m_captureBackend->isRecording()) {
        keepFrom = std::min(keepFrom, m_recordingSinceMs);
    }
    while (!m_seenGames.isEmpty() && m_seenGames.first().first < keepFrom) {
        m_seenGames.removeFirst();
    }
}

void AppCore::stopRefusedCapture()
{
    if (m_logger) {
        m_logger->warn("Sharing the screen was not allowed, stopping the capture.");
    }
    if (m_captureBackend->isRecording()) {
        m_captureBackend->stopRecording();
    }
    if (m_captureBackend->isReplayArmed()) {
        m_captureBackend->disarmReplay();
    }
    // Asking again right away would only annoy. The next game or the user turns it on again.
    m_autoArmedByGame = false;
    m_sharingRefused = true;
    showOsdNotification(tr("Ekran paylaşım izni verilmedi"), QString(), QStringLiteral("error"));
    updateTelemetryTimerState();
    updateTrayMenuTexts();
    emit captureStateChanged();
    emit metricsChanged();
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
    if (m_config->isNew()) {
        storeRecommendedEncoding();
        m_captureBackend->initialize(m_config->toCaptureConfig());
    }

    m_screenshotService = std::make_unique<ScreenshotService>(m_config.get(), m_captureBackend.get(), this);

    m_hotkeyManager = std::make_unique<HotkeyManager>(m_config.get(), this);
    m_hotkeyManager->initialize(m_options.enableNativeHotkeys);
    connect(m_hotkeyManager.get(), &HotkeyManager::bindingsChanged, this, &AppCore::hotkeysChanged);
    m_longReplayShortcut = m_hotkeyManager->binding(HotkeyManager::HotkeyAction::SaveLongReplay).valid;
    connect(m_hotkeyManager.get(), &HotkeyManager::bindingsChanged, this, &AppCore::followLongReplayShortcut);
    connect(m_hotkeyManager.get(), &HotkeyManager::conflictsChanged, this, &AppCore::hotkeysChanged);
    connect(m_hotkeyManager.get(), &HotkeyManager::captureStateChanged, this, &AppCore::hotkeyCaptureChanged);
    connect(m_hotkeyManager.get(), &HotkeyManager::captureStateChanged, this, [this]() {
        if (hotkeyCaptureActive() && m_mainWindow) {
            shortcut_inhibitor::hold(m_mainWindow.data());
        } else {
            shortcut_inhibitor::release();
        }
    });
    connect(m_hotkeyManager.get(), &HotkeyManager::bindingRejected, this, [this](const QString& reason) {
        showOsdNotification(reason, QString(), QStringLiteral("error"));
    });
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
        case HotkeyManager::HotkeyAction::EditScreenshot:
            editScreenshot();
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
        emit captureStateChanged();
    });
    connect(m_watchdog.get(), &Watchdog::healthChanged, this, [this](bool) {
        updateTrayMenuTexts();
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

bool AppCore::backendAvailable() const { return m_captureBackend && m_captureBackend->isAvailable(); }
bool AppCore::replayArmed() const { return m_captureBackend && m_captureBackend->isReplayArmed(); }
bool AppCore::recordingActive() const { return m_captureBackend && m_captureBackend->isRecording(); }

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

bool AppCore::toggleReplayArm()
{
    if (!m_captureBackend || !m_captureBackend->isAvailable()) {
        reportCaptureError(tr("Anlık Tekrar başlatılamadı"));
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
        {
            // A change of the settings that still waits must not turn it on again.
            const std::lock_guard<std::mutex> lock(m_reconfigMutex);
            m_reconfigWantReplay = false;
        }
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
    if (!m_captureBackend) {
        return false;
    }
    if (m_options.enableNativeSystemIntegration &&
        ((m_watchdog && m_watchdog->isRecovering()) || m_reconfigInFlight.load(std::memory_order_acquire))) {
        showOsdNotification(tr("Klip kaydedilemedi"), tr("Anlık Tekrar hazırlanıyor"), QStringLiteral("error"));
        return false;
    }
    if (!m_captureBackend->isReplayArmed()) {
        showOsdNotification(tr("Klip kaydedilemedi"), tr("Anlık Tekrar kapalı"), QStringLiteral("error"));
        return false;
    }

    if (const qint64 freeBytes = freeDiskBytes(); freeBytes >= 0 && freeBytes < kNoSpaceBytes) {
        showOsdNotification(tr("Klip kaydedilemedi"), tr("Diskte yer kalmadı"), QStringLiteral("error"));
        return false;
    }

    const CaptureHealthSnapshot before = m_captureBackend->healthSnapshot();
    const int wantedSec = (m_config ? m_config->currentReplaySec() : 60) * (longReplay ? 2 : 1);
    const int bufferedSec = static_cast<int>(before.replayAgeMs / 1000);
    m_shortReplaySec = before.replayAgeMs >= 0 && bufferedSec < wantedSec ? std::max(1, bufferedSec) : 0;
    rememberReplayGame(wantedSec);
    const bool ok = longReplay ? m_captureBackend->saveLongReplay() : m_captureBackend->saveReplay();
    if (m_logger) {
        m_logger->info("Save replay trigger {}.", ok ? "succeeded" : "failed");
    }
    if (!ok) {
        reportCaptureError(tr("Klip kaydedilemedi"));
        return false;
    }
    m_savedReplays.last().path = libraryPath(m_captureBackend->lastOutputPath());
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
    announceReplaySaved();
    return true;
}

void AppCore::announceReplaySaved()
{
    const int settleMs = m_options.customBackend ? 1200 : 0;
    QTimer::singleShot(settleMs, this, &AppCore::rescanLibrary);
    const QString saveLocation = formatDisplaySaveLocation(
        m_config ? m_config->currentOutputDirectory() : QString{});
    showOsdNotification(
        tr("Klip kaydedildi"),
        m_shortReplaySec > 0 ? tr("Anlık tekrar yeni başladı, klip yaklaşık %1 sn").arg(m_shortReplaySec)
                             : tr("%1 konumuna kaydedildi").arg(saveLocation),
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
        reportCaptureError(tr("Klip kaydedilemedi"));
        rescanLibrary();
    }
    if (m_pendingReplaySaves == 0) {
        m_replaySaveTimer->stop();
    }
}

void AppCore::reportCaptureError(const QString& title)
{
    const CaptureHealthSnapshot health = m_captureBackend ? m_captureBackend->healthSnapshot() : CaptureHealthSnapshot{};
    const std::string& reason = health.lastError;
    if (m_logger) {
        m_logger->error("Capture error: {}", reason.empty() ? "no details from the backend" : reason);
    }
    const QString outputDir = m_config ? m_config->currentOutputDirectory() : QString{};
    const QStorageInfo storage(outputDir);
    constexpr qint64 kLowSpaceBytes = 200ll * 1024 * 1024;
    const bool storageProblem = !QFileInfo(outputDir).isWritable() ||
        (storage.isValid() && storage.bytesAvailable() < kLowSpaceBytes);
    showOsdNotification(
        title,
        storageProblem         ? tr("Kayıt klasörünü ve boş alanı kontrol edin")
        : health.finishingFile ? tr("Önceki video hâlâ diske yazılıyor")
                               : QString(),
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
        m_rearmingReplay = true;
        applyReplayModePolicy();
        m_rearmingReplay = false;
        if (!m_captureBackend->isReplayArmed()) {
            scheduleReplayRearm(attempt + 1);
        }
    });
}

bool AppCore::toggleRecording()
{
    if (!m_captureBackend || !m_captureBackend->isAvailable()) {
        reportCaptureError(tr("Kayıt başlatılamadı"));
        return false;
    }
    if (m_options.enableNativeSystemIntegration &&
        ((m_watchdog && m_watchdog->isRecovering()) || m_reconfigInFlight.load(std::memory_order_acquire))) {
        showOsdNotification(tr("Kayıt hazırlanıyor"), QString(), QStringLiteral("info"));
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
        m_savedReplays.append({stoppedAtMs - kFileTimeToleranceMs, m_recordingPath, game, audioPrograms});
        persistPipewireRestoreToken();
        updateTelemetryTimerState();
        m_recordingBeingWritten = m_captureBackend->healthSnapshot().finishingFile;
        QTimer::singleShot(1200, this, &AppCore::awaitRecordingFile);
        if (const qint64 freeBytes = freeDiskBytes(); freeBytes >= 0 && freeBytes < kNoSpaceBytes) {
            showOsdNotification(
                tr("Disk doldu, kayıt durdu"), tr("Buraya kadarki kısım kaydedildi"), QStringLiteral("error"));
        } else if (broken) {
            reportCaptureError(tr("Kayıt yarıda kesildi"));
        } else if (m_recordingBeingWritten) {
            showOsdNotification(tr("Video diske yazılıyor"), tr("Disk yavaş yanıt veriyor"), QStringLiteral("info"));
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
            // Clips saved during the recording change the last path.
            m_recordingPath = libraryPath(m_captureBackend->lastOutputPath());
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
    emit metricsChanged();
    return ok;
}

void AppCore::awaitRecordingFile()
{
    if (m_shuttingDown || !m_captureBackend) {
        return;
    }
    if (m_recordingBeingWritten) {
        if (m_captureBackend->healthSnapshot().finishingFile) {
            QTimer::singleShot(1000, this, &AppCore::awaitRecordingFile);
            return;
        }
        m_recordingBeingWritten = false;
        showOsdNotification(tr("Video kaydedildi"), QString(), QStringLiteral("clip"));
    }
    rescanLibrary();
}

bool AppCore::stopCaptureReconfigWorker()
{
    bool ended = true;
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
                std::chrono::seconds(15),
                [this]() { return m_reconfigExited; });
        }
        if (exited) {
            m_reconfigThread.join();
        } else {
            ended = false;
            m_reconfigThread.detach();
        }
    }
    m_reconfigInFlight.store(false, std::memory_order_release);
    return ended;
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
    m_gameConfig = cfg;

    if (!m_options.enableNativeSystemIntegration) {
        if (!rearmReplayIfActive || !m_captureBackend->isReplayArmed() || m_captureBackend->isRecording()) {
            m_captureBackend->initialize(cfg);
            persistPipewireRestoreToken();
            return;
        }
        if (m_captureBackend->adjustReplay(cfg)) {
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
                    if (jobNeedsRearm && backend->adjustReplay(jobCfg)) {
                        didRearm = true;
                        rearmOk = true;
                    } else if (shouldRearmReplay) {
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
                            } else if (didRearm) {
                                scheduleReplayRearm(0);
                            }
                            retryDeferredReplayArm();
                            updateTelemetryTimerState();
                            emit captureStateChanged();
                            emit metricsChanged();
                        }, Qt::QueuedConnection);
                    }
                }
            });
        }
    }
    m_reconfigCv.notify_one();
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

void AppCore::refreshAudioSources()
{
    if (!m_captureBackend || m_shuttingDown) {
        return;
    }
    if (!m_options.enableNativeSystemIntegration) {
        applyAudioSources(m_captureBackend->enumerateAudioSources());
        return;
    }
    if (m_audioRefreshRunning) {
        m_audioRefreshAgain = true;
        return;
    }
    // A stuck sound server can take seconds to answer.
    m_audioRefreshRunning = true;
    m_audioRefreshPool.start([this, backend = m_captureBackend]() {
        std::vector<AudioSourceInfo> sources = backend->enumerateAudioSources();
        QMetaObject::invokeMethod(this, [this, sources = std::move(sources)]() {
            m_audioRefreshRunning = false;
            applyAudioSources(sources);
            if (std::exchange(m_audioRefreshAgain, false)) {
                refreshAudioSources();
            }
        }, Qt::QueuedConnection);
    });
}

void AppCore::applyAudioSources(const std::vector<AudioSourceInfo>& sources)
{
    if (m_shuttingDown) {
        return;
    }
    QVariantList next;
    QSet<QString> activeDeviceIds;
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
                emit metricsChanged();
            } else if (!m_rearmingReplay) {
                scheduleReplayRearm(0);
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
                emit metricsChanged();
            } else if (!m_rearmingReplay) {
                scheduleReplayRearm(0);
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
        if (!m_captureBackend->isReplayArmed() && !m_sharingRefused) {
            if (m_captureBackend->armReplay(m_config->currentReplaySec(), m_config->replayMaxRamMb())) {
                persistPipewireRestoreToken();
                m_autoArmedByGame = true;
                m_autoArmFailed = false;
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
                emit metricsChanged();
            } else if (!m_autoArmFailed) {
                m_autoArmFailed = true;
                reportCaptureError(tr("Anlık Tekrar başlatılamadı"));
            }
        }
        return;
    }
    m_autoArmFailed = false;
    m_sharingRefused = false;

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
            emit metricsChanged();
        }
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

}
