#pragma once

#include "capture/ICaptureBackend.h"
#include "capture/ObsCommon.h"

#include <QObject>

#include <array>
#include <atomic>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

struct obs_source;
struct obs_scene;
struct obs_output;
struct obs_encoder;

namespace fragman {

namespace process_audio {
class Router;
}

class KWinWindowTracker;

class LinuxObsBackend final : public ICaptureBackend {
public:
    using SelectedEncoderSpec = ObsSelectedEncoderSpec;
    using VideoPipelineSpec = ObsVideoPipelineSpec;
    using ReplayOutputSpec = ObsReplayOutputSpec;
    using RecordingOutputSpec = ObsRecordingOutputSpec;

    static constexpr std::array<std::string_view, 9> kAllowedPlugins{{
        "linux-pipewire",
        "linux-pulseaudio",
        "linux-pipewire-audio",
        "linux-capture",
        "linux-vkcapture",
        "obs-ffmpeg",
        "obs-x264",
        "obs-nvenc",
        "obs-qsv11",
    }};

    LinuxObsBackend();
    ~LinuxObsBackend() override;

    bool initialize(const CaptureConfig& cfg) override;
    void shutdown() override;
    static void shutdownProcessGlobal();

    bool armReplay(int seconds, int maxRamMb) override;
    void disarmReplay() override;
    bool adjustReplay(const CaptureConfig& cfg) override;
    void dropOldReplay() override;
    void setGameName(const std::string& game) override;
    std::string lastOutputPath() const override;
    bool saveReplay() override;
    bool saveLongReplay() override;

    bool startRecording() override;
    void stopRecording() override;

    std::vector<AudioSourceInfo> enumerateAudioSources() override;
    std::vector<AudioSourceInfo> enumerateAudioDevicesOnly() override;
    std::vector<MonitorInfo> enumerateMonitors() override;
    ActiveWindowInfo getActiveWindow() override;
    EncoderCapabilities detectHardwareEncoders() override;

    bool isAvailable() const override;
    bool hasLiveAudioTrack(int trackIndex) const override;
    bool isReplayArmed() const override;
    bool isRecording() const override;
    bool sharingRefused() override;
    CaptureHealthSnapshot healthSnapshot() const override;
    bool recoverPipeline() override;
    std::string pipewireRestoreToken() const override;

    static bool isPluginAllowed(std::string_view pluginName);
    static ObsSelectedEncoderSpec selectEncoder(const CaptureConfig& cfg, const EncoderCapabilities& caps);

private:
    bool initializeLocked(const CaptureConfig& cfg);
    bool armReplayLocked(int seconds, int maxRamMb);
    bool startReplayOutputsLocked(int seconds, int maxRamMb);
    void stopReplayOutputsLocked();
    // What a buffer that was started at 'sinceMs' for 'seconds' holds by now.
    static std::int64_t heldMs(std::int64_t sinceMs, std::int64_t seconds);
    std::int64_t oldReplayMsLocked() const;
    // Takes the member itself, it can change until the lock is held.
    bool saveReplayFrom(bool longReplay);
    bool startRecordingLocked();
    bool ensureActivePipeline();
    std::vector<std::string> buildEncoderCandidateListLocked(const SelectedEncoderSpec& encSpec) const;
    bool createVideoEncoderForIdLocked(
        const std::string& encoderId,
        const SelectedEncoderSpec& encSpec,
        int targetVideoKbps,
        int targetMaxKbps);
    bool tryAdvanceFallbackVideoEncoderLocked();
    bool ensureVideoCapturePluginLoadedLocked();
    void capturePipewireRestoreTokenLocked() const;
    void forgetPipewireRestoreTokenLocked();
    void releasePipelineIfIdle();
    void destroyActiveObsObjects();
    bool destroyActiveObsObjectsBounded(int timeoutMs);
    std::uint64_t currentLiveFrameCountLocked() const;
    void parkIdleVideoLocked();
    void followScreenGpuLocked();
    void applyDeferredStopsLocked();
    bool prepareOutputDirectoryLocked(const std::string& directory);
    void updateReplaySaveStateLocked() const;
    void finishPendingReplaySaveLocked();
    bool hasFreeSpaceLocked(const std::string& directory);
    void reportDeadOutputsLocked(CaptureHealthSnapshot& snap) const;

