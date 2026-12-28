#include "capture/ProcessAudio.h"

#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS) && defined(FRAGMAN_HAS_LIBPULSE)

#include "capture/AudioHistory.h"
#include "capture/AudioRouting.h"
#include "capture/ProgramMixes.h"

#include <obs.h>
#include <util/platform.h>

#include <pulse/pulseaudio.h>

#include <spdlog/spdlog.h>

#include <unistd.h>

#include <algorithm>
#include <filesystem>
#include <map>
#include <system_error>
#include <utility>

namespace fragman::process_audio {

namespace {

// Channels 0 to 4 belong to the picture and the fixed audio sources.
constexpr std::uint32_t kFirstChannel = 8;
constexpr std::uint32_t kLastChannel = 63;
constexpr std::uint32_t kSampleRate = 48000;
constexpr std::uint32_t kChannels = 2;
constexpr std::uint32_t kFrameSize = kChannels * sizeof(float);
constexpr pa_usec_t kReconnectUs = 2 * PA_USEC_PER_SEC;

using Properties = std::map<std::string, std::string>;

Properties readProperties(const pa_proplist* list)
{
    static constexpr const char* kNames[] = {
        PA_PROP_APPLICATION_NAME, PA_PROP_APPLICATION_PROCESS_BINARY, PA_PROP_APPLICATION_PROCESS_ID,
        PA_PROP_MEDIA_ROLE, "pipewire.access.portal.app_id", "node.link-group",
    };
    Properties result;
    for (const char* name : kNames) {
        const char* value = list ? pa_proplist_gets(list, name) : nullptr;
        if (value && value[0] != '\0') {
            result[name] = value;
        }
    }
    return result;
}

std::string value(const Properties& properties, const char* name)
{
    const auto it = properties.find(name);
    return it == properties.end() ? std::string() : it->second;
}

}

struct Router::State {
    struct Capture {
        State* owner = nullptr;
        AudioTrackRole role = AudioTrackRole::Game;
        std::string program;
        std::uint32_t sink = PA_INVALID_INDEX;
        std::uint32_t channel = 0;
        obs_source_t* source = nullptr;
        pa_stream* stream = nullptr;
        std::uint64_t lastHeardNs = 0;
    };

    struct Playing {
        std::uint32_t index = PA_INVALID_INDEX;
        std::uint32_t client = PA_INVALID_INDEX;
        std::uint32_t sink = PA_INVALID_INDEX;
        Properties properties;
    };

    std::array<RoutedTrack, 4> tracks;
    ProgramMixes mixes;
    std::unordered_set<std::string> claimed;

    pa_threaded_mainloop* mainloop = nullptr;
    pa_context* context = nullptr;
    pa_time_event* reconnect = nullptr;
    std::map<std::uint32_t, std::unique_ptr<Capture>> captures;
    std::map<std::uint32_t, Properties> clients;
    std::map<std::uint32_t, std::string> monitors;
    std::vector<Playing> playing;
    bool scanning = false;
    bool scanAgain = false;

    void connect()
    {
        context = pa_context_new(pa_threaded_mainloop_get_api(mainloop), "Fragman");
        if (!context) {
            return;
        }
        pa_context_set_state_callback(context, &State::contextChanged, this);
        if (pa_context_connect(context, nullptr, PA_CONTEXT_NOAUTOSPAWN, nullptr) < 0) {
            reconnectLater();
        }
    }

    void disconnect()
    {
        while (!captures.empty()) {
            release(*captures.begin()->second);
            captures.erase(captures.begin());
        }
        if (context) {
            pa_context_set_state_callback(context, nullptr, nullptr);
            pa_context_set_subscribe_callback(context, nullptr, nullptr);
            pa_context_disconnect(context);
            pa_context_unref(context);
            context = nullptr;
        }
        scanning = false;
        scanAgain = false;
    }

    void reconnectLater()
    {
        if (reconnect) {
            return;
        }
        reconnect = pa_context_rttime_new(context, pa_rtclock_now() + kReconnectUs, &State::reconnectNow, this);
    }

