#pragma once

#include "capture/ICaptureBackend.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// Decides which audio track every running program belongs to.
namespace fragman::audio_routing {

struct ProgramAudio {
    std::uint32_t pid = 0;
    AudioTrackRole role = AudioTrackRole::Game;

    bool operator==(const ProgramAudio&) const = default;
};

// Empty for programs that are never recorded: this one, and mixers that repeat the sound of the others.
std::optional<AudioTrackRole> roleForProgram(std::string_view executablePath);

std::string lowered(std::string_view text);

// What a sound server knows about a program that plays.
struct StreamInfo {
    std::string name;
    std::string binary;
    std::string executable;
    // Id of the sandbox it runs in, empty outside of one.
    std::string sandbox;
};

struct StreamProgram {
    std::string name;
    AudioTrackRole role = AudioTrackRole::Game;
};

std::optional<StreamProgram> programOfStream(const StreamInfo& info);

// Capturing a program also captures everything it started. Drops the entries whose sound another entry already
// carries, and launchers that would pull the sound of a program from a different track into their own.
std::vector<ProgramAudio> withoutOverlaps(
    std::vector<ProgramAudio> programs,
    const std::unordered_map<std::uint32_t, std::uint32_t>& parents);

// Shares the mixes of one track between its programs, so that each has a mix of its own while there are enough.
class MixShare {
public:
    MixShare(std::vector<std::uint32_t> mixes, std::int64_t keepMs);

    // Mix for a program that is making sound now. A program keeps its mix until it has been quiet for keepMs and
    // another one needs it.
    std::uint32_t mixFor(const std::string& program, std::int64_t nowMs);

private:
    struct Entry {
        std::uint32_t mix = 0;
        std::int64_t lastHeardMs = 0;
    };

    std::vector<std::uint32_t> m_mixes;
    std::int64_t m_keepMs = 0;
    std::map<std::string, Entry> m_programs;
};

}
