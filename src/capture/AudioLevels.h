#pragma once

#include <array>

// Live loudness of the recorded audio tracks, measured on the mixes libobs already produces.
namespace clipstudio::audio_levels {

// Mix of every audio track, -1 for tracks that are not being captured.
void setMixes(const std::array<int, 4>& mixes);

// Highest sample since the previous call for every track, 0 to 1. Starts measuring on first use.
std::array<float, 4> takePeaks();
void stop();

}
