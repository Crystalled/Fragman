#include "capture/WindowsObsBackend.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <iomanip>
#include <memory>
#include <sstream>
#include <thread>
#include <unordered_set>

#include <spdlog/spdlog.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <functiondiscoverykeys_devpkey.h>
#include <wintrust.h>
#include <softpub.h>
#endif

#if defined(_WIN32) && defined(CLIPSTUDIO_HAS_LIBOBS)
#include <obs.h>
#include <util/platform.h>
#endif

namespace clipstudio {

namespace {

std::int64_t steadyNowMs()
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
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

std::string pathToGenericUtf8(const std::filesystem::path& p)
{
    return wideToUtf8(p.generic_wstring());
}

std::filesystem::path pathFromUtf8(std::string_view utf8)
{
    return std::filesystem::path(utf8ToWide(utf8));
}

struct EnumMonitorEntry {
    std::string id;
    std::string name;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    bool primary = false;
};

BOOL CALLBACK collectMonitorInfoProc(HMONITOR handle, HDC, LPRECT rect, LPARAM param)
{
    auto* list = reinterpret_cast<std::vector<EnumMonitorEntry>*>(param);
    if (!list) {
        return FALSE;
    }

    EnumMonitorEntry entry;
    if (rect) {
        entry.width = static_cast<std::uint32_t>(std::max<LONG>(0, rect->right - rect->left));
        entry.height = static_cast<std::uint32_t>(std::max<LONG>(0, rect->bottom - rect->top));
    }

    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(handle, reinterpret_cast<LPMONITORINFO>(&mi))) {
        entry.primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;

        DISPLAY_DEVICEW ifaceDev{};
        ifaceDev.cb = sizeof(ifaceDev);
        if (EnumDisplayDevicesW(mi.szDevice, 0, &ifaceDev, EDD_GET_DEVICE_INTERFACE_NAME) && ifaceDev.DeviceID[0] != L'\0') {
            entry.id = wideToUtf8(ifaceDev.DeviceID);
        } else {
            entry.id = wideToUtf8(mi.szDevice);
        }

        DISPLAY_DEVICEW friendlyDev{};
        friendlyDev.cb = sizeof(friendlyDev);
        if (EnumDisplayDevicesW(mi.szDevice, 0, &friendlyDev, 0) && friendlyDev.DeviceString[0] != L'\0') {
            entry.name = wideToUtf8(friendlyDev.DeviceString);
        } else {
            entry.name = wideToUtf8(mi.szDevice);
        }

        if (entry.width == 0 || entry.height == 0) {
            entry.width = static_cast<std::uint32_t>(std::max<LONG>(0, mi.rcMonitor.right - mi.rcMonitor.left));
            entry.height = static_cast<std::uint32_t>(std::max<LONG>(0, mi.rcMonitor.bottom - mi.rcMonitor.top));
        }
    }

    if (!entry.id.empty()) {
        list->push_back(std::move(entry));
    }
    return TRUE;
}

std::vector<EnumMonitorEntry> queryDesktopMonitors()
{
    std::vector<EnumMonitorEntry> monitors;
    EnumDisplayMonitors(nullptr, nullptr, &collectMonitorInfoProc, reinterpret_cast<LPARAM>(&monitors));
    return monitors;
}

void resolveMonitorSelection(
    int requestedIndex,
    std::string& monitorIdOut,
    std::uint32_t& widthOut,
    std::uint32_t& heightOut)
{
    const std::vector<EnumMonitorEntry> monitors = queryDesktopMonitors();
    if (!monitors.empty()) {
        const std::size_t idx = static_cast<std::size_t>(
            std::clamp(requestedIndex, 0, static_cast<int>(monitors.size()) - 1));
        monitorIdOut = monitors[idx].id;
        widthOut = monitors[idx].width;
        heightOut = monitors[idx].height;
        return;
    }

    monitorIdOut.clear();
    widthOut = static_cast<std::uint32_t>(std::max(0, GetSystemMetrics(SM_CXSCREEN)));
    heightOut = static_cast<std::uint32_t>(std::max(0, GetSystemMetrics(SM_CYSCREEN)));
}
#endif

#if defined(_WIN32) && defined(CLIPSTUDIO_HAS_LIBOBS)
std::atomic<bool> g_obsEncoderFaultDetected{false};
std::atomic<bool> g_obsAmfTextureOomDetected{false};
std::atomic<bool> g_obsDriverWedged{false};

void shutdownObsAtProcessExit()
{
    WindowsObsBackend::shutdownProcessGlobal();
}

void obsDiagnosticLogHandler(int lvl, const char* msg, va_list args, void*)
{
    if (!msg) {
        return;
    }
    char buf[1024]{};
    const int n = std::vsnprintf(buf, sizeof(buf), msg, args);
    if (n <= 0) {
        return;
    }
    const std::string_view text(buf, static_cast<std::size_t>(std::min<int>(n, static_cast<int>(sizeof(buf) - 1))));
    if (text.find("AMF_OUT_OF_MEMORY") != std::string_view::npos ||
        (text.find("texture-amf") != std::string_view::npos && text.find("failed") != std::string_view::npos)) {
        g_obsAmfTextureOomDetected.store(true, std::memory_order_release);
        g_obsEncoderFaultDetected.store(true, std::memory_order_release);
    } else if (text.find("Error encoding with encoder") != std::string_view::npos ||
               text.find("QueryOutput failed") != std::string_view::npos ||
               text.find("SubmitInput timed out") != std::string_view::npos ||
               text.find("SubmitInput failed") != std::string_view::npos ||
               text.find("NVENC Error:") != std::string_view::npos ||
               text.find("Encode failed") != std::string_view::npos ||
               text.find("encode failed") != std::string_view::npos ||
               text.find("MFX_ERR_DEVICE_LOST") != std::string_view::npos ||
               text.find("MFX_ERR_DEVICE_FAILED") != std::string_view::npos) {
        g_obsEncoderFaultDetected.store(true, std::memory_order_release);
    }
    if (lvl <= LOG_ERROR || text.find("WASAPI:") != std::string_view::npos) {
        spdlog::info("[libobs] {}", text);
    }
}

bool canStandardWasapiLoopbackInitialize(const std::string& deviceIdUtf8, HRESULT* outHr = nullptr)
{
    if (outHr) {
        *outHr = S_OK;
    }
    HRESULT coHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool shouldUninit = SUCCEEDED(coHr);
    bool ok = false;
    HRESULT probeHr = E_FAIL;

    IMMDeviceEnumerator* enumerator = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator))) && enumerator) {
        IMMDevice* dev = nullptr;
        if (deviceIdUtf8.empty() || deviceIdUtf8 == "default") {
            probeHr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &dev);
        } else {
            const int wlen = MultiByteToWideChar(CP_UTF8, 0, deviceIdUtf8.c_str(), -1, nullptr, 0);
            if (wlen > 0) {
                std::wstring wid(static_cast<std::size_t>(wlen), L'\0');
                MultiByteToWideChar(CP_UTF8, 0, deviceIdUtf8.c_str(), -1, wid.data(), wlen);
                probeHr = enumerator->GetDevice(wid.c_str(), &dev);
            }
        }
        if (SUCCEEDED(probeHr) && dev) {
            IAudioClient* client = nullptr;
            probeHr = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client));
            if (SUCCEEDED(probeHr) && client) {
                WAVEFORMATEX* wfex = nullptr;
                probeHr = client->GetMixFormat(&wfex);
                if (SUCCEEDED(probeHr) && wfex) {
                    probeHr = client->Initialize(
                        AUDCLNT_SHAREMODE_SHARED,
                        AUDCLNT_STREAMFLAGS_LOOPBACK,
                        2000000,
                        0,
                        wfex,
                        nullptr);
                    ok = SUCCEEDED(probeHr);
                    CoTaskMemFree(wfex);
                }
                client->Release();
            }
            dev->Release();
        }
        enumerator->Release();
    }

    if (shouldUninit) {
        CoUninitialize();
    }
    if (outHr) {
        *outHr = probeHr;
    }
    return ok;
}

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

struct SystemProcessLoopbackSource {
    obs_source_t* obsSource = nullptr;
    HANDLE stopEvent = nullptr;
    std::thread worker;
};

void systemProcessLoopbackThread(SystemProcessLoopbackSource* ctx)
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
        params.ProcessLoopbackParams.TargetProcessId = GetCurrentProcessId();
        params.ProcessLoopbackParams.ProcessLoopbackMode = PROCESS_LOOPBACK_MODE_EXCLUDE_TARGET_PROCESS_TREE;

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
                        spdlog::info("[libobs] WASAPI Process Loopback (pre-APO 48kHz stereo) initialized");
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

