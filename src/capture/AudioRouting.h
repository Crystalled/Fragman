#pragma once

#include "capture/ICaptureBackend.h"

#include <cstdint>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <vector>

// Decides which audio track every running program belongs to.
namespace clipstudio::audio_routing {

struct ProgramAudio {
    std::uint32_t pid = 0;
    AudioTrackRole role = AudioTrackRole::Game;

    bool operator==(const ProgramAudio&) const = default;
};

// Empty for programs that are never recorded: this one, and mixers that repeat the sound of the others.
std::optional<AudioTrackRole> roleForProgram(std::string_view executablePath);

// Capturing a program also captures everything it started. Drops the entries whose sound another entry already
// carries, and launchers that would pull the sound of a program from a different track into their own.
std::vector<ProgramAudio> withoutOverlaps(
    std::vector<ProgramAudio> programs,
    const std::unordered_map<std::uint32_t, std::uint32_t>& parents);

}
