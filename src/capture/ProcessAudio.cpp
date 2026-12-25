#include "capture/ProcessAudio.h"

#if defined(_WIN32) && defined(FRAGMAN_HAS_LIBOBS)

#include "capture/AudioHistory.h"
#include "capture/AudioRouting.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <audiopolicy.h>
#include <mmdeviceapi.h>
#include <tlhelp32.h>

#include <obs.h>
#include <util/platform.h>

#include <spdlog/spdlog.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstring>
#include <map>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

namespace fragman::process_audio {

namespace {

// Channels 0 to 4 belong to the picture and the fixed audio sources.
constexpr std::uint32_t kFirstChannel = 8;
constexpr std::uint32_t kLastChannel = 63;
constexpr DWORD kScanIntervalMs = 400;

class ProcessLoopbackCompletionHandler final : public IActivateAudioInterfaceCompletionHandler, public IAgileObject {
public:
    ProcessLoopbackCompletionHandler()
        : m_doneEvent(CreateEventW(nullptr, TRUE, FALSE, nullptr))
    {
    }

    ~ProcessLoopbackCompletionHandler()
    {
        if (m_client) {
            m_client->Release();
            m_client = nullptr;
        }
        if (m_doneEvent) {
            CloseHandle(m_doneEvent);
            m_doneEvent = nullptr;
        }
    }

    STDMETHOD(QueryInterface)(REFIID riid, void** ppv) override
    {
        if (!ppv) {
            return E_POINTER;
        }
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IActivateAudioInterfaceCompletionHandler)) {
            *ppv = static_cast<IActivateAudioInterfaceCompletionHandler*>(this);
            AddRef();
            return S_OK;
        }
        if (riid == __uuidof(IAgileObject)) {
            *ppv = static_cast<IAgileObject*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }

    STDMETHOD_(ULONG, AddRef)() override
    {
        return static_cast<ULONG>(++m_refCount);
    }

    STDMETHOD_(ULONG, Release)() override
    {
        const long next = --m_refCount;
        if (next == 0) {
            delete this;
            return 0;
        }
        return static_cast<ULONG>(next);
    }

    STDMETHOD(ActivateCompleted)(IActivateAudioInterfaceAsyncOperation* op) override
    {
        if (op) {
            IUnknown* unk = nullptr;
            HRESULT hr = op->GetActivateResult(&m_activateHr, &unk);
            if (SUCCEEDED(hr) && SUCCEEDED(m_activateHr) && unk) {
                unk->QueryInterface(__uuidof(IAudioClient), reinterpret_cast<void**>(&m_client));
                unk->Release();
            }
        }
        if (m_doneEvent) {
            SetEvent(m_doneEvent);
        }
        return S_OK;
    }

    HANDLE doneEvent() const { return m_doneEvent; }
    HRESULT activateHr() const { return m_activateHr; }
    IAudioClient* takeClient()
    {
        IAudioClient* c = m_client;
        m_client = nullptr;
        return c;
    }

private:
    std::atomic<long> m_refCount{1};
    HANDLE m_doneEvent = nullptr;
    HRESULT m_activateHr = E_FAIL;
    IAudioClient* m_client = nullptr;
};

std::int64_t wallClockMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

// Tracks of the running capture, shared by the sources of all programs.
struct SharedMixes {
    struct Track {
        audio_routing::MixShare share;
        std::vector<std::uint32_t> mixes;
        std::vector<std::string> titles;
    };

    std::mutex mutex;
    std::map<AudioTrackRole, Track> tracks;
    std::uint32_t alwaysMask = 0;