void registerSystemProcessLoopbackSource()
{
    static bool s_registered = false;
    if (s_registered) {
        return;
    }
    obs_source_info info{};
    info.id = "clipstudio_system_audio_loopback";
    info.type = OBS_SOURCE_TYPE_INPUT;
    info.output_flags = OBS_SOURCE_AUDIO;
    info.get_name = [](void*) -> const char* { return "ClipStudio System Audio Loopback"; };
    info.create = [](obs_data_t*, obs_source_t* source) -> void* {
        auto* ctx = new SystemProcessLoopbackSource();
        ctx->obsSource = source;
        ctx->stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        ctx->worker = std::thread(&systemProcessLoopbackThread, ctx);
        return ctx;
    };
    info.destroy = [](void* data) {
        auto* ctx = static_cast<SystemProcessLoopbackSource*>(data);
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

void stopAndReleaseObsOutput(obs_output_t*& output, bool allowFastForceStop = false)
{
    if (!output) {
        return;
    }
    if (obs_output_active(output)) {
        obs_output_stop(output);
        const int gracefulPolls = allowFastForceStop ? 8 : 150;
        for (int i = 0; i < gracefulPolls && obs_output_active(output); ++i) {
            Sleep(15);
        }
        if (obs_output_active(output)) {
            obs_output_force_stop(output);
            const int forcePolls = allowFastForceStop ? 60 : 100;
            for (int i = 0; i < forcePolls && obs_output_active(output); ++i) {
                Sleep(15);
            }
        }
    }
    obs_output_release(output);
    output = nullptr;
}
#endif

}

WindowsObsBackend::~WindowsObsBackend()
{
    shutdown();
}

bool WindowsObsBackend::isPluginAllowed(std::string_view pluginName)
{
    std::string normalized(pluginName);
    if (normalized.size() > 4 && normalized.substr(normalized.size() - 4) == ".dll") {
        normalized.resize(normalized.size() - 4);
    }
    for (const std::string_view allowed : kAllowedPlugins) {
        if (normalized == allowed) {
            return true;
        }
    }
    return false;
}

WindowsObsBackend::SelectedEncoderSpec WindowsObsBackend::selectEncoder(
    const CaptureConfig& cfg,
    const EncoderCapabilities& caps)
{
    SelectedEncoderSpec spec;
    const bool lowVram = cfg.lowVramOptimization;

    auto resolveCodecForFamily = [&](bool hasH264, bool hasHevc, bool hasAv1) -> VideoCodec {
        if (cfg.codec == VideoCodec::Av1 && hasAv1) {
            return VideoCodec::Av1;
        }
        if ((cfg.codec == VideoCodec::Av1 || cfg.codec == VideoCodec::Hevc || cfg.hdrEnabled) && hasHevc) {
            return VideoCodec::Hevc;
        }
        if (cfg.hdrEnabled && hasAv1) {
            return VideoCodec::Av1;
        }
        if (hasH264) {
            return VideoCodec::H264;
        }
        if (hasHevc) {
            return VideoCodec::Hevc;
        }
        if (hasAv1) {
            return VideoCodec::Av1;
        }
        return VideoCodec::H264;
    };

    if (cfg.encoderPreference == EncoderPreference::AutoGpu) {
        if (caps.hasNvenc()) {
            spec.familyLabel = "NVENC";
            spec.isHardware = true;
            spec.codec = resolveCodecForFamily(caps.nvencH264, caps.nvencHevc, caps.nvencAv1);
            switch (spec.codec) {
            case VideoCodec::Av1:
                spec.obsEncoderId = "jim_av1_nvenc";
                break;
            case VideoCodec::Hevc:
                spec.obsEncoderId = "jim_hevc_nvenc";
                break;
            case VideoCodec::H264:
            default:
                spec.obsEncoderId = "jim_nvenc";
                break;
            }
            spec.preset = lowVram ? "p4" : "p5";
            spec.bFrames = lowVram ? 0 : 2;
            spec.lookahead = false;
            spec.adaptiveQuantization = !lowVram;
            spec.rateControl = "CQP";
            spec.qualityParam = (spec.codec == VideoCodec::Av1 ? 30 : 26);
            return spec;
        }

        if (caps.hasAmf()) {
            spec.familyLabel = "AMF";
            spec.isHardware = true;
            spec.codec = resolveCodecForFamily(caps.amfH264, caps.amfHevc, caps.amfAv1);
            switch (spec.codec) {
            case VideoCodec::Av1:
                spec.obsEncoderId = "av1_texture_amf";
                break;
            case VideoCodec::Hevc:
                spec.obsEncoderId = "h265_texture_amf";
                break;
            case VideoCodec::H264:
            default:
                spec.obsEncoderId = "h264_texture_amf";
                break;
            }
            spec.preset = lowVram ? "speed" : "balanced";
            spec.bFrames = lowVram ? 0 : 2;
            spec.lookahead = false;
            spec.vbaq = !lowVram;
            spec.rateControl = "CQP";
            spec.qualityParam = (spec.codec == VideoCodec::Av1 ? 30 : 26);
            return spec;
        }

        if (caps.hasQsv()) {
            spec.familyLabel = "QSV";
            spec.isHardware = true;
            spec.codec = resolveCodecForFamily(caps.qsvH264, caps.qsvHevc, caps.qsvAv1);
            switch (spec.codec) {
            case VideoCodec::Av1:
                spec.obsEncoderId = "obs_qsv11_av1";
                break;
            case VideoCodec::Hevc:
                spec.obsEncoderId = "obs_qsv11_hevc";
                break;
            case VideoCodec::H264:
            default:
                spec.obsEncoderId = "obs_qsv11_v2";
                break;
            }
            spec.preset = lowVram ? "TU4" : "TU4";
            spec.bFrames = lowVram ? 0 : 2;
            spec.lookahead = false;
            spec.qsvLookaheadDepth = lowVram ? 0 : 15;
            spec.rateControl = "ICQ";
            spec.qualityParam = 26;
            return spec;
        }
    }

    spec.obsEncoderId = "obs_x264";
    spec.familyLabel = "x264";
    spec.codec = VideoCodec::H264;
    spec.isHardware = false;
    spec.preset = lowVram ? "veryfast" : "faster";
    spec.bFrames = lowVram ? 0 : 2;
    spec.lookahead = false;
    spec.x264Lookahead = lowVram ? 0 : 20;
    spec.rateControl = "CRF";
    spec.qualityParam = 25;
    return spec;
}

WindowsObsBackend::VideoPipelineSpec WindowsObsBackend::buildVideoSpec(
    const CaptureConfig& cfg,
    std::uint32_t monitorW,
    std::uint32_t monitorH)
{
    return obs_common::buildVideoSpec(cfg, monitorW, monitorH);
}

int WindowsObsBackend::computeTargetVideoBitrateKbps(
    int targetSizeMb,
    int durationSec,
    int audioTrackCount,
    int audioBitrateKbpsPerTrack)
{
    return obs_common::computeTargetVideoBitrateKbps(targetSizeMb, durationSec, audioTrackCount, audioBitrateKbpsPerTrack);
}

std::uint32_t WindowsObsBackend::computeAudioTrackMask(const CaptureConfig& cfg)
{
    return obs_common::computeAudioTrackMask(cfg);
}

WindowsObsBackend::ReplayOutputSpec WindowsObsBackend::buildReplaySpec(
    const CaptureConfig& cfg,
    int seconds,
    int maxRamMb)
{
    return obs_common::buildReplaySpec(cfg, seconds, maxRamMb);
}

WindowsObsBackend::RecordingOutputSpec WindowsObsBackend::buildRecordingSpec(const CaptureConfig& cfg)
{
    return obs_common::buildRecordingSpec(cfg);
}

std::string WindowsObsBackend::sanitizeFilenameComponent(std::string_view raw)
{
    return obs_common::sanitizeFilenameComponent(raw);
}

std::string WindowsObsBackend::buildOutputFilePath(
    const CaptureConfig& cfg,
    const ActiveWindowInfo& activeWin,
    std::string_view timestampOverride)
{
    return obs_common::buildOutputFilePath(cfg, activeWin, timestampOverride);
}

bool WindowsObsBackend::isNonGameProcess(std::string_view exeName)
{
    return obs_common::isNonGameProcess(exeName);
}

bool WindowsObsBackend::evaluateGameCaptureFallback(std::int64_t elapsedMs, bool hasFrame)
{
    return obs_common::evaluateGameCaptureFallback(elapsedMs, hasFrame);
}

float WindowsObsBackend::gainDbToMultiplier(double gainDb)
{
    return obs_common::gainDbToMultiplier(gainDb);
}

std::string WindowsObsBackend::formatWasapiProcessTarget(
    std::string_view title,
    std::string_view className,
    std::string_view exeName)
{
    auto escapeToken = [](std::string_view raw) {
        std::string out = replaceAll(std::string(raw), "#", "#22");
        return replaceAll(std::move(out), ":", "#3A");
    };
    return escapeToken(title) + ":" + escapeToken(className) + ":" + escapeToken(exeName);
}

bool WindowsObsBackend::initialize(const CaptureConfig& cfg)
{
    std::unique_lock<std::timed_mutex> lock(m_mutex, std::chrono::milliseconds(1500));
    if (!lock.owns_lock()) {
        spdlog::warn("WindowsObsBackend::initialize timed out waiting for capture mutex.");
        return false;
    }
    if (m_initialized) {
        if (cfg.monitorIndex != m_config.monitorIndex || cfg.method != m_config.method) {
            m_forceMonitorWgc = false;
        }
        m_config = cfg;
#if defined(_WIN32) && defined(CLIPSTUDIO_HAS_LIBOBS)
        for (std::size_t i = 0; i < m_audioSources.size(); ++i) {
            if (m_audioSources[i]) {
                obs_source_set_volume(m_audioSources[i], gainDbToMultiplier(cfg.audioTracks[i].gainDb));
            }
        }
#endif
        return true;
    }

    m_config = cfg;
    m_activeMethod = cfg.method;
    m_health = CaptureHealth::Idle;
    m_lastError.clear();

#if defined(_WIN32) && defined(CLIPSTUDIO_HAS_LIBOBS)
    const std::filesystem::path exeDir = []() -> std::filesystem::path {
        wchar_t buf[1024]{};
        const DWORD len = GetModuleFileNameW(nullptr, buf, 1024);
        return (len > 0 && len < 1024) ? std::filesystem::path(buf).parent_path() : std::filesystem::path();
    }();

    if (!obs_initialized()) {
        std::error_code ec;
        std::filesystem::path obsConfigDir;
        wchar_t localAppDataBuf[MAX_PATH]{};
        const DWORD envLen = GetEnvironmentVariableW(L"LOCALAPPDATA", localAppDataBuf, MAX_PATH);
        if (envLen > 0 && envLen < MAX_PATH) {
            obsConfigDir = std::filesystem::path(localAppDataBuf) / "ClipStudio" / "obs-config";
        } else {
            obsConfigDir = std::filesystem::temp_directory_path(ec) / "ClipStudio" / "obs-config";
        }
        std::filesystem::create_directories(obsConfigDir, ec);
        const std::string obsConfigUtf8 = pathToGenericUtf8(obsConfigDir);

        base_set_log_handler(&obsDiagnosticLogHandler, nullptr);
        if (!obs_startup("en-US", obsConfigUtf8.c_str(), nullptr)) {
            m_lastError = "obs_startup failed";
            m_health = CaptureHealth::EncoderError;
            return false;
        }

        std::string libobsDataPath = pathToGenericUtf8(exeDir / "data" / "libobs");
        if (!libobsDataPath.empty() && libobsDataPath.back() != '/') {
            libobsDataPath.push_back('/');
        }
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
        obs_add_data_path(libobsDataPath.c_str());
#ifdef _MSC_VER
#pragma warning(pop)
#endif

        const std::filesystem::path pluginDir = exeDir / "obs-plugins" / "64bit";
        const std::filesystem::path dataDir = exeDir / "data" / "obs-plugins";

        for (const std::string_view plugin : kAllowedPlugins) {
            if (!isPluginAllowed(plugin) || plugin == "win-capture") {
                continue;
            }
            const std::filesystem::path binFile = pluginDir / (std::string(plugin) + ".dll");
            if (!std::filesystem::exists(binFile)) {
                continue;
            }
            const std::string binPath = pathToGenericUtf8(binFile);
            std::string pluginDataPath = pathToGenericUtf8(dataDir / std::string(plugin));
            if (!pluginDataPath.empty() && pluginDataPath.back() != '/') {
                pluginDataPath.push_back('/');
            }
            obs_module_t* mod = nullptr;
            const int loadRes = obs_open_module(&mod, binPath.c_str(), pluginDataPath.c_str());
            if (loadRes == MODULE_SUCCESS && mod) {
                obs_init_module(mod);
            } else {
                spdlog::warn("Failed to load OBS plugin '{}' (code={}).", binPath, loadRes);
            }
        }
        obs_post_load_modules();
        registerSystemProcessLoopbackSource();
        std::atexit(&shutdownObsAtProcessExit);
    }
    m_libobsLoaded = obs_initialized();
#else
    m_libobsLoaded = false;
#endif

    m_cachedCaps = detectHardwareEncoders();
    m_initialized = true;
    return true;
}

void WindowsObsBackend::shutdown()
{
    std::unique_lock<std::timed_mutex> lock(m_mutex, std::chrono::milliseconds(1500));
    if (!lock.owns_lock()) {
        spdlog::warn("WindowsObsBackend::shutdown timed out waiting for capture mutex; skipping teardown.");
        m_replayArmed = false;
        m_recordingActive = false;
        m_initialized = false;
        return;
    }
    m_replayArmed = false;
    m_recordingActive = false;
#if defined(_WIN32) && defined(CLIPSTUDIO_HAS_LIBOBS)
    if (!g_obsDriverWedged.load(std::memory_order_acquire)) {
        destroyActiveObsObjectsBounded(2000);
    }
#else
    destroyActiveObsObjects();
#endif

#if defined(_WIN32) && defined(CLIPSTUDIO_HAS_LIBOBS)
    m_libobsLoaded = false;
#endif

    m_initialized = false;
    m_health = CaptureHealth::Idle;
}

void WindowsObsBackend::shutdownProcessGlobal()
{
#if defined(_WIN32) && defined(CLIPSTUDIO_HAS_LIBOBS)
    if (g_obsDriverWedged.load(std::memory_order_acquire)) {
        return;
    }
    if (obs_initialized()) {
        obs_shutdown();
    }
#endif
}

bool WindowsObsBackend::verifySignedGameCaptureHook() const
{
#ifdef _WIN32
    wchar_t buf[1024]{};
    const DWORD len = GetModuleFileNameW(nullptr, buf, 1024);
    if (len == 0 || len >= 1024) {
        return false;
    }
    const std::filesystem::path exeDir = std::filesystem::path(buf).parent_path();
    std::filesystem::path hookPath = exeDir / "data" / "obs-plugins" / "win-capture" / "graphics-hook64.dll";
    if (!std::filesystem::exists(hookPath)) {
        hookPath = exeDir / "obs-plugins" / "64bit" / "graphics-hook64.dll";
    }
    if (!std::filesystem::exists(hookPath)) {
        return false;
    }

    WINTRUST_FILE_INFO fileInfo{};
    fileInfo.cbStruct = sizeof(WINTRUST_FILE_INFO);
    fileInfo.pcwszFilePath = hookPath.c_str();

    WINTRUST_DATA trustData{};
    trustData.cbStruct = sizeof(WINTRUST_DATA);
    trustData.dwUIChoice = WTD_UI_NONE;
    trustData.fdwRevocationChecks = WTD_REVOKE_NONE;
    trustData.dwUnionChoice = WTD_CHOICE_FILE;
    trustData.pFile = &fileInfo;
    trustData.dwStateAction = WTD_STATEACTION_VERIFY;

    GUID policyGuid = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    const LONG status = WinVerifyTrust(nullptr, &policyGuid, &trustData);
    trustData.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(nullptr, &policyGuid, &trustData);
    return status == ERROR_SUCCESS;
#else
    return false;
#endif
}

bool WindowsObsBackend::ensureWinCaptureLoaded()
{
#if defined(_WIN32) && defined(CLIPSTUDIO_HAS_LIBOBS)
    static bool s_winCaptureLoaded = false;
    if (s_winCaptureLoaded) {
        return true;
    }

    wchar_t buf[1024]{};
    const DWORD len = GetModuleFileNameW(nullptr, buf, 1024);
    if (len == 0 || len >= 1024) {
        return false;
    }
    const std::filesystem::path exeDir = std::filesystem::path(buf).parent_path();
    const std::filesystem::path binFile = exeDir / "obs-plugins" / "64bit" / "win-capture.dll";
    if (!std::filesystem::exists(binFile)) {
        return false;
    }

    std::string pluginDataPath = pathToGenericUtf8(exeDir / "data" / "obs-plugins" / "win-capture");
    if (!pluginDataPath.empty() && pluginDataPath.back() != '/') {
        pluginDataPath.push_back('/');
    }
    const std::string binPath = pathToGenericUtf8(binFile);

    obs_module_t* mod = nullptr;
    if (obs_open_module(&mod, binPath.c_str(), pluginDataPath.c_str()) == MODULE_SUCCESS && mod) {
        obs_init_module(mod);
        s_winCaptureLoaded = true;
        return true;
    }
    return false;
#else
    return false;
#endif
}

bool WindowsObsBackend::ensureActivePipeline()
{
#if defined(_WIN32) && defined(CLIPSTUDIO_HAS_LIBOBS)
    if (!m_libobsLoaded || g_obsDriverWedged.load(std::memory_order_acquire)) {
        if (g_obsDriverWedged.load(std::memory_order_acquire)) {
            m_lastError = "GPU encoder driver wedged; restart ClipStudio to reinitialize capture.";
            m_health = CaptureHealth::EncoderError;
        }
        return false;
    }
    if (m_videoSource && m_videoEncoder) {
        return true;
    }

    std::string selectedMonitorId;
    std::uint32_t monW = 0;
    std::uint32_t monH = 0;
    resolveMonitorSelection(m_config.monitorIndex, selectedMonitorId, monW, monH);
    const VideoPipelineSpec vSpec = buildVideoSpec(m_config, monW, monH);

    const bool videoSpecChanged =
        !m_videoInitialized ||
        !obs_get_video() ||
        m_activeVideoSpec.baseWidth != vSpec.baseWidth ||
        m_activeVideoSpec.baseHeight != vSpec.baseHeight ||
        m_activeVideoSpec.outputWidth != vSpec.outputWidth ||
        m_activeVideoSpec.outputHeight != vSpec.outputHeight ||
        m_activeVideoSpec.fpsNum != vSpec.fpsNum ||
        m_activeVideoSpec.fpsDen != vSpec.fpsDen ||
        m_activeVideoSpec.pixelFormat != vSpec.pixelFormat ||
        m_activeVideoSpec.colorSpace != vSpec.colorSpace ||
        m_activeVideoSpec.oneToOneCanvas != vSpec.oneToOneCanvas;

    if (videoSpecChanged) {
        obs_video_info ovi{};
        ovi.graphics_module = "libobs-d3d11";
        ovi.fps_num = vSpec.fpsNum;
        ovi.fps_den = vSpec.fpsDen;
        ovi.base_width = vSpec.baseWidth;
        ovi.base_height = vSpec.baseHeight;
        ovi.output_width = vSpec.outputWidth;
        ovi.output_height = vSpec.outputHeight;
        ovi.output_format = m_config.hdrEnabled ? VIDEO_FORMAT_P010 : VIDEO_FORMAT_NV12;
        ovi.colorspace = m_config.hdrEnabled ? VIDEO_CS_2100_PQ : VIDEO_CS_709;
        ovi.range = VIDEO_RANGE_PARTIAL;
        ovi.gpu_conversion = true;
        ovi.scale_type = vSpec.oneToOneCanvas ? OBS_SCALE_DISABLE : OBS_SCALE_BICUBIC;
        if (obs_reset_video(&ovi) != OBS_VIDEO_SUCCESS) {
            m_lastError = "obs_reset_video failed";
            m_health = CaptureHealth::EncoderError;
            return false;
        }
        m_activeVideoSpec = vSpec;
        m_videoInitialized = true;
    }

    ensureWinCaptureLoaded();

    if (!m_audioInitialized || !obs_get_audio()) {
        obs_audio_info oai{};
        oai.samples_per_sec = 48000;
        oai.speakers = SPEAKERS_STEREO;
        obs_reset_audio(&oai);
        obs_set_audio_monitoring_device("Disabled", "none");
        m_audioInitialized = true;
    }

    m_activeMethod = m_config.method;
    if (m_activeMethod == CaptureMethod::GameCaptureSignedHook && !verifySignedGameCaptureHook()) {
        m_activeMethod = CaptureMethod::DxgiOrWgcMonitor;
        m_health = CaptureHealth::HookBlockedFallback;
    }

    const char* videoSourceId = (m_activeMethod == CaptureMethod::GameCaptureSignedHook)
        ? "game_capture"
        : (m_activeMethod == CaptureMethod::WindowWgc ? "window_capture" : "monitor_capture");

    obs_data_t* vSettings = obs_data_create();
    if (m_activeMethod == CaptureMethod::DxgiOrWgcMonitor) {
        if (!selectedMonitorId.empty()) {
            obs_data_set_string(vSettings, "monitor_id", selectedMonitorId.c_str());
        }
        obs_data_set_int(vSettings, "method", m_forceMonitorWgc ? 2 : 0);
        obs_data_set_bool(vSettings, "capture_cursor", true);
        obs_data_set_bool(vSettings, "force_sdr", false);
    } else if (m_activeMethod == CaptureMethod::GameCaptureSignedHook) {
        obs_data_set_string(vSettings, "capture_mode", "any_fullscreen");
        obs_data_set_bool(vSettings, "capture_cursor", true);
        obs_data_set_bool(vSettings, "sli_compatibility", false);
        obs_data_set_bool(vSettings, "force_scaling", false);
        obs_data_set_bool(vSettings, "allow_transparency", false);
        obs_data_set_bool(vSettings, "limit_framerate", false);
        obs_data_set_bool(vSettings, "anti_cheat_hook", true);
        obs_data_set_string(vSettings, "rgb10a2_space", m_config.hdrEnabled ? "2100pq" : "srgb");
    } else if (m_activeMethod == CaptureMethod::WindowWgc) {
        obs_data_set_int(vSettings, "method", 2);
        obs_data_set_bool(vSettings, "cursor", true);
    }
    m_videoSource = obs_source_create(videoSourceId, "clipstudio_video", vSettings, nullptr);
    obs_data_release(vSettings);
    if (!m_videoSource) {
        m_lastError = "Failed to create libobs capture source";
        m_health = CaptureHealth::DeviceLost;
        return false;
    }
    const char* actualSrcId = obs_source_get_id(m_videoSource);
    m_activeVideoSourceId = actualSrcId ? actualSrcId : videoSourceId;
    obs_set_output_source(0, m_videoSource);

    struct ActiveWasapiEndpoints {
        std::string defaultRenderId;
        std::string defaultCaptureId;
        std::unordered_set<std::string> activeRenderIds;
        std::unordered_set<std::string> activeCaptureIds;
    };

    const auto queryActiveWasapiEndpoints = []() -> ActiveWasapiEndpoints {
        ActiveWasapiEndpoints info;
        HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        const bool shouldUninit = SUCCEEDED(hr);
        IMMDeviceEnumerator* enumerator = nullptr;
        if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator))) && enumerator) {
            auto readDefault = [&](EDataFlow flow, std::string& out) {
                IMMDevice* dev = nullptr;
                if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(flow, eConsole, &dev)) && dev) {
                    LPWSTR idWide = nullptr;
                    if (SUCCEEDED(dev->GetId(&idWide)) && idWide) {
                        out = wideToUtf8(idWide);
                        CoTaskMemFree(idWide);
                    }
                    dev->Release();
                }
            };
            auto collectActive = [&](EDataFlow flow, std::unordered_set<std::string>& outSet) {
                IMMDeviceCollection* col = nullptr;
                if (SUCCEEDED(enumerator->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, &col)) && col) {
                    UINT count = 0;
                    col->GetCount(&count);
                    for (UINT idx = 0; idx < count; ++idx) {
                        IMMDevice* dev = nullptr;
                        if (SUCCEEDED(col->Item(idx, &dev)) && dev) {
                            LPWSTR idWide = nullptr;
                            if (SUCCEEDED(dev->GetId(&idWide)) && idWide) {
                                outSet.insert(wideToUtf8(idWide));
                                CoTaskMemFree(idWide);
                            }
                            dev->Release();
                        }
                    }
                    col->Release();
                }
            };
            readDefault(eRender, info.defaultRenderId);
            readDefault(eCapture, info.defaultCaptureId);
            collectActive(eRender, info.activeRenderIds);
            collectActive(eCapture, info.activeCaptureIds);
            enumerator->Release();
        }
        if (shouldUninit) {
            CoUninitialize();
        }
        return info;
    };

    const ActiveWasapiEndpoints wasapiInfo = queryActiveWasapiEndpoints();

    struct CreatedAudioTrack {
        std::size_t slot = 0;
        obs_source_t* source = nullptr;
        const char* label = "System Audio";
    };
    std::vector<CreatedAudioTrack> createdTracks;
    std::unordered_set<std::string> createdAudioKeys;

    for (std::size_t i = 0; i < m_config.audioTracks.size(); ++i) {
        const auto& trackCfg = m_config.audioTracks[i];
        if (!trackCfg.enabled) {
            continue;
        }
        const char* srcId = "wasapi_output_capture";
        if (trackCfg.role == AudioTrackRole::Microphone) {
            srcId = "wasapi_input_capture";
        } else if (trackCfg.role == AudioTrackRole::Game || trackCfg.role == AudioTrackRole::Chat) {
            if (trackCfg.deviceOrProcessId.empty() || trackCfg.deviceOrProcessId.rfind("{0.0.", 0) == 0) {
                srcId = "wasapi_output_capture";
            } else {
                srcId = "wasapi_process_output_capture";
            }
        }

        const bool isInput = (std::string_view(srcId) == "wasapi_input_capture");
        const bool isOutput = (std::string_view(srcId) == "wasapi_output_capture");
        std::string resolvedDeviceId = trackCfg.deviceOrProcessId;
        std::string effectiveKeyId = resolvedDeviceId;

        if (isInput || isOutput) {
            const auto& activeSet = isInput ? wasapiInfo.activeCaptureIds : wasapiInfo.activeRenderIds;
            const std::string& defId = isInput ? wasapiInfo.defaultCaptureId : wasapiInfo.defaultRenderId;
            const bool savedDeviceMissing =
                !resolvedDeviceId.empty() && !activeSet.empty() && activeSet.find(resolvedDeviceId) == activeSet.end();
            if (resolvedDeviceId.empty() || savedDeviceMissing) {
                resolvedDeviceId = "default";
                effectiveKeyId = defId.empty() ? std::string("default") : defId;
            }
        } else if (effectiveKeyId.empty()) {
            effectiveKeyId = "default";
        }

        const std::string targetKey = std::string(srcId) + "|" + effectiveKeyId;
        if (!createdAudioKeys.insert(targetKey).second) {
            continue;
        }

        const char* effectiveSrcId = srcId;
        if (isOutput) {
            HRESULT probeHr = S_OK;
            if (!canStandardWasapiLoopbackInitialize(resolvedDeviceId, &probeHr)) {
                effectiveSrcId = "clipstudio_system_audio_loopback";
                spdlog::info(
                    "Standard WASAPI loopback failed for '{}' (HR=0x{:08X}); using Windows Process Loopback (pre-APO stereo).",
                    resolvedDeviceId,
                    static_cast<unsigned long>(probeHr));
            }
        }

        obs_data_t* aSettings = obs_data_create();
        if (std::string_view(effectiveSrcId) == "wasapi_process_output_capture") {
            obs_data_set_string(aSettings, "window", resolvedDeviceId.c_str());
        } else if (std::string_view(effectiveSrcId) != "clipstudio_system_audio_loopback") {
            obs_data_set_string(aSettings, "device_id", resolvedDeviceId.c_str());
            obs_data_set_bool(aSettings, "use_device_timing", false);
        }
        obs_source_t* aSrc = obs_source_create(effectiveSrcId, ("clipstudio_audio_" + std::to_string(i)).c_str(), aSettings, nullptr);
        obs_data_release(aSettings);
        if (aSrc) {
            obs_source_set_volume(aSrc, gainDbToMultiplier(trackCfg.gainDb));
            obs_set_output_source(static_cast<uint32_t>(i + 1), aSrc);
            m_audioSources[i] = aSrc;

            const char* trackLabel = "System Audio";
            switch (trackCfg.role) {
            case AudioTrackRole::Game:
                trackLabel = "Game Audio";
                break;
            case AudioTrackRole::Chat:
                trackLabel = "Chat Audio";
                break;
            case AudioTrackRole::Microphone:
                trackLabel = "Microphone";
                break;
            case AudioTrackRole::System:
            default:
                trackLabel = "System Audio";
                break;
            }
            createdTracks.push_back(CreatedAudioTrack{i, aSrc, trackLabel});
        }
    }

    const bool createMasterMix = createdTracks.size() >= 2;
    const int audioBitrateKbps = (m_config.targetClipSizeMb > 0)
        ? (m_config.targetClipSizeMb <= 10 ? 96 : 128)
        : 192;
    auto createAacEncoder = [audioBitrateKbps](const char* name, std::size_t mixerIdx) -> obs_encoder_t* {
        obs_data_t* encSettings = obs_data_create();
        obs_data_set_int(encSettings, "bitrate", audioBitrateKbps);
        obs_encoder_t* enc = obs_audio_encoder_create("ffmpeg_aac", name, encSettings, mixerIdx, nullptr);
        obs_data_release(encSettings);
        if (enc) {
            obs_encoder_set_audio(enc, obs_get_audio());
        }
        return enc;
    };

    if (createMasterMix) {
        m_masterAudioEncoder = createAacEncoder("All Audio", 0);
        for (const CreatedAudioTrack& ct : createdTracks) {
            const std::size_t isoMixerIdx = ct.slot + 1;
            const std::uint32_t mixerMask = (1U << 0U) | (1U << static_cast<unsigned>(isoMixerIdx));
            obs_source_set_audio_mixers(ct.source, mixerMask);
            m_audioEncoders[ct.slot] = createAacEncoder(ct.label, isoMixerIdx);
        }
    } else if (createdTracks.size() == 1) {
        const CreatedAudioTrack& ct = createdTracks.front();
        obs_source_set_audio_mixers(ct.source, 1U << 0U);
        m_audioEncoders[ct.slot] = createAacEncoder(ct.label, 0);
    }

    m_lastAudioBitrateKbps = audioBitrateKbps;
    const SelectedEncoderSpec encSpec = selectEncoder(m_config, m_cachedCaps);
    m_activeEncoderSpec = encSpec;
    m_activeEncoderCandidates = buildEncoderCandidateListLocked(encSpec);
    m_activeEncoderCandidateIdx = 0;

    const int activeAudioEncCount =
        (m_masterAudioEncoder ? 1 : 0) +
        static_cast<int>(std::count_if(
            m_audioEncoders.begin(),
            m_audioEncoders.end(),
            [](const obs_encoder* e) { return e != nullptr; }));
    const int targetVideoKbps = computeTargetVideoBitrateKbps(
        m_config.targetClipSizeMb,
        m_config.replayDurationSec,
        activeAudioEncCount,
        audioBitrateKbps);
    const int targetMaxKbps = targetVideoKbps > 0
        ? std::max(targetVideoKbps, static_cast<int>(std::llround(static_cast<double>(targetVideoKbps) * 1.10)))
        : 0;

    while (m_activeEncoderCandidateIdx < m_activeEncoderCandidates.size()) {
        if (createVideoEncoderForIdLocked(
                m_activeEncoderCandidates[m_activeEncoderCandidateIdx],
                encSpec,
                targetVideoKbps,
                targetMaxKbps)) {
            break;
        }
        ++m_activeEncoderCandidateIdx;
    }
    if (!m_videoEncoder) {
        m_lastError = "Failed to create video encoder";
        m_health = CaptureHealth::EncoderError;
        destroyActiveObsObjects();
        return false;
    }
    g_obsEncoderFaultDetected.store(false, std::memory_order_release);
    m_hookStartEpochMs = steadyNowMs();
    m_lastFrameEpochMs = m_hookStartEpochMs;
    m_health = CaptureHealth::Healthy;
    return true;
