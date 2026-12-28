#include "capture/LinuxObsBackend.h"
#include "capture/AudioHistory.h"
#include "capture/AudioLevels.h"
#include "capture/AudioRouting.h"
#include "capture/ProcessAudio.h"
#include "capture/WaylandOutputs.h"
#include "core/KWinWindowTracker.h"

#include <cstring>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QObject>
#include <QRect>
#include <QScreen>
#include <QString>
#include <QThread>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <map>
#include <thread>
#include <utility>
#include <unordered_set>
#include <vector>

#include <spdlog/spdlog.h>

#if defined(__linux__)
#include <dlfcn.h>
#include <fcntl.h>
#include <unistd.h>
#endif

#if defined(__linux__) && defined(FRAGMAN_HAS_QT_WAYLAND)
#include <QtGui/qguiapplication_platform.h>
#endif

#if defined(__linux__) && defined(FRAGMAN_HAS_LIBPULSE)
#include <pulse/pulseaudio.h>
#endif

#if defined(__linux__) && __has_include(<va/va.h>) && __has_include(<va/va_drm.h>)
#include <va/va.h>
#include <va/va_drm.h>
#define FRAGMAN_HAS_VA_HEADERS 1
#endif

#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
#include <obs.h>
#include <util/platform.h>
#if __has_include(<obs-nix-platform.h>)
#include <obs-nix-platform.h>
#define FRAGMAN_HAS_OBS_NIX_PLATFORM 1
#elif __has_include(<obs/obs-nix-platform.h>)
#include <obs/obs-nix-platform.h>
#define FRAGMAN_HAS_OBS_NIX_PLATFORM 1
#endif
#endif

namespace fragman {

namespace {

constexpr const char* kDefaultVaapiDevice = "/dev/dri/renderD128";
constexpr std::int64_t kReplaySaveTimeoutMs = 30000;
// A recording may need a moment to finish its file on a slow disk, a replay buffer has nothing left to write.
constexpr int kRecordingStopMs = 5000;
constexpr int kReplayStopMs = 120;
constexpr int kForcedStopMs = 1500;
// Longer than everything above together.
constexpr int kTeardownTimeoutMs = 10000;

QHash<QString, QSize> waylandSizes()
{
    return QGuiApplication::platformName().startsWith(QLatin1String("wayland")) ? wayland_outputs::pixelSizes()
                                                                                 : QHash<QString, QSize>();
}

QSize screenPixels(const QScreen& screen, const QHash<QString, QSize>& real)
{
    if (const auto it = real.constFind(screen.name()); it != real.cend()) {
        return *it;
    }
    return (QSizeF(screen.geometry().size()) * screen.devicePixelRatio()).toSize();
}

// Screens come and go on the main thread, the capture is built up on others. Those read the sizes from here.
struct ScreenSizes {
    std::mutex mutex;
    std::vector<QSize> pixels;
};

ScreenSizes& screenSizes()
{
    static ScreenSizes sizes;
    return sizes;
}

bool onGuiThread()
{
    return QCoreApplication::instance() && QThread::currentThread() == QCoreApplication::instance()->thread();
}

void rememberScreenSizes(const QScreen* removed = nullptr)
{
    std::vector<QSize> pixels;
    const QHash<QString, QSize> real = waylandSizes();
    for (const QScreen* screen : QGuiApplication::screens()) {
        if (screen != removed) {
            pixels.push_back(screenPixels(*screen, real));
        }
    }
    const std::lock_guard<std::mutex> lock(screenSizes().mutex);
    screenSizes().pixels = std::move(pixels);
}

enum class NixPlatformKind {
    Offscreen = 0,
    Wayland = 1,
    X11 = 2,
};

std::int64_t steadyNowMs()
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

NixPlatformKind detectPlatformKind()
{
    auto* guiApp = qobject_cast<QGuiApplication*>(QGuiApplication::instance());
    if (!guiApp) {
        return NixPlatformKind::Offscreen;
    }
    const QString platform = guiApp->platformName().toLower();
    if (platform.startsWith(QStringLiteral("wayland"))) {
        return NixPlatformKind::Wayland;
    }
    if (platform == QStringLiteral("xcb")) {
        return NixPlatformKind::X11;
    }
    return NixPlatformKind::Offscreen;
}

#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
std::filesystem::path resolveExecutableDir()
{
    std::error_code ec;
    const std::filesystem::path selfExe = std::filesystem::read_symlink("/proc/self/exe", ec);
    if (!ec && !selfExe.empty()) {
        return selfExe.parent_path();
    }
    if (QCoreApplication::instance()) {
        return std::filesystem::path(QCoreApplication::applicationDirPath().toStdString());
    }
    return {};
}

std::filesystem::path resolveObsConfigDir()
{
    std::error_code ec;
    std::filesystem::path base;
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && xdg[0] != '\0') {
        base = std::filesystem::path(xdg);
    } else if (const char* home = std::getenv("HOME"); home && home[0] != '\0') {
        base = std::filesystem::path(home) / ".config";
    } else {
        base = std::filesystem::temp_directory_path(ec);
    }
    const std::filesystem::path configDir = base / "Fragman" / "obs-config";
    std::filesystem::create_directories(configDir, ec);
    return configDir;
}
#endif

struct VaapiEncodeCaps {
    bool h264 = false;
    bool hevc = false;
    bool hevc10 = false;
    bool av1 = false;