    std::uint32_t heard(AudioTrackRole role, const std::string& path)
    {
        const std::int64_t now = wallClockMs();
        std::lock_guard<std::mutex> lock(mutex);
        const auto it = tracks.find(role);
        if (it == tracks.end()) {
            return alwaysMask;
        }
        Track& track = it->second;
        std::string name = path.substr(path.find_last_of("\\/") + 1);
        const std::uint32_t mix = track.share.mixFor(name, now);
        const auto position = std::find(track.mixes.begin(), track.mixes.end(), mix) - track.mixes.begin();
        if (static_cast<std::size_t>(position) < track.titles.size()) {
            audio_history::heard(track.titles[static_cast<std::size_t>(position)], path, now);
        }
        return alwaysMask | (1U << mix);
    }
};

struct ProgramSound {
    std::shared_ptr<SharedMixes> mixes;
    AudioTrackRole role = AudioTrackRole::Game;
    std::string path;
};

struct LoopbackSource {
    std::unique_ptr<ProgramSound> program;
    std::uint64_t lastHeardNs = 0;
    DWORD pid = 0;
    obs_source_t* obsSource = nullptr;
    HANDLE stopEvent = nullptr;
    std::thread worker;
};

// Picks the mix before the first sound of a program is handed over, so that nothing lands on the wrong track.
void noteSound(LoopbackSource* ctx, const std::vector<float>& samples)
{
    constexpr float kAudible = 0.001f;
    constexpr std::uint64_t kEveryNs = 500'000'000ULL;
    const std::uint64_t now = os_gettime_ns();
    if (!ctx->program || (ctx->lastHeardNs != 0 && now - ctx->lastHeardNs < kEveryNs) ||
        std::none_of(samples.begin(), samples.end(), [](float sample) { return std::abs(sample) > kAudible; })) {
        return;
    }
    ctx->lastHeardNs = now;
    const std::uint32_t mask = ctx->program->mixes->heard(ctx->program->role, ctx->program->path);
    if (obs_source_get_audio_mixers(ctx->obsSource) != mask) {
        obs_source_set_audio_mixers(ctx->obsSource, mask);
    }
}

void captureThread(LoopbackSource* ctx)
{
    if (!ctx || !ctx->obsSource) {
        return;
    }
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    HRESULT coHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool shouldUninit = SUCCEEDED(coHr);

    using ActivateAudioInterfaceAsyncFn = HRESULT(WINAPI*)(
        LPCWSTR,
        REFIID,
        PROPVARIANT*,
        IActivateAudioInterfaceCompletionHandler*,
        IActivateAudioInterfaceAsyncOperation**);

    HMODULE mmdev = LoadLibraryW(L"mmdevapi.dll");
    auto activateAsync = mmdev
        ? reinterpret_cast<ActivateAudioInterfaceAsyncFn>(GetProcAddress(mmdev, "ActivateAudioInterfaceAsync"))
        : nullptr;

    if (activateAsync) {
        AUDIOCLIENT_ACTIVATION_PARAMS params{};
        params.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
        params.ProcessLoopbackParams.TargetProcessId = ctx->pid != 0 ? ctx->pid : GetCurrentProcessId();
        params.ProcessLoopbackParams.ProcessLoopbackMode = ctx->pid != 0
            ? PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE
            : PROCESS_LOOPBACK_MODE_EXCLUDE_TARGET_PROCESS_TREE;

        PROPVARIANT pv{};
        pv.vt = VT_BLOB;
        pv.blob.cbSize = sizeof(params);
        pv.blob.pBlobData = reinterpret_cast<BYTE*>(&params);

        auto* handler = new ProcessLoopbackCompletionHandler();
        IActivateAudioInterfaceAsyncOperation* op = nullptr;
        HRESULT hr = activateAsync(
            VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK,
            __uuidof(IAudioClient),
            &pv,
            handler,
            &op);

        IAudioClient* client = nullptr;
        if (SUCCEEDED(hr)) {
            if (WaitForSingleObject(handler->doneEvent(), 3000) == WAIT_OBJECT_0 && SUCCEEDED(handler->activateHr())) {
                client = handler->takeClient();
            }
            if (op) {
                op->Release();
            }
        }
        handler->Release();

        if (client) {
            constexpr UINT32 kSampleRate = 48000;
            constexpr UINT32 kChannels = 2;
            WAVEFORMATEX wf{};
            wf.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
            wf.nChannels = kChannels;
            wf.nSamplesPerSec = kSampleRate;
            wf.wBitsPerSample = 32;
            wf.nBlockAlign = kChannels * 4;
            wf.nAvgBytesPerSec = kSampleRate * wf.nBlockAlign;

            hr = client->Initialize(
                AUDCLNT_SHAREMODE_SHARED,
                AUDCLNT_STREAMFLAGS_LOOPBACK,
                2000000,
                0,
                &wf,
                nullptr);

            if (SUCCEEDED(hr)) {
                IAudioCaptureClient* cap = nullptr;
                hr = client->GetService(__uuidof(IAudioCaptureClient), reinterpret_cast<void**>(&cap));
                if (SUCCEEDED(hr) && cap) {
                    if (SUCCEEDED(client->Start())) {
                        if (ctx->pid == 0) {
                            spdlog::info("[libobs] WASAPI Process Loopback (pre-APO 48kHz stereo) initialized");
                        }
                        std::vector<float> pcmBuf;
                        pcmBuf.reserve(4096 * kChannels);

                        while (WaitForSingleObject(ctx->stopEvent, 10) == WAIT_TIMEOUT) {
                            UINT32 packetFrames = 0;
                            while (SUCCEEDED(cap->GetNextPacketSize(&packetFrames)) && packetFrames > 0) {
                                BYTE* data = nullptr;
                                UINT32 frames = 0;
                                DWORD flags = 0;
                                if (FAILED(cap->GetBuffer(&data, &frames, &flags, nullptr, nullptr))) {
                                    break;
                                }
                                if (frames > 0) {
                                    const std::size_t sampleCount = static_cast<std::size_t>(frames) * kChannels;
                                    pcmBuf.resize(sampleCount);
                                    if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) || !data) {
                                        std::fill(pcmBuf.begin(), pcmBuf.end(), 0.0f);
                                    } else {
                                        std::memcpy(pcmBuf.data(), data, sampleCount * sizeof(float));
                                    }

                                    noteSound(ctx, pcmBuf);
                                    obs_source_audio outAudio{};
                                    outAudio.data[0] = reinterpret_cast<const uint8_t*>(pcmBuf.data());
                                    outAudio.frames = frames;
                                    outAudio.speakers = SPEAKERS_STEREO;
                                    outAudio.format = AUDIO_FORMAT_FLOAT;
                                    outAudio.samples_per_sec = kSampleRate;
                                    const uint64_t durationNs = (static_cast<uint64_t>(frames) * 1000000000ULL) / kSampleRate;
                                    const uint64_t nowNs = os_gettime_ns();
                                    outAudio.timestamp = (nowNs > durationNs) ? (nowNs - durationNs) : nowNs;
                                    obs_source_output_audio(ctx->obsSource, &outAudio);
                                }
                                cap->ReleaseBuffer(frames);
                            }
                        }
                        client->Stop();
                    }
                    cap->Release();
                }
            }
            client->Release();
        }
    }

    if (mmdev) {
        FreeLibrary(mmdev);
    }
    if (shouldUninit) {
        CoUninitialize();
    }
}

