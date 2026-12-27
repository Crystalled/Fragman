#include "capture/ObsCommon.h"

#include "capture/AudioRouting.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <iomanip>
#include <sstream>
#include <thread>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace fragman::obs_common {

namespace {

std::string formatCurrentTimestamp()
{
    const auto now = std::chrono::system_clock::now();
    const std::time_t tt = std::chrono::system_clock::to_time_t(now);
    std::tm localTm{};
#ifdef _WIN32
    localtime_s(&localTm, &tt);
#else
    localtime_r(&tt, &localTm);
#endif
    std::ostringstream oss;
    oss << std::put_time(&localTm, "%Y-%m-%d_%H-%M-%S");
    return oss.str();
}

std::string replaceAll(std::string input, std::string_view from, std::string_view to)
{
    if (from.empty()) {
        return input;
    }
    std::size_t pos = 0;
    while ((pos = input.find(from, pos)) != std::string::npos) {
        input.replace(pos, from.size(), to);
        pos += to.size();
    }
    return input;
}

#ifdef _WIN32
std::string wideToUtf8(const std::wstring& w)
{
    if (w.empty()) {
        return {};
    }
    const int sizeNeeded = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (sizeNeeded <= 0) {
        return {};
    }
    std::string out(static_cast<std::size_t>(sizeNeeded), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), sizeNeeded, nullptr, nullptr);
    return out;
}

std::wstring utf8ToWide(std::string_view utf8)
{
    if (utf8.empty()) {
        return {};
    }
    const int sizeNeeded = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (sizeNeeded <= 0) {
        return {};
    }
    std::wstring out(static_cast<std::size_t>(sizeNeeded), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), sizeNeeded);
    return out;
}

std::string pathToUtf8(const std::filesystem::path& p)
{
    return wideToUtf8(p.wstring());
}

std::filesystem::path pathFromUtf8(std::string_view utf8)
{
    return std::filesystem::path(utf8ToWide(utf8));
}
#else
std::string pathToUtf8(const std::filesystem::path& p)
{
    return p.string();
}

std::filesystem::path pathFromUtf8(std::string_view utf8)
{
    return std::filesystem::path(std::string(utf8));
}
#endif

}

ObsVideoPipelineSpec buildVideoSpec(
    const CaptureConfig& cfg,
    std::uint32_t monitorW,
    std::uint32_t monitorH)
{
    const std::uint32_t rawW = monitorW >= 320 ? monitorW : 1920U;
    const std::uint32_t rawH = monitorH >= 240 ? monitorH : 1080U;
    const std::uint32_t evenW = rawW & ~1U;
    const std::uint32_t evenH = rawH & ~1U;

    std::uint32_t outW = evenW;
    std::uint32_t outH = evenH;
    std::uint32_t maxShortSide = 0;
    if (cfg.outputResolution == OutputResolution::P1080) {
        maxShortSide = 1080U;
    } else if (cfg.outputResolution == OutputResolution::P720) {
        maxShortSide = 720U;
    }

    if (maxShortSide > 0) {
        if (evenW >= evenH) {
            if (evenH > maxShortSide) {
                outH = maxShortSide & ~1U;
                const double scaledW = (static_cast<double>(evenW) * static_cast<double>(outH)) / static_cast<double>(evenH);
                outW = std::max<std::uint32_t>(320U, static_cast<std::uint32_t>(std::llround(scaledW)) & ~1U);
            }
        } else {
            if (evenW > maxShortSide) {
                outW = maxShortSide & ~1U;
                const double scaledH = (static_cast<double>(evenH) * static_cast<double>(outW)) / static_cast<double>(evenW);
                outH = std::max<std::uint32_t>(240U, static_cast<std::uint32_t>(std::llround(scaledH)) & ~1U);
            }
        }
    }

    ObsVideoPipelineSpec spec;
    spec.baseWidth = evenW;
    spec.baseHeight = evenH;
    spec.outputWidth = outW;
    spec.outputHeight = outH;
    spec.fpsNum = static_cast<std::uint32_t>(std::clamp(cfg.fps, 15, 240));
    spec.fpsDen = 1;
    spec.oneToOneCanvas = (outW == evenW && outH == evenH);

    if (cfg.hdrEnabled) {
        spec.pixelFormat = "P010";
        spec.colorSpace = "2100_PQ";
    } else {
        spec.pixelFormat = "NV12";
        spec.colorSpace = "709";
    }
    return spec;
}