#else
    return false;
#endif
}

std::vector<std::string> WindowsObsBackend::buildEncoderCandidateListLocked(const SelectedEncoderSpec& encSpec) const
{
    std::vector<std::string> out;
#if defined(_WIN32) && defined(CLIPSTUDIO_HAS_LIBOBS)
    auto isObsEncoderRegistered = [](std::string_view targetId) -> bool {
        std::size_t idx = 0;
        const char* id = nullptr;
        while (obs_enum_encoder_types(idx++, &id)) {
            if (id && targetId == id) {
                return true;
            }
        }
        return false;
    };
    auto addIfRegistered = [&](std::string_view id) {
        if (id.empty() || !isObsEncoderRegistered(id)) {
            return;
        }
        for (const std::string& existing : out) {
            if (existing == id) {
                return;
            }
        }
        out.emplace_back(id);
    };

    const bool hdr = m_config.hdrEnabled;

    if (encSpec.isHardware) {
        if (encSpec.obsEncoderId == "jim_av1_nvenc") {
            addIfRegistered("jim_av1_nvenc");
            addIfRegistered("obs_nvenc_av1_tex");
            addIfRegistered("obs_nvenc_av1_soft");
        } else if (encSpec.obsEncoderId == "jim_hevc_nvenc") {
            addIfRegistered("jim_hevc_nvenc");
            addIfRegistered("obs_nvenc_hevc_tex");
            addIfRegistered("obs_nvenc_hevc_soft");
            addIfRegistered("ffmpeg_hevc_nvenc");
        } else if (encSpec.obsEncoderId == "jim_nvenc") {
            addIfRegistered("jim_nvenc");
            addIfRegistered("obs_nvenc_h264_tex");
            addIfRegistered("obs_nvenc_h264_soft");
            addIfRegistered("ffmpeg_nvenc");
        } else if (encSpec.obsEncoderId.find("_texture_amf") != std::string::npos) {
            std::string fallbackAmf = encSpec.obsEncoderId;
            fallbackAmf.replace(fallbackAmf.find("_texture_amf"), 12, "_fallback_amf");
            if (m_preferAmfFallback && isObsEncoderRegistered(fallbackAmf)) {
                spdlog::info(
                    "AMF texture OOM detected previously; switching from '{}' to host-surface '{}'.",
                    encSpec.obsEncoderId,
                    fallbackAmf);
                addIfRegistered(fallbackAmf);
            }
            addIfRegistered(encSpec.obsEncoderId);
            addIfRegistered(fallbackAmf);
        } else if (encSpec.obsEncoderId == "obs_qsv11_av1") {
            addIfRegistered("obs_qsv11_av1");
            addIfRegistered("obs_qsv11_av1_soft");
        } else if (encSpec.obsEncoderId == "obs_qsv11_hevc") {
            addIfRegistered("obs_qsv11_hevc");
            addIfRegistered("obs_qsv11_hevc_soft");
        } else if (encSpec.obsEncoderId == "obs_qsv11_v2") {
            addIfRegistered("obs_qsv11_v2");
            addIfRegistered("obs_qsv11_soft_v2");
        } else {
            addIfRegistered(encSpec.obsEncoderId);
        }

        if (encSpec.familyLabel == "NVENC") {
            addIfRegistered("jim_hevc_nvenc");
            addIfRegistered("obs_nvenc_hevc_tex");
            addIfRegistered("obs_nvenc_hevc_soft");
            if (!hdr) {
                addIfRegistered("jim_nvenc");
                addIfRegistered("obs_nvenc_h264_tex");
                addIfRegistered("obs_nvenc_h264_soft");
                addIfRegistered("ffmpeg_nvenc");
            }
        } else if (encSpec.familyLabel == "AMF") {
            if (m_preferAmfFallback) {
                addIfRegistered("h265_fallback_amf");
                addIfRegistered("h265_texture_amf");
                if (!hdr) {
                    addIfRegistered("h264_fallback_amf");
                    addIfRegistered("h264_texture_amf");
                }
            } else {
                addIfRegistered("h265_texture_amf");
                addIfRegistered("h265_fallback_amf");
                if (!hdr) {
                    addIfRegistered("h264_texture_amf");
                    addIfRegistered("h264_fallback_amf");
                }
            }
        } else if (encSpec.familyLabel == "QSV") {
            addIfRegistered("obs_qsv11_hevc");
            addIfRegistered("obs_qsv11_hevc_soft");
            if (!hdr) {
                addIfRegistered("obs_qsv11_v2");
                addIfRegistered("obs_qsv11_soft_v2");
            }
        }

        addIfRegistered("h265_texture_amf");
        addIfRegistered("h265_fallback_amf");
        addIfRegistered("jim_hevc_nvenc");
        addIfRegistered("obs_qsv11_hevc");
        if (!hdr) {
            addIfRegistered("h264_texture_amf");
            addIfRegistered("h264_fallback_amf");
            addIfRegistered("jim_nvenc");
            addIfRegistered("obs_qsv11_v2");
            addIfRegistered("obs_qsv11_soft_v2");
            addIfRegistered("obs_x264");
            addIfRegistered("ffmpeg_openh264");
        }
        addIfRegistered("ffmpeg_svt_av1");
        return out;
    }

    if (!hdr) {
        addIfRegistered(encSpec.obsEncoderId);
        addIfRegistered("ffmpeg_openh264");
    }
    if (m_config.fps > 60 && !isObsEncoderRegistered("obs_x264") && !isObsEncoderRegistered("ffmpeg_openh264")) {
        addIfRegistered("h265_texture_amf");
        addIfRegistered("jim_hevc_nvenc");
        addIfRegistered("obs_qsv11_hevc");
        if (!hdr) {
            addIfRegistered("h264_texture_amf");
            addIfRegistered("jim_nvenc");
            addIfRegistered("obs_qsv11_v2");
        }
        if (!out.empty() && out.front() != "ffmpeg_svt_av1") {
            spdlog::info(
                "CPU software AV1 (ffmpeg_svt_av1) cannot sustain {} FPS in real time; using hardware encoder '{}'.",
                m_config.fps,
                out.front());
        }
        addIfRegistered("ffmpeg_svt_av1");
    } else {
        addIfRegistered("ffmpeg_svt_av1");
        addIfRegistered("h265_texture_amf");
        addIfRegistered("jim_hevc_nvenc");
        addIfRegistered("obs_qsv11_hevc");
        if (!hdr) {
            addIfRegistered("h264_texture_amf");
            addIfRegistered("jim_nvenc");
            addIfRegistered("obs_qsv11_v2");
        }
        addIfRegistered("ffmpeg_aom_av1");
    }
#else
    (void)encSpec;
#endif
    return out;
}