    static void reconnectNow(pa_mainloop_api* api, pa_time_event* event, const timeval*, void* userdata)
    {
        auto* self = static_cast<State*>(userdata);
        api->time_free(event);
        self->reconnect = nullptr;
        self->disconnect();
        self->connect();
    }

    static void contextChanged(pa_context* ctx, void* userdata)
    {
        auto* self = static_cast<State*>(userdata);
        switch (pa_context_get_state(ctx)) {
        case PA_CONTEXT_READY:
            pa_context_set_subscribe_callback(ctx, &State::somethingChanged, self);
            finish(pa_context_subscribe(ctx, PA_SUBSCRIPTION_MASK_SINK_INPUT, nullptr, nullptr));
            self->scan();
            break;
        case PA_CONTEXT_FAILED:
        case PA_CONTEXT_TERMINATED:
            self->reconnectLater();
            break;
        default:
            break;
        }
    }

    static void somethingChanged(pa_context*, pa_subscription_event_type_t, std::uint32_t, void* userdata)
    {
        static_cast<State*>(userdata)->scan();
    }

    static void finish(pa_operation* operation)
    {
        if (operation) {
            pa_operation_unref(operation);
        }
    }

    // Asks for the clients, the outputs and what plays now, then follows the changes.
    void scan()
    {
        if (scanning) {
            scanAgain = true;
            return;
        }
        scanning = true;
        scanAgain = false;
        clients.clear();
        monitors.clear();
        playing.clear();
        finish(pa_context_get_client_info_list(context, [](pa_context*, const pa_client_info* info, int, void* userdata) {
            if (info) {
                static_cast<State*>(userdata)->clients[info->index] = readProperties(info->proplist);
            }
        }, this));
        finish(pa_context_get_sink_info_list(context, [](pa_context*, const pa_sink_info* info, int, void* userdata) {
            if (info && info->monitor_source_name) {
                static_cast<State*>(userdata)->monitors[info->index] = info->monitor_source_name;
            }
        }, this));
        finish(pa_context_get_sink_input_info_list(context, [](pa_context*, const pa_sink_input_info* info, int eol, void* userdata) {
            auto* self = static_cast<State*>(userdata);
            if (info) {
                self->playing.push_back({info->index, info->client, info->sink, readProperties(info->proplist)});
            }
            if (eol != 0) {
                self->scanning = false;
                if (eol > 0) {
                    self->update();
                }
                if (self->scanAgain) {
                    self->scan();
                }
            }
        }, this));
    }

    void update()
    {
        std::map<std::uint32_t, std::pair<const Playing*, audio_routing::StreamProgram>> wanted;
        for (const Playing& stream : playing) {
            Properties properties = stream.properties;
            if (const auto client = clients.find(stream.client); client != clients.end()) {
                properties.insert(client->second.begin(), client->second.end());
            }
            if (value(properties, PA_PROP_MEDIA_ROLE) == "event" || properties.contains("node.link-group")) {
                continue;
            }
            const std::string pid = value(properties, PA_PROP_APPLICATION_PROCESS_ID);
            if (pid == std::to_string(getpid())) {
                continue;
            }
            audio_routing::StreamInfo info;
            info.name = value(properties, PA_PROP_APPLICATION_NAME);
            info.binary = value(properties, PA_PROP_APPLICATION_PROCESS_BINARY);
            info.sandbox = value(properties, "pipewire.access.portal.app_id");
            if (!pid.empty() && std::all_of(pid.begin(), pid.end(), [](unsigned char ch) { return ch >= '0' && ch <= '9'; })) {
                std::error_code ec;
                info.executable = std::filesystem::read_symlink("/proc/" + pid + "/exe", ec).string();
            }
            const bool ownTrack = claimed.contains(audio_routing::lowered(info.binary)) ||
                claimed.contains(audio_routing::lowered(info.name));
            const auto program = audio_routing::programOfStream(info);
            if (program && !ownTrack && tracks[static_cast<std::size_t>(program->role)].active) {
                wanted.emplace(stream.index, std::make_pair(&stream, *program));
            }
        }
        for (auto it = captures.begin(); it != captures.end();) {
            const auto now = wanted.find(it->first);
            const bool ended = !it->second->stream || !PA_STREAM_IS_GOOD(pa_stream_get_state(it->second->stream));
            if (now == wanted.end() || ended || now->second.first->sink != it->second->sink ||
                now->second.second.role != it->second->role || now->second.second.name != it->second->program) {
                release(*it->second);
                it = captures.erase(it);
            } else {
                ++it;
            }
        }
        for (const auto& [index, entry] : wanted) {
            if (!captures.contains(index)) {
                start(index, *entry.first, entry.second);
            }
        }
    }

