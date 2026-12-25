#include "capture/AudioLevels.h"

#ifdef FRAGMAN_HAS_LIBOBS

#include <obs.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <mutex>

namespace fragman::audio_levels {

namespace {

constexpr std::size_t kMixes = 6;

std::array<std::atomic<std::uint32_t>, 4> g_mixes{};
std::array<std::atomic<float>, kMixes> g_peaks{};
std::mutex g_mutex;
bool g_running = false;

void onAudio(void* param, std::size_t, audio_data* data)
{
    if (!data) {
        return;
    }
    auto& peak = g_peaks[reinterpret_cast<std::uintptr_t>(param)];
    float highest = peak.load(std::memory_order_relaxed);
    for (std::size_t channel = 0; channel < 2; ++channel) {
        const auto* samples = reinterpret_cast<const float*>(data->data[channel]);
        for (std::uint32_t i = 0; samples && i < data->frames; ++i) {
            highest = std::max(highest, std::abs(samples[i]));
        }
    }
    peak.store(highest, std::memory_order_relaxed);
}

}

void setMixes(const std::array<std::uint32_t, 4>& mixes)
{
    for (std::size_t i = 0; i < mixes.size(); ++i) {
        g_mixes[i].store(mixes[i], std::memory_order_relaxed);
    }
}

std::array<float, 4> takePeaks()
{
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (!g_running && obs_initialized() && obs_get_audio()) {
            for (std::size_t mix = 0; mix < kMixes; ++mix) {
                g_peaks[mix].store(0.0f, std::memory_order_relaxed);
                obs_add_raw_audio_callback(mix, nullptr, &onAudio, reinterpret_cast<void*>(mix));
            }
            g_running = true;
        }
    }
    std::array<float, kMixes> peaks{};
    for (std::size_t mix = 0; mix < kMixes; ++mix) {
        peaks[mix] = g_peaks[mix].exchange(0.0f, std::memory_order_relaxed);
    }
    std::array<float, 4> levels{};
    for (std::size_t i = 0; i < levels.size(); ++i) {
        const std::uint32_t mixes = g_mixes[i].load(std::memory_order_relaxed);
        for (std::size_t mix = 0; mix < kMixes; ++mix) {
            if ((mixes >> mix) & 1U) {
                levels[i] = std::max(levels[i], std::min(1.0f, peaks[mix]));
            }
        }
    }
    return levels;
}

void stop()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_running && obs_initialized()) {
        for (std::size_t mix = 0; mix < kMixes; ++mix) {
            obs_remove_raw_audio_callback(mix, &onAudio, reinterpret_cast<void*>(mix));
        }
    }
    g_running = false;
}

}

#else

namespace fragman::audio_levels {

void setMixes(const std::array<std::uint32_t, 4>&) {}
std::array<float, 4> takePeaks() { return {}; }
void stop() {}

}

#endif