bool WindowsObsBackend::createVideoEncoderForIdLocked(
    const std::string& encoderId,
    const SelectedEncoderSpec& encSpec,
    int targetVideoKbps,
    int targetMaxKbps)
{
#if defined(_WIN32) && defined(CLIPSTUDIO_HAS_LIBOBS)
    if (encoderId.empty()) {
        return false;
    }

    obs_data_t* eSettings = obs_data_create();
    obs_data_set_int(eSettings, "keyint_sec", 2);
    if (encoderId.find("amf") != std::string::npos) {
        if (targetVideoKbps > 0) {
            obs_data_set_string(eSettings, "rate_control", "VBR");
            obs_data_set_int(eSettings, "bitrate", targetVideoKbps);
            obs_data_set_int(eSettings, "max_bitrate", targetMaxKbps);
            if (!m_config.lowVramOptimization) {
                obs_data_set_string(eSettings, "ffmpeg_opts", "vbaq=true");
            }
        } else {
            obs_data_set_string(eSettings, "rate_control", "CQP");
            obs_data_set_int(eSettings, "cqp", encoderId.find("av1") != std::string::npos ? 30 : 26);
        }
        obs_data_set_string(eSettings, "preset", m_config.lowVramOptimization ? "speed" : "balanced");
        if (encoderId.find("h265") == std::string::npos) {
            obs_data_set_int(eSettings, "bf", encSpec.bFrames);
        }
        obs_data_set_bool(eSettings, "pre_analysis", !m_config.lowVramOptimization);
    } else if (encoderId.find("nvenc") != std::string::npos) {
        if (targetVideoKbps > 0) {
            obs_data_set_string(eSettings, "rate_control", "VBR");
            obs_data_set_int(eSettings, "bitrate", targetVideoKbps);
            obs_data_set_int(eSettings, "max_bitrate", targetMaxKbps);
        } else {
            obs_data_set_string(eSettings, "rate_control", "CQP");
            obs_data_set_int(eSettings, "cqp", encoderId.find("av1") != std::string::npos ? 30 : 26);
        }
        const char* nvPreset = (encSpec.obsEncoderId == encoderId && !encSpec.preset.empty())
            ? encSpec.preset.c_str()
            : "p4";
        obs_data_set_string(eSettings, "preset", nvPreset);
        obs_data_set_string(eSettings, "preset2", nvPreset);
        obs_data_set_string(eSettings, "tune", "hq");
        obs_data_set_int(eSettings, "bf", encSpec.bFrames);
        obs_data_set_int(eSettings, "bframes", encSpec.bFrames);
        obs_data_set_bool(eSettings, "lookahead", encSpec.lookahead);
        obs_data_set_bool(eSettings, "psycho_aq", encSpec.adaptiveQuantization);
        obs_data_set_bool(eSettings, "adaptive_quantization", encSpec.adaptiveQuantization);
        obs_data_set_string(eSettings, "multipass", m_config.lowVramOptimization ? "disabled" : "qres");
    } else if (encoderId.find("qsv11") != std::string::npos) {
        if (targetVideoKbps > 0) {
            obs_data_set_string(eSettings, "rate_control", "VBR");
            obs_data_set_int(eSettings, "bitrate", targetVideoKbps);
            obs_data_set_int(eSettings, "max_bitrate", targetMaxKbps);
        } else {
            obs_data_set_string(eSettings, "rate_control", "ICQ");
            obs_data_set_int(eSettings, "icq_quality", 26);
            obs_data_set_int(eSettings, "cqp", 26);
            obs_data_set_int(eSettings, "qpi", 26);
            obs_data_set_int(eSettings, "qpp", 26);
            obs_data_set_int(eSettings, "qpb", 26);
        }
        const char* qsvUsage = (encSpec.obsEncoderId == encoderId && !encSpec.preset.empty())
            ? encSpec.preset.c_str()
            : "TU4";
        obs_data_set_string(eSettings, "target_usage", qsvUsage);
        obs_data_set_int(eSettings, "bframes", encSpec.bFrames);
        obs_data_set_int(eSettings, "la_depth", encSpec.qsvLookaheadDepth);
        obs_data_set_string(eSettings, "latency", "normal");
    } else if (encoderId == "obs_x264") {
        if (targetVideoKbps > 0) {
            obs_data_set_string(eSettings, "rate_control", "VBR");
            obs_data_set_int(eSettings, "bitrate", targetVideoKbps);
            obs_data_set_bool(eSettings, "use_bufsize", true);
            obs_data_set_int(eSettings, "buffer_size", targetVideoKbps);
        } else {
            obs_data_set_string(eSettings, "rate_control", "CRF");
            obs_data_set_int(eSettings, "crf", 25);
        }
        obs_data_set_string(eSettings, "preset", encSpec.preset.empty() ? "veryfast" : encSpec.preset.c_str());
        obs_data_set_int(eSettings, "bf", encSpec.bFrames);
    } else if (encoderId == "ffmpeg_svt_av1") {
        if (targetVideoKbps > 0) {
            obs_data_set_string(eSettings, "rate_control", "VBR");
            obs_data_set_int(eSettings, "bitrate", targetVideoKbps);
            obs_data_set_int(eSettings, "max_bitrate", targetMaxKbps);
        } else {
            obs_data_set_string(eSettings, "rate_control", "CQP");
            obs_data_set_int(eSettings, "cqp", m_config.fps >= 60 ? 35 : 32);
        }
        obs_data_set_int(eSettings, "preset", m_config.fps >= 60 ? 12 : 11);
        const unsigned hwThreads = std::max(2u, std::thread::hardware_concurrency());
        const int svtLp = (hwThreads <= 4u) ? 2 : (hwThreads <= 16u ? 4 : 6);
        const std::string svtOpts =
            "svtav1-params=lookahead=0:pred-struct=1:enable-overlays=0:fast-decode=1:lp=" + std::to_string(svtLp);
        obs_data_set_string(eSettings, "ffmpeg_opts", svtOpts.c_str());
    } else if (encoderId == "ffmpeg_aom_av1") {
        obs_data_set_string(eSettings, "rate_control", "CQP");
        obs_data_set_int(eSettings, "cqp", 35);
        obs_data_set_int(eSettings, "preset", 10);
    } else {
        obs_data_set_string(eSettings, "rate_control", "VBR");
        obs_data_set_int(eSettings, "bitrate", targetVideoKbps > 0 ? targetVideoKbps : 12000);
        obs_data_set_int(eSettings, "max_bitrate", targetMaxKbps > 0 ? targetMaxKbps : 20000);
    }

    m_videoEncoder = obs_video_encoder_create(encoderId.c_str(), "clipstudio_venc", eSettings, nullptr);
    obs_data_release(eSettings);
    if (!m_videoEncoder) {
        return false;
    }
    const char* actualEncId = obs_encoder_get_id(m_videoEncoder);
    m_activeEncoderId = actualEncId ? actualEncId : encoderId;
    obs_encoder_set_video(m_videoEncoder, obs_get_video());
    return true;
#else
    (void)encoderId;
    (void)encSpec;
    (void)targetVideoKbps;
    (void)targetMaxKbps;
    return false;
#endif
}

