#pragma once

#include "capture/AudioRouting.h"
#include "capture/ICaptureBackend.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

struct obs_source;

namespace fragman::process_audio {

struct RoutedTrack;

// Tracks of the running capture, shared by the sources of all programs.
class ProgramMixes {
public:
    void addTrack(AudioTrackRole role, const RoutedTrack& track, std::int64_t keepMs);
    void setAlwaysMask(std::uint32_t mask) { m_alwaysMask = mask; }
    std::uint32_t alwaysMask() const { return m_alwaysMask; }

    // Notes that a program makes sound now and returns the mixes it belongs on.
    std::uint32_t heard(AudioTrackRole role, const std::string& path);

private:
    struct Track {
        audio_routing::MixShare share;
        std::vector<std::uint32_t> mixes;
        std::vector<std::string> titles;
    };

    std::mutex m_mutex;
    std::map<AudioTrackRole, Track> m_tracks;
    std::uint32_t m_alwaysMask = 0;
};

// Picks the mix before the first sound of a program is handed over, so that nothing lands on the wrong track.
void noteSound(obs_source* source, ProgramMixes& mixes, AudioTrackRole role, const std::string& path,
               std::uint64_t& lastHeardNs, const float* samples, std::size_t count);

const char* roleName(AudioTrackRole role);

}