    mutable std::timed_mutex m_mutex;
    mutable std::mutex m_tokenMutex;
    CaptureConfig m_config;
    std::string m_gameName;
    std::vector<std::string> m_outputPaths;
    EncoderCapabilities m_cachedCaps;
    // What the running capture can use, which depends on the graphics card of the screen.
    EncoderCapabilities m_usableCaps;
    std::string m_vaapiPath;
    bool m_vaapiDrawsScreen = true;
    bool m_hdrActive = false;
    mutable std::uint32_t m_streamWidth = 0;
    mutable std::uint32_t m_streamHeight = 0;
    mutable std::atomic<bool> m_wrongCanvas{false};
    mutable std::string m_restoreToken;
    std::atomic<bool> m_initialized{false};
    std::atomic<bool> m_libobsLoaded{false};
    std::atomic<bool> m_replayArmed{false};
    std::int64_t m_replayArmedAtMs = 0;
    int m_replaySec = 0;
    std::int64_t m_oldReplayArmedAtMs = 0;
    int m_oldReplaySec = 0;
    std::int64_t m_replaySavedAtMs = 0;
    std::atomic<bool> m_recordingActive{false};
    std::atomic<bool> m_disarmDeferred{false};
    std::atomic<bool> m_stopRecordingDeferred{false};
    mutable std::deque<std::int64_t> m_replaySavesPending;
    mutable std::uint64_t m_replaySavesSeen = 0;
    mutable std::uint64_t m_replaySaveFailuresSeen = 0;
    bool m_isWayland = false;
    bool m_isX11 = false;
    mutable std::atomic<bool> m_waitingForPortalFrames{false};
    bool m_forceScreenCaptureFallback = false;
    CaptureMethod m_activeMethod = CaptureMethod::DxgiOrWgcMonitor;
    mutable CaptureHealth m_health = CaptureHealth::Idle;
    mutable std::string m_lastError;
    std::string m_activeEncoderId;
    std::string m_activeVideoSourceId;
    std::uint64_t m_frameCounter = 0;
    mutable std::atomic<std::uint64_t> m_lastKnownFrameCounter{0};
    std::uint64_t m_droppedFrames = 0;
    std::int64_t m_hookStartEpochMs = 0;
    std::int64_t m_lastFrameEpochMs = 0;
    bool m_videoInitialized = false;
    bool m_audioInitialized = false;
    int m_lastAudioBitrateKbps = 192;
    SelectedEncoderSpec m_activeEncoderSpec;
    std::vector<std::string> m_activeEncoderCandidates;
    std::size_t m_activeEncoderCandidateIdx = 0;
    VideoPipelineSpec m_activeVideoSpec;

    std::unique_ptr<KWinWindowTracker> m_windowTracker;
    std::unique_ptr<QObject> m_screenWatch;
    void* m_waylandDisplay = nullptr;

    obs_source* m_videoSource = nullptr;
    obs_scene* m_videoScene = nullptr;
    std::array<obs_source*, 4> m_audioSources{{nullptr, nullptr, nullptr, nullptr}};
    obs_encoder* m_videoEncoder = nullptr;
    obs_encoder* m_masterAudioEncoder = nullptr;
    std::array<obs_encoder*, 4> m_audioEncoders{{nullptr, nullptr, nullptr, nullptr}};
    std::vector<obs_encoder*> m_extraAudioEncoders;
    std::shared_ptr<process_audio::Router> m_audioRouter;
    obs_output* m_replayOutput = nullptr;
    // Same encoded frames as m_replayOutput, twice as long.
    obs_output* m_longReplayOutput = nullptr;
    // The buffers from before the length was changed, until the new ones hold as much.
    obs_output* m_oldReplayOutput = nullptr;
    obs_output* m_oldLongReplayOutput = nullptr;
    obs_output* m_recordOutput = nullptr;
};

}
