#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace fragman {

enum class CaptureMethod {
    DxgiOrWgcMonitor = 0,
    WindowWgc = 1,
    GameCaptureSignedHook = 2
};

enum class EncoderPreference {
    AutoGpu = 0,
    CpuX264 = 1
};

enum class VideoCodec {
    H264 = 0,
    Hevc = 1,
    Av1 = 2
};

enum class OutputResolution {
    Native = 0,
    P1080 = 1,
    P720 = 2
};

enum class AudioTrackRole {
    Game = 0,
    Chat = 1,
    Microphone = 2,
    System = 3
};

enum class CaptureHealth {
    Idle = 0,
    Healthy = 1,
    Stalled = 2,
    DeviceLost = 3,
    EncoderError = 4,
    HookBlockedFallback = 5,
    PortalPending = 6
};

struct AudioTrackConfig {
    int trackIndex = 0;
    AudioTrackRole role = AudioTrackRole::Game;
    bool enabled = true;
    std::string deviceOrProcessId;
    double gainDb = 0.0;

    bool operator==(const AudioTrackConfig&) const = default;
};

struct CaptureConfig {
    std::string outputDirectory;
    std::string filenameTemplate = "{game}_{date}_{time}";
    bool subfolderByGame = true;

    CaptureMethod method = CaptureMethod::DxgiOrWgcMonitor;
    EncoderPreference encoderPreference = EncoderPreference::AutoGpu;
    VideoCodec codec = VideoCodec::H264;
    bool lowVramOptimization = true;
    bool hdrEnabled = false;

    int fps = 60;
    OutputResolution outputResolution = OutputResolution::Native;
    int targetClipSizeMb = 0;
    int replayDurationSec = 60;
    // Keeps twice the replay length as well, for saveLongReplay.
    bool longReplay = false;
    int replayMaxRamMb = 1024;
    int monitorIndex = 0;
    std::string pipewireRestoreToken;
    bool useHybridMp4 = true;

    std::array<AudioTrackConfig, 4> audioTracks{{
        AudioTrackConfig{0, AudioTrackRole::Game, true, {}, 0.0},
        AudioTrackConfig{1, AudioTrackRole::Chat, true, {}, 0.0},
        AudioTrackConfig{2, AudioTrackRole::Microphone, true, {}, 0.0},
        AudioTrackConfig{3, AudioTrackRole::System, true, {}, 0.0},
    }};

    bool operator==(const CaptureConfig&) const = default;
};

struct AudioSourceInfo {
    std::string id;
    std::string name;
    bool isInput = false;
    bool isProcessLoopback = false;
    bool isDefault = false;
    bool present = true;
};

struct ActiveWindowInfo {
    std::string title;
    std::string processName;
    std::string executablePath;
    int width = 0;
    int height = 0;
    bool isFullscreen = false;
    bool isLikelyGame = false;
    unsigned long processId = 0;
};

struct MonitorInfo {
    int index = 0;
    std::string id;
    std::string name;
    int width = 0;
    int height = 0;
    bool primary = false;
};

struct EncoderCapabilities {
    bool nvencH264 = false;
    bool nvencHevc = false;
    bool nvencAv1 = false;

    bool amfH264 = false;
    bool amfHevc = false;
    bool amfAv1 = false;

    bool qsvH264 = false;
    bool qsvHevc = false;
    bool qsvAv1 = false;

    bool vaapiH264 = false;
    bool vaapiHevc = false;
    bool vaapiAv1 = false;

    bool x264 = true;
    // The screen is drawn by an NVIDIA card, so another one would need every frame copied to it.
    bool nvidiaDisplay = false;

    bool hasNvenc() const { return nvencH264 || nvencHevc || nvencAv1; }
    bool hasAmf() const { return amfH264 || amfHevc || amfAv1; }
    bool hasQsv() const { return qsvH264 || qsvHevc || qsvAv1; }
    bool hasVaapi() const { return vaapiH264 || vaapiHevc || vaapiAv1; }