bool WindowsObsBackend::tryAdvanceFallbackVideoEncoderLocked()
{
#if defined(_WIN32) && defined(CLIPSTUDIO_HAS_LIBOBS)
    if (m_replayArmed || m_recordingActive) {
        return false;
    }

    const std::string failedEncId = m_activeEncoderId;
    if (m_videoEncoder) {
        obs_encoder_release(m_videoEncoder);
        m_videoEncoder = nullptr;
    }
    m_activeEncoderId.clear();

    const int activeAudioEncCount =
        (m_masterAudioEncoder ? 1 : 0) +
        static_cast<int>(std::count_if(
            m_audioEncoders.begin(),
            m_audioEncoders.end(),
            [](const obs_encoder* e) { return e != nullptr; }));
    const int targetVideoKbps = computeTargetVideoBitrateKbps(
        m_config.targetClipSizeMb,
        m_config.replayDurationSec,
        activeAudioEncCount,
        m_lastAudioBitrateKbps);
    const int targetMaxKbps = targetVideoKbps > 0
        ? std::max(targetVideoKbps, static_cast<int>(std::llround(static_cast<double>(targetVideoKbps) * 1.10)))
        : 0;

    while (m_activeEncoderCandidateIdx + 1 < m_activeEncoderCandidates.size()) {
        ++m_activeEncoderCandidateIdx;
        const std::string& nextId = m_activeEncoderCandidates[m_activeEncoderCandidateIdx];
        if (createVideoEncoderForIdLocked(nextId, m_activeEncoderSpec, targetVideoKbps, targetMaxKbps)) {
            g_obsEncoderFaultDetected.store(false, std::memory_order_release);
            spdlog::info(
                "Encoder '{}' failed to start; falling back to '{}'.",
                failedEncId.empty() ? "unknown" : failedEncId,
                m_activeEncoderId);
            return true;
        }
    }
    return false;
#else
    return false;
#endif
}