    bool any() const { return h264 || hevc || av1; }
};

VaapiEncodeCaps probeVaapiEncodeEntrypoints(const char* devicePath)
{
    VaapiEncodeCaps result;
#if defined(__linux__) && defined(FRAGMAN_HAS_VA_HEADERS)
    const int fd = ::open(devicePath, O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        return result;
    }

    void* vaLib = ::dlopen("libva.so.2", RTLD_LAZY | RTLD_LOCAL);
    void* vaDrmLib = ::dlopen("libva-drm.so.2", RTLD_LAZY | RTLD_LOCAL);
    if (!vaLib || !vaDrmLib) {
        if (vaDrmLib) {
            ::dlclose(vaDrmLib);
        }
        if (vaLib) {
            ::dlclose(vaLib);
        }
        ::close(fd);
        return result;
    }

    using VaGetDisplayDrmFn = VADisplay (*)(int);
    using VaInitializeFn = VAStatus (*)(VADisplay, int*, int*);
    using VaTerminateFn = VAStatus (*)(VADisplay);
    using VaMaxNumEntrypointsFn = int (*)(VADisplay);
    using VaQueryConfigEntrypointsFn = VAStatus (*)(VADisplay, VAProfile, VAEntrypoint*, int*);

    const auto fnGetDisplay = reinterpret_cast<VaGetDisplayDrmFn>(::dlsym(vaDrmLib, "vaGetDisplayDRM"));
    const auto fnInit = reinterpret_cast<VaInitializeFn>(::dlsym(vaLib, "vaInitialize"));
    const auto fnTerm = reinterpret_cast<VaTerminateFn>(::dlsym(vaLib, "vaTerminate"));
    const auto fnMaxEp = reinterpret_cast<VaMaxNumEntrypointsFn>(::dlsym(vaLib, "vaMaxNumEntrypoints"));
    const auto fnQueryEp = reinterpret_cast<VaQueryConfigEntrypointsFn>(::dlsym(vaLib, "vaQueryConfigEntrypoints"));

    if (fnGetDisplay && fnInit && fnTerm && fnMaxEp && fnQueryEp) {
        VADisplay dpy = fnGetDisplay(fd);
        int major = 0;
        int minor = 0;
        if (dpy && fnInit(dpy, &major, &minor) == VA_STATUS_SUCCESS) {
            const int maxEp = std::max(1, fnMaxEp(dpy));
            std::vector<VAEntrypoint> entrypoints(static_cast<std::size_t>(maxEp));

            auto hasEncodeEntrypoint = [&](VAProfile profile) -> bool {
                int numEp = 0;
                if (fnQueryEp(dpy, profile, entrypoints.data(), &numEp) != VA_STATUS_SUCCESS || numEp <= 0) {
                    return false;
                }
                const int count = std::min(numEp, maxEp);
                for (int i = 0; i < count; ++i) {
                    if (entrypoints[static_cast<std::size_t>(i)] == VAEntrypointEncSlice ||
                        entrypoints[static_cast<std::size_t>(i)] == VAEntrypointEncSliceLP) {
                        return true;
                    }
                }
                return false;
            };

            result.h264 = hasEncodeEntrypoint(VAProfileH264High) ||
                hasEncodeEntrypoint(VAProfileH264Main) ||
                hasEncodeEntrypoint(VAProfileH264ConstrainedBaseline);
            result.hevc10 = hasEncodeEntrypoint(VAProfileHEVCMain10);
            result.hevc = result.hevc10 || hasEncodeEntrypoint(VAProfileHEVCMain);
            result.av1 = hasEncodeEntrypoint(VAProfileAV1Profile0) ||
                hasEncodeEntrypoint(VAProfileAV1Profile1);

            fnTerm(dpy);
        }
    }

    ::dlclose(vaDrmLib);
    ::dlclose(vaLib);
    ::close(fd);
#else
    (void)devicePath;
#endif
    return result;
}

struct VaapiDevice {
    std::string path = kDefaultVaapiDevice;
    VaapiEncodeCaps caps;
};

const VaapiDevice& vaapiDevice()
{
    static const VaapiDevice s_device = [] {
        VaapiDevice dev;
        std::error_code ec;
        for (int minor = 128; minor < 144; ++minor) {
            const std::string path = "/dev/dri/renderD" + std::to_string(minor);
            if (!std::filesystem::exists(path, ec)) {
                continue;
            }
            const VaapiEncodeCaps caps = probeVaapiEncodeEntrypoints(path.c_str());
            if (caps.any()) {
                dev.path = path;
                dev.caps = caps;
                break;
            }
        }
        return dev;
    }();
    return s_device;
}

#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
// Device file of the graphics card that draws the captured picture, empty when the driver does not tell.
std::string screenRenderNode()
{
    using GetProc = void* (*)(const char*);
    using GetDisplay = void* (*)();
    using QueryDisplay = unsigned int (*)(void*, int, std::intptr_t*);
    using QueryDevice = const char* (*)(void*, int);
    constexpr int kEglDevice = 0x322C;
    constexpr int kEglRenderNodeFile = 0x3377;

    void* egl = ::dlopen("libEGL.so.1", RTLD_LAZY | RTLD_LOCAL);
    if (!egl) {
        return {};
    }
    std::string node;
    const auto getProc = reinterpret_cast<GetProc>(::dlsym(egl, "eglGetProcAddress"));
    const auto getDisplay = reinterpret_cast<GetDisplay>(::dlsym(egl, "eglGetCurrentDisplay"));
    const auto queryDisplay = getProc ? reinterpret_cast<QueryDisplay>(getProc("eglQueryDisplayAttribEXT")) : nullptr;
    const auto queryDevice = getProc ? reinterpret_cast<QueryDevice>(getProc("eglQueryDeviceStringEXT")) : nullptr;
    if (getDisplay && queryDisplay && queryDevice) {
        obs_enter_graphics();
        std::intptr_t device = 0;
        if (void* display = getDisplay(); display && queryDisplay(display, kEglDevice, &device) && device) {
            const char* path = queryDevice(reinterpret_cast<void*>(device), kEglRenderNodeFile);
            node = path ? path : "";
        }
        obs_leave_graphics();
    }
    ::dlclose(egl);
    return node;
}

bool isNvidia(const std::string& renderNode)
{
    std::ifstream file("/sys/class/drm/" + std::filesystem::path(renderNode).filename().string() + "/device/vendor");
    std::string vendor;
    return file >> vendor && vendor == "0x10de";
}

// A saved sound device. Everything else that is not known right now is the name of a program.
bool isSoundDeviceName(std::string_view id)
{
    return id.starts_with("alsa_") || id.starts_with("bluez_") || id.ends_with(".monitor");
}
#endif

#if defined(__linux__) && defined(FRAGMAN_HAS_LIBPULSE)
struct PulseAudioSnapshot {
    std::string defaultSink;
    std::string defaultSource;
    std::vector<AudioSourceInfo> devices;
    std::vector<AudioSourceInfo> appStreams;
    std::unordered_set<std::string> sinkNames;
    std::unordered_set<std::string> sourceNames;
};

struct PulseQueryState {
    pa_threaded_mainloop* mainloop = nullptr;
    pa_context* context = nullptr;
    bool ready = false;
    bool failed = false;
    bool done = false;
    std::string selfPidStr;
    std::unordered_set<std::string> seenAppKeys;
    PulseAudioSnapshot snapshot;
};

void pulseQueryStateCb(pa_context* ctx, void* userdata)
{
    auto* st = static_cast<PulseQueryState*>(userdata);
    if (!st || !ctx) {
        return;
    }
    switch (pa_context_get_state(ctx)) {
    case PA_CONTEXT_READY:
        st->ready = true;
        pa_threaded_mainloop_signal(st->mainloop, 0);
        break;
    case PA_CONTEXT_FAILED:
    case PA_CONTEXT_TERMINATED:
        st->failed = true;
        pa_threaded_mainloop_signal(st->mainloop, 0);
        break;
    default:
        break;
    }
}

void pulseServerInfoCb(pa_context*, const pa_server_info* info, void* userdata)
{
    auto* st = static_cast<PulseQueryState*>(userdata);
    if (!st) {
        return;
    }
    if (info) {
        if (info->default_sink_name) {
            st->snapshot.defaultSink = info->default_sink_name;
        }
        if (info->default_source_name) {
            st->snapshot.defaultSource = info->default_source_name;
        }
    }
    st->done = true;
    pa_threaded_mainloop_signal(st->mainloop, 0);
}

void pulseSinkInfoCb(pa_context*, const pa_sink_info* info, int eol, void* userdata)
{
    auto* st = static_cast<PulseQueryState*>(userdata);
    if (!st) {
        return;
    }
    if (eol > 0 || !info) {
        st->done = true;
        pa_threaded_mainloop_signal(st->mainloop, 0);
        return;
    }
    if (info->name && info->name[0] != '\0') {
        const std::string name(info->name);
        const std::string desc = (info->description && info->description[0] != '\0')
            ? std::string(info->description)
            : name;
        const bool isDefault = !st->snapshot.defaultSink.empty() && name == st->snapshot.defaultSink;
        st->snapshot.sinkNames.insert(name);
        st->snapshot.devices.push_back(AudioSourceInfo{name, desc, false, false, isDefault, true});
    }
}

void pulseSourceInfoCb(pa_context*, const pa_source_info* info, int eol, void* userdata)
{
    auto* st = static_cast<PulseQueryState*>(userdata);
    if (!st) {
        return;
    }
    if (eol > 0 || !info) {
        st->done = true;
        pa_threaded_mainloop_signal(st->mainloop, 0);
        return;
    }
    if (info->monitor_of_sink != PA_INVALID_INDEX) {
        return;
    }
    if (info->name && info->name[0] != '\0') {
        const std::string name(info->name);
        const std::string desc = (info->description && info->description[0] != '\0')
            ? std::string(info->description)
            : name;
        const bool isDefault = !st->snapshot.defaultSource.empty() && name == st->snapshot.defaultSource;
        st->snapshot.sourceNames.insert(name);
        st->snapshot.devices.push_back(AudioSourceInfo{name, desc, true, false, isDefault, true});
    }
}

void pulseSinkInputInfoCb(pa_context*, const pa_sink_input_info* info, int eol, void* userdata)
{
    auto* st = static_cast<PulseQueryState*>(userdata);
    if (!st) {
        return;
    }
    if (eol > 0 || !info) {
        st->done = true;
        pa_threaded_mainloop_signal(st->mainloop, 0);
        return;
    }
    if (st->snapshot.appStreams.size() >= 40 || !info->proplist) {
        return;
    }

    const char* pidProp = pa_proplist_gets(info->proplist, PA_PROP_APPLICATION_PROCESS_ID);
    if (pidProp && st->selfPidStr == pidProp) {
        return;
    }

    const char* binaryProp = pa_proplist_gets(info->proplist, PA_PROP_APPLICATION_PROCESS_BINARY);
    const char* appNameProp = pa_proplist_gets(info->proplist, PA_PROP_APPLICATION_NAME);
    const char* mediaNameProp = pa_proplist_gets(info->proplist, PA_PROP_MEDIA_NAME);

    std::string targetId;
    if (binaryProp && binaryProp[0] != '\0') {
        targetId = binaryProp;
    } else if (appNameProp && appNameProp[0] != '\0') {
        targetId = appNameProp;
    } else if (mediaNameProp && mediaNameProp[0] != '\0') {
        targetId = mediaNameProp;
    }
    if (targetId.empty() || !st->seenAppKeys.insert(targetId).second) {
        return;
    }

    std::string displayName = targetId;
    if (appNameProp && appNameProp[0] != '\0' && targetId != appNameProp) {
        displayName += " — ";
        displayName += appNameProp;
    } else if (mediaNameProp && mediaNameProp[0] != '\0' && targetId != mediaNameProp) {
        displayName += " — ";
        displayName += mediaNameProp;
    }

    st->snapshot.appStreams.push_back(AudioSourceInfo{
        std::move(targetId),
        std::move(displayName),
        false,
        true,
        false,
        true,
    });
}

void pulseDeadlineCb(pa_mainloop_api*, pa_time_event*, const struct timeval*, void* userdata)
{
    auto* st = static_cast<PulseQueryState*>(userdata);
    st->failed = true;
    pa_threaded_mainloop_signal(st->mainloop, 0);
}

bool waitForPulseOperation(PulseQueryState& st, pa_operation* op)
{
    if (!op) {
        return false;
    }
    while (!st.done && !st.failed) {
        pa_threaded_mainloop_wait(st.mainloop);
    }
    const bool ok = st.done && !st.failed;
    pa_operation_cancel(op);
    pa_operation_unref(op);
    return ok;
}

PulseAudioSnapshot queryPulseAudio(bool includeAppStreams)
{
    PulseQueryState st;
    st.selfPidStr = std::to_string(static_cast<unsigned long>(::getpid()));
    st.mainloop = pa_threaded_mainloop_new();
    if (!st.mainloop) {
        return st.snapshot;
    }
    pa_mainloop_api* api = pa_threaded_mainloop_get_api(st.mainloop);
    st.context = pa_context_new(api, "Fragman Enumerator");
    if (!st.context) {
        pa_threaded_mainloop_free(st.mainloop);
        return st.snapshot;
    }

    pa_context_set_state_callback(st.context, &pulseQueryStateCb, &st);
    pa_threaded_mainloop_lock(st.mainloop);
    if (pa_context_connect(st.context, nullptr, PA_CONTEXT_NOFLAGS, nullptr) < 0 ||
        pa_threaded_mainloop_start(st.mainloop) < 0) {
        pa_threaded_mainloop_unlock(st.mainloop);
        pa_context_set_state_callback(st.context, nullptr, nullptr);
        pa_context_unref(st.context);
        pa_threaded_mainloop_free(st.mainloop);
        return st.snapshot;
    }

    pa_time_event* deadline = pa_context_rttime_new(
        st.context, pa_rtclock_now() + 2 * PA_USEC_PER_SEC, &pulseDeadlineCb, &st);
    while (!st.ready && !st.failed) {
        pa_threaded_mainloop_wait(st.mainloop);
    }

    if (st.ready && !st.failed) {
        st.done = false;
        waitForPulseOperation(st, pa_context_get_server_info(st.context, &pulseServerInfoCb, &st));

        st.done = false;
        waitForPulseOperation(st, pa_context_get_sink_info_list(st.context, &pulseSinkInfoCb, &st));

        st.done = false;
        waitForPulseOperation(st, pa_context_get_source_info_list(st.context, &pulseSourceInfoCb, &st));

        if (includeAppStreams) {
            st.done = false;
            waitForPulseOperation(st, pa_context_get_sink_input_info_list(st.context, &pulseSinkInputInfoCb, &st));
        }
    }

    if (deadline) {
        api->time_free(deadline);
    }
    pa_context_set_state_callback(st.context, nullptr, nullptr);
    pa_context_disconnect(st.context);
    pa_context_unref(st.context);
    st.context = nullptr;
    pa_threaded_mainloop_unlock(st.mainloop);
    pa_threaded_mainloop_stop(st.mainloop);
    pa_threaded_mainloop_free(st.mainloop);
    // Half a list would look like unplugged devices.
    return st.failed ? PulseAudioSnapshot{} : st.snapshot;
}
#endif

#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
std::atomic<bool> g_obsEncoderFaultDetected{false};
std::atomic<bool> g_obsDriverWedged{false};
std::atomic<bool> g_sharingRefused{false};
std::atomic<std::uint64_t> g_replaySavesCompleted{0};
std::atomic<std::uint64_t> g_replaySavesFailed{0};

void onReplaySaved(void* output, calldata_t*)
{
    std::string path;
    calldata_t cd{};
    if (proc_handler_t* ph = obs_output_get_proc_handler(static_cast<obs_output_t*>(output));
        ph && proc_handler_call(ph, "get_last_replay", &cd)) {
        const char* value = calldata_string(&cd, "path");
        path = value ? value : "";
    }
    calldata_free(&cd);

    std::error_code ec;
    const std::uintmax_t size = path.empty() ? 0 : std::filesystem::file_size(path, ec);
    if (!path.empty() && (ec || size == 0)) {
        if (!ec) {
            std::filesystem::remove(path, ec);
        }
        g_replaySavesFailed.fetch_add(1, std::memory_order_acq_rel);
        return;
    }
    g_replaySavesCompleted.fetch_add(1, std::memory_order_acq_rel);
}

void shutdownObsAtProcessExit()
{
    LinuxObsBackend::shutdownProcessGlobal();
}

void obsDiagnosticLogHandler(int lvl, const char* msg, va_list args, void*)
{
    if (!msg) {
        return;
    }
    if (std::strstr(msg, "buffer contains corrupted data")) {
        return;
    }
    char buf[1024];
    const int n = std::vsnprintf(buf, sizeof(buf), msg, args);
    if (n <= 0) {
        return;
    }
    const std::string_view text(buf, static_cast<std::size_t>(std::min<int>(n, static_cast<int>(sizeof(buf) - 1))));
    if (text.find("Error encoding with encoder") != std::string_view::npos ||
        text.find("QueryOutput failed") != std::string_view::npos ||
        text.find("SubmitInput failed") != std::string_view::npos ||
        text.find("NVENC Error:") != std::string_view::npos ||
        text.find("Encode failed") != std::string_view::npos ||
        text.find("encode failed") != std::string_view::npos ||
        text.find("MFX_ERR_DEVICE_LOST") != std::string_view::npos ||
        text.find("MFX_ERR_DEVICE_FAILED") != std::string_view::npos ||
        (text.find("vaapi") != std::string_view::npos && text.find("failed") != std::string_view::npos) ||
        (text.find("VAAPI") != std::string_view::npos && text.find("failed") != std::string_view::npos)) {
        g_obsEncoderFaultDetected.store(true, std::memory_order_release);
    }
    if (lvl <= LOG_WARNING && text.find("_replay'") != std::string_view::npos &&
        (text.find("Failed to create process pipe") != std::string_view::npos ||
         text.find("Failed to create muxer thread") != std::string_view::npos ||
         text.find("Could not write") != std::string_view::npos)) {
        g_replaySavesFailed.fetch_add(1, std::memory_order_acq_rel);
    }
    if (text.find("denied or cancelled by user") != std::string_view::npos) {
        g_sharingRefused.store(true, std::memory_order_release);
    }
    if (text.find("Attempted to add Scene without specifying a canvas") != std::string_view::npos) {
        return;
    }
    if (lvl <= LOG_ERROR) {
        spdlog::error("[libobs] {}", text);
    } else if (lvl <= LOG_WARNING) {
        spdlog::warn("[libobs] {}", text);
    } else if (text.find("pipewire") != std::string_view::npos ||
        text.find("pulse") != std::string_view::npos ||
        text.find("vaapi") != std::string_view::npos ||
        text.find("VAAPI encoder") != std::string_view::npos) {
        spdlog::info("[libobs] {}", text);
    }
}

bool isObsEncoderRegistered(std::string_view targetId)
{
    std::size_t idx = 0;
    const char* id = nullptr;
    while (obs_enum_encoder_types(idx++, &id)) {
        if (id && targetId == id) {
            return true;
        }
    }
    return false;
}

bool isObsSourceRegistered(std::string_view targetId)
{
    std::size_t idx = 0;
    const char* id = nullptr;
    while (obs_enum_input_types(idx++, &id)) {
        if (id && targetId == id) {
            return true;
        }
    }
    return false;
}

// Stops all of them at the same time, so that the wait is that of the slowest.
void stopAndReleaseObsOutputs(std::initializer_list<obs_output_t**> outputs, int gracefulMs)
{
    const auto anyActive = [&outputs] {
        return std::any_of(outputs.begin(), outputs.end(), [](obs_output_t** output) { return *output && obs_output_active(*output); });
    };
    const auto waitFor = [&anyActive](int timeoutMs) {
        const std::int64_t start = steadyNowMs();
        while (anyActive() && steadyNowMs() - start < timeoutMs) {
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }
    };
    for (obs_output_t** output : outputs) {
        if (*output && obs_output_active(*output)) {
            obs_output_stop(*output);
        }
    }
    waitFor(gracefulMs);
    if (anyActive()) {
        for (obs_output_t** output : outputs) {
            if (*output && obs_output_active(*output)) {
                obs_output_force_stop(*output);
            }
        }
        waitFor(kForcedStopMs);
    }
    for (obs_output_t** output : outputs) {
        obs_output_release(std::exchange(*output, nullptr));
    }
}

void addTrailingSlash(std::string& path)
{
    if (!path.empty() && path.back() != '/') {
        path.push_back('/');
    }
}

// The replay buffer reads these again for every clip it writes.
void nameNextReplay(
    obs_output_t* output, const CaptureConfig& cfg, const std::string& game, std::vector<std::string>& taken)
{
    const std::string path = obs_common::buildOutputFilePath(cfg, game, {}, taken);
    obs_common::rememberOutputPath(taken, path);
    const std::filesystem::path target = path;
    std::error_code ec;
    std::filesystem::create_directories(target.parent_path(), ec);
    obs_data_t* settings = obs_data_create();
    obs_data_set_string(settings, "directory", target.parent_path().string().c_str());
    obs_data_set_string(settings, "format", target.stem().string().c_str());
    obs_output_update(output, settings);
    obs_data_release(settings);
}

std::string outputError(const char* prefix, obs_output_t* output)
{
    const char* detail = output ? obs_output_get_last_error(output) : nullptr;
    return (detail && detail[0] != '\0') ? std::string(prefix) + ": " + detail : std::string(prefix);
}

struct ObsRuntimePaths {
    std::filesystem::path plugins;
    std::filesystem::path data;
};

ObsRuntimePaths resolveObsRuntimePaths(const std::filesystem::path& exeDir)
{
    std::vector<ObsRuntimePaths> roots{{exeDir / "obs-plugins", exeDir / "data"}};
#ifdef FRAGMAN_LIBOBS_DIR
    const std::filesystem::path devDir(FRAGMAN_LIBOBS_DIR);
    roots.push_back({devDir / "obs-plugins", devDir / "data"});
#endif
    roots.push_back({"/usr/lib/obs-plugins", "/usr/share/obs"});
    roots.push_back({"/usr/lib64/obs-plugins", "/usr/share/obs"});
    roots.push_back({"/usr/local/lib/obs-plugins", "/usr/local/share/obs"});
    std::error_code ec;
    for (const ObsRuntimePaths& root : roots) {
        if (std::filesystem::is_directory(root.plugins, ec)) {
            return root;
        }
    }
    return roots.front();
}

bool loadSingleAllowlistedPlugin(
    std::string_view plugin,
    const std::filesystem::path& exeDir,
    std::unordered_set<std::string>& loadedPlugins)
{
    if (!LinuxObsBackend::isPluginAllowed(plugin)) {
        return false;
    }
    const std::string pluginStr(plugin);
    if (loadedPlugins.find(pluginStr) != loadedPlugins.end()) {
        return true;
    }

    std::error_code ec;
    const ObsRuntimePaths runtime = resolveObsRuntimePaths(exeDir);
    const std::filesystem::path foundBin = runtime.plugins / (pluginStr + ".so");
    if (!std::filesystem::exists(foundBin, ec)) {
        return false;
    }

    std::string pluginDataPath;
    const std::filesystem::path pluginData = runtime.data / "obs-plugins" / pluginStr;
    if (std::filesystem::is_directory(pluginData, ec)) {
        pluginDataPath = pluginData.generic_string();
        addTrailingSlash(pluginDataPath);
    }

    const std::string binPath = foundBin.generic_string();
    obs_module_t* mod = nullptr;
    const int loadRes = obs_open_module(
        &mod,
        binPath.c_str(),
        pluginDataPath.empty() ? nullptr : pluginDataPath.c_str());
    if (loadRes == MODULE_SUCCESS && mod) {
        if (obs_init_module(mod)) {
            loadedPlugins.insert(pluginStr);
            spdlog::info("LinuxObsBackend: loaded plugin '{}' from '{}'.", pluginStr, binPath);
            return true;
        }
        spdlog::warn("LinuxObsBackend: obs_init_module failed for '{}'.", pluginStr);
        return false;
    }
    spdlog::warn("LinuxObsBackend: failed to open plugin '{}' (code={}).", binPath, loadRes);
    return false;
}

std::unordered_set<std::string>& processLoadedPlugins()
{
    static std::unordered_set<std::string> s_loaded;
    return s_loaded;
}

void loadAllowlistedPlugins(const std::filesystem::path& exeDir)
{
    std::error_code ec;
    const std::filesystem::path libobsData = resolveObsRuntimePaths(exeDir).data / "libobs";
    if (std::filesystem::is_directory(libobsData, ec)) {
        std::string dataPath = libobsData.generic_string();
        addTrailingSlash(dataPath);
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif
        obs_add_data_path(dataPath.c_str());
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif
        spdlog::info("LinuxObsBackend: using libobs data path '{}'.", dataPath);
    } else {
        spdlog::error("LinuxObsBackend: libobs data directory '{}' is missing.", libobsData.generic_string());
    }

    auto& loadedPlugins = processLoadedPlugins();
    for (const std::string_view plugin : LinuxObsBackend::kAllowedPlugins) {
        if (plugin == "linux-pipewire" || plugin == "linux-capture") {
            continue;
        }
        loadSingleAllowlistedPlugin(plugin, exeDir, loadedPlugins);
    }
    obs_post_load_modules();
    process_audio::registerSource();
}

void resolveMonitorSize(int requestedIndex, std::uint32_t& widthOut, std::uint32_t& heightOut)
{
    widthOut = 1920;
    heightOut = 1080;
    const std::lock_guard<std::mutex> lock(screenSizes().mutex);
    const std::vector<QSize>& screens = screenSizes().pixels;
    if (screens.empty()) {
        return;
    }
    const QSize pixels = screens[static_cast<std::size_t>(std::clamp(requestedIndex, 0, static_cast<int>(screens.size()) - 1))];
    widthOut = static_cast<std::uint32_t>(std::max(320, pixels.width()));
    heightOut = static_cast<std::uint32_t>(std::max(240, pixels.height()));
}
#endif

}

