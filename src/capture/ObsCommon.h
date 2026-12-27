#pragma once

#include "capture/ICaptureBackend.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace fragman {

struct ObsSelectedEncoderSpec {
    std::string obsEncoderId;
    std::string familyLabel;
    VideoCodec codec = VideoCodec::H264;
    bool isHardware = false;
    int bFrames = 0;
    bool lookahead = false;
    bool adaptiveQuantization = false;
    bool vbaq = false;
    int qsvLookaheadDepth = 0;
    int x264Lookahead = 0;
    std::string preset;
    std::string rateControl;
    int qualityParam = 26;
};

struct ObsVideoPipelineSpec {
    std::uint32_t baseWidth = 1920;
    std::uint32_t baseHeight = 1080;
    std::uint32_t outputWidth = 1920;
    std::uint32_t outputHeight = 1080;
    std::uint32_t fpsNum = 60;
    std::uint32_t fpsDen = 1;
    std::string pixelFormat = "NV12";
    std::string colorSpace = "709";
    bool oneToOneCanvas = true;
};

inline constexpr int kKeyframeIntervalSec = 2;

struct ObsReplayOutputSpec {
    std::string obsOutputId = "replay_buffer";
    std::string containerFormat = "hybrid_mp4";
    int maxTimeSec = 60;
    // libobs drops whole groups of pictures, so it is told to keep one more than asked for.
    int extraTimeSec = 0;
    int maxRamMb = 1024;
    std::uint32_t audioTrackMask = 0x07;
};

struct ObsRecordingOutputSpec {
    std::string obsOutputId = "ffmpeg_muxer";
    std::string containerFormat = "hybrid_mp4";
    std::uint32_t audioTrackMask = 0x07;
};

namespace obs_common {

ObsVideoPipelineSpec buildVideoSpec(const CaptureConfig& cfg, std::uint32_t monitorW, std::uint32_t monitorH);
int computeTargetVideoBitrateKbps(
    int targetSizeMb,
    int durationSec,
    int audioTrackCount,
    int audioBitrateKbpsPerTrack);
std::uint32_t computeAudioTrackMask(const CaptureConfig& cfg);
ObsReplayOutputSpec buildReplaySpec(const CaptureConfig& cfg, int seconds, int maxRamMb);
ObsRecordingOutputSpec buildRecordingSpec(const CaptureConfig& cfg);
// True when 'wanted' only differs from 'running' in settings that need another replay buffer but no new encoder.
bool onlyReplayDiffers(const CaptureConfig& running, const CaptureConfig& wanted);
// Index of the shortest buffer that holds the wanted time, or of the longest one when none does.
std::size_t bestReplay(const std::vector<std::int64_t>& heldMs, std::int64_t wantedMs);
const char* x264Preset(bool lowLoad);
const char* x264Options(const ObsVideoPipelineSpec& video);
std::string sanitizeFilenameComponent(std::string_view raw);
// Without a game the file goes to the output folder itself and is named after the app.
// 'taken' are paths that were given out before and may not exist as files yet.
std::string buildOutputFilePath(
    const CaptureConfig& cfg,
    std::string_view game,
    std::string_view timestampOverride = {},
    const std::vector<std::string>& taken = {});
// Keeps the paths given out last.
void rememberOutputPath(std::vector<std::string>& taken, const std::string& path);
bool isNonGameProcess(std::string_view exeName);
// The name of the program that Wine runs, from the start of its command line.
std::string windowsProgramName(std::string_view command);
bool evaluateGameCaptureFallback(std::int64_t elapsedMs, bool hasFrame);
float gainDbToMultiplier(double gainDb);

}

}