std::string utf8(const wchar_t* text)
{
    const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1) {
        return {};
    }
    std::string out(static_cast<std::size_t>(size - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), size, nullptr, nullptr);
    return out;
}

// Programs that hold an audio stream open on any output device.
std::vector<DWORD> programsWithSound(IMMDeviceEnumerator* devices)
{
    std::vector<DWORD> pids;
    IMMDeviceCollection* outputs = nullptr;
    if (FAILED(devices->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &outputs)) || !outputs) {
        return pids;
    }
    UINT outputCount = 0;
    outputs->GetCount(&outputCount);
    for (UINT i = 0; i < outputCount; ++i) {
        IMMDevice* output = nullptr;
        IAudioSessionManager2* manager = nullptr;
        IAudioSessionEnumerator* sessions = nullptr;
        if (SUCCEEDED(outputs->Item(i, &output)) && output &&
            SUCCEEDED(output->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&manager))) &&
            SUCCEEDED(manager->GetSessionEnumerator(&sessions))) {
            int sessionCount = 0;
            sessions->GetCount(&sessionCount);
            for (int s = 0; s < sessionCount; ++s) {
                IAudioSessionControl* control = nullptr;
                IAudioSessionControl2* session = nullptr;
                if (SUCCEEDED(sessions->GetSession(s, &control)) && control &&
                    SUCCEEDED(control->QueryInterface(__uuidof(IAudioSessionControl2), reinterpret_cast<void**>(&session)))) {
                    AudioSessionState state = AudioSessionStateExpired;
                    DWORD pid = 0;
                    if (SUCCEEDED(session->GetState(&state)) && state != AudioSessionStateExpired &&
                        session->IsSystemSoundsSession() != S_OK && SUCCEEDED(session->GetProcessId(&pid)) && pid != 0 &&
                        std::find(pids.begin(), pids.end(), pid) == pids.end()) {
                        pids.push_back(pid);
                    }
                    session->Release();
                }
                if (control) {
                    control->Release();
                }
            }
        }
        if (sessions) {
            sessions->Release();
        }
        if (manager) {
            manager->Release();
        }
        if (output) {
            output->Release();
        }
    }
    outputs->Release();
    return pids;
}