const char* x264Preset(bool lowLoad)
{
    if (!lowLoad) {
        return "faster";
    }
    const unsigned threads = std::thread::hardware_concurrency();
    return threads <= 4 ? "ultrafast" : (threads <= 8 ? "superfast" : "veryfast");
}

const char* x264Options(const ObsVideoPipelineSpec& video)
{
    // x264 starts 1.5 threads per core and each one keeps its own frames in memory.
    return std::min(video.outputWidth, video.outputHeight) <= 1080 ? "threads=6" : "";
}

int computeTargetVideoBitrateKbps(
    int targetSizeMb,
    int durationSec,
    int audioTrackCount,
    int audioBitrateKbpsPerTrack)
{
    if (targetSizeMb <= 0) {
        return 0;
    }
    const int safeDuration = std::clamp(durationSec, 5, 600);
    const int safeTracks = std::clamp(audioTrackCount, 0, 6);
    const int safeAudioKbps = std::clamp(audioBitrateKbpsPerTrack, 64, 320);

    const double totalBudgetBits = static_cast<double>(targetSizeMb) * 1000000.0 * 8.0 * 0.86;
    const double totalKbps = totalBudgetBits / (static_cast<double>(safeDuration) * 1000.0);
    const int videoKbps = static_cast<int>(std::floor(totalKbps)) - (safeTracks * safeAudioKbps);
    return std::clamp(videoKbps, 350, 50000);
}

std::uint32_t computeAudioTrackMask(const CaptureConfig& cfg)
{
    std::uint32_t mask = 0;
    for (std::size_t i = 0; i < cfg.audioTracks.size(); ++i) {
        if (cfg.audioTracks[i].enabled) {
            const int idx = std::clamp(cfg.audioTracks[i].trackIndex, 0, 3);
            mask |= (1U << static_cast<unsigned>(idx));
        }
    }
    return mask != 0 ? mask : 1U;
}

ObsReplayOutputSpec buildReplaySpec(
    const CaptureConfig& cfg,
    int seconds,
    int maxRamMb)
{
    ObsReplayOutputSpec spec;
    spec.obsOutputId = "replay_buffer";
    spec.containerFormat = cfg.useHybridMp4 ? "hybrid_mp4" : "matroska";
    spec.maxTimeSec = std::clamp(seconds > 0 ? seconds : cfg.replayDurationSec, 5, 600);
    // A clip with a size limit must not get longer than the bitrate was calculated for.
    spec.extraTimeSec = cfg.targetClipSizeMb > 0 ? 0 : kKeyframeIntervalSec;
    spec.maxRamMb = std::clamp(maxRamMb > 0 ? maxRamMb : cfg.replayMaxRamMb, 64, 16384);
    spec.audioTrackMask = computeAudioTrackMask(cfg);
    return spec;
}

bool onlyReplayDiffers(const CaptureConfig& running, const CaptureConfig& wanted)
{
    // With a size limit the bitrate depends on the length.
    if (wanted.targetClipSizeMb > 0 && running.replayDurationSec != wanted.replayDurationSec) {
        return false;
    }
    CaptureConfig other = running;
    other.outputDirectory = wanted.outputDirectory;
    other.filenameTemplate = wanted.filenameTemplate;
    other.subfolderByGame = wanted.subfolderByGame;
    other.replayDurationSec = wanted.replayDurationSec;
    other.longReplay = wanted.longReplay;
    other.replayMaxRamMb = wanted.replayMaxRamMb;
    if (other == running) {
        return false;
    }
    other.pipewireRestoreToken = wanted.pipewireRestoreToken;
    for (std::size_t i = 0; i < other.audioTracks.size(); ++i) {
        other.audioTracks[i].gainDb = wanted.audioTracks[i].gainDb;
    }
    return other == wanted;
}

