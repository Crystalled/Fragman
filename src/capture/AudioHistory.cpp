#include "capture/AudioHistory.h"

#include <algorithm>
#include <mutex>

namespace fragman::audio_history {

namespace {

struct Span {
    std::string track;
    std::string program;
    std::int64_t fromMs = 0;
    std::int64_t toMs = 0;
};

constexpr std::int64_t kJoinMs = 3000;
constexpr std::int64_t kKeepMs = 24LL * 60 * 60 * 1000;

std::mutex g_mutex;
std::vector<std::string> g_tracks;
std::vector<Span> g_spans;

}

void setTracks(const std::vector<std::string>& titles)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    g_tracks = titles;
}

void heard(const std::string& track, const std::string& executablePath, std::int64_t atMs)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    for (auto it = g_spans.rbegin(); it != g_spans.rend(); ++it) {
        if (it->track == track && it->program == executablePath) {
            if (atMs >= it->toMs && atMs - it->toMs <= kJoinMs) {
                it->toMs = atMs;
                return;
            }
            break;
        }
    }
    std::erase_if(g_spans, [atMs](const Span& span) { return atMs - span.toMs > kKeepMs; });
    g_spans.push_back({track, executablePath, atMs, atMs});
}

std::map<std::string, std::vector<std::string>> between(std::int64_t fromMs, std::int64_t toMs)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    std::map<std::string, std::map<std::string, std::int64_t>> durations;
    for (const std::string& track : g_tracks) {
        durations[track];
    }
    for (const Span& span : g_spans) {
        const std::int64_t start = std::max(span.fromMs, fromMs);
        const std::int64_t end = std::min(span.toMs, toMs);
        if (start <= end) {
            durations[span.track][span.program] += end - start + 1;
        }
    }
    std::map<std::string, std::vector<std::string>> result;
    for (const auto& [track, programs] : durations) {
        std::vector<std::pair<std::int64_t, std::string>> sorted;
        for (const auto& [program, duration] : programs) {
            sorted.emplace_back(-duration, program);
        }
        std::sort(sorted.begin(), sorted.end());
        auto& names = result[track];
        for (auto& [duration, program] : sorted) {
            names.push_back(std::move(program));
        }
    }
    return result;
}

}