struct ProcessTable {
    std::unordered_map<std::uint32_t, std::uint32_t> parents;
    std::unordered_map<std::uint32_t, std::string> names;
};

std::uint64_t startTime(DWORD pid)
{
    FILETIME created{}, exited{}, kernel{}, user{};
    const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) {
        return 0;
    }
    const bool known = GetProcessTimes(process, &created, &exited, &kernel, &user) != 0;
    CloseHandle(process);
    return known ? (static_cast<std::uint64_t>(created.dwHighDateTime) << 32U) | created.dwLowDateTime : 0;
}

ProcessTable readProcesses(const std::vector<DWORD>& of)
{
    ProcessTable table;
    std::unordered_map<std::uint32_t, std::uint32_t> listed;
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return table;
    }
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry)) {
        listed[entry.th32ProcessID] = entry.th32ParentProcessID;
        table.names[entry.th32ProcessID] = utf8(entry.szExeFile);
    }
    CloseHandle(snapshot);

    // A parent id can belong to a newer process once the real parent is gone.
    for (const DWORD first : of) {
        DWORD pid = first;
        while (!table.parents.contains(pid)) {
            const auto it = listed.find(pid);
            const DWORD parent = it == listed.end() ? 0 : it->second;
            const bool real = parent != 0 && parent != pid && listed.contains(parent) && startTime(parent) <= startTime(pid);
            table.parents[pid] = real ? parent : 0;
            if (!real) {
                break;
            }
            pid = parent;
        }
    }
    return table;
}

std::string executablePath(DWORD pid, const ProcessTable& table)
{
    std::string path;
    if (const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        wchar_t buffer[1024]{};
        DWORD length = 1024;
        if (QueryFullProcessImageNameW(process, 0, buffer, &length)) {
            path = utf8(buffer);
        }
        CloseHandle(process);
    }
    if (path.empty()) {
        if (const auto it = table.names.find(pid); it != table.names.end()) {
            path = it->second;
        }
    }
    return path;
}

// Headset and mixer services play the sound of other programs a second time.
bool isService(DWORD pid, const ProcessTable& table)
{
    const auto parent = table.parents.find(pid);
    const auto name = parent == table.parents.end() ? table.names.end() : table.names.find(parent->second);
    return name != table.names.end() && _stricmp(name->second.c_str(), "services.exe") == 0;
}

