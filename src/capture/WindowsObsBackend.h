#pragma once

#include "capture/ICaptureBackend.h"
#include "capture/ObsCommon.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>

struct obs_source;
struct obs_output;
struct obs_encoder;

namespace fragman {

namespace process_audio {
class Router;
}

class WindowsObsBackend final : public ICaptureBackend {
public:
    using SelectedEncoderSpec = ObsSelectedEncoderSpec;
    using VideoPipelineSpec = ObsVideoPipelineSpec;
    using ReplayOutputSpec = ObsReplayOutputSpec;
    using RecordingOutputSpec = ObsRecordingOutputSpec;

    static constexpr std::array<std::string_view, 7> kAllowedPlugins{{
        "win-capture",
        "win-wasapi",
        "obs-nvenc",
        "enc-amf",
        "obs-qsv11",
        "obs-x264",
        "obs-ffmpeg",
    }};

    WindowsObsBackend() = default;
    ~WindowsObsBackend() override;

    bool initialize(const CaptureConfig& cfg) override;
    void shutdown() override;
    static void shutdownProcessGlobal();

    bool armReplay(int seconds, int maxRamMb) override;
    void disarmReplay() override;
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
    void setPictureHidden(bool hidden) override;
    bool hdrSwitched() override;
    bool isRecording() const override;
    CaptureHealthSnapshot healthSnapshot() const override;
    bool recoverPipeline() override;

    static bool isPluginAllowed(std::string_view pluginName);
    static SelectedEncoderSpec selectEncoder(const CaptureConfig& cfg, const EncoderCapabilities& caps);
    static VideoPipelineSpec buildVideoSpec(const CaptureConfig& cfg, std::uint32_t monitorW, std::uint32_t monitorH);
    static int computeTargetVideoBitrateKbps(
        int targetSizeMb,
        int durationSec,
        int audioTrackCount,
        int audioBitrateKbpsPerTrack);
    static ReplayOutputSpec buildReplaySpec(const CaptureConfig& cfg, int seconds, int maxRamMb);
    static RecordingOutputSpec buildRecordingSpec(const CaptureConfig& cfg);
    static std::uint32_t computeAudioTrackMask(const CaptureConfig& cfg);
    static std::string sanitizeFilenameComponent(std::string_view raw);
    static std::string buildOutputFilePath(
        const CaptureConfig& cfg,
        std::string_view game,
        std::string_view timestampOverride = {});
    static bool isNonGameProcess(std::string_view exeName);
    static bool evaluateGameCaptureFallback(std::int64_t elapsedMs, bool hasFrame);
    static float gainDbToMultiplier(double gainDb);
    static std::string formatWasapiProcessTarget(
        std::string_view title,
        std::string_view className,
        std::string_view exeName);

private:
    bool armReplayLocked(int seconds, int maxRamMb);
    bool startRecordingLocked();
    bool ensureActivePipeline();
    std::vector<std::string> buildEncoderCandidateListLocked(const SelectedEncoderSpec& encSpec) const;
    bool createVideoEncoderForIdLocked(
        const std::string& encoderId,
        const SelectedEncoderSpec& encSpec,
        int targetVideoKbps,
        int targetMaxKbps);
    bool tryAdvanceFallbackVideoEncoderLocked();
    void releasePipelineIfIdle();
    void destroyActiveObsObjects();
    bool destroyActiveObsObjectsBounded(int timeoutMs = 4000);
    bool verifySignedGameCaptureHook() const;
    bool ensureWinCaptureLoaded();
    std::uint64_t currentLiveFrameCountLocked() const;

    mutable std::timed_mutex m_mutex;
    CaptureConfig m_config;
    std::string m_gameName;
    std::vector<std::string> m_outputPaths;
    EncoderCapabilities m_cachedCaps;
    std::atomic<bool> m_initialized{false};
    std::atomic<bool> m_libobsLoaded{false};
    std::atomic<bool> m_replayArmed{false};
    std::int64_t m_replayArmedAtMs = 0;
    std::atomic<bool> m_recordingActive{false};
    CaptureMethod m_activeMethod = CaptureMethod::DxgiOrWgcMonitor;
    CaptureHealth m_health = CaptureHealth::Idle;
    std::string m_lastError;
    std::string m_activeEncoderId;
    std::string m_activeVideoSourceId;
    std::atomic<bool> m_pictureHidden{false};
    std::uint64_t m_frameCounter = 0;
    mutable std::atomic<std::uint64_t> m_lastKnownFrameCounter{0};
    std::uint64_t m_droppedFrames = 0;
    std::int64_t m_hookStartEpochMs = 0;
    std::int64_t m_lastFrameEpochMs = 0;
    bool m_videoInitialized = false;
    bool m_audioInitialized = false;
    bool m_preferAmfFallback = false;
    bool m_forceMonitorWgc = false;
    // The setting. m_config.hdrEnabled only stays on while the screen shows HDR.
    bool m_hdrWanted = false;
    int m_lastAudioBitrateKbps = 192;
    SelectedEncoderSpec m_activeEncoderSpec;
    std::vector<std::string> m_activeEncoderCandidates;
    std::size_t m_activeEncoderCandidateIdx = 0;
    VideoPipelineSpec m_activeVideoSpec;

    obs_source* m_videoSource = nullptr;
    std::array<obs_source*, 4> m_audioSources{{nullptr, nullptr, nullptr, nullptr}};
    std::shared_ptr<process_audio::Router> m_audioRouter;
    obs_encoder* m_videoEncoder = nullptr;
    obs_encoder* m_masterAudioEncoder = nullptr;
    std::array<obs_encoder*, 4> m_audioEncoders{{nullptr, nullptr, nullptr, nullptr}};
    // Further tracks for the programs on the system track.
    std::vector<obs_encoder*> m_extraAudioEncoders;
    obs_output* m_replayOutput = nullptr;
    // Same encoded frames as m_replayOutput, twice as long.
    obs_output* m_longReplayOutput = nullptr;
    obs_output* m_recordOutput = nullptr;
};

}