    std::vector<std::string> supportedLabels() const
    {
        std::vector<std::string> labels;
        if (hasNvenc()) {
            labels.emplace_back("NVENC");
        }
        if (hasAmf()) {
            labels.emplace_back("AMF");
        }
        if (hasQsv()) {
            labels.emplace_back("QSV");
        }
        if (hasVaapi()) {
            labels.emplace_back("VAAPI");
        }
        if (x264) {
            labels.emplace_back("x264");
        }
        return labels;
    }
};

struct CaptureHealthSnapshot {
    CaptureHealth state = CaptureHealth::Idle;
    bool replayActive = false;
    // Length of the video that can be saved, or longer once the buffer is full. -1 when unknown.
    std::int64_t replayAgeMs = -1;
    bool recordingActive = false;
    std::uint64_t frameCounter = 0;
    std::uint64_t droppedFrames = 0;
    std::int64_t lastFrameAgeMs = 0;
    CaptureMethod activeCaptureMethod = CaptureMethod::DxgiOrWgcMonitor;
    std::string lastError;
    std::string activeEncoderId;
    std::string activeVideoSourceId;
    std::uint64_t averageFrameTimeNs = 0;
    std::uint32_t laggedFrames = 0;
    std::uint32_t totalVideoFrames = 0;
    int activeAudioEncoders = 0;
    // The shared screen has another size than the video.
    bool wrongCanvas = false;
    // An earlier recording is still being written. The picture can stand still until then.
    bool finishingFile = false;
    std::uint64_t replaySavesCompleted = 0;
    std::uint64_t replaySavesFailed = 0;
};

class ICaptureBackend {
public:
    virtual ~ICaptureBackend() = default;
    virtual bool initialize(const CaptureConfig& cfg) = 0;
    virtual void shutdown() = 0;
    virtual bool armReplay(int seconds, int maxRamMb) = 0;
    virtual void disarmReplay() = 0;
    // Takes over a new clip length or output folder without losing what is buffered. False when that is not
    // possible and the replay buffer has to start again.
    virtual bool adjustReplay(const CaptureConfig&) { return false; }
    // Frees the buffer adjustReplay kept once the new one holds enough. Called every now and then.
    virtual void dropOldReplay() {}
    // Used for the name and the folder of what is saved from now on, empty outside games.
    virtual void setGameName(const std::string&) {}
    // File of the latest replay or recording.
    virtual std::string lastOutputPath() const { return {}; }
    virtual bool saveReplay() = 0;
    virtual bool saveLongReplay() { return false; }
    virtual bool startRecording() = 0;
    virtual void stopRecording() = 0;
    virtual std::vector<AudioSourceInfo> enumerateAudioSources() = 0;
    virtual std::vector<AudioSourceInfo> enumerateAudioDevicesOnly() { return enumerateAudioSources(); }
    virtual std::vector<MonitorInfo> enumerateMonitors() { return {}; }
    virtual ActiveWindowInfo getActiveWindow() = 0;
    virtual EncoderCapabilities detectHardwareEncoders() = 0;

    virtual bool isAvailable() const { return false; }
    virtual bool isReplayArmed() const { return false; }
    // True when the track is part of the running capture, so it can be muted without starting over.
    virtual bool hasLiveAudioTrack(int) const { return false; }
    virtual bool isRecording() const { return false; }
    // Records black instead of the screen without stopping the capture or its sound.
    virtual void setPictureHidden(bool) {}
    // True after HDR was switched on or off for the screen while it is being captured.
    virtual bool hdrSwitched() { return false; }
    // True once after the user did not allow sharing the screen.
    virtual bool sharingRefused() { return false; }
    virtual CaptureHealthSnapshot healthSnapshot() const { return {}; }
    virtual bool recoverPipeline() { return false; }
    virtual std::string pipewireRestoreToken() const { return {}; }
};

}