const char* roleName(AudioTrackRole role)
{
    return role == AudioTrackRole::Chat ? "chat" : (role == AudioTrackRole::System ? "system" : "game");
}

}

bool isSupported()
{
    static const bool supported = []() {
        using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
        const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
        const auto getVersion = ntdll ? reinterpret_cast<RtlGetVersionFn>(GetProcAddress(ntdll, "RtlGetVersion")) : nullptr;
        OSVERSIONINFOW version{};
        version.dwOSVersionInfoSize = sizeof(version);
        // Recording single programs came with Windows 10 2004.
        return getVersion && getVersion(&version) == 0 && version.dwBuildNumber >= 19041;
    }();
    return supported;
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
    info.get_name = [](void*) -> const char* { return "Fragman System Audio Loopback"; };
    info.create = [](obs_data_t* settings, obs_source_t* source) -> void* {
        auto* ctx = new LoopbackSource();
        ctx->pid = static_cast<DWORD>(obs_data_get_int(settings, "pid"));
        ctx->program.reset(reinterpret_cast<ProgramSound*>(static_cast<std::intptr_t>(obs_data_get_int(settings, "program"))));
        obs_data_set_int(settings, "program", 0);
        ctx->obsSource = source;
        ctx->stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        ctx->worker = std::thread(&captureThread, ctx);
        return ctx;
    };
    info.destroy = [](void* data) {
        auto* ctx = static_cast<LoopbackSource*>(data);
        if (!ctx) {
            return;
        }
        if (ctx->stopEvent) {
            SetEvent(ctx->stopEvent);
        }
        if (ctx->worker.joinable()) {
            ctx->worker.join();
        }
        if (ctx->stopEvent) {
            CloseHandle(ctx->stopEvent);
            ctx->stopEvent = nullptr;
        }
        delete ctx;
    };
    obs_register_source(&info);
    s_registered = true;
}

struct Router::State {
    struct Capture {
        AudioTrackRole role = AudioTrackRole::Game;
        std::uint32_t channel = 0;
        obs_source_t* source = nullptr;
    };

    std::mutex mutex;
    std::array<RoutedTrack, 4> tracks;
    std::shared_ptr<SharedMixes> mixes = std::make_shared<SharedMixes>();
    std::unordered_set<std::string> claimed;
    std::map<std::uint32_t, Capture> captures;
    HANDLE stopEvent = nullptr;
    std::thread worker;

    void scan(IMMDeviceEnumerator* devices)
    {
        const std::vector<DWORD> pids = programsWithSound(devices);
        const ProcessTable processes = readProcesses(pids);
        std::vector<audio_routing::ProgramAudio> programs;
        std::unordered_map<std::uint32_t, std::string> paths;
        for (const DWORD pid : pids) {
            if (pid == GetCurrentProcessId()) {
                continue;
            }
            const std::string path = executablePath(pid, processes);
            std::string file = path.substr(path.find_last_of("\\/") + 1);
            std::transform(file.begin(), file.end(), file.begin(), [](unsigned char ch) {
                return static_cast<char>(std::tolower(ch));
            });
            const auto role = audio_routing::roleForProgram(path);
            if (role && !claimed.contains(file) && !isService(pid, processes)) {
                programs.push_back({pid, *role});
                paths[pid] = path;
            }
        }
        // Tracks that are off still take part, so that their programs are kept out of the others.
        programs = audio_routing::withoutOverlaps(std::move(programs), processes.parents);

        std::lock_guard<std::mutex> lock(mutex);
        for (auto it = captures.begin(); it != captures.end();) {
            const audio_routing::ProgramAudio current{it->first, it->second.role};
            if (std::find(programs.begin(), programs.end(), current) == programs.end()) {
                release(it->second);
                it = captures.erase(it);
            } else {
                ++it;
            }
        }
        for (const audio_routing::ProgramAudio& program : programs) {
            const RoutedTrack& track = tracks[static_cast<std::size_t>(program.role)];
            if (track.active && !captures.contains(program.pid)) {
                start(program, track, paths[program.pid]);
            }
        }
    }