void WindowsObsBackend::destroyActiveObsObjects()
{
    destroyActiveObsObjectsBounded(4000);
}

bool WindowsObsBackend::destroyActiveObsObjectsBounded(int timeoutMs)
{
    m_activeEncoderId.clear();
    m_activeVideoSourceId.clear();
    m_activeEncoderCandidates.clear();
    m_activeEncoderCandidateIdx = 0;
#if defined(_WIN32) && defined(CLIPSTUDIO_HAS_LIBOBS)
    struct DetachableObsObjects {
        obs_output_t* replayOut = nullptr;
        obs_output_t* recordOut = nullptr;
        obs_encoder_t* videoEnc = nullptr;
        obs_encoder_t* masterAudioEnc = nullptr;
        std::array<obs_encoder_t*, 4> audioEncs{{nullptr, nullptr, nullptr, nullptr}};
        obs_source_t* videoSrc = nullptr;
        std::array<obs_source_t*, 4> audioSrcs{{nullptr, nullptr, nullptr, nullptr}};
    };

    auto objs = std::make_shared<DetachableObsObjects>();
    objs->replayOut = m_replayOutput;
    m_replayOutput = nullptr;
    objs->recordOut = m_recordOutput;
    m_recordOutput = nullptr;
    objs->videoEnc = m_videoEncoder;
    m_videoEncoder = nullptr;
    objs->masterAudioEnc = m_masterAudioEncoder;
    m_masterAudioEncoder = nullptr;
    for (std::size_t i = 0; i < m_audioEncoders.size(); ++i) {
        objs->audioEncs[i] = m_audioEncoders[i];
        m_audioEncoders[i] = nullptr;
    }
    objs->videoSrc = m_videoSource;
    m_videoSource = nullptr;
    for (std::size_t i = 0; i < m_audioSources.size(); ++i) {
        objs->audioSrcs[i] = m_audioSources[i];
        m_audioSources[i] = nullptr;
    }

    const bool hasAny = objs->replayOut || objs->recordOut || objs->videoEnc || objs->masterAudioEnc ||
        objs->videoSrc ||
        std::any_of(objs->audioEncs.begin(), objs->audioEncs.end(), [](obs_encoder_t* e) { return e != nullptr; }) ||
        std::any_of(objs->audioSrcs.begin(), objs->audioSrcs.end(), [](obs_source_t* s) { return s != nullptr; });
    if (!hasAny) {
        return true;
    }

    struct SyncState {
        std::mutex mu;
        std::condition_variable cv;
        bool finished = false;
    };
    auto sync = std::make_shared<SyncState>();

    std::thread cleaner([objs, sync]() {
        stopAndReleaseObsOutput(objs->replayOut, true);
        stopAndReleaseObsOutput(objs->recordOut, false);
        if (objs->videoEnc) {
            obs_encoder_release(objs->videoEnc);
            objs->videoEnc = nullptr;
        }
        if (objs->masterAudioEnc) {
            obs_encoder_release(objs->masterAudioEnc);
            objs->masterAudioEnc = nullptr;
        }
        for (auto& aEnc : objs->audioEncs) {
            if (aEnc) {
                obs_encoder_release(aEnc);
                aEnc = nullptr;
            }
        }
        if (objs->videoSrc) {
            obs_set_output_source(0, nullptr);
            obs_source_release(objs->videoSrc);
            objs->videoSrc = nullptr;
        }
        for (std::size_t i = 0; i < objs->audioSrcs.size(); ++i) {
            if (objs->audioSrcs[i]) {
                obs_set_output_source(static_cast<uint32_t>(i + 1), nullptr);
                obs_source_release(objs->audioSrcs[i]);
                objs->audioSrcs[i] = nullptr;
            }
        }
        {
            std::lock_guard<std::mutex> lk(sync->mu);
            sync->finished = true;
        }
        sync->cv.notify_all();
    });

    bool doneInTime = false;
    {
        std::unique_lock<std::mutex> ul(sync->mu);
        doneInTime = sync->cv.wait_for(
            ul,
            std::chrono::milliseconds(std::max(500, timeoutMs)),
            [&]() { return sync->finished; });
    }

    if (doneInTime) {
        cleaner.join();
        return true;
    }

    g_obsDriverWedged.store(true, std::memory_order_release);
    m_health = CaptureHealth::EncoderError;
    m_lastError = "GPU encoder teardown timed out (driver wedged)";
    spdlog::warn(
        "OBS teardown timed out after {} ms (GPU encoder driver wedged); detaching stuck teardown to keep UI responsive.",
        timeoutMs);
    cleaner.detach();
    return false;
#else
    (void)timeoutMs;
    return true;
#endif
}

void WindowsObsBackend::releasePipelineIfIdle()
{
    if (!m_replayArmed && !m_recordingActive) {
        destroyActiveObsObjects();
        m_health = CaptureHealth::Idle;
    }
}

bool WindowsObsBackend::armReplay(int seconds, int maxRamMb)
{
    std::unique_lock<std::timed_mutex> lock(m_mutex, std::chrono::milliseconds(1500));
    if (!lock.owns_lock()) {
        spdlog::warn("WindowsObsBackend::armReplay timed out waiting for capture mutex.");
        return false;
    }
    return armReplayLocked(seconds, maxRamMb);
}

bool WindowsObsBackend::armReplayLocked(int seconds, int maxRamMb)
{
    if (!m_initialized || !m_libobsLoaded) {
        return false;
    }
    if (!ensureActivePipeline()) {
        return false;
    }

#if defined(_WIN32) && defined(CLIPSTUDIO_HAS_LIBOBS)
    if (m_replayArmed && m_replayOutput) {
        return true;
    }
    const ReplayOutputSpec rSpec = buildReplaySpec(m_config, seconds, maxRamMb);
    std::error_code ec;
    std::filesystem::create_directories(pathFromUtf8(m_config.outputDirectory), ec);

    const bool sharedEncoderInUse = m_recordingActive;
    while (true) {
        obs_data_t* settings = obs_data_create();
        obs_data_set_string(settings, "directory", m_config.outputDirectory.c_str());
        obs_data_set_string(settings, "format", "ClipStudio_%CCYY-%MM-%DD_%hh-%mm-%ss");
        obs_data_set_string(settings, "extension", m_config.useHybridMp4 ? "mp4" : "mkv");
        obs_data_set_bool(settings, "allow_spaces", false);
        if (m_config.useHybridMp4) {
            obs_data_set_string(settings, "muxer_settings", "movflags=frag_keyframe+empty_moov+delay_moov");
        }
        obs_data_set_int(settings, "max_time_sec", rSpec.maxTimeSec);
        obs_data_set_int(settings, "max_size_mb", rSpec.maxRamMb);

        m_replayOutput = obs_output_create(rSpec.obsOutputId.c_str(), "clipstudio_replay", settings, nullptr);
        obs_data_release(settings);
        if (!m_replayOutput) {
            m_lastError = "Failed to create replay_buffer output";
            releasePipelineIfIdle();
            return false;
        }

        obs_output_set_video_encoder(m_replayOutput, m_videoEncoder);
        std::size_t replayAudioOutIdx = 0;
        if (m_masterAudioEncoder) {
            obs_output_set_audio_encoder(m_replayOutput, m_masterAudioEncoder, replayAudioOutIdx++);
        }
        for (std::size_t i = 0; i < m_audioEncoders.size(); ++i) {
            if (m_audioEncoders[i]) {
                obs_output_set_audio_encoder(m_replayOutput, m_audioEncoders[i], replayAudioOutIdx++);
            }
        }
        if (obs_output_start(m_replayOutput)) {
            break;
        }

        obs_output_release(m_replayOutput);
        m_replayOutput = nullptr;
        if (!sharedEncoderInUse && tryAdvanceFallbackVideoEncoderLocked()) {
            continue;
        }
        m_lastError = "Failed to start replay buffer";
        m_health = CaptureHealth::EncoderError;
        releasePipelineIfIdle();
        return false;
    }

    m_replayArmed = true;
    m_health = CaptureHealth::Healthy;
    return true;
#else
    (void)seconds;
    (void)maxRamMb;
    return false;
#endif
}