LinuxObsBackend::LinuxObsBackend()
    : m_windowTracker(std::make_unique<KWinWindowTracker>())
{
    auto* guiApp = qobject_cast<QGuiApplication*>(QGuiApplication::instance());
    if (!guiApp || !onGuiThread()) {
        return;
    }
    m_screenWatch = std::make_unique<QObject>();
    const auto watch = [this](QScreen* screen) {
        QObject::connect(screen, &QScreen::geometryChanged, m_screenWatch.get(), [] { rememberScreenSizes(); });
    };
    for (QScreen* screen : guiApp->screens()) {
        watch(screen);
    }
    QObject::connect(guiApp, &QGuiApplication::screenAdded, m_screenWatch.get(), [watch](QScreen* screen) {
        watch(screen);
        rememberScreenSizes();
    });
    QObject::connect(guiApp, &QGuiApplication::screenRemoved, m_screenWatch.get(),
                     [](QScreen* screen) { rememberScreenSizes(screen); });
#if defined(FRAGMAN_HAS_QT_WAYLAND)
    if (auto* wayland = guiApp->nativeInterface<QNativeInterface::QWaylandApplication>()) {
        m_waylandDisplay = wayland->display();
    }
#endif
}

LinuxObsBackend::~LinuxObsBackend()
{
    shutdown();
}

bool LinuxObsBackend::initialize(const CaptureConfig& cfg)
{
    // Both belong to the main thread. A later try on another one uses what is there.
    if (!m_initialized && onGuiThread() && detectPlatformKind() != NixPlatformKind::Offscreen) {
        rememberScreenSizes();
        if (m_windowTracker) {
            m_windowTracker->initialize();
        }
    }
    std::unique_lock<std::timed_mutex> lock(m_mutex, std::chrono::milliseconds(1500));
    if (!lock.owns_lock()) {
        spdlog::warn("LinuxObsBackend::initialize timed out waiting for capture mutex.");
        return false;
    }
    return initializeLocked(cfg);
}