    void start(const audio_routing::ProgramAudio& program, const RoutedTrack& track, const std::string& path)
    {
        std::uint32_t channel = kFirstChannel;
        while (std::any_of(captures.begin(), captures.end(), [channel](const auto& entry) {
            return entry.second.channel == channel;
        })) {
            ++channel;
        }
        if (channel > kLastChannel) {
            return;
        }
        obs_data_t* settings = obs_data_create();
        obs_data_set_int(settings, "pid", program.pid);
        // The source takes the object over while it is created.
        auto* sound = new ProgramSound{mixes, program.role, path};
        obs_data_set_int(settings, "program", static_cast<long long>(reinterpret_cast<std::intptr_t>(sound)));
        obs_source_t* source = obs_source_create_private(
            kSourceId, ("fragman_program_" + std::to_string(program.pid)).c_str(), settings);
        obs_data_release(settings);
        if (!source) {
            return;
        }
        obs_source_set_audio_mixers(source, mixes->alwaysMask);
        obs_source_set_volume(source, track.gain);
        obs_source_set_muted(source, track.muted);
        obs_set_output_source(channel, source);
        captures[program.pid] = Capture{program.role, channel, source};
        spdlog::info("Recording '{}' on the {} track.", path.substr(path.find_last_of("\\/") + 1), roleName(program.role));
    }

    static void release(Capture& capture)
    {
        obs_set_output_source(capture.channel, nullptr);
        obs_source_release(capture.source);
        capture.source = nullptr;
    }

    void run()
    {
        const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        IMMDeviceEnumerator* devices = nullptr;
        if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices))) && devices) {
            do {
                scan(devices);
            } while (WaitForSingleObject(stopEvent, kScanIntervalMs) == WAIT_TIMEOUT);
            devices->Release();
        }
        if (SUCCEEDED(com)) {
            CoUninitialize();
        }
    }
};

Router::Router(const std::array<RoutedTrack, 4>& tracks, std::unordered_set<std::string> claimed,
               std::uint32_t alwaysMask, std::int64_t keepMs)
    : m_state(std::make_unique<State>())
{
    m_state->tracks = tracks;
    m_state->claimed = std::move(claimed);
    m_state->mixes->alwaysMask = alwaysMask;
    std::vector<std::string> titles;
    for (std::size_t i = 0; i < tracks.size(); ++i) {
        if (tracks[i].active) {
            m_state->mixes->tracks.emplace(
                static_cast<AudioTrackRole>(i),
                SharedMixes::Track{audio_routing::MixShare(tracks[i].mixes, keepMs), tracks[i].mixes, tracks[i].titles});
            titles.insert(titles.end(), tracks[i].titles.begin(), tracks[i].titles.end());
        }
    }
    audio_history::setTracks(titles);
    m_state->stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    m_state->worker = std::thread(&State::run, m_state.get());
}

Router::~Router()
{
    SetEvent(m_state->stopEvent);
    m_state->worker.join();
    CloseHandle(m_state->stopEvent);
    for (auto& [pid, capture] : m_state->captures) {
        State::release(capture);
    }
}

void Router::setTrack(AudioTrackRole role, float gain, bool muted)
{
    std::lock_guard<std::mutex> lock(m_state->mutex);
    RoutedTrack& track = m_state->tracks[static_cast<std::size_t>(role)];
    track.gain = gain;
    track.muted = muted;
    for (auto& [pid, capture] : m_state->captures) {
        if (capture.role == role) {
            obs_source_set_volume(capture.source, gain);
            obs_source_set_muted(capture.source, muted);
        }
    }
}

}

#endif