std::size_t bestReplay(const std::vector<std::int64_t>& heldMs, std::int64_t wantedMs)
{
    std::size_t best = 0;
    for (std::size_t i = 1; i < heldMs.size(); ++i) {
        if (heldMs[best] < wantedMs ? heldMs[i] > heldMs[best] : heldMs[i] >= wantedMs && heldMs[i] < heldMs[best]) {
            best = i;
        }
    }
    return best;
}

ObsRecordingOutputSpec buildRecordingSpec(const CaptureConfig& cfg)
{
    ObsRecordingOutputSpec spec;
    spec.obsOutputId = "ffmpeg_muxer";
    spec.containerFormat = cfg.useHybridMp4 ? "hybrid_mp4" : "matroska";
    spec.audioTrackMask = computeAudioTrackMask(cfg);
    return spec;
}

std::string sanitizeFilenameComponent(std::string_view raw)
{
    std::string out;
    out.reserve(raw.size());
    for (const char ch : raw) {
        const auto uch = static_cast<unsigned char>(ch);
        if (uch < 0x20 || ch == '<' || ch == '>' || ch == ':' || ch == '"' ||
            ch == '/' || ch == '\\' || ch == '|' || ch == '?' || ch == '*') {
            out.push_back('_');
        } else {
            out.push_back(ch);
        }
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) {
        out.pop_back();
    }
    return out.empty() ? std::string("Desktop") : out;
}

std::string buildOutputFilePath(
    const CaptureConfig& cfg,
    std::string_view game,
    std::string_view timestampOverride,
    const std::vector<std::string>& taken)
{
    const std::string gameName = game.empty() ? std::string("Fragman") : sanitizeFilenameComponent(game);

    const std::string stamp = timestampOverride.empty()
        ? formatCurrentTimestamp()
        : std::string(timestampOverride);
    const std::size_t sep = stamp.find('_');
    const std::string datePart = sep != std::string::npos ? stamp.substr(0, sep) : stamp;
    const std::string timePart = sep != std::string::npos ? stamp.substr(sep + 1) : "00-00-00";

    std::string pattern = cfg.filenameTemplate.empty() ? "{game}_{date}_{time}" : cfg.filenameTemplate;
    pattern = replaceAll(std::move(pattern), "{game}", gameName);
    pattern = replaceAll(std::move(pattern), "{date}", datePart);
    pattern = replaceAll(std::move(pattern), "{time}", timePart);
    pattern = sanitizeFilenameComponent(pattern);
    // libobs fills in what follows a percent sign.
    std::replace(pattern.begin(), pattern.end(), '%', '_');

    std::filesystem::path dir = pathFromUtf8(cfg.outputDirectory.empty() ? std::string_view(".") : std::string_view(cfg.outputDirectory));
    if (cfg.subfolderByGame && !game.empty()) {
        dir /= pathFromUtf8(gameName);
    }
    const std::string ext = cfg.useHybridMp4 ? ".mp4" : ".mkv";
    std::filesystem::path target = dir / pathFromUtf8(pattern + ext);
    std::error_code ec;
    const auto isTaken = [&]() {
        return std::filesystem::exists(target, ec) ||
            std::find(taken.begin(), taken.end(), pathToUtf8(target.lexically_normal())) != taken.end();
    };
    for (int n = 2; n < 1000 && isTaken(); ++n) {
        target = dir / pathFromUtf8(pattern + "_" + std::to_string(n) + ext);
    }
    return pathToUtf8(target.lexically_normal());
}

void rememberOutputPath(std::vector<std::string>& taken, const std::string& path)
{
    constexpr std::size_t kKept = 16;
    taken.push_back(path);
    if (taken.size() > kKept) {
        taken.erase(taken.begin());
    }
}