void WindowsObsBackend::disarmReplay()
{
    std::unique_lock<std::timed_mutex> lock(m_mutex, std::chrono::milliseconds(1500));
    if (!lock.owns_lock()) {
        spdlog::warn("WindowsObsBackend::disarmReplay timed out waiting for capture mutex.");
        m_replayArmed = false;
        return;
    }
    m_replayArmed = false;
#if defined(_WIN32) && defined(CLIPSTUDIO_HAS_LIBOBS)
    stopAndReleaseObsOutput(m_replayOutput, true);
#endif
    releasePipelineIfIdle();
}

bool WindowsObsBackend::saveReplay()
{
    std::unique_lock<std::timed_mutex> lock(m_mutex, std::chrono::milliseconds(1000));
    if (!lock.owns_lock()) {
        spdlog::warn("WindowsObsBackend::saveReplay timed out waiting for capture mutex.");
        return false;
    }
    if (!m_replayArmed || !m_replayOutput) {
        return false;
    }
#if defined(_WIN32) && defined(CLIPSTUDIO_HAS_LIBOBS)
    proc_handler_t* ph = obs_output_get_proc_handler(m_replayOutput);
    if (!ph) {
        return false;
    }
    calldata_t cd{};
    const bool ok = proc_handler_call(ph, "save", &cd);
    calldata_free(&cd);
    return ok;
#else
    return false;
#endif
}

bool WindowsObsBackend::startRecording()
{
    std::unique_lock<std::timed_mutex> lock(m_mutex, std::chrono::milliseconds(1500));
    if (!lock.owns_lock()) {
        spdlog::warn("WindowsObsBackend::startRecording timed out waiting for capture mutex.");
        return false;
    }
    return startRecordingLocked();
}

bool WindowsObsBackend::startRecordingLocked()
{
    if (!m_initialized || !m_libobsLoaded) {
        return false;
    }
    if (m_recordingActive && m_recordOutput) {
        return true;
    }
    if (!ensureActivePipeline()) {
        return false;
    }

#if defined(_WIN32) && defined(CLIPSTUDIO_HAS_LIBOBS)
    const ActiveWindowInfo activeWin = getActiveWindow();
    const std::string outPath = buildOutputFilePath(m_config, activeWin);
    std::error_code ec;
    std::filesystem::create_directories(pathFromUtf8(outPath).parent_path(), ec);

    const RecordingOutputSpec rSpec = buildRecordingSpec(m_config);
    const bool sharedEncoderInUse = m_replayArmed;
    while (true) {
        obs_data_t* settings = obs_data_create();
        obs_data_set_string(settings, "path", outPath.c_str());
        if (m_config.useHybridMp4) {
            obs_data_set_string(settings, "muxer_settings", "movflags=frag_keyframe+empty_moov+delay_moov");
        }

        m_recordOutput = obs_output_create(rSpec.obsOutputId.c_str(), "clipstudio_record", settings, nullptr);
        obs_data_release(settings);
        if (!m_recordOutput) {
            m_lastError = "Failed to create recording output";
            releasePipelineIfIdle();
            return false;
        }

        obs_output_set_video_encoder(m_recordOutput, m_videoEncoder);
        std::size_t recordAudioOutIdx = 0;
        if (m_masterAudioEncoder) {
            obs_output_set_audio_encoder(m_recordOutput, m_masterAudioEncoder, recordAudioOutIdx++);
        }
        for (std::size_t i = 0; i < m_audioEncoders.size(); ++i) {
            if (m_audioEncoders[i]) {
                obs_output_set_audio_encoder(m_recordOutput, m_audioEncoders[i], recordAudioOutIdx++);
            }
        }
        if (obs_output_start(m_recordOutput)) {
            break;
        }

        obs_output_release(m_recordOutput);
        m_recordOutput = nullptr;
        if (!sharedEncoderInUse && tryAdvanceFallbackVideoEncoderLocked()) {
            continue;
        }
        m_lastError = "Failed to start recording";
        m_health = CaptureHealth::EncoderError;
        releasePipelineIfIdle();
        return false;
    }

    m_recordingActive = true;
    m_health = CaptureHealth::Healthy;
    return true;
#else
    return false;
#endif
}

void WindowsObsBackend::stopRecording()
{
    std::unique_lock<std::timed_mutex> lock(m_mutex, std::chrono::milliseconds(1500));
    if (!lock.owns_lock()) {
        spdlog::warn("WindowsObsBackend::stopRecording timed out waiting for capture mutex.");
        m_recordingActive = false;
        return;
    }
    m_recordingActive = false;
#if defined(_WIN32) && defined(CLIPSTUDIO_HAS_LIBOBS)
    stopAndReleaseObsOutput(m_recordOutput);
#endif
    releasePipelineIfIdle();
}

std::vector<AudioSourceInfo> WindowsObsBackend::enumerateAudioDevicesOnly()
{
    std::vector<AudioSourceInfo> sources;
#ifdef _WIN32
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool shouldUninit = SUCCEEDED(hr);

    IMMDeviceEnumerator* enumerator = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator))) && enumerator) {
        auto collectFlow = [&](EDataFlow flow, bool isInput) {
            IMMDeviceCollection* collection = nullptr;
            if (FAILED(enumerator->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, &collection)) || !collection) {
                return;
            }
            UINT count = 0;
            collection->GetCount(&count);
            for (UINT i = 0; i < count; ++i) {
                IMMDevice* dev = nullptr;
                if (FAILED(collection->Item(i, &dev)) || !dev) {
                    continue;
                }
                LPWSTR idWide = nullptr;
                dev->GetId(&idWide);
                std::string idUtf8 = idWide ? wideToUtf8(idWide) : std::string();
                if (idWide) {
                    CoTaskMemFree(idWide);
                }

                std::string friendlyName = idUtf8;
                IPropertyStore* props = nullptr;
                if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &props)) && props) {
                    PROPVARIANT varName;
                    PropVariantInit(&varName);
                    if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &varName)) && varName.vt == VT_LPWSTR && varName.pwszVal) {
                        friendlyName = wideToUtf8(varName.pwszVal);
                    }
                    PropVariantClear(&varName);
                    props->Release();
                }

                sources.push_back(AudioSourceInfo{std::move(idUtf8), std::move(friendlyName), isInput, false, i == 0, true});
                dev->Release();
            }
            collection->Release();
        };

        collectFlow(eRender, false);
        collectFlow(eCapture, true);
        enumerator->Release();
    }

    if (shouldUninit) {
        CoUninitialize();
    }
#endif
    return sources;
}

std::vector<AudioSourceInfo> WindowsObsBackend::enumerateAudioSources()
{
    std::vector<AudioSourceInfo> sources = enumerateAudioDevicesOnly();
#ifdef _WIN32
    struct EnumProcessAudioCtx {
        std::vector<AudioSourceInfo>* sources = nullptr;
        std::unordered_set<std::string> seenSelectors;
        DWORD selfPid = 0;
        std::size_t addedCount = 0;
    };

    EnumProcessAudioCtx enumCtx;
    enumCtx.sources = &sources;
    enumCtx.selfPid = GetCurrentProcessId();

    EnumWindows([](HWND hwnd, LPARAM param) -> BOOL {
        auto* ctx = reinterpret_cast<EnumProcessAudioCtx*>(param);
        if (!ctx || !ctx->sources || ctx->addedCount >= 40) {
            return FALSE;
        }
        if (!IsWindowVisible(hwnd)) {
            return TRUE;
        }
        if ((GetWindowLongW(hwnd, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) != 0) {
            return TRUE;
        }

        const int titleLen = GetWindowTextLengthW(hwnd);
        if (titleLen <= 0) {
            return TRUE;
        }
        std::wstring titleW(static_cast<std::size_t>(titleLen) + 1, L'\0');
        const int actualTitleLen = GetWindowTextW(hwnd, titleW.data(), titleLen + 1);
        if (actualTitleLen <= 0) {
            return TRUE;
        }
        titleW.resize(static_cast<std::size_t>(actualTitleLen));

        wchar_t classBuf[256]{};
        const int classLen = GetClassNameW(hwnd, classBuf, 256);
        if (classLen <= 0) {
            return TRUE;
        }

        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (pid == 0 || pid == ctx->selfPid) {
            return TRUE;
        }

        HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!proc) {
            return TRUE;
        }
        wchar_t pathBuf[1024]{};
        DWORD pathLen = 1024;
        std::string exeName;
        if (QueryFullProcessImageNameW(proc, 0, pathBuf, &pathLen) && pathLen > 0) {
            exeName = pathToUtf8(std::filesystem::path(std::wstring(pathBuf, pathLen)).filename());
        }
        CloseHandle(proc);
        if (exeName.empty() || exeName == "TextInputHost.exe") {
            return TRUE;
        }

        const std::string titleUtf8 = wideToUtf8(titleW);
        const std::string classUtf8 = wideToUtf8(std::wstring(classBuf, static_cast<std::size_t>(classLen)));
        if (titleUtf8 == "Program Manager") {
            return TRUE;
        }

        std::string selector = formatWasapiProcessTarget(titleUtf8, classUtf8, exeName);
        if (!ctx->seenSelectors.insert(selector).second) {
            return TRUE;
        }

        ctx->sources->push_back(AudioSourceInfo{
            std::move(selector),
            exeName + " — " + titleUtf8,
            false,
            true,
            false,
            true,
        });
        ++ctx->addedCount;
        return TRUE;
    }, reinterpret_cast<LPARAM>(&enumCtx));
#endif
    return sources;
}

