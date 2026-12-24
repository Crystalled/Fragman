#pragma once

#include "capture/ICaptureBackend.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_set>

// Windows capture of the sound of single programs, or of everything except this one.
namespace clipstudio::process_audio {

// Source id of the capture. The "pid" setting selects one program; 0 records everything but this process.
inline constexpr const char* kSourceId = "clipstudio_system_audio_loopback";

bool isSupported();
void registerSource();

struct RoutedTrack {
    bool active = false;
    bool muted = false;
    float gain = 1.0f;
    std::uint32_t mixers = 1;
};

// Follows the programs that play sound and records each of them on the track it belongs to.
class Router {
public:
    // Tracks are indexed by AudioTrackRole. Programs in "claimed" (lower case file names) have a track of their own.
    Router(const std::array<RoutedTrack, 4>& tracks, std::unordered_set<std::string> claimed);
    ~Router();

    Router(const Router&) = delete;
    Router& operator=(const Router&) = delete;

    void setTrack(AudioTrackRole role, float gain, bool muted);

private:
    struct State;
    std::unique_ptr<State> m_state;
};

}