bool isNonGameProcess(std::string_view exeName)
{
    const std::size_t lastSlash = exeName.find_last_of("/\\");
    std::string_view file = (lastSlash == std::string_view::npos)
        ? exeName
        : exeName.substr(lastSlash + 1);
    if (file.empty()) {
        return true;
    }

    // Browsers, players, launchers and chat apps that also get their own audio track.
    if (audio_routing::roleForProgram(file) != AudioTrackRole::Game) {
        return true;
    }

    std::string lower;
    lower.reserve(file.size());
    for (const char ch : file) {
        lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }

    static constexpr std::array<std::string_view, 103> kNonGameExecutables{{
        "explorer.exe",
        "dwm.exe",
        "shellexperiencehost.exe",
        "searchhost.exe",
        "lockapp.exe",
        "applicationframehost.exe",
        "fragman.exe",
        "chrome.exe",
        "msedge.exe",
        "firefox.exe",
        "brave.exe",
        "opera.exe",
        "discord.exe",
        "code.exe",
        "windowsterminal.exe",
        "fragman",
        "plasmashell",
        "kwin_wayland",
        "kwin_x11",
        "krunner",
        "kscreenlocker_greet",
        "dolphin",
        "nautilus",
        "thunar",
        "konsole",
        "alacritty",
        "kitty",
        "ghostty",
        "wezterm-gui",
        "gnome-terminal-server",
        "firefox",
        "chromium",
        "google-chrome",
        "brave",
        "brave-browser",
        "opera",
        "vivaldi-bin",
        "zen-bin",
        "librewolf",
        "discord",
        "vesktop",
        "slack",
        "telegram-desktop",
        "code",
        "code-oss",
        "codium",
        "cursor",
        "obsidian",
        "systemsettings",
        "org.kde.dolphin",
        "org.kde.konsole",
        "org.kde.plasmashell",
        "spectacle",
        "flameshot",
        "ksnip",
        "gnome-screenshot",
        "satty",
        "swappy",
        "gnome-shell",
        "gnome-control-center",
        "foot",
        "ptyxis",
        "kgx",
        "xterm",
        "haruna",
        "dragon",
        "smplayer",
        "celluloid",
        "totem",
        "showtime",
        "kodi",
        "kodi.bin",
        "gwenview",
        "okular",
        "eog",
        "loupe",
        "evince",
        "papers",
        "feh",
        "imv",
        "nsxiv",
        "vivaldi",
        "floorp",
        "waterfox-bin",
        "thorium-browser",
        "microsoft-edge",
        "helium",
        "kate",
        "kwrite",
        "gedit",
        "gnome-text-editor",
        "soffice.bin",
        "gimp",
        "krita",
        "inkscape",
        "blender",
        "obs",
        "lutris",
        "heroic",
        "krdc",
        "remmina",
        "virt-viewer",
        "virt-manager",
    }};

    for (const std::string_view nonGame : kNonGameExecutables) {
        if (lower == nonGame) {
            return true;
        }
    }
    // Distributions number the shared runtime: electron39.
    return lower.starts_with("electron") && lower.find_first_not_of("0123456789", 8) == std::string::npos;
}

std::string windowsProgramName(std::string_view command)
{
    const std::string_view file = command.substr(command.find_last_of("/\\") + 1);
    if (file.size() <= 4) {
        return {};
    }
    std::string extension(file.substr(file.size() - 4));
    std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return extension == ".exe" ? std::string(file) : std::string();
}

bool evaluateGameCaptureFallback(std::int64_t elapsedMs, bool hasFrame)
{
    return !hasFrame && elapsedMs >= 2000;
}

float gainDbToMultiplier(double gainDb)
{
    const double clamped = std::clamp(gainDb, -24.0, 12.0);
    return static_cast<float>(std::pow(10.0, clamped / 20.0));
}

}
