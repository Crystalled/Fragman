#pragma once

#include "capture/ICaptureBackend.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

// Windows capture of the sound of single programs, or of everything except this one.
namespace fragman::process_audio {

// Source id of the capture. The "pid" setting selects one program; 0 records everything but this process.
inline constexpr const char* kSourceId = "fragman_system_audio_loopback";

bool isSupported();
void registerSource();

struct RoutedTrack {
    bool active = false;
    bool muted = false;
    float gain = 1.0f;
    // Mixes the programs of this track can use and the title of each in the recorded file.
    std::vector<std::uint32_t> mixes;
    std::vector<std::string> titles;
};

// Follows the programs that play sound and records each of them on the track it belongs to.
class Router {
public:
    // Tracks are indexed by AudioTrackRole. Programs in "claimed" (lower case file names) have a track of their own.
    // Every program also plays on the mixes in "alwaysMask". A quiet program keeps its mix for keepMs.
    Router(const std::array<RoutedTrack, 4>& tracks, std::unordered_set<std::string> claimed,
           std::uint32_t alwaysMask, std::int64_t keepMs);
    ~Router();

    Router(const Router&) = delete;
    Router& operator=(const Router&) = delete;

    void setTrack(AudioTrackRole role, float gain, bool muted);

private:
    struct State;
    std::unique_ptr<State> m_state;
};

}