    void start(std::uint32_t index, const Playing& playingStream, const audio_routing::StreamProgram& program)
    {
        const auto monitor = monitors.find(playingStream.sink);
        std::uint32_t channel = kFirstChannel;
        while (std::any_of(captures.begin(), captures.end(), [channel](const auto& entry) {
            return entry.second->channel == channel;
        })) {
            ++channel;
        }
        if (channel > kLastChannel || monitor == monitors.end()) {
            return;
        }
        const pa_sample_spec format{PA_SAMPLE_FLOAT32LE, kSampleRate, kChannels};
        pa_stream* stream = pa_stream_new(context, "Fragman", &format, nullptr);
        if (!stream) {
            return;
        }
        auto capture = std::make_unique<Capture>();
        capture->owner = this;
        capture->role = program.role;
        capture->program = program.name;
        capture->sink = playingStream.sink;
        capture->channel = channel;
        capture->stream = stream;
        const RoutedTrack& track = tracks[static_cast<std::size_t>(program.role)];
        capture->source = obs_source_create_private(kSourceId, ("fragman_program_" + std::to_string(index)).c_str(), nullptr);

        pa_buffer_attr buffer{};
        buffer.maxlength = static_cast<std::uint32_t>(-1);
        buffer.fragsize = kSampleRate / 40 * kFrameSize;
        pa_stream_set_read_callback(stream, &State::soundArrived, capture.get());
        // Once the program is gone the stream has to end instead of moving on to the microphone.
        const auto flags = static_cast<pa_stream_flags_t>(PA_STREAM_ADJUST_LATENCY | PA_STREAM_DONT_MOVE);
        if (!capture->source || pa_stream_set_monitor_stream(stream, index) < 0 ||
            pa_stream_connect_record(stream, monitor->second.c_str(), &buffer, flags) < 0) {
            release(*capture);
            return;
        }
        obs_source_set_audio_mixers(capture->source, mixes.alwaysMask());
        obs_source_set_volume(capture->source, track.gain);
        obs_source_set_muted(capture->source, track.muted);
        obs_set_output_source(channel, capture->source);
        captures[index] = std::move(capture);
        spdlog::info("Recording '{}' on the {} track.", program.name, roleName(program.role));
    }

    static void soundArrived(pa_stream* stream, std::size_t, void* userdata)
    {
        auto* capture = static_cast<Capture*>(userdata);
        const void* data = nullptr;
        std::size_t bytes = 0;
        while (pa_stream_readable_size(stream) > 0 && pa_stream_peek(stream, &data, &bytes) == 0 && bytes > 0) {
            const auto frames = static_cast<std::uint32_t>(bytes / kFrameSize);
            if (data && frames > 0) {
                noteSound(capture->source, capture->owner->mixes, capture->role, capture->program, capture->lastHeardNs,
                          static_cast<const float*>(data), static_cast<std::size_t>(frames) * kChannels);
                obs_source_audio audio{};
                audio.data[0] = static_cast<const std::uint8_t*>(data);
                audio.frames = frames;
                audio.speakers = SPEAKERS_STEREO;
                audio.format = AUDIO_FORMAT_FLOAT;
                audio.samples_per_sec = kSampleRate;
                audio.timestamp = os_gettime_ns() - static_cast<std::uint64_t>(frames) * 1'000'000'000ULL / kSampleRate;
                obs_source_output_audio(capture->source, &audio);
            }
            pa_stream_drop(stream);
        }
    }

