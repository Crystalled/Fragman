#include "capture/ProgramMixes.h"

#if defined(FRAGMAN_HAS_LIBOBS)

#include "capture/AudioHistory.h"
#include "capture/ProcessAudio.h"

#include <obs.h>
#include <util/platform.h>

#include <algorithm>
#include <chrono>
#include <cmath>

namespace fragman::process_audio {

void ProgramMixes::addTrack(AudioTrackRole role, const RoutedTrack& track, std::int64_t keepMs)
{
    m_tracks.emplace(role, Track{audio_routing::MixShare(track.mixes, keepMs), track.mixes, track.titles});
}

std::uint32_t ProgramMixes::heard(AudioTrackRole role, const std::string& path)
{
    const std::int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto it = m_tracks.find(role);
    if (it == m_tracks.end()) {
        return m_alwaysMask;
    }
    Track& track = it->second;
    const std::string name = path.substr(path.find_last_of("\\/") + 1);
    const std::uint32_t mix = track.share.mixFor(name, now);
    const auto position = std::find(track.mixes.begin(), track.mixes.end(), mix) - track.mixes.begin();
    if (static_cast<std::size_t>(position) < track.titles.size()) {
        audio_history::heard(track.titles[static_cast<std::size_t>(position)], path, now);
    }
    return m_alwaysMask | (1U << mix);
}

void noteSound(obs_source* source, ProgramMixes& mixes, AudioTrackRole role, const std::string& path,
               std::uint64_t& lastHeardNs, const float* samples, std::size_t count)
{
    constexpr float kAudible = 0.001f;
    constexpr std::uint64_t kEveryNs = 500'000'000ULL;
    const std::uint64_t now = os_gettime_ns();
    if ((lastHeardNs != 0 && now - lastHeardNs < kEveryNs) ||
        std::none_of(samples, samples + count, [](float sample) { return std::abs(sample) > kAudible; })) {
        return;
    }
    lastHeardNs = now;
    const std::uint32_t mask = mixes.heard(role, path);
    if (obs_source_get_audio_mixers(source) != mask) {
        obs_source_set_audio_mixers(source, mask);
    }
}

const char* roleName(AudioTrackRole role)
{
    return role == AudioTrackRole::Chat ? "chat" : (role == AudioTrackRole::System ? "system" : "game");
}

}

#endif