bool LinuxObsBackend::initializeLocked(const CaptureConfig& cfg)
{
    if (m_initialized) {
        if (cfg.monitorIndex != m_config.monitorIndex || cfg.method != m_config.method) {
            m_forceScreenCaptureFallback = false;
        }
        const bool otherTarget = cfg.monitorIndex != m_config.monitorIndex ||
            (cfg.method == CaptureMethod::WindowWgc) != (m_config.method == CaptureMethod::WindowWgc);
        m_config = cfg;
        if (otherTarget) {
            forgetPipewireRestoreTokenLocked();
        } else if (!cfg.pipewireRestoreToken.empty()) {
            std::lock_guard<std::mutex> tokenLock(m_tokenMutex);
            m_restoreToken = cfg.pipewireRestoreToken;
        }
#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
        for (std::size_t i = 0; i < m_audioSources.size(); ++i) {
            if (m_audioSources[i]) {
                obs_source_set_volume(m_audioSources[i], obs_common::gainDbToMultiplier(cfg.audioTracks[i].gainDb));
                obs_source_set_muted(m_audioSources[i], !cfg.audioTracks[i].enabled);
            } else if (m_audioRouter && m_audioEncoders[i]) {
                m_audioRouter->setTrack(
                    cfg.audioTracks[i].role, obs_common::gainDbToMultiplier(cfg.audioTracks[i].gainDb), !cfg.audioTracks[i].enabled);
            }
        }
#endif
        return true;
    }

    m_config = cfg;
    {
        std::lock_guard<std::mutex> tokenLock(m_tokenMutex);
        m_restoreToken = cfg.pipewireRestoreToken;
    }
    m_activeMethod = cfg.method;
    m_health = CaptureHealth::Idle;
    m_lastError.clear();
#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
    m_replaySavesSeen = g_replaySavesCompleted.load(std::memory_order_acquire);
    m_replaySaveFailuresSeen = g_replaySavesFailed.load(std::memory_order_acquire);
#endif

    const NixPlatformKind plat = detectPlatformKind();
    m_isWayland = (plat == NixPlatformKind::Wayland);
    m_isX11 = (plat == NixPlatformKind::X11);

#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
    if (plat == NixPlatformKind::Offscreen) {
        m_libobsLoaded = false;
        m_cachedCaps = detectHardwareEncoders();
        m_initialized = true;
        return true;
    }

    if (!obs_initialized()) {
#ifdef FRAGMAN_HAS_OBS_NIX_PLATFORM
        if (m_isWayland) {
            obs_set_nix_platform(OBS_NIX_PLATFORM_WAYLAND);
            if (m_waylandDisplay) {
                obs_set_nix_platform_display(m_waylandDisplay);
            }
        } else if (m_isX11) {
            obs_set_nix_platform(OBS_NIX_PLATFORM_X11_EGL);
        }
#endif

        const std::string configUtf8 = resolveObsConfigDir().generic_string();
        base_set_log_handler(&obsDiagnosticLogHandler, nullptr);
        if (!obs_startup("en-US", configUtf8.c_str(), nullptr)) {
            m_lastError = "obs_startup failed";
            m_health = CaptureHealth::EncoderError;
            return false;
        }

        loadAllowlistedPlugins(resolveExecutableDir());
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

void LinuxObsBackend::shutdown()
{
    std::unique_lock<std::timed_mutex> lock(m_mutex, std::chrono::milliseconds(kTeardownTimeoutMs));
    if (!lock.owns_lock()) {
        spdlog::warn("LinuxObsBackend::shutdown timed out waiting for capture mutex; skipping teardown.");
#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
        g_obsDriverWedged.store(true, std::memory_order_release);
#endif
        m_replayArmed = false;
        m_recordingActive = false;
        m_initialized = false;
        return;
    }
    m_replayArmed = false;
    m_recordingActive = false;
#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
    if (!g_obsDriverWedged.load(std::memory_order_acquire)) {
        finishPendingReplaySaveLocked();
        destroyActiveObsObjects();
    }
#else
    destroyActiveObsObjects();
#endif

    if (m_windowTracker) {
        m_windowTracker->shutdown();
    }

    m_libobsLoaded = false;
    m_initialized = false;
    m_health = CaptureHealth::Idle;
}

void LinuxObsBackend::shutdownProcessGlobal()
{
#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
    if (g_obsDriverWedged.load(std::memory_order_acquire)) {
        return;
    }
    if (obs_initialized()) {
        obs_shutdown();
    }
#endif
}

void LinuxObsBackend::capturePipewireRestoreTokenLocked() const
{
#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
    if (!m_videoSource) {
        return;
    }
    if (m_activeVideoSourceId != "pipewire-screen-capture-source" &&
        m_activeVideoSourceId != "pipewire-window-capture-source") {
        return;
    }
    obs_data_t* settings = obs_source_get_settings(m_videoSource);
    if (!settings) {
        return;
    }
    const char* token = obs_data_get_string(settings, "RestoreToken");
    if (token && token[0] != '\0') {
        std::lock_guard<std::mutex> tokenLock(m_tokenMutex);
        m_restoreToken = token;
    }
    obs_data_release(settings);
#endif
}

void LinuxObsBackend::forgetPipewireRestoreTokenLocked()
{
#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
    if (m_videoSource) {
        if (obs_data_t* settings = obs_source_get_settings(m_videoSource)) {
            obs_data_erase(settings, "RestoreToken");
            obs_data_release(settings);
        }
    }
#endif
    std::lock_guard<std::mutex> tokenLock(m_tokenMutex);
    m_restoreToken.clear();
}

bool LinuxObsBackend::ensureVideoCapturePluginLoadedLocked()
{
#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
    const std::filesystem::path exeDir = resolveExecutableDir();
    auto& loadedPlugins = processLoadedPlugins();
    if (m_isWayland) {
        return loadSingleAllowlistedPlugin("linux-pipewire", exeDir, loadedPlugins);
    }
    if (m_isX11) {
        return loadSingleAllowlistedPlugin("linux-capture", exeDir, loadedPlugins);
    }
    return false;
#else
    return false;
#endif
}

void LinuxObsBackend::followScreenGpuLocked()
{
#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
    m_usableCaps = m_cachedCaps;
    m_vaapiPath = vaapiDevice().path;
    m_vaapiDrawsScreen = true;
    bool hevc10 = vaapiDevice().caps.hevc10;

    if (const std::string node = screenRenderNode(); !node.empty()) {
        static std::map<std::string, VaapiEncodeCaps> known;
        const auto [it, added] = known.try_emplace(node);
        if (added) {
            it->second = probeVaapiEncodeEntrypoints(node.c_str());
            spdlog::info("LinuxObsBackend: the screen is drawn by {}.", node);
        }
        const VaapiEncodeCaps& caps = it->second;
        m_usableCaps.nvidiaDisplay = isNvidia(node);
        if (caps.any()) {
            m_vaapiPath = node;
            hevc10 = caps.hevc10;
            m_usableCaps.vaapiH264 = caps.h264 && isObsEncoderRegistered("ffmpeg_vaapi_tex");
            m_usableCaps.vaapiHevc = caps.hevc && isObsEncoderRegistered("hevc_ffmpeg_vaapi_tex");
            m_usableCaps.vaapiAv1 = caps.av1 && isObsEncoderRegistered("av1_ffmpeg_vaapi_tex");
        } else {
            m_vaapiDrawsScreen = false;
        }
    }
    if (m_hdrActive && !hevc10) {
        m_usableCaps.vaapiHevc = false;
    }
#endif
}

bool LinuxObsBackend::ensureActivePipeline()
{
#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
    if (!m_libobsLoaded || g_obsDriverWedged.load(std::memory_order_acquire)) {
        if (g_obsDriverWedged.load(std::memory_order_acquire)) {
            m_lastError = "GPU encoder driver wedged; restart Fragman to reinitialize capture.";
            m_health = CaptureHealth::EncoderError;
        }
        return false;
    }
    if (m_videoSource && m_videoEncoder) {
        return true;
    }

    const bool gameCapture = m_config.method == CaptureMethod::GameCaptureSignedHook && !m_forceScreenCaptureFallback &&
        isObsSourceRegistered("vkcapture-source");
    const bool screenPortal = m_isWayland && !gameCapture && m_config.method != CaptureMethod::WindowWgc;
    // The desktop only shares its screens in SDR.
    m_hdrActive = m_config.hdrEnabled && gameCapture;

    std::uint32_t monW = 1920;
    std::uint32_t monH = 1080;
    resolveMonitorSize(m_config.monitorIndex, monW, monH);
    if (screenPortal && m_streamWidth > 0 && m_streamHeight > 0) {
        monW = m_streamWidth;
        monH = m_streamHeight;
    }
    CaptureConfig videoConfig = m_config;
    videoConfig.hdrEnabled = m_hdrActive;
    const VideoPipelineSpec vSpec = obs_common::buildVideoSpec(videoConfig, monW, monH);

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
        ovi.graphics_module = "libobs-opengl";
        ovi.fps_num = vSpec.fpsNum;
        ovi.fps_den = vSpec.fpsDen;
        ovi.base_width = vSpec.baseWidth;
        ovi.base_height = vSpec.baseHeight;
        ovi.output_width = vSpec.outputWidth;
        ovi.output_height = vSpec.outputHeight;
        ovi.output_format = m_hdrActive ? VIDEO_FORMAT_P010 : VIDEO_FORMAT_NV12;
        ovi.colorspace = m_hdrActive ? VIDEO_CS_2100_PQ : VIDEO_CS_709;
        ovi.range = VIDEO_RANGE_PARTIAL;
        ovi.gpu_conversion = true;
        ovi.scale_type = vSpec.oneToOneCanvas ? OBS_SCALE_DISABLE : OBS_SCALE_BICUBIC;
        if (obs_reset_video(&ovi) != OBS_VIDEO_SUCCESS) {
            m_lastError = "obs_reset_video failed";
            m_health = CaptureHealth::EncoderError;
            return false;
        }
        // libobs leaves both at 0, which turns the picture black or green as soon as HDR is involved.
        obs_set_video_levels(300.0f, 1000.0f);
        m_activeVideoSpec = vSpec;
        m_videoInitialized = true;
    }
    followScreenGpuLocked();

    ensureVideoCapturePluginLoadedLocked();

    if (!m_audioInitialized || !obs_get_audio()) {
        obs_audio_info oai{};
        oai.samples_per_sec = 48000;
        oai.speakers = SPEAKERS_STEREO;
        if (!obs_reset_audio(&oai)) {
            m_lastError = "obs_reset_audio failed";
            m_health = CaptureHealth::EncoderError;
            return false;
        }
        obs_set_audio_monitoring_device("Disabled", "none");
        m_audioInitialized = true;
    }

    m_activeMethod = m_config.method;
    if (m_forceScreenCaptureFallback && m_activeMethod == CaptureMethod::GameCaptureSignedHook) {
        m_activeMethod = CaptureMethod::DxgiOrWgcMonitor;
    }

    const bool hasVkCapture = isObsSourceRegistered("vkcapture-source");
    const char* videoSourceId = nullptr;
    if (m_isWayland) {
        if (m_activeMethod == CaptureMethod::GameCaptureSignedHook && hasVkCapture) {
            videoSourceId = "vkcapture-source";
        } else if (m_activeMethod == CaptureMethod::WindowWgc) {
            videoSourceId = "pipewire-window-capture-source";
        } else {
            if (m_activeMethod == CaptureMethod::GameCaptureSignedHook && !hasVkCapture) {
                m_activeMethod = CaptureMethod::DxgiOrWgcMonitor;
            }
            videoSourceId = "pipewire-screen-capture-source";
        }
    } else {
        if (m_activeMethod == CaptureMethod::GameCaptureSignedHook && hasVkCapture) {
            videoSourceId = "vkcapture-source";
        } else {
            // There is no way to pick a window on X11, its capture would stay black.
            m_activeMethod = CaptureMethod::DxgiOrWgcMonitor;
            videoSourceId = "xshm_input";
        }
    }

    obs_data_t* vSettings = obs_data_create();
    const std::string_view srcIdView(videoSourceId);
    const std::string savedToken = pipewireRestoreToken();
    if (srcIdView == "pipewire-screen-capture-source" || srcIdView == "pipewire-window-capture-source") {
        obs_data_set_bool(vSettings, "ShowCursor", true);
        if (!savedToken.empty()) {
            obs_data_set_string(vSettings, "RestoreToken", savedToken.c_str());
        }
        m_waitingForPortalFrames = true;
    } else if (srcIdView == "vkcapture-source") {
        obs_data_set_bool(vSettings, "capture_cursor", true);
        obs_data_set_bool(vSettings, "allow_transparency", false);
        m_waitingForPortalFrames = false;
    } else if (srcIdView == "xshm_input") {
        obs_data_set_int(vSettings, "screen", std::max(0, m_config.monitorIndex));
        obs_data_set_bool(vSettings, "show_cursor", true);
        m_waitingForPortalFrames = false;
    }

    g_sharingRefused.store(false, std::memory_order_release);
    m_wrongCanvas = false;
    m_videoSource = obs_source_create(videoSourceId, "fragman_video", vSettings, nullptr);
    obs_data_release(vSettings);
    if (!m_videoSource) {
        m_waitingForPortalFrames = false;
        m_lastError = std::string("Failed to create libobs capture source: ") + videoSourceId;
        m_health = CaptureHealth::DeviceLost;
        return false;
    }
    const char* actualSrcId = obs_source_get_id(m_videoSource);
    m_activeVideoSourceId = actualSrcId ? actualSrcId : videoSourceId;

    m_videoScene = obs_scene_create_private("fragman_scene");
    obs_sceneitem_t* item = m_videoScene ? obs_scene_add(m_videoScene, m_videoSource) : nullptr;
    if (item) {
        vec2 bounds;
        vec2_set(&bounds, static_cast<float>(vSpec.baseWidth), static_cast<float>(vSpec.baseHeight));
        obs_sceneitem_set_bounds_type(item, OBS_BOUNDS_SCALE_INNER);
        obs_sceneitem_set_bounds_alignment(item, OBS_ALIGN_CENTER);
        obs_sceneitem_set_bounds(item, &bounds);
        obs_set_output_source(0, obs_scene_get_source(m_videoScene));
    } else {
        obs_set_output_source(0, m_videoSource);
    }

#if defined(FRAGMAN_HAS_LIBPULSE)
    const PulseAudioSnapshot paInfo = queryPulseAudio(false);
#endif
    const bool hasPipewireAppAudio = isObsSourceRegistered("pipewire_audio_application_capture");

    struct CreatedAudioTrack {
        std::size_t slot = 0;
        obs_source_t* source = nullptr;
        const char* label = "System Audio";
    };
    std::vector<CreatedAudioTrack> createdTracks;
    std::unordered_set<std::string> createdAudioKeys;
    std::array<process_audio::RoutedTrack, 4> routedTracks{};
    std::unordered_set<std::string> claimedPrograms;
    const bool routePrograms = process_audio::isSupported();
    const auto trackLabelFor = [](AudioTrackRole role) -> const char* {
        switch (role) {
        case AudioTrackRole::Game:
            return "Game Audio";
        case AudioTrackRole::Chat:
            return "Chat Audio";
        case AudioTrackRole::Microphone:
            return "Microphone";
        case AudioTrackRole::System:
        default:
            return "System Audio";
        }
    };

    for (std::size_t i = 0; i < m_config.audioTracks.size(); ++i) {
        const auto& trackCfg = m_config.audioTracks[i];
        if (!trackCfg.enabled) {
            continue;
        }

        if (routePrograms && trackCfg.role != AudioTrackRole::Microphone && trackCfg.deviceOrProcessId.empty()) {
            auto& routed = routedTracks[static_cast<std::size_t>(trackCfg.role)];
            routed.active = true;
            routed.gain = obs_common::gainDbToMultiplier(trackCfg.gainDb);
            createdTracks.push_back(CreatedAudioTrack{i, nullptr, trackLabelFor(trackCfg.role)});
            continue;
        }

        const char* srcId = "pulse_output_capture";
        bool isAppCapture = false;
        bool isInput = false;
        if (trackCfg.role == AudioTrackRole::Microphone) {
            srcId = "pulse_input_capture";
            isInput = true;
        } else if (trackCfg.role == AudioTrackRole::Game || trackCfg.role == AudioTrackRole::Chat) {
            if (!trackCfg.deviceOrProcessId.empty()) {
                bool isKnownSink = false;
#if defined(FRAGMAN_HAS_LIBPULSE)
                isKnownSink = paInfo.sinkNames.find(trackCfg.deviceOrProcessId) != paInfo.sinkNames.end();
#endif
                if (!isKnownSink && trackCfg.deviceOrProcessId != "default" && hasPipewireAppAudio &&
                    !isSoundDeviceName(trackCfg.deviceOrProcessId)) {
                    srcId = "pipewire_audio_application_capture";
                    isAppCapture = true;
                }
            }
        }

        std::string resolvedDeviceId = trackCfg.deviceOrProcessId;
        std::string effectiveKeyId = resolvedDeviceId;

        if (!isAppCapture) {
#if defined(FRAGMAN_HAS_LIBPULSE)
            const auto& activeSet = isInput ? paInfo.sourceNames : paInfo.sinkNames;
            const std::string& defId = isInput ? paInfo.defaultSource : paInfo.defaultSink;
            const bool savedDeviceMissing = !resolvedDeviceId.empty() &&
                resolvedDeviceId != "default" &&
                !activeSet.empty() &&
                activeSet.find(resolvedDeviceId) == activeSet.end();
            if (resolvedDeviceId.empty() || savedDeviceMissing) {
                resolvedDeviceId = "default";
                effectiveKeyId = defId.empty() ? std::string("default") : defId;
            }
#else
            if (resolvedDeviceId.empty()) {
                resolvedDeviceId = "default";
                effectiveKeyId = "default";
            }
#endif
        } else if (effectiveKeyId.empty()) {
            effectiveKeyId = "default";
        }

        const std::string targetKey = std::string(srcId) + "|" + effectiveKeyId;
        if (!createdAudioKeys.insert(targetKey).second) {
            continue;
        }

        obs_data_t* aSettings = obs_data_create();
        if (isAppCapture) {
            obs_data_set_string(aSettings, "TargetName", resolvedDeviceId.c_str());
            claimedPrograms.insert(audio_routing::lowered(resolvedDeviceId));
        } else {
            obs_data_set_string(aSettings, "device_id", resolvedDeviceId.c_str());
        }
        obs_source_t* aSrc = obs_source_create(
            srcId,
            ("fragman_audio_" + std::to_string(i)).c_str(),
            aSettings,
            nullptr);
        obs_data_release(aSettings);
        if (aSrc) {
            obs_source_set_volume(aSrc, obs_common::gainDbToMultiplier(trackCfg.gainDb));
            obs_set_output_source(static_cast<uint32_t>(i + 1), aSrc);
            m_audioSources[i] = aSrc;

            createdTracks.push_back(CreatedAudioTrack{i, aSrc, trackLabelFor(trackCfg.role)});
        }
    }

    const bool splitSystem = routedTracks[static_cast<std::size_t>(AudioTrackRole::System)].active;
    const bool createMasterMix = createdTracks.size() >= 2 || splitSystem;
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

    std::array<std::uint32_t, 4> levelMixes{};
    audio_history::setTracks({});
    if (createMasterMix) {
        m_masterAudioEncoder = createAacEncoder("All Audio", 0);
        for (const CreatedAudioTrack& ct : createdTracks) {
            const std::size_t isoMixerIdx = ct.slot + 1;
            const std::uint32_t mixerMask = (1U << 0U) | (1U << static_cast<unsigned>(isoMixerIdx));
            if (ct.source) {
                obs_source_set_audio_mixers(ct.source, mixerMask);
            } else {
                auto& routed = routedTracks[static_cast<std::size_t>(m_config.audioTracks[ct.slot].role)];
                routed.mixes = {static_cast<std::uint32_t>(isoMixerIdx)};
                routed.titles = {ct.label};
            }
            levelMixes[ct.slot] = 1U << static_cast<unsigned>(isoMixerIdx);
            m_audioEncoders[ct.slot] = createAacEncoder(ct.label, isoMixerIdx);
        }
        if (splitSystem) {
            // Players and browsers share what the other tracks leave free, so that each can have its own.
            auto& system = routedTracks[static_cast<std::size_t>(AudioTrackRole::System)];
            const auto slot = static_cast<std::size_t>(
                std::find_if(createdTracks.begin(), createdTracks.end(), [&](const CreatedAudioTrack& ct) {
                    return !ct.source && m_config.audioTracks[ct.slot].role == AudioTrackRole::System;
                })->slot);
            for (std::uint32_t mix = 1; mix < MAX_AUDIO_MIXES; ++mix) {
                const bool used = std::any_of(createdTracks.begin(), createdTracks.end(), [mix](const CreatedAudioTrack& ct) {
                    return ct.slot + 1 == mix;
                });
                if (used) {
                    continue;
                }
                const std::string title = "System Audio " + std::to_string(system.mixes.size() + 1);
                if (obs_encoder_t* encoder = createAacEncoder(title.c_str(), mix)) {
                    m_extraAudioEncoders.push_back(encoder);
                    system.mixes.push_back(mix);
                    system.titles.push_back(title);
                    levelMixes[slot] |= 1U << mix;
                }
            }
        }
    } else if (createdTracks.size() == 1) {
        const CreatedAudioTrack& ct = createdTracks.front();
        if (ct.source) {
            obs_source_set_audio_mixers(ct.source, 1U << 0U);
        } else {
            auto& routed = routedTracks[static_cast<std::size_t>(m_config.audioTracks[ct.slot].role)];
            routed.mixes = {0};
            routed.titles = {ct.label};
        }
        levelMixes[ct.slot] = 1U << 0U;
        m_audioEncoders[ct.slot] = createAacEncoder(ct.label, 0);
    }
    if (std::any_of(routedTracks.begin(), routedTracks.end(), [](const auto& track) { return track.active; })) {
        const std::int64_t keepMs = std::max<std::int64_t>(600, m_config.replayDurationSec * 2) * 1000;
        m_audioRouter = std::make_shared<process_audio::Router>(
            routedTracks, std::move(claimedPrograms), createMasterMix ? 1U : 0U, keepMs);
    }
    audio_levels::setMixes(levelMixes);
    m_lastAudioBitrateKbps = audioBitrateKbps;
    const SelectedEncoderSpec encSpec = selectEncoder(videoConfig, m_usableCaps);
    m_activeEncoderSpec = encSpec;
    m_activeEncoderCandidates = buildEncoderCandidateListLocked(encSpec);
    m_activeEncoderCandidateIdx = 0;

    const int activeAudioEncCount =
        (m_masterAudioEncoder ? 1 : 0) +
        static_cast<int>(std::count_if(
            m_audioEncoders.begin(),
            m_audioEncoders.end(),
            [](const obs_encoder* e) { return e != nullptr; })) +
        static_cast<int>(m_extraAudioEncoders.size());
    const int targetVideoKbps = obs_common::computeTargetVideoBitrateKbps(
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
    m_health = m_waitingForPortalFrames ? CaptureHealth::PortalPending : CaptureHealth::Healthy;
    return true;
#else
    return false;
#endif
}

std::vector<std::string> LinuxObsBackend::buildEncoderCandidateListLocked(const SelectedEncoderSpec& encSpec) const
{
    std::vector<std::string> out;
#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
    auto addIfRegistered = [&](std::string_view id) {
        if (id.empty() || !isObsEncoderRegistered(id)) {
            return;
        }
        // Frames of one card cannot be handed over to another one.
        if (!m_vaapiDrawsScreen && id.ends_with("vaapi_tex")) {
            return;
        }
        for (const std::string& existing : out) {
            if (existing == id) {
                return;
            }
        }
        out.emplace_back(id);
    };

    const bool hdr = m_hdrActive;

    if (encSpec.isHardware) {
        if (encSpec.obsEncoderId == "av1_ffmpeg_vaapi_tex") {
            addIfRegistered("av1_ffmpeg_vaapi_tex");
            addIfRegistered("av1_ffmpeg_vaapi");
        } else if (encSpec.obsEncoderId == "hevc_ffmpeg_vaapi_tex") {
            addIfRegistered("hevc_ffmpeg_vaapi_tex");
            addIfRegistered("hevc_ffmpeg_vaapi");
        } else if (encSpec.obsEncoderId == "ffmpeg_vaapi_tex") {
            addIfRegistered("ffmpeg_vaapi_tex");
            addIfRegistered("ffmpeg_vaapi");
        } else if (encSpec.obsEncoderId == "obs_nvenc_av1_tex") {
            addIfRegistered("obs_nvenc_av1_tex");
            addIfRegistered("obs_nvenc_av1_soft");
            addIfRegistered("jim_av1_nvenc");
        } else if (encSpec.obsEncoderId == "obs_nvenc_hevc_tex") {
            addIfRegistered("obs_nvenc_hevc_tex");
            addIfRegistered("obs_nvenc_hevc_soft");
            addIfRegistered("jim_hevc_nvenc");
            addIfRegistered("ffmpeg_hevc_nvenc");
        } else if (encSpec.obsEncoderId == "obs_nvenc_h264_tex") {
            addIfRegistered("obs_nvenc_h264_tex");
            addIfRegistered("obs_nvenc_h264_soft");
            addIfRegistered("jim_nvenc");
            addIfRegistered("ffmpeg_nvenc");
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

        if (encSpec.familyLabel == "VAAPI") {
            if (m_usableCaps.vaapiHevc) {
                addIfRegistered("hevc_ffmpeg_vaapi_tex");
                addIfRegistered("hevc_ffmpeg_vaapi");
            }
            if (!hdr && m_usableCaps.vaapiH264) {
                addIfRegistered("ffmpeg_vaapi_tex");
                addIfRegistered("ffmpeg_vaapi");
            }
        } else if (encSpec.familyLabel == "NVENC") {
            addIfRegistered("obs_nvenc_hevc_tex");
            addIfRegistered("obs_nvenc_hevc_soft");
            addIfRegistered("jim_hevc_nvenc");
            if (!hdr) {
                addIfRegistered("obs_nvenc_h264_tex");
                addIfRegistered("obs_nvenc_h264_soft");
                addIfRegistered("jim_nvenc");
                addIfRegistered("ffmpeg_nvenc");
            }
        } else if (encSpec.familyLabel == "QSV") {
            addIfRegistered("obs_qsv11_hevc");
            addIfRegistered("obs_qsv11_hevc_soft");
            if (!hdr) {
                addIfRegistered("obs_qsv11_v2");
                addIfRegistered("obs_qsv11_soft_v2");
            }
        }

        if (m_usableCaps.vaapiHevc) {
            addIfRegistered("hevc_ffmpeg_vaapi_tex");
            addIfRegistered("hevc_ffmpeg_vaapi");
        }
        addIfRegistered("obs_nvenc_hevc_tex");
        addIfRegistered("jim_hevc_nvenc");
        addIfRegistered("obs_qsv11_hevc");
        if (!hdr) {
            if (m_usableCaps.vaapiH264) {
                addIfRegistered("ffmpeg_vaapi_tex");
                addIfRegistered("ffmpeg_vaapi");
            }
            addIfRegistered("obs_nvenc_h264_tex");
            addIfRegistered("jim_nvenc");
            addIfRegistered("obs_qsv11_v2");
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
    if (m_usableCaps.vaapiHevc) {
        addIfRegistered("hevc_ffmpeg_vaapi_tex");
        addIfRegistered("hevc_ffmpeg_vaapi");
    }
    if (!hdr && m_usableCaps.vaapiH264) {
        addIfRegistered("ffmpeg_vaapi_tex");
        addIfRegistered("ffmpeg_vaapi");
    }
    addIfRegistered("obs_nvenc_hevc_tex");
    addIfRegistered("jim_hevc_nvenc");
    addIfRegistered("obs_qsv11_hevc");
    if (!hdr) {
        addIfRegistered("obs_nvenc_h264_tex");
        addIfRegistered("jim_nvenc");
        addIfRegistered("obs_qsv11_v2");
    }
    addIfRegistered("ffmpeg_svt_av1");
#else
    (void)encSpec;
#endif
    return out;
}

bool LinuxObsBackend::createVideoEncoderForIdLocked(
    const std::string& encoderId,
    const SelectedEncoderSpec& encSpec,
    int targetVideoKbps,
    int targetMaxKbps)
{
#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
    if (encoderId.empty()) {
        return false;
    }

    obs_data_t* eSettings = obs_data_create();
    obs_data_set_int(eSettings, "keyint_sec", kKeyframeIntervalSec);

    if (encoderId.find("vaapi") != std::string::npos) {
        obs_data_set_string(eSettings, "vaapi_device", m_vaapiPath.c_str());
        if (targetVideoKbps > 0) {
            obs_data_set_string(eSettings, "rate_control", "VBR");
            obs_data_set_int(eSettings, "bitrate", targetVideoKbps);
            obs_data_set_int(eSettings, "maxrate", targetMaxKbps);
        } else {
            obs_data_set_string(eSettings, "rate_control", "CQP");
            const int cqp = (encoderId.find("av1") != std::string::npos) ? 30 : 26;
            obs_data_set_int(eSettings, "qp", cqp);
        }
        obs_data_set_int(eSettings, "bf", encSpec.bFrames);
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
        obs_data_set_string(eSettings, "x264opts", obs_common::x264Options(m_activeVideoSpec));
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
    } else {
        obs_data_set_string(eSettings, "rate_control", "VBR");
        obs_data_set_int(eSettings, "bitrate", targetVideoKbps > 0 ? targetVideoKbps : 12000);
        obs_data_set_int(eSettings, "max_bitrate", targetMaxKbps > 0 ? targetMaxKbps : 20000);
    }

    m_videoEncoder = obs_video_encoder_create(encoderId.c_str(), "fragman_venc", eSettings, nullptr);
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

bool LinuxObsBackend::tryAdvanceFallbackVideoEncoderLocked()
{
#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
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
            [](const obs_encoder* e) { return e != nullptr; })) +
        static_cast<int>(m_extraAudioEncoders.size());
    const int targetVideoKbps = obs_common::computeTargetVideoBitrateKbps(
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
                "LinuxObsBackend: encoder '{}' failed to start; falling back to '{}'.",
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

void LinuxObsBackend::destroyActiveObsObjects()
{
    destroyActiveObsObjectsBounded(kTeardownTimeoutMs);
}

bool LinuxObsBackend::destroyActiveObsObjectsBounded(int timeoutMs)
{
    capturePipewireRestoreTokenLocked();

    m_waitingForPortalFrames = false;
    m_activeEncoderId.clear();
    m_activeVideoSourceId.clear();
    m_activeEncoderCandidates.clear();
    m_activeEncoderCandidateIdx = 0;

#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
    struct DetachableObsObjects {
        std::shared_ptr<process_audio::Router> audioRouter;
        obs_output_t* replayOut = nullptr;
        obs_output_t* longReplayOut = nullptr;
        obs_output_t* oldReplayOut = nullptr;
        obs_output_t* oldLongReplayOut = nullptr;
        obs_output_t* recordOut = nullptr;
        obs_encoder_t* videoEnc = nullptr;
        obs_encoder_t* masterAudioEnc = nullptr;
        std::array<obs_encoder_t*, 4> audioEncs{{nullptr, nullptr, nullptr, nullptr}};
        std::vector<obs_encoder_t*> extraAudioEncs;
        obs_source_t* videoSrc = nullptr;
        obs_scene_t* videoScene = nullptr;
        std::array<obs_source_t*, 4> audioSrcs{{nullptr, nullptr, nullptr, nullptr}};
    };

    auto objs = std::make_shared<DetachableObsObjects>();
    objs->audioRouter = std::exchange(m_audioRouter, nullptr);
    audio_levels::setMixes({});
    objs->replayOut = m_replayOutput;
    m_replayOutput = nullptr;
    objs->longReplayOut = m_longReplayOutput;
    m_longReplayOutput = nullptr;
    objs->oldReplayOut = std::exchange(m_oldReplayOutput, nullptr);
    objs->oldLongReplayOut = std::exchange(m_oldLongReplayOutput, nullptr);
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
    objs->extraAudioEncs = std::exchange(m_extraAudioEncoders, {});
    objs->videoSrc = m_videoSource;
    m_videoSource = nullptr;
    objs->videoScene = m_videoScene;
    m_videoScene = nullptr;
    for (std::size_t i = 0; i < m_audioSources.size(); ++i) {
        objs->audioSrcs[i] = m_audioSources[i];
        m_audioSources[i] = nullptr;
    }

    const bool hasAny = objs->replayOut || objs->longReplayOut || objs->oldReplayOut || objs->oldLongReplayOut ||
        objs->recordOut || objs->videoEnc || objs->masterAudioEnc || objs->videoSrc || objs->videoScene ||
        objs->audioRouter || !objs->extraAudioEncs.empty() ||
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
        stopAndReleaseObsOutputs(
            {&objs->oldLongReplayOut, &objs->oldReplayOut, &objs->longReplayOut, &objs->replayOut}, kReplayStopMs);
        stopAndReleaseObsOutputs({&objs->recordOut}, kRecordingStopMs);
        objs->audioRouter.reset();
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
        for (obs_encoder_t* encoder : objs->extraAudioEncs) {
            obs_encoder_release(encoder);
        }
        if (objs->videoSrc || objs->videoScene) {
            obs_set_output_source(0, nullptr);
            obs_scene_release(objs->videoScene);
            objs->videoScene = nullptr;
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
        "LinuxObsBackend: teardown timed out after {} ms; detaching stuck teardown.",
        timeoutMs);
    cleaner.detach();
    return false;
#else
    (void)timeoutMs;
    return true;
#endif
}

void LinuxObsBackend::releasePipelineIfIdle()
{
    if (!m_replayArmed && !m_recordingActive) {
        if (destroyActiveObsObjectsBounded(kTeardownTimeoutMs)) {
            parkIdleVideoLocked();
        }
        m_health = CaptureHealth::Idle;
    }
}

void LinuxObsBackend::parkIdleVideoLocked()
{
#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
    if (!m_videoInitialized || g_obsDriverWedged.load(std::memory_order_acquire)) {
        return;
    }
    obs_video_info ovi{};
    ovi.graphics_module = "libobs-opengl";
    ovi.fps_num = 5;
    ovi.fps_den = 1;
    ovi.base_width = 64;
    ovi.base_height = 64;
    ovi.output_width = 64;
    ovi.output_height = 64;
    ovi.output_format = VIDEO_FORMAT_NV12;
    ovi.colorspace = VIDEO_CS_709;
    ovi.range = VIDEO_RANGE_PARTIAL;
    ovi.gpu_conversion = true;
    ovi.scale_type = OBS_SCALE_DISABLE;
    const int res = obs_reset_video(&ovi);
    if (res == OBS_VIDEO_CURRENTLY_ACTIVE) {
        return;
    }
    if (res != OBS_VIDEO_SUCCESS) {
        spdlog::warn("LinuxObsBackend: could not shrink the idle video pipeline (code={}).", res);
    }
    m_videoInitialized = false;
#endif
}

void LinuxObsBackend::applyDeferredStopsLocked()
{
    const bool disarm = m_disarmDeferred.exchange(false);
    const bool stopRec = m_stopRecordingDeferred.exchange(false);
    if (!disarm && !stopRec) {
        return;
    }
#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
    if (disarm) {
        m_replayArmed = false;
        finishPendingReplaySaveLocked();
        stopReplayOutputsLocked();
    }
    if (stopRec) {
        m_recordingActive = false;
        stopAndReleaseObsOutputs({&m_recordOutput}, kRecordingStopMs);
    }
#endif
    releasePipelineIfIdle();
}

bool LinuxObsBackend::prepareOutputDirectoryLocked(const std::string& directory)
{
    std::error_code ec;
    std::filesystem::create_directories(directory, ec);
#if defined(__linux__)
    if (::access(directory.c_str(), W_OK | X_OK) != 0) {
        m_lastError = "Output directory is not writable: " + directory;
        spdlog::error("LinuxObsBackend: {}", m_lastError);
        return false;
    }
#endif
    return true;
}

bool LinuxObsBackend::hasFreeSpaceLocked(const std::string& directory)
{
    constexpr std::uintmax_t kMinFreeBytes = 64ull * 1024 * 1024;
    std::error_code ec;
    const std::filesystem::space_info info = std::filesystem::space(directory, ec);
    if (ec || info.available >= kMinFreeBytes) {
        return true;
    }
    m_lastError = "Not enough free disk space in " + directory;
    spdlog::error("LinuxObsBackend: {}", m_lastError);
    return false;
}

void LinuxObsBackend::finishPendingReplaySaveLocked()
{
#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
    constexpr std::int64_t kMaxWaitMs = 3000;
    const std::int64_t start = steadyNowMs();
    updateReplaySaveStateLocked();
    while (m_replayOutput && !m_replaySavesPending.empty() && steadyNowMs() - start < kMaxWaitMs) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        updateReplaySaveStateLocked();
    }
    if (!m_replaySavesPending.empty()) {
        g_replaySavesFailed.fetch_add(m_replaySavesPending.size(), std::memory_order_acq_rel);
        updateReplaySaveStateLocked();
    }
#endif
}

bool LinuxObsBackend::armReplay(int seconds, int maxRamMb)
{
    std::unique_lock<std::timed_mutex> lock(m_mutex, std::chrono::milliseconds(1500));
    if (!lock.owns_lock()) {
        spdlog::warn("LinuxObsBackend::armReplay timed out waiting for capture mutex.");
        return false;
    }
    applyDeferredStopsLocked();
    const bool ok = armReplayLocked(seconds, maxRamMb);
    applyDeferredStopsLocked();
    return ok && m_replayArmed;
}

bool LinuxObsBackend::startReplayOutputsLocked(int seconds, int maxRamMb)
{
#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
    const ReplayOutputSpec rSpec = obs_common::buildReplaySpec(m_config, seconds, maxRamMb);

    obs_data_t* settings = obs_data_create();
    obs_data_set_string(settings, "directory", m_config.outputDirectory.c_str());
    obs_data_set_string(settings, "format", "Fragman_%CCYY-%MM-%DD_%hh-%mm-%ss");
    obs_data_set_string(settings, "extension", m_config.useHybridMp4 ? "mp4" : "mkv");
    obs_data_set_bool(settings, "allow_spaces", true);
    if (m_config.useHybridMp4) {
        obs_data_set_string(settings, "muxer_settings", "movflags=frag_keyframe+empty_moov+delay_moov");
    }
    obs_data_set_int(settings, "max_time_sec", rSpec.maxTimeSec + rSpec.extraTimeSec);
    obs_data_set_int(settings, "max_size_mb", rSpec.maxRamMb);

    m_replayOutput = obs_output_create(rSpec.obsOutputId.c_str(), "fragman_replay", settings, nullptr);
    if (m_replayOutput && m_config.longReplay) {
        // An output keeps the settings object it was given, so the longer one needs its own.
        obs_data_t* longSettings = obs_data_create();
        obs_data_apply(longSettings, settings);
        obs_data_set_int(longSettings, "max_time_sec", static_cast<long long>(rSpec.maxTimeSec) * 2 + rSpec.extraTimeSec);
        m_longReplayOutput = obs_output_create(rSpec.obsOutputId.c_str(), "fragman_long_replay", longSettings, nullptr);
        obs_data_release(longSettings);
    }
    obs_data_release(settings);
    if (!m_replayOutput) {
        m_lastError = "Failed to create replay_buffer output";
        return false;
    }

    for (obs_output_t* output : {m_replayOutput, m_longReplayOutput}) {
        if (!output) {
            continue;
        }
        obs_output_set_video_encoder(output, m_videoEncoder);
        std::size_t replayAudioOutIdx = 0;
        if (m_masterAudioEncoder) {
            obs_output_set_audio_encoder(output, m_masterAudioEncoder, replayAudioOutIdx++);
        }
        for (obs_encoder_t* encoder : m_audioEncoders) {
            if (encoder) {
                obs_output_set_audio_encoder(output, encoder, replayAudioOutIdx++);
            }
        }
        for (obs_encoder_t* encoder : m_extraAudioEncoders) {
            obs_output_set_audio_encoder(output, encoder, replayAudioOutIdx++);
        }
    }
    if (obs_output_start(m_replayOutput)) {
        if (m_longReplayOutput && !obs_output_start(m_longReplayOutput)) {
            spdlog::warn("The long replay buffer could not be started.");
            obs_output_release(m_longReplayOutput);
            m_longReplayOutput = nullptr;
        }
        for (obs_output_t* output : {m_replayOutput, m_longReplayOutput}) {
            if (output) {
                signal_handler_connect(obs_output_get_signal_handler(output), "saved", &onReplaySaved, output);
            }
        }
        m_replayArmedAtMs = steadyNowMs();
        m_replaySec = rSpec.maxTimeSec;
        return true;
    }

    m_lastError = outputError("Failed to start replay buffer", m_replayOutput);
    obs_output_release(m_replayOutput);
    m_replayOutput = nullptr;
    if (m_longReplayOutput) {
        obs_output_release(m_longReplayOutput);
        m_longReplayOutput = nullptr;
    }
    return false;
#else
    (void)seconds;
    (void)maxRamMb;
    return false;
#endif
}

void LinuxObsBackend::stopReplayOutputsLocked()
{
#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
    stopAndReleaseObsOutputs(
        {&m_oldLongReplayOutput, &m_oldReplayOutput, &m_longReplayOutput, &m_replayOutput}, kReplayStopMs);
#endif
}

std::int64_t LinuxObsBackend::heldMs(std::int64_t sinceMs, std::int64_t seconds)
{
    return std::min(steadyNowMs() - sinceMs, seconds * 1000);
}

std::int64_t LinuxObsBackend::oldReplayMsLocked() const
{
    if (!m_oldReplayOutput) {
        return 0;
    }
    return heldMs(m_oldReplayArmedAtMs, m_oldLongReplayOutput ? 2LL * m_oldReplaySec : m_oldReplaySec);
}

bool LinuxObsBackend::adjustReplay(const CaptureConfig& cfg)
{
    std::unique_lock<std::timed_mutex> lock(m_mutex, std::chrono::milliseconds(1500));
    if (!lock.owns_lock() || !m_replayArmed || !m_replayOutput) {
        return false;
    }
#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
    CaptureConfig running = m_config;
    if (!obs_output_active(m_replayOutput) || !obs_common::onlyReplayDiffers(running, cfg)) {
        return false;
    }
    finishPendingReplaySaveLocked();
    const bool sameLength = cfg.replayDurationSec == running.replayDurationSec &&
        cfg.longReplay == running.longReplay && cfg.replayMaxRamMb == running.replayMaxRamMb;
    if (!sameLength) {
        // After several changes in a row the buffer that holds the most is the one to keep.
        const std::int64_t held = heldMs(m_replayArmedAtMs, m_longReplayOutput ? 2LL * m_replaySec : m_replaySec);
        if (oldReplayMsLocked() > held) {
            stopAndReleaseObsOutputs({&m_longReplayOutput, &m_replayOutput}, kReplayStopMs);
        } else {
            stopAndReleaseObsOutputs({&m_oldLongReplayOutput, &m_oldReplayOutput}, kReplayStopMs);
            m_oldReplayOutput = std::exchange(m_replayOutput, nullptr);
            m_oldLongReplayOutput = std::exchange(m_longReplayOutput, nullptr);
            m_oldReplayArmedAtMs = m_replayArmedAtMs;
            m_oldReplaySec = m_replaySec;
        }
        m_config.longReplay = cfg.longReplay;
        if (!startReplayOutputsLocked(cfg.replayDurationSec, cfg.replayMaxRamMb)) {
            spdlog::warn("LinuxObsBackend: the replay buffer could not be adjusted: {}", m_lastError);
            m_replayOutput = std::exchange(m_oldReplayOutput, nullptr);
            m_longReplayOutput = std::exchange(m_oldLongReplayOutput, nullptr);
            m_replayArmedAtMs = m_oldReplayArmedAtMs;
            m_replaySec = m_oldReplaySec;
            m_config.longReplay = running.longReplay;
            return false;
        }
    }
    const bool ok = initializeLocked(cfg);
    applyDeferredStopsLocked();
    return ok;
#else
    (void)cfg;
    return false;
#endif
}

void LinuxObsBackend::dropOldReplay()
{
#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
    // A clip is written a moment after it was asked for.
    constexpr std::int64_t kSaveTimeMs = 10'000;
    const std::unique_lock<std::timed_mutex> lock(m_mutex, std::try_to_lock);
    if (!lock.owns_lock()) {
        return;
    }
    applyDeferredStopsLocked();
    updateReplaySaveStateLocked();
    if (!m_oldReplayOutput || !m_replaySavesPending.empty() || steadyNowMs() - m_replaySavedAtMs < kSaveTimeMs) {
        return;
    }
    const std::int64_t age = steadyNowMs() - m_replayArmedAtMs;
    if (age >= (m_longReplayOutput ? 2000LL : 1000LL) * m_replaySec || age >= oldReplayMsLocked()) {
        stopAndReleaseObsOutputs({&m_oldLongReplayOutput, &m_oldReplayOutput}, kReplayStopMs);
    }
#endif
}

bool LinuxObsBackend::armReplayLocked(int seconds, int maxRamMb)
{
    if (!m_initialized || !m_libobsLoaded) {
        return false;
    }
    if (m_replayArmed && m_replayOutput) {
        return true;
    }
    if (!prepareOutputDirectoryLocked(m_config.outputDirectory)) {
        return false;
    }
    if (!ensureActivePipeline()) {
        releasePipelineIfIdle();
        return false;
    }

#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
    const bool sharedEncoderInUse = m_recordingActive;
    while (!startReplayOutputsLocked(seconds, maxRamMb)) {
        if (!sharedEncoderInUse && tryAdvanceFallbackVideoEncoderLocked()) {
            continue;
        }
        spdlog::error("LinuxObsBackend: {}", m_lastError);
        m_health = CaptureHealth::EncoderError;
        releasePipelineIfIdle();
        return false;
    }

    m_replayArmed = true;
    m_replaySavesPending.clear();
    m_lastError.clear();
    m_health = m_waitingForPortalFrames ? CaptureHealth::PortalPending : CaptureHealth::Healthy;
    return true;
#else
    (void)seconds;
    (void)maxRamMb;
    return false;
#endif
}

void LinuxObsBackend::disarmReplay()
{
    std::unique_lock<std::timed_mutex> lock(m_mutex, std::chrono::milliseconds(1500));
    if (!lock.owns_lock()) {
        spdlog::warn("LinuxObsBackend::disarmReplay deferred; capture mutex is busy.");
        m_replayArmed = false;
        m_disarmDeferred = true;
        if (lock.try_lock()) {
            applyDeferredStopsLocked();
        }
        return;
    }
    m_replayArmed = false;
#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
    finishPendingReplaySaveLocked();
    stopReplayOutputsLocked();
#endif
    applyDeferredStopsLocked();
    releasePipelineIfIdle();
}

void LinuxObsBackend::setGameName(const std::string& game)
{
    const std::unique_lock<std::timed_mutex> lock(m_mutex, std::chrono::milliseconds(1000));
    if (lock.owns_lock()) {
        m_gameName = game;
    }
}

std::string LinuxObsBackend::lastOutputPath() const
{
    const std::unique_lock<std::timed_mutex> lock(m_mutex, std::chrono::milliseconds(1000));
    return lock.owns_lock() && !m_outputPaths.empty() ? m_outputPaths.back() : std::string();
}

bool LinuxObsBackend::saveReplay()
{
    return saveReplayFrom(false);
}

bool LinuxObsBackend::saveLongReplay()
{
    return saveReplayFrom(true);
}

bool LinuxObsBackend::saveReplayFrom(bool longReplay)
{
    std::unique_lock<std::timed_mutex> lock(m_mutex, std::chrono::milliseconds(1000));
    if (!lock.owns_lock()) {
        spdlog::warn("LinuxObsBackend::saveReplay timed out waiting for capture mutex.");
        return false;
    }
    if (!m_replayArmed || !m_replayOutput || (longReplay && !m_longReplayOutput)) {
        return false;
    }
#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
    updateReplaySaveStateLocked();
    if (!obs_output_active(m_replayOutput)) {
        m_lastError = outputError("Replay buffer has stopped", m_replayOutput);
        return false;
    }
    if (m_waitingForPortalFrames &&
        (obs_source_get_width(m_videoSource) == 0 || obs_source_get_height(m_videoSource) == 0)) {
        m_lastError = "Screen sharing permission is still pending; nothing has been captured yet";
        return false;
    }
    std::vector<obs_output_t*> buffers;
    std::vector<std::int64_t> held;
    const auto add = [&](obs_output_t* output, std::int64_t sinceMs, std::int64_t seconds) {
        if (output && obs_output_active(output)) {
            buffers.push_back(output);
            held.push_back(heldMs(sinceMs, seconds));
        }
    };
    add(m_replayOutput, m_replayArmedAtMs, m_replaySec);
    add(m_longReplayOutput, m_replayArmedAtMs, 2LL * m_replaySec);
    add(m_oldReplayOutput, m_oldReplayArmedAtMs, m_oldReplaySec);
    add(m_oldLongReplayOutput, m_oldReplayArmedAtMs, 2LL * m_oldReplaySec);
    obs_output_t* output = buffers[obs_common::bestReplay(held, (longReplay ? 2000LL : 1000LL) * m_replaySec)];
    if (obs_output_get_total_frames(output) == 0) {
        m_lastError = "Replay buffer has no frames yet";
        return false;
    }
    if (!prepareOutputDirectoryLocked(m_config.outputDirectory) ||
        !hasFreeSpaceLocked(m_config.outputDirectory)) {
        return false;
    }
    proc_handler_t* ph = obs_output_get_proc_handler(output);
    if (!ph) {
        return false;
    }
    nameNextReplay(output, m_config, m_gameName, m_outputPaths);
    calldata_t cd{};
    const bool ok = proc_handler_call(ph, "save", &cd);
    calldata_free(&cd);
    if (ok) {
        m_replaySavedAtMs = steadyNowMs();
        m_replaySavesPending.push_back(m_replaySavedAtMs);
    }
    return ok;
#else
    return false;
#endif
}

bool LinuxObsBackend::startRecording()
{
    std::unique_lock<std::timed_mutex> lock(m_mutex, std::chrono::milliseconds(1500));
    if (!lock.owns_lock()) {
        spdlog::warn("LinuxObsBackend::startRecording timed out waiting for capture mutex.");
        return false;
    }
    applyDeferredStopsLocked();
    const bool ok = startRecordingLocked();
    applyDeferredStopsLocked();
    return ok && m_recordingActive;
}

bool LinuxObsBackend::startRecordingLocked()
{
    if (!m_initialized || !m_libobsLoaded) {
        return false;
    }
    if (m_recordingActive && m_recordOutput) {
        return true;
    }

#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
    const std::string outPath = obs_common::buildOutputFilePath(m_config, m_gameName, {}, m_outputPaths);
    const std::string outDir = std::filesystem::path(outPath).parent_path().string();
    if (!prepareOutputDirectoryLocked(outDir) || !hasFreeSpaceLocked(outDir)) {
        releasePipelineIfIdle();
        return false;
    }
    if (!ensureActivePipeline()) {
        releasePipelineIfIdle();
        return false;
    }

    const RecordingOutputSpec rSpec = obs_common::buildRecordingSpec(m_config);
    const bool sharedEncoderInUse = m_replayArmed;
    while (true) {
        obs_data_t* settings = obs_data_create();
        obs_data_set_string(settings, "path", outPath.c_str());
        if (m_config.useHybridMp4) {
            obs_data_set_string(settings, "muxer_settings", "movflags=frag_keyframe+empty_moov+delay_moov");
        }

        m_recordOutput = obs_output_create(rSpec.obsOutputId.c_str(), "fragman_record", settings, nullptr);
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
        for (obs_encoder_t* encoder : m_extraAudioEncoders) {
            obs_output_set_audio_encoder(m_recordOutput, encoder, recordAudioOutIdx++);
        }
        if (obs_output_start(m_recordOutput)) {
            break;
        }

        const std::string startError = outputError("Failed to start recording", m_recordOutput);
        obs_output_release(m_recordOutput);
        m_recordOutput = nullptr;
        if (!sharedEncoderInUse && tryAdvanceFallbackVideoEncoderLocked()) {
            continue;
        }
        m_lastError = startError;
        spdlog::error("LinuxObsBackend: {}", m_lastError);
        m_health = CaptureHealth::EncoderError;
        releasePipelineIfIdle();
        return false;
    }

    obs_common::rememberOutputPath(m_outputPaths, outPath);
    m_recordingActive = true;
    m_lastError.clear();
    m_health = m_waitingForPortalFrames ? CaptureHealth::PortalPending : CaptureHealth::Healthy;
    return true;
#else
    return false;
#endif
}

void LinuxObsBackend::stopRecording()
{
    std::unique_lock<std::timed_mutex> lock(m_mutex, std::chrono::milliseconds(1500));
    if (!lock.owns_lock()) {
        spdlog::warn("LinuxObsBackend::stopRecording deferred; capture mutex is busy.");
        m_recordingActive = false;
        m_stopRecordingDeferred = true;
        if (lock.try_lock()) {
            applyDeferredStopsLocked();
        }
        return;
    }
    m_recordingActive = false;
#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
    stopAndReleaseObsOutputs({&m_recordOutput}, kRecordingStopMs);
#endif
    applyDeferredStopsLocked();
    releasePipelineIfIdle();
}

std::vector<AudioSourceInfo> LinuxObsBackend::enumerateAudioDevicesOnly()
{
#if defined(__linux__) && defined(FRAGMAN_HAS_LIBPULSE)
    return queryPulseAudio(false).devices;
#else
    return {};
#endif
}

std::vector<AudioSourceInfo> LinuxObsBackend::enumerateAudioSources()
{
#if defined(__linux__) && defined(FRAGMAN_HAS_LIBPULSE)
    PulseAudioSnapshot snap = queryPulseAudio(true);
    std::vector<AudioSourceInfo> sources = std::move(snap.devices);
    sources.reserve(sources.size() + snap.appStreams.size());
    for (auto& app : snap.appStreams) {
        sources.push_back(std::move(app));
    }
    return sources;
#else
    return {};
#endif
}

std::vector<MonitorInfo> LinuxObsBackend::enumerateMonitors()
{
    std::vector<MonitorInfo> out;
    auto* guiApp = qobject_cast<QGuiApplication*>(QGuiApplication::instance());
    if (!guiApp) {
        return out;
    }
    const QList<QScreen*> screens = guiApp->screens();
    QScreen* primary = guiApp->primaryScreen();
    out.reserve(static_cast<std::size_t>(screens.size()));
    const QHash<QString, QSize> real = waylandSizes();
    for (int i = 0; i < screens.size(); ++i) {
        QScreen* scr = screens.at(i);
        if (!scr) {
            continue;
        }
        const QSize pixels = screenPixels(*scr, real);
        MonitorInfo mi;
        mi.index = i;
        mi.id = scr->name().toStdString();
        const QString model = scr->model().trimmed();
        const QString mfg = scr->manufacturer().trimmed();
        if (!mfg.isEmpty() && !model.isEmpty()) {
            mi.name = (mfg + QLatin1Char(' ') + model).toStdString();
        } else if (!model.isEmpty()) {
            mi.name = model.toStdString();
        } else if (!mi.id.empty()) {
            mi.name = mi.id;
        } else {
            mi.name = "Monitor " + std::to_string(i + 1);
        }
        mi.width = pixels.width();
        mi.height = pixels.height();
        mi.primary = (scr == primary);
        out.push_back(std::move(mi));
    }
    return out;
}

ActiveWindowInfo LinuxObsBackend::getActiveWindow()
{
    if (m_windowTracker && m_windowTracker->isAvailable()) {
        return m_windowTracker->activeWindow();
    }
    return {};
}

EncoderCapabilities LinuxObsBackend::detectHardwareEncoders()
{
    EncoderCapabilities caps;
    caps.x264 = true;

    const VaapiEncodeCaps& vaCaps = vaapiDevice().caps;
    caps.vaapiH264 = vaCaps.h264;
    caps.vaapiHevc = vaCaps.hevc;
    caps.vaapiAv1 = vaCaps.av1;

#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
    if (m_libobsLoaded) {
        bool obsVaapiH264 = false;
        bool obsVaapiHevc = false;
        bool obsVaapiAv1 = false;
        std::size_t idx = 0;
        const char* encoderId = nullptr;
        while (obs_enum_encoder_types(idx++, &encoderId)) {
            if (!encoderId) {
                continue;
            }
            const std::string_view id(encoderId);
            if (id == "ffmpeg_vaapi_tex" || id == "ffmpeg_vaapi") {
                obsVaapiH264 = true;
            } else if (id == "hevc_ffmpeg_vaapi_tex" || id == "hevc_ffmpeg_vaapi") {
                obsVaapiHevc = true;
            } else if (id == "av1_ffmpeg_vaapi_tex" || id == "av1_ffmpeg_vaapi") {
                obsVaapiAv1 = true;
            } else if (id == "jim_nvenc" || id == "obs_nvenc_h264_tex" || id == "obs_nvenc_h264_soft" || id == "ffmpeg_nvenc") {
                caps.nvencH264 = true;
            } else if (id == "jim_hevc_nvenc" || id == "obs_nvenc_hevc_tex" || id == "obs_nvenc_hevc_soft" || id == "ffmpeg_hevc_nvenc") {
                caps.nvencHevc = true;
            } else if (id == "jim_av1_nvenc" || id == "obs_nvenc_av1_tex" || id == "obs_nvenc_av1_soft") {
                caps.nvencAv1 = true;
            } else if (id == "obs_qsv11" || id == "obs_qsv11_v2" || id == "obs_qsv11_soft_v2") {
                caps.qsvH264 = true;
            } else if (id == "obs_qsv11_hevc" || id == "obs_qsv11_hevc_soft") {
                caps.qsvHevc = true;
            } else if (id == "obs_qsv11_av1" || id == "obs_qsv11_av1_soft") {
                caps.qsvAv1 = true;
            }
        }
        caps.vaapiH264 = caps.vaapiH264 && obsVaapiH264;
        caps.vaapiHevc = caps.vaapiHevc && obsVaapiHevc;
        caps.vaapiAv1 = caps.vaapiAv1 && obsVaapiAv1;
    }
#endif

    return caps;
}

bool LinuxObsBackend::isAvailable() const
{
    return m_initialized.load() && m_libobsLoaded.load();
}

bool LinuxObsBackend::hasLiveAudioTrack(int trackIndex) const
{
    const std::unique_lock<std::timed_mutex> lock(m_mutex, std::try_to_lock);
    return lock.owns_lock() && trackIndex >= 0 && trackIndex < static_cast<int>(m_audioEncoders.size()) &&
        m_audioEncoders[static_cast<std::size_t>(trackIndex)] != nullptr;
}

bool LinuxObsBackend::isReplayArmed() const
{
    return m_replayArmed.load();
}

bool LinuxObsBackend::isRecording() const
{
    return m_recordingActive.load();
}

std::uint64_t LinuxObsBackend::currentLiveFrameCountLocked() const
{
    std::uint64_t liveFrames = m_frameCounter;
#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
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

void LinuxObsBackend::updateReplaySaveStateLocked() const
{
#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
    // Two clips can be on their way at once, one from each buffer.
    const auto settle = [this](std::uint64_t count) {
        for (; count > 0 && !m_replaySavesPending.empty(); --count) {
            m_replaySavesPending.pop_front();
        }
    };
    const std::uint64_t completed = g_replaySavesCompleted.load(std::memory_order_acquire);
    settle(completed - m_replaySavesSeen);
    m_replaySavesSeen = completed;
    if (!m_replaySavesPending.empty() && steadyNowMs() - m_replaySavesPending.front() > kReplaySaveTimeoutMs) {
        g_replaySavesFailed.fetch_add(1, std::memory_order_acq_rel);
    }
    const std::uint64_t failed = g_replaySavesFailed.load(std::memory_order_acquire);
    if (failed != m_replaySaveFailuresSeen) {
        settle(failed - m_replaySaveFailuresSeen);
        m_replaySaveFailuresSeen = failed;
        m_lastError = "Replay clip could not be written to " + m_config.outputDirectory;
        spdlog::error("LinuxObsBackend: {}", m_lastError);
    }
#endif
}

void LinuxObsBackend::reportDeadOutputsLocked(CaptureHealthSnapshot& snap) const
{
#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
    const bool replayDead = m_replayArmed && m_replayOutput && !obs_output_active(m_replayOutput);
    const bool recordDead = m_recordingActive && m_recordOutput && !obs_output_active(m_recordOutput);
    if (!replayDead && !recordDead) {
        return;
    }
    m_lastError = recordDead ? outputError("Recording stopped unexpectedly", m_recordOutput)
                             : outputError("Replay buffer stopped unexpectedly", m_replayOutput);
    snap.state = CaptureHealth::EncoderError;
#else
    (void)snap;
#endif
}

bool LinuxObsBackend::sharingRefused()
{
#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
    return g_sharingRefused.exchange(false, std::memory_order_acq_rel) && m_waitingForPortalFrames;
#else
    return false;
#endif
}

CaptureHealthSnapshot LinuxObsBackend::healthSnapshot() const
{
    std::unique_lock<std::timed_mutex> lock(m_mutex, std::try_to_lock);
    if (!lock.owns_lock()) {
        CaptureHealthSnapshot busySnap;
        busySnap.state = m_waitingForPortalFrames ? CaptureHealth::PortalPending : CaptureHealth::Healthy;
        busySnap.replayActive = m_replayArmed.load();
        busySnap.recordingActive = m_recordingActive.load();
        busySnap.frameCounter = m_lastKnownFrameCounter.load(std::memory_order_relaxed);
#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
        busySnap.replaySavesCompleted = g_replaySavesCompleted.load(std::memory_order_acquire);
        busySnap.replaySavesFailed = g_replaySavesFailed.load(std::memory_order_acquire);
#endif
        return busySnap;
    }

    CaptureHealthSnapshot snap;
    snap.state = m_health;
    snap.replayActive = m_replayArmed;
    snap.replayAgeMs = m_replayArmed ? std::max(oldReplayMsLocked(), steadyNowMs() - m_replayArmedAtMs) : -1;
    snap.recordingActive = m_recordingActive;
    snap.frameCounter = m_frameCounter;
    snap.droppedFrames = m_droppedFrames;
    snap.lastFrameAgeMs = (m_lastFrameEpochMs > 0) ? (steadyNowMs() - m_lastFrameEpochMs) : 0;
    snap.activeCaptureMethod = m_activeMethod;
    snap.lastError = m_lastError;
    snap.activeEncoderId = m_activeEncoderId;
    snap.activeVideoSourceId = m_activeVideoSourceId;

#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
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
    snap.activeAudioEncoders = audioEncCount + static_cast<int>(m_extraAudioEncoders.size());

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

    const bool sourceHasFrame = m_videoSource &&
        obs_source_get_width(m_videoSource) > 0 &&
        obs_source_get_height(m_videoSource) > 0;

    if (m_waitingForPortalFrames && (m_replayArmed || m_recordingActive)) {
        if (!sourceHasFrame) {
            if (snap.state != CaptureHealth::EncoderError) {
                snap.state = CaptureHealth::PortalPending;
                m_health = CaptureHealth::PortalPending;
            }
        } else {
            m_waitingForPortalFrames = false;
            m_health = CaptureHealth::Healthy;
            if (snap.state == CaptureHealth::PortalPending) {
                snap.state = CaptureHealth::Healthy;
            }
            capturePipewireRestoreTokenLocked();
            // Another screen than expected may have been picked. Starting over must not ask again, and must not
            // cut a recording in two.
            const std::uint32_t width = obs_source_get_width(m_videoSource);
            const std::uint32_t height = obs_source_get_height(m_videoSource);
            if (m_activeVideoSourceId == "pipewire-screen-capture-source" &&
                (width / 2 != m_activeVideoSpec.baseWidth / 2 || height / 2 != m_activeVideoSpec.baseHeight / 2)) {
                m_streamWidth = width;
                m_streamHeight = height;
                m_wrongCanvas = !m_recordingActive && !pipewireRestoreToken().empty();
            }
        }
    } else if (m_activeMethod == CaptureMethod::GameCaptureSignedHook &&
               m_activeVideoSourceId == "vkcapture-source" &&
               (m_replayArmed || m_recordingActive)) {
        const std::int64_t elapsed = steadyNowMs() - m_hookStartEpochMs;
        if (obs_common::evaluateGameCaptureFallback(elapsed, sourceHasFrame)) {
            snap.state = CaptureHealth::HookBlockedFallback;
        }
    }

    snap.wrongCanvas = m_wrongCanvas;
    updateReplaySaveStateLocked();
    reportDeadOutputsLocked(snap);
    snap.lastError = m_lastError;
    snap.replaySavesCompleted = m_replaySavesSeen;
    snap.replaySavesFailed = m_replaySaveFailuresSeen;
#endif
    return snap;
}

bool LinuxObsBackend::recoverPipeline()
{
    std::unique_lock<std::timed_mutex> lock(m_mutex, std::chrono::milliseconds(2000));
    if (!lock.owns_lock()) {
        spdlog::warn("LinuxObsBackend::recoverPipeline timed out waiting for capture mutex.");
        return false;
    }
    if (!m_initialized || !m_libobsLoaded) {
        return false;
    }
    applyDeferredStopsLocked();
#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
    if (g_obsDriverWedged.load(std::memory_order_acquire)) {
        m_replayArmed = false;
        m_recordingActive = false;
        m_health = CaptureHealth::EncoderError;
        return false;
    }
    g_obsEncoderFaultDetected.store(false, std::memory_order_release);
#endif

    const bool wasReplay = m_replayArmed;
    const bool wasRecording = m_recordingActive;
    if (!wasReplay && !wasRecording) {
        return true;
    }

#if defined(__linux__) && defined(FRAGMAN_HAS_LIBOBS)
    const bool sourceHasFrame = m_videoSource &&
        obs_source_get_width(m_videoSource) > 0 &&
        obs_source_get_height(m_videoSource) > 0;
    if (m_activeMethod == CaptureMethod::GameCaptureSignedHook &&
        m_activeVideoSourceId == "vkcapture-source" &&
        obs_common::evaluateGameCaptureFallback(steadyNowMs() - m_hookStartEpochMs, sourceHasFrame)) {
        m_forceScreenCaptureFallback = true;
        m_config.method = CaptureMethod::DxgiOrWgcMonitor;
    }
#endif

    m_replayArmed = false;
    m_recordingActive = false;
    finishPendingReplaySaveLocked();
    if (!destroyActiveObsObjectsBounded(kTeardownTimeoutMs)) {
        return false;
    }
    m_videoInitialized = false;

    if (!ensureActivePipeline()) {
        releasePipelineIfIdle();
        return false;
    }

    bool ok = true;
    if (wasReplay) {
        ok = armReplayLocked(m_config.replayDurationSec, m_config.replayMaxRamMb) && ok;
    }
    if (wasRecording) {
        ok = startRecordingLocked() && ok;
    }
    applyDeferredStopsLocked();
    return ok;
}

std::string LinuxObsBackend::pipewireRestoreToken() const
{
    std::lock_guard<std::mutex> tokenLock(m_tokenMutex);
    return m_restoreToken;
}

bool LinuxObsBackend::isPluginAllowed(std::string_view pluginName)
{
    std::string normalized(pluginName);
    if (normalized.size() > 3 && normalized.substr(normalized.size() - 3) == ".so") {
        normalized.resize(normalized.size() - 3);
    }
    for (const std::string_view allowed : kAllowedPlugins) {
        if (normalized == allowed) {
            return true;
        }
    }
    return false;
}

ObsSelectedEncoderSpec LinuxObsBackend::selectEncoder(
    const CaptureConfig& cfg,
    const EncoderCapabilities& caps)
{
    ObsSelectedEncoderSpec spec;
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
        if (caps.hasVaapi() && !(caps.nvidiaDisplay && caps.hasNvenc())) {
            spec.familyLabel = "VAAPI";
            spec.isHardware = true;
            spec.codec = resolveCodecForFamily(caps.vaapiH264, caps.vaapiHevc, caps.vaapiAv1);
            switch (spec.codec) {
            case VideoCodec::Av1:
                spec.obsEncoderId = "av1_ffmpeg_vaapi_tex";
                break;
            case VideoCodec::Hevc:
                spec.obsEncoderId = "hevc_ffmpeg_vaapi_tex";
                break;
            case VideoCodec::H264:
            default:
                spec.obsEncoderId = "ffmpeg_vaapi_tex";
                break;
            }
            spec.preset = lowVram ? "speed" : "balanced";
            spec.bFrames = 0;
            spec.lookahead = false;
            spec.rateControl = "CQP";
            spec.qualityParam = (spec.codec == VideoCodec::Av1 ? 30 : 26);
            return spec;
        }

        if (caps.hasNvenc()) {
            spec.familyLabel = "NVENC";
            spec.isHardware = true;
            spec.codec = resolveCodecForFamily(caps.nvencH264, caps.nvencHevc, caps.nvencAv1);
            switch (spec.codec) {
            case VideoCodec::Av1:
                spec.obsEncoderId = "obs_nvenc_av1_tex";
                break;
            case VideoCodec::Hevc:
                spec.obsEncoderId = "obs_nvenc_hevc_tex";
                break;
            case VideoCodec::H264:
            default:
                spec.obsEncoderId = "obs_nvenc_h264_tex";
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
            spec.preset = "TU4";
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
    spec.preset = obs_common::x264Preset(lowVram);
    spec.bFrames = lowVram ? 0 : 2;
    spec.lookahead = false;
    spec.x264Lookahead = lowVram ? 0 : 20;
    spec.rateControl = "CRF";
    spec.qualityParam = 25;
    return spec;
}

}
