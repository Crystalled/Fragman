#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

// Remembers which programs were heard on which recorded audio track.
namespace fragman::audio_history {

// Titles of the tracks that follow programs in the running capture.
void setTracks(const std::vector<std::string>& titles);

void heard(const std::string& track, const std::string& executablePath, std::int64_t atMs);

// Programs of every followed track between two moments, the one heard longest first. Quiet tracks have an empty list.
std::map<std::string, std::vector<std::string>> between(std::int64_t fromMs, std::int64_t toMs);

}