std::vector<MonitorInfo> WindowsObsBackend::enumerateMonitors()
{
    std::vector<MonitorInfo> out;
#ifdef _WIN32
    const std::vector<EnumMonitorEntry> entries = queryDesktopMonitors();
    out.reserve(entries.size());
    for (std::size_t i = 0; i < entries.size(); ++i) {
        MonitorInfo mi;
        mi.index = static_cast<int>(i);
        mi.id = entries[i].id;
        mi.name = entries[i].name.empty() ? ("Monitor " + std::to_string(i + 1)) : entries[i].name;
        mi.width = static_cast<int>(entries[i].width);
        mi.height = static_cast<int>(entries[i].height);
        mi.primary = entries[i].primary;
        out.push_back(std::move(mi));
    }
#endif
    return out;
}

ActiveWindowInfo WindowsObsBackend::getActiveWindow()
{
    ActiveWindowInfo info;
#ifdef _WIN32
    HWND hwnd = GetForegroundWindow();
    if (!hwnd) {
        return info;
    }

    wchar_t titleBuf[512]{};
    const int titleLen = GetWindowTextW(hwnd, titleBuf, 512);
    if (titleLen > 0) {
        info.title = wideToUtf8(std::wstring(titleBuf, static_cast<std::size_t>(titleLen)));
    }

    RECT rect{};
    if (GetWindowRect(hwnd, &rect)) {
        info.width = rect.right - rect.left;
        info.height = rect.bottom - rect.top;
        HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{sizeof(MONITORINFO)};
        if (GetMonitorInfoW(mon, &mi)) {
            info.isFullscreen = (rect.left <= mi.rcMonitor.left && rect.top <= mi.rcMonitor.top &&
                                 rect.right >= mi.rcMonitor.right && rect.bottom >= mi.rcMonitor.bottom);
        }
    }

    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != 0) {
        HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (proc) {
            wchar_t pathBuf[1024]{};
            DWORD pathLen = 1024;
            if (QueryFullProcessImageNameW(proc, 0, pathBuf, &pathLen)) {
                const std::filesystem::path exeFsPath(std::wstring(pathBuf, pathLen));
                info.executablePath = pathToUtf8(exeFsPath);
                info.processName = pathToUtf8(exeFsPath.filename());
                info.isLikelyGame = info.isFullscreen && !isNonGameProcess(info.processName);
            }
            CloseHandle(proc);
        }
    }
#endif
    return info;
}

EncoderCapabilities WindowsObsBackend::detectHardwareEncoders()
{
    EncoderCapabilities caps;
    caps.x264 = true;

#if defined(_WIN32) && defined(CLIPSTUDIO_HAS_LIBOBS)
    if (m_libobsLoaded) {
        std::size_t idx = 0;
        const char* encoderId = nullptr;
        while (obs_enum_encoder_types(idx++, &encoderId)) {
            if (!encoderId) {
                continue;
            }
            const std::string_view id(encoderId);
            if (id == "jim_nvenc" || id == "obs_nvenc_h264_tex" || id == "obs_nvenc_h264_soft" || id == "ffmpeg_nvenc") {
                caps.nvencH264 = true;
            } else if (id == "jim_hevc_nvenc" || id == "obs_nvenc_hevc_tex" || id == "obs_nvenc_hevc_soft" || id == "ffmpeg_hevc_nvenc") {
                caps.nvencHevc = true;
            } else if (id == "jim_av1_nvenc" || id == "obs_nvenc_av1_tex" || id == "obs_nvenc_av1_soft") {
                caps.nvencAv1 = true;
            } else if (id == "h264_texture_amf" || id == "h264_fallback_amf") {
                caps.amfH264 = true;
            } else if (id == "h265_texture_amf" || id == "h265_fallback_amf") {
                caps.amfHevc = true;
            } else if (id == "av1_texture_amf" || id == "av1_fallback_amf") {
                caps.amfAv1 = true;
            } else if (id == "obs_qsv11" || id == "obs_qsv11_v2" || id == "obs_qsv11_soft_v2") {
                caps.qsvH264 = true;
            } else if (id == "obs_qsv11_hevc" || id == "obs_qsv11_hevc_soft") {
                caps.qsvHevc = true;
            } else if (id == "obs_qsv11_av1" || id == "obs_qsv11_av1_soft") {
                caps.qsvAv1 = true;
            }
        }
    }
#endif

    return caps;
}

bool WindowsObsBackend::isAvailable() const
{
    return m_initialized.load() && m_libobsLoaded.load();
}

bool WindowsObsBackend::isReplayArmed() const
{
    return m_replayArmed.load();
}

bool WindowsObsBackend::isRecording() const
{
    return m_recordingActive.load();
}

std::uint64_t WindowsObsBackend::currentLiveFrameCountLocked() const
{
    std::uint64_t liveFrames = m_frameCounter;
#if defined(_WIN32) && defined(CLIPSTUDIO_HAS_LIBOBS)
    if (m_libobsLoaded && (m_replayArmed || m_recordingActive)) {
        obs_output_t* activeOut = m_recordOutput ? m_recordOutput : m_replayOutput;
        if (activeOut) {
            liveFrames = static_cast<std::uint64_t>(std::max(0, obs_output_get_total_frames(activeOut)));
        }
        if (liveFrames == 0) {
            liveFrames = static_cast<std::uint64_t>(obs_get_total_frames());
        }
    }
#endif
    m_lastKnownFrameCounter.store(liveFrames, std::memory_order_relaxed);
    return liveFrames;
}

CaptureHealthSnapshot WindowsObsBackend::healthSnapshot() const
{
    std::unique_lock<std::timed_mutex> lock(m_mutex, std::try_to_lock);
    if (!lock.owns_lock()) {
        CaptureHealthSnapshot busySnap;
        busySnap.state = CaptureHealth::Healthy;
        busySnap.replayActive = m_replayArmed.load();
        busySnap.recordingActive = m_recordingActive.load();
        busySnap.frameCounter = m_lastKnownFrameCounter.load(std::memory_order_relaxed);
        return busySnap;
    }
    CaptureHealthSnapshot snap;
    snap.state = m_health;
    snap.replayActive = m_replayArmed;
    snap.recordingActive = m_recordingActive;
    snap.frameCounter = m_frameCounter;
    snap.droppedFrames = m_droppedFrames;
    snap.lastFrameAgeMs = (m_lastFrameEpochMs > 0) ? (steadyNowMs() - m_lastFrameEpochMs) : 0;
    snap.activeCaptureMethod = m_activeMethod;
    snap.lastError = m_lastError;
    snap.activeEncoderId = m_activeEncoderId;
    snap.activeVideoSourceId = m_activeVideoSourceId;

#if defined(_WIN32) && defined(CLIPSTUDIO_HAS_LIBOBS)
    if (g_obsDriverWedged.load(std::memory_order_acquire) ||
        g_obsEncoderFaultDetected.load(std::memory_order_acquire)) {
        snap.state = CaptureHealth::EncoderError;
    }
    std::uint64_t liveDropped = m_droppedFrames;
    int audioEncCount = m_masterAudioEncoder ? 1 : 0;
    for (const obs_encoder* enc : m_audioEncoders) {
        if (enc) {
            ++audioEncCount;
        }
    }
    snap.activeAudioEncoders = audioEncCount;

    if (m_libobsLoaded && (m_replayArmed || m_recordingActive)) {
        obs_output_t* activeOut = m_recordOutput ? m_recordOutput : m_replayOutput;
        if (activeOut) {
            liveDropped = static_cast<std::uint64_t>(std::max(0, obs_output_get_frames_dropped(activeOut)));
        }
        snap.averageFrameTimeNs = obs_get_average_frame_time_ns();
        snap.laggedFrames = obs_get_lagged_frames();
        snap.totalVideoFrames = obs_get_total_frames();
    }
    const std::uint64_t liveFrames = currentLiveFrameCountLocked();
    snap.frameCounter = liveFrames;
    snap.droppedFrames = liveDropped;

    if (m_activeMethod == CaptureMethod::GameCaptureSignedHook && (m_replayArmed || m_recordingActive)) {
        const std::int64_t elapsed = steadyNowMs() - m_hookStartEpochMs;
        if (evaluateGameCaptureFallback(elapsed, liveFrames > 0)) {
            snap.state = CaptureHealth::HookBlockedFallback;
        }
    }
#endif
    return snap;
}

bool WindowsObsBackend::recoverPipeline()
{
    std::unique_lock<std::timed_mutex> lock(m_mutex, std::chrono::milliseconds(2000));
    if (!lock.owns_lock()) {
        spdlog::warn("WindowsObsBackend::recoverPipeline timed out waiting for capture mutex.");
        return false;
    }
    if (!m_initialized || !m_libobsLoaded) {
        return false;
    }
#if defined(_WIN32) && defined(CLIPSTUDIO_HAS_LIBOBS)
    if (g_obsDriverWedged.load(std::memory_order_acquire)) {
        m_replayArmed = false;
        m_recordingActive = false;
        m_health = CaptureHealth::EncoderError;
        return false;
    }
    if (g_obsAmfTextureOomDetected.exchange(false, std::memory_order_acq_rel)) {
        m_preferAmfFallback = true;
    }
    g_obsEncoderFaultDetected.store(false, std::memory_order_release);
#endif

    const bool wasReplay = m_replayArmed;
    const bool wasRecording = m_recordingActive;
    if (!wasReplay && !wasRecording) {
        return true;
    }

    const std::uint64_t liveFrames = currentLiveFrameCountLocked();
    if (m_activeMethod == CaptureMethod::GameCaptureSignedHook &&
        evaluateGameCaptureFallback(steadyNowMs() - m_hookStartEpochMs, liveFrames > 0)) {
        m_config.method = CaptureMethod::DxgiOrWgcMonitor;
    } else if (m_activeMethod == CaptureMethod::DxgiOrWgcMonitor &&
               !m_forceMonitorWgc &&
               evaluateGameCaptureFallback(steadyNowMs() - m_hookStartEpochMs, liveFrames > 0)) {
        m_forceMonitorWgc = true;
    }

    m_replayArmed = false;
    m_recordingActive = false;
    if (!destroyActiveObsObjectsBounded(4000)) {
        return false;
    }
    m_videoInitialized = false;

    if (!ensureActivePipeline()) {
        return false;
    }

    bool ok = true;
    if (wasReplay) {
        ok = armReplayLocked(m_config.replayDurationSec, m_config.replayMaxRamMb) && ok;
    }
    if (wasRecording) {
        ok = startRecordingLocked() && ok;
    }
    return ok;
}

}
