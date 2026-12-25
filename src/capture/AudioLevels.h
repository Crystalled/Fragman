#pragma once

#include <array>
#include <cstdint>

// Live loudness of the recorded audio tracks, measured on the mixes libobs already produces.
namespace fragman::audio_levels {

// Mixes of every audio track as a bit mask, 0 for tracks that are not being captured.
void setMixes(const std::array<std::uint32_t, 4>& mixes);

// Highest sample since the previous call for every track, 0 to 1. Starts measuring on first use.
std::array<float, 4> takePeaks();
void stop();

}
