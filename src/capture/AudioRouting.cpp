#include "capture/AudioRouting.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <string>

namespace fragman::audio_routing {

namespace {

constexpr std::array<std::string_view, 22> kChatPrograms{{
    "discord", "discordptb", "discordcanary", "discorddevelopment", "vesktop", "guilded", "teams", "ms-teams",
    "slack", "ts3client_win64", "ts3client_win32", "teamspeak", "teamspeak3", "mumble", "zoom", "skype",
    "telegram", "whatsapp", "whatsapp.root", "signal", "element", "ventrilo",
}};

constexpr std::array<std::string_view, 54> kDesktopPrograms{{
    "chrome", "msedge", "msedgewebview2", "firefox", "brave", "opera", "opera_gx", "vivaldi", "zen", "librewolf",
    "waterfox", "arc", "iexplore", "spotify", "itunes", "applemusic", "tidal", "deezer", "foobar2000", "winamp",
    "musicbee", "aimp", "vlc", "mpv", "mpc-hc64", "mpc-be64", "potplayermini64", "wmplayer", "microsoft.media.player",
    "video.ui", "explorer", "steam", "steamwebhelper", "epicgameslauncher", "epicwebhelper", "riot client",
    "riotclientservices", "riotclientux", "leagueclient", "leagueclientux", "leagueclientuxrender", "battle.net",
    "eadesktop", "upc", "ubisoftconnect", "galaxyclient", "obs64", "obs32", "wallpaper32", "wallpaper64",
    "code", "windowsterminal", "nvcontainer", "radeonsoftware",
}};

// These play the sound of every other program again, so recording them would mix the tracks.
constexpr std::array<std::string_view, 8> kMixers{{
    "voicemeeter", "voicemeeterpro", "voicemeeter8", "voicemeeter_x64", "voicemeeterpro_x64", "voicemeeter8x64",
    "steelseriessonar", "quantumserver",
}};

template <std::size_t N>
bool contains(const std::array<std::string_view, N>& names, std::string_view name)
{
    return std::find(names.begin(), names.end(), name) != names.end();
}

}

std::optional<AudioTrackRole> roleForProgram(std::string_view executablePath)
{
    std::string path(executablePath);
    std::transform(path.begin(), path.end(), path.begin(), [](unsigned char ch) {
        return ch == '/' ? '\\' : static_cast<char>(std::tolower(ch));
    });
    const std::size_t slash = path.rfind('\\');
    std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
    if (name.ends_with(".exe")) {
        name.resize(name.size() - 4);
    }
    if (name.empty() || name == "fragman" || contains(kMixers, name)) {
        return std::nullopt;
    }
    if (contains(kChatPrograms, name)) {
        return AudioTrackRole::Chat;
    }
    // Per-user desktop apps install under Programs, parts of the system under Windows.
    if (contains(kDesktopPrograms, name) || path.find("\\appdata\\local\\programs\\") != std::string::npos ||
        path.find(":\\windows\\") == 1) {
        return AudioTrackRole::System;
    }
    return AudioTrackRole::Game;
}

std::vector<ProgramAudio> withoutOverlaps(
    std::vector<ProgramAudio> programs,
    const std::unordered_map<std::uint32_t, std::uint32_t>& parents)
{
    const auto startedBy = [&parents](std::uint32_t pid, std::uint32_t ancestor) {
        for (int depth = 0; depth < 32; ++depth) {
            const auto it = parents.find(pid);
            if (it == parents.end() || it->second == 0 || it->second == pid) {
                return false;
            }
            pid = it->second;
            if (pid == ancestor) {
                return true;
            }
        }
        return false;
    };

    std::vector<ProgramAudio> separate;
    for (const ProgramAudio& program : programs) {
        const bool startedOtherTrack = std::any_of(programs.begin(), programs.end(), [&](const ProgramAudio& other) {
            return other.role != program.role && startedBy(other.pid, program.pid);
        });
        if (!startedOtherTrack) {
            separate.push_back(program);
        }
    }
    std::vector<ProgramAudio> result;
    for (const ProgramAudio& program : separate) {
        const bool covered = std::any_of(separate.begin(), separate.end(), [&](const ProgramAudio& other) {
            return other.pid != program.pid && startedBy(program.pid, other.pid);
        });
        if (!covered) {
            result.push_back(program);
        }
    }
    return result;
}

MixShare::MixShare(std::vector<std::uint32_t> mixes, std::int64_t keepMs)
    : m_mixes(std::move(mixes))
    , m_keepMs(keepMs)
{
}

std::uint32_t MixShare::mixFor(const std::string& program, std::int64_t nowMs)
{
    if (const auto known = m_programs.find(program); known != m_programs.end()) {
        known->second.lastHeardMs = nowMs;
        return known->second.mix;
    }
    if (m_mixes.empty()) {
        return 0;
    }
    std::uint32_t chosen = m_mixes.back();
    for (const std::uint32_t mix : m_mixes) {
        const bool taken = std::any_of(m_programs.begin(), m_programs.end(), [&](const auto& entry) {
            return entry.second.mix == mix && nowMs - entry.second.lastHeardMs < m_keepMs;
        });
        if (!taken) {
            chosen = mix;
            std::erase_if(m_programs, [mix](const auto& entry) { return entry.second.mix == mix; });
            break;
        }
    }
    m_programs[program] = Entry{chosen, nowMs};
    return chosen;
}

}