    static void release(Capture& capture)
    {
        if (capture.stream) {
            pa_stream_set_read_callback(capture.stream, nullptr, nullptr);
            pa_stream_disconnect(capture.stream);
            pa_stream_unref(capture.stream);
            capture.stream = nullptr;
        }
        if (capture.source) {
            obs_source_t* shown = obs_get_output_source(capture.channel);
            if (shown == capture.source) {
                obs_set_output_source(capture.channel, nullptr);
            }
            obs_source_release(shown);
            obs_source_release(capture.source);
            capture.source = nullptr;
        }
    }
};

bool isSupported()
{
    return true;
}

void registerSource()
{
    static bool s_registered = false;
    if (s_registered) {
        return;
    }
    obs_source_info info{};
    info.id = kSourceId;
    info.type = OBS_SOURCE_TYPE_INPUT;
    info.output_flags = OBS_SOURCE_AUDIO;
    info.get_name = [](void*) -> const char* { return "Fragman Program Audio"; };
    info.create = [](obs_data_t*, obs_source_t* source) -> void* { return source; };
    info.destroy = [](void*) {};
    obs_register_source(&info);
    s_registered = true;
}

Router::Router(const std::array<RoutedTrack, 4>& tracks, std::unordered_set<std::string> claimed,
               std::uint32_t alwaysMask, std::int64_t keepMs)
    : m_state(std::make_unique<State>())
{
    m_state->tracks = tracks;
    m_state->claimed = std::move(claimed);
    m_state->mixes.setAlwaysMask(alwaysMask);
    std::vector<std::string> titles;
    for (std::size_t i = 0; i < tracks.size(); ++i) {
        if (tracks[i].active) {
            m_state->mixes.addTrack(static_cast<AudioTrackRole>(i), tracks[i], keepMs);
            titles.insert(titles.end(), tracks[i].titles.begin(), tracks[i].titles.end());
        }
    }
    audio_history::setTracks(titles);
    m_state->mainloop = pa_threaded_mainloop_new();
    if (m_state->mainloop) {
        m_state->connect();
        pa_threaded_mainloop_start(m_state->mainloop);
    }
}

Router::~Router()
{
    if (!m_state->mainloop) {
        return;
    }
    pa_threaded_mainloop_stop(m_state->mainloop);
    if (m_state->reconnect) {
        pa_threaded_mainloop_get_api(m_state->mainloop)->time_free(m_state->reconnect);
        m_state->reconnect = nullptr;
    }
    m_state->disconnect();
    pa_threaded_mainloop_free(m_state->mainloop);
}

void Router::setTrack(AudioTrackRole role, float gain, bool muted)
{
    if (!m_state->mainloop) {
        return;
    }
    pa_threaded_mainloop_lock(m_state->mainloop);
    RoutedTrack& track = m_state->tracks[static_cast<std::size_t>(role)];
    track.gain = gain;
    track.muted = muted;
    for (const auto& [index, capture] : m_state->captures) {
        if (capture->role == role) {
            obs_source_set_volume(capture->source, gain);
            obs_source_set_muted(capture->source, muted);
        }
    }
    pa_threaded_mainloop_unlock(m_state->mainloop);
}

}

#elif defined(__linux__)

namespace fragman::process_audio {

struct Router::State {};

bool isSupported() { return false; }
void registerSource() {}
Router::Router(const std::array<RoutedTrack, 4>&, std::unordered_set<std::string>, std::uint32_t, std::int64_t) {}
Router::~Router() = default;
void Router::setTrack(AudioTrackRole, float, bool) {}

}

#endif
