#include "core/Watchdog.h"
#include "capture/ICaptureBackend.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QScreen>
#include <QStringList>

#include <algorithm>
#include <chrono>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmdeviceapi.h>
#include <objbase.h>
#elif defined(__linux__) && defined(FRAGMAN_HAS_LIBPULSE)
#include <pulse/pulseaudio.h>
#endif

namespace fragman {

namespace {
constexpr int kMaxConsecutiveFailures = 5;
constexpr int kStallTickThreshold = 2;
constexpr std::int64_t kFallbackAudioPollIntervalMs = 30000;

// While every monitor sleeps, Qt stands in a nameless screen that cannot be captured.
bool screensAsleep()
{
#ifdef __linux__
    if (!qobject_cast<QGuiApplication*>(QCoreApplication::instance()) ||
        !QGuiApplication::platformName().startsWith(QStringLiteral("wayland"))) {
        return false;
    }
    const QScreen* screen = QGuiApplication::primaryScreen();
    return !screen || screen->name().isEmpty();
#else
    return false;
#endif
}

#ifdef _WIN32
class AudioNotificationClient final : public IMMNotificationClient {
public:
    explicit AudioNotificationClient(std::shared_ptr<std::atomic<bool>> dirtyFlag)
        : m_dirtyFlag(std::move(dirtyFlag))
    {
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override
    {
        if (!ppvObject) {
            return E_POINTER;
        }
        *ppvObject = nullptr;
        if (riid == __uuidof(IUnknown)) {
            *ppvObject = static_cast<IUnknown*>(this);
            AddRef();
            return S_OK;
        }
        if (riid == __uuidof(IMMNotificationClient)) {
            *ppvObject = static_cast<IMMNotificationClient*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override
    {
        return static_cast<ULONG>(InterlockedIncrement(&m_refCount));
    }

    ULONG STDMETHODCALLTYPE Release() override
    {
        const LONG remaining = InterlockedDecrement(&m_refCount);
        if (remaining == 0) {
            delete this;
        }
        return static_cast<ULONG>(remaining);
    }

    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override
    {
        markDirty();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override
    {
        markDirty();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override
    {
        markDirty();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(
        EDataFlow,
        ERole,
        LPCWSTR) override
    {
        markDirty();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override
    {
        return S_OK;
    }

private:
    ~AudioNotificationClient() = default;

    void markDirty()
    {
        if (m_dirtyFlag) {
            m_dirtyFlag->store(true, std::memory_order_release);
        }
    }

    volatile LONG m_refCount = 1;
    std::shared_ptr<std::atomic<bool>> m_dirtyFlag;
};
#elif defined(__linux__) && defined(FRAGMAN_HAS_LIBPULSE)
struct PulseAudioMonitor {
    pa_threaded_mainloop* mainloop = nullptr;
    pa_context* context = nullptr;
    std::shared_ptr<std::atomic<bool>> dirtyFlag;
    std::atomic<bool>* activeFlag = nullptr;
};

void pulseSubscribeCallback(
    pa_context*,
    pa_subscription_event_type_t type,
    uint32_t,
    void* userdata)
{
    auto* mon = static_cast<PulseAudioMonitor*>(userdata);
    if (!mon || !mon->dirtyFlag) {
        return;
    }
    const auto facility = static_cast<pa_subscription_event_type_t>(type & PA_SUBSCRIPTION_EVENT_FACILITY_MASK);
    const auto eventType = static_cast<pa_subscription_event_type_t>(type & PA_SUBSCRIPTION_EVENT_TYPE_MASK);
    const bool deviceEvent =
        facility == PA_SUBSCRIPTION_EVENT_SINK || facility == PA_SUBSCRIPTION_EVENT_SOURCE;
    if (facility == PA_SUBSCRIPTION_EVENT_SERVER ||
        (deviceEvent && (eventType == PA_SUBSCRIPTION_EVENT_NEW || eventType == PA_SUBSCRIPTION_EVENT_REMOVE))) {
        mon->dirtyFlag->store(true, std::memory_order_release);
    }
}

void pulseContextStateCallback(pa_context* ctx, void* userdata)
{
    auto* mon = static_cast<PulseAudioMonitor*>(userdata);
    if (!mon || !ctx) {
        return;
    }
    const pa_context_state_t state = pa_context_get_state(ctx);
    if (state == PA_CONTEXT_READY) {
        pa_context_set_subscribe_callback(ctx, &pulseSubscribeCallback, mon);
        pa_operation* op = pa_context_subscribe(
            ctx,
            static_cast<pa_subscription_mask_t>(
                PA_SUBSCRIPTION_MASK_SINK |
                PA_SUBSCRIPTION_MASK_SOURCE |
                PA_SUBSCRIPTION_MASK_SERVER),
            nullptr,
            nullptr);
        if (op) {
            pa_operation_unref(op);
        }
        if (mon->activeFlag) {
            mon->activeFlag->store(true, std::memory_order_release);
        }
    } else if (state == PA_CONTEXT_FAILED || state == PA_CONTEXT_TERMINATED) {
        if (mon->activeFlag) {
            mon->activeFlag->store(false, std::memory_order_release);
        }
    }
}
#endif
}

Watchdog::Watchdog(ICaptureBackend* backend, int intervalMs, QObject* parent)
    : QObject(parent)
    , m_backend(backend)
    , m_intervalMs(std::max(intervalMs, 20))
    , m_minRecoveryIntervalMs(std::min(m_intervalMs / 2, 500))
    , m_audioDirtyFlag(std::make_shared<std::atomic<bool>>(false))
    , m_recoverySync(std::make_shared<RecoverySync>())
{
    m_timer.setTimerType(Qt::CoarseTimer);
    m_timer.setInterval(m_intervalMs);
    connect(&m_timer, &QTimer::timeout, this, &Watchdog::onTimerTick);
}

Watchdog::~Watchdog()
{
    stop();
}

void Watchdog::start()
{
    m_recoverySync->stopping.store(false, std::memory_order_release);
    if (!m_displaySignalsConnected) {
        connectDisplaySignals();
    }
    m_lastAudioSignature.clear();
    m_stalledTicks = 0;
    m_consecutiveFailures = 0;
    m_pendingDisplayChange = false;
    m_lastAudioCheckMs = 0;
    if (m_audioDirtyFlag) {
        m_audioDirtyFlag->store(false, std::memory_order_release);
    }
#if defined(_WIN32) || (defined(__linux__) && defined(FRAGMAN_HAS_LIBPULSE))
    startNativeAudioMonitor();
#endif
    m_timer.start(m_intervalMs);
}

bool Watchdog::stop()
{
    bool ended = true;
    m_recoverySync->stopping.store(true, std::memory_order_release);
    m_timer.stop();
    if (m_recoveryThread.joinable()) {
        bool finished = false;
        {
            std::unique_lock<std::mutex> ul(m_recoverySync->mutex);
            finished = m_recoverySync->cv.wait_for(
                ul,
                std::chrono::seconds(15),
                [this]() { return m_recoverySync->finished; });
        }
        if (finished) {
            m_recoveryThread.join();
        } else {
            ended = false;
            m_recoveryThread.detach();
            m_recoverySync = std::make_shared<RecoverySync>();
            m_recoverySync->stopping.store(true, std::memory_order_release);
        }
    }
    m_recoveryInProgress.store(false, std::memory_order_release);
#if defined(_WIN32) || (defined(__linux__) && defined(FRAGMAN_HAS_LIBPULSE))
    stopNativeAudioMonitor();
#endif
    return ended;
}

#ifdef _WIN32
void Watchdog::startNativeAudioMonitor()
{
    if (m_audioEnumerator) {
        return;
    }

    HRESULT coHr = S_OK;
    if (!m_comInitialized) {
        coHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        if (SUCCEEDED(coHr)) {
            m_comInitialized = true;
        }
    }

    if (FAILED(coHr) && coHr != RPC_E_CHANGED_MODE) {
        return;
    }

    IMMDeviceEnumerator* enumerator = nullptr;
    const HRESULT createHr = CoCreateInstance(
        __uuidof(MMDeviceEnumerator),
        nullptr,
        CLSCTX_ALL,
        IID_PPV_ARGS(&enumerator));
    if (FAILED(createHr) || !enumerator) {
        return;
    }

    auto* client = new AudioNotificationClient(m_audioDirtyFlag);
    const HRESULT regHr = enumerator->RegisterEndpointNotificationCallback(client);
    if (SUCCEEDED(regHr)) {
        m_audioEnumerator = enumerator;
        m_audioNotifyClient = static_cast<IMMNotificationClient*>(client);
        m_hasNativeAudioMonitor = true;
    } else {
        client->Release();
        enumerator->Release();
        m_hasNativeAudioMonitor = false;
    }
}

void Watchdog::stopNativeAudioMonitor()
{
    if (m_audioEnumerator) {
        auto* enumerator = static_cast<IMMDeviceEnumerator*>(m_audioEnumerator);
        if (m_audioNotifyClient) {
            auto* client = static_cast<IMMNotificationClient*>(m_audioNotifyClient);
            enumerator->UnregisterEndpointNotificationCallback(client);
            client->Release();
            m_audioNotifyClient = nullptr;
        }
        enumerator->Release();
        m_audioEnumerator = nullptr;
    } else if (m_audioNotifyClient) {
        static_cast<IMMNotificationClient*>(m_audioNotifyClient)->Release();
        m_audioNotifyClient = nullptr;
    }
    m_hasNativeAudioMonitor.store(false, std::memory_order_release);
    if (m_comInitialized) {
        CoUninitialize();
        m_comInitialized = false;
    }
}
#elif defined(__linux__) && defined(FRAGMAN_HAS_LIBPULSE)
void Watchdog::startNativeAudioMonitor()
{
    if (m_pulseMonitor) {
        return;
    }

    auto* mon = new PulseAudioMonitor();
    mon->dirtyFlag = m_audioDirtyFlag;
    mon->activeFlag = &m_hasNativeAudioMonitor;
    mon->mainloop = pa_threaded_mainloop_new();
    if (!mon->mainloop) {
        delete mon;
        return;
    }

    pa_mainloop_api* api = pa_threaded_mainloop_get_api(mon->mainloop);
    mon->context = pa_context_new(api, "Fragman Watchdog");
    if (!mon->context) {
        pa_threaded_mainloop_free(mon->mainloop);
        delete mon;
        return;
    }

    pa_context_set_state_callback(mon->context, &pulseContextStateCallback, mon);
    if (pa_context_connect(mon->context, nullptr, PA_CONTEXT_NOFLAGS, nullptr) < 0) {
        pa_context_set_state_callback(mon->context, nullptr, nullptr);
        pa_context_unref(mon->context);
        pa_threaded_mainloop_free(mon->mainloop);
        delete mon;
        return;
    }

    if (pa_threaded_mainloop_start(mon->mainloop) < 0) {
        pa_context_set_state_callback(mon->context, nullptr, nullptr);
        pa_context_disconnect(mon->context);
        pa_context_unref(mon->context);
        pa_threaded_mainloop_free(mon->mainloop);
        delete mon;
        return;
    }

    m_pulseMonitor = mon;
}

void Watchdog::stopNativeAudioMonitor()
{
    auto* mon = static_cast<PulseAudioMonitor*>(m_pulseMonitor);
    m_pulseMonitor = nullptr;
    if (!mon) {
        m_hasNativeAudioMonitor.store(false, std::memory_order_release);
        return;
    }

    if (mon->mainloop) {
        pa_threaded_mainloop_lock(mon->mainloop);
        if (mon->context) {
            pa_context_set_subscribe_callback(mon->context, nullptr, nullptr);
            pa_context_set_state_callback(mon->context, nullptr, nullptr);
            pa_context_disconnect(mon->context);
            pa_context_unref(mon->context);
            mon->context = nullptr;
        }
        pa_threaded_mainloop_unlock(mon->mainloop);
        pa_threaded_mainloop_stop(mon->mainloop);
        pa_threaded_mainloop_free(mon->mainloop);
        mon->mainloop = nullptr;
    } else if (mon->context) {
        pa_context_set_subscribe_callback(mon->context, nullptr, nullptr);
        pa_context_set_state_callback(mon->context, nullptr, nullptr);
        pa_context_disconnect(mon->context);
        pa_context_unref(mon->context);
        mon->context = nullptr;
    }

    m_hasNativeAudioMonitor.store(false, std::memory_order_release);
    delete mon;
}
#endif

bool Watchdog::isRunning() const
{
    return m_timer.isActive();
}

void Watchdog::setIntervalMs(int intervalMs)
{
    m_intervalMs = std::max(intervalMs, 20);
    m_minRecoveryIntervalMs = std::min(m_intervalMs / 2, 500);
    m_timer.setInterval(m_intervalMs);
}

int Watchdog::intervalMs() const
{
    return m_intervalMs;
}

bool Watchdog::isHealthy() const
{
    return m_healthy;
}

int Watchdog::recoveryCount() const
{
    return m_recoveryCount;
}

QString Watchdog::lastRecoveryReason() const
{
    return m_lastRecoveryReason;
}

int Watchdog::lastCheckDurationMs() const
{
    return m_lastCheckDurationMs;
}

void Watchdog::notifyDisplayOrPowerChange()
{
    m_pendingDisplayChange = true;
}

bool Watchdog::isRecovering() const
{
    return m_recoveryInProgress.load(std::memory_order_acquire);
}

void Watchdog::setReconfiguring(bool active)
{
    m_reconfiguring.store(active, std::memory_order_release);
}

void Watchdog::resetHealthBaseline()
{
    m_stalledTicks = 0;
    m_consecutiveFailures = 0;
    m_pendingDisplayChange = false;
    if (m_backend) {
        m_lastFrameCounter = m_backend->healthSnapshot().frameCounter;
    }
    if (m_audioDirtyFlag) {
        m_audioDirtyFlag->store(false, std::memory_order_release);
    }
    if (!m_healthy) {
        m_healthy = true;
        emit healthChanged(true);
    }
}

void Watchdog::connectDisplaySignals()
{
    auto* guiApp = qobject_cast<QGuiApplication*>(QGuiApplication::instance());
    if (!guiApp) {
        return;
    }

    m_displaySignalsConnected = true;
    auto bindScreen = [this](QScreen* screen) {
        if (!screen) {
            return;
        }
        connect(screen, &QScreen::geometryChanged, this, &Watchdog::notifyDisplayOrPowerChange, Qt::UniqueConnection);
    };

    for (QScreen* screen : guiApp->screens()) {
        bindScreen(screen);
    }
    connect(guiApp, &QGuiApplication::screenAdded, this, [this, bindScreen](QScreen* screen) {
        bindScreen(screen);
        notifyDisplayOrPowerChange();
    });
    connect(guiApp, &QGuiApplication::screenRemoved, this, [this](QScreen*) {
        notifyDisplayOrPowerChange();
    });
}

QString Watchdog::computeAudioTopologySignature() const
{
    if (!m_backend) {
        return {};
    }

    const std::vector<AudioSourceInfo> sources = m_backend->enumerateAudioDevicesOnly();
    QStringList parts;
    parts.reserve(static_cast<int>(sources.size()));
    for (const AudioSourceInfo& src : sources) {
        if (src.isProcessLoopback) {
            continue;
        }
        parts.append(QStringLiteral("%1|%2|%3")
                         .arg(QString::fromStdString(src.id),
                              src.isInput ? QStringLiteral("in") : QStringLiteral("out"),
                              src.present ? QStringLiteral("1") : QStringLiteral("0")));
    }
    parts.sort();
    return parts.join(QLatin1Char(';'));
}

void Watchdog::onTimerTick()
{
    runCheck(false);
}

void Watchdog::checkNow()
{
    runCheck(true);
}

void Watchdog::runCheck(bool forceAudioProbe)
{
    if (!m_backend ||
        m_recoveryInProgress.load(std::memory_order_acquire) ||
        m_reconfiguring.load(std::memory_order_acquire)) {
        return;
    }

    QElapsedTimer checkTimer;
    checkTimer.start();

    const CaptureHealthSnapshot snap = m_backend->healthSnapshot();

    if (!snap.replayActive && !snap.recordingActive) {
        m_pendingDisplayChange = false;
        m_stalledTicks = 0;
        m_lastFrameCounter = snap.frameCounter;
        m_lastAudioSignature.clear();
        m_lastAudioCheckMs = 0;
        if (m_audioDirtyFlag) {
            m_audioDirtyFlag->store(false, std::memory_order_release);
        }
        if (!m_healthy) {
            m_healthy = true;
            emit healthChanged(true);
        }
        m_lastCheckDurationMs = static_cast<int>(checkTimer.elapsed());
        return;
    }

    if (snap.state == CaptureHealth::PortalPending || snap.finishingFile) {
        m_stalledTicks = 0;
        m_pendingDisplayChange = false;
        m_lastFrameCounter = snap.frameCounter;
        if (!m_healthy) {
            m_healthy = true;
            emit healthChanged(true);
        }
        m_lastCheckDurationMs = static_cast<int>(checkTimer.elapsed());
        return;
    }

    if (screensAsleep()) {
        m_pendingDisplayChange = true;
        m_stalledTicks = 0;
        m_lastFrameCounter = snap.frameCounter;
        m_lastCheckDurationMs = static_cast<int>(checkTimer.elapsed());
        return;
    }

    const std::int64_t nowMs = QDateTime::currentMSecsSinceEpoch();
    const bool dirtyFromCallback = m_audioDirtyFlag
        ? m_audioDirtyFlag->exchange(false, std::memory_order_acq_rel)
        : false;
    const bool shouldProbeAudio = forceAudioProbe
        || m_lastAudioSignature.isEmpty()
        || dirtyFromCallback
        || (!m_hasNativeAudioMonitor.load(std::memory_order_acquire) && (nowMs - m_lastAudioCheckMs) >= kFallbackAudioPollIntervalMs);

    bool audioChanged = false;
    if (shouldProbeAudio) {
#if defined(__linux__) && defined(FRAGMAN_HAS_LIBPULSE)
        if (m_pulseMonitor && !m_hasNativeAudioMonitor.load(std::memory_order_acquire) &&
            m_lastAudioCheckMs > 0) {
            stopNativeAudioMonitor();
            startNativeAudioMonitor();
        }
#endif
        const QString currentAudioSig = computeAudioTopologySignature();
        m_lastAudioCheckMs = nowMs;
        if (currentAudioSig.isEmpty()) {
            // The sound server did not answer.
        } else if (m_lastAudioSignature.isEmpty()) {
            m_lastAudioSignature = currentAudioSig;
        } else {
            audioChanged = (currentAudioSig != m_lastAudioSignature);
            m_lastAudioSignature = currentAudioSig;
        }
    }

    QString faultReason;
    switch (snap.state) {
    case CaptureHealth::DeviceLost:
        faultReason = QStringLiteral("device_lost");
        break;
    case CaptureHealth::EncoderError:
        faultReason = QStringLiteral("encoder_error");
        break;
    case CaptureHealth::Stalled:
        faultReason = QStringLiteral("capture_stalled");
        break;
    case CaptureHealth::HookBlockedFallback:
        faultReason = QStringLiteral("hook_blocked_wgc_fallback");
        break;
    case CaptureHealth::PortalPending:
    case CaptureHealth::Idle:
    case CaptureHealth::Healthy:
        break;
    }

    if (faultReason.isEmpty()) {
        if (snap.frameCounter == m_lastFrameCounter) {
            ++m_stalledTicks;
            if (m_stalledTicks >= kStallTickThreshold) {
                faultReason = QStringLiteral("frame_freeze");
            }
        } else {
            m_stalledTicks = 0;
            m_lastFrameCounter = snap.frameCounter;
        }
    }

    if (faultReason.isEmpty() && audioChanged) {
        faultReason = QStringLiteral("audio_topology_changed");
    }
    if (faultReason.isEmpty() && (m_pendingDisplayChange || snap.wrongCanvas)) {
        faultReason = QStringLiteral("display_geometry_changed");
    }
    m_pendingDisplayChange = false;

    if (faultReason.isEmpty()) {
        m_consecutiveFailures = 0;
        if (!m_healthy) {
            m_healthy = true;
            emit healthChanged(true);
        }
        m_lastCheckDurationMs = static_cast<int>(checkTimer.elapsed());
        return;
    }

    attemptRecovery(faultReason);
    m_lastCheckDurationMs = static_cast<int>(checkTimer.elapsed());
}

void Watchdog::attemptRecovery(const QString& reason)
{
    if (!m_backend || m_consecutiveFailures >= kMaxConsecutiveFailures || m_recoveryInProgress.load(std::memory_order_acquire)) {
        return;
    }

    const std::int64_t nowMs = QDateTime::currentMSecsSinceEpoch();
    if (m_lastRecoveryMs > 0 && (nowMs - m_lastRecoveryMs) < m_minRecoveryIntervalMs) {
        return;
    }
    m_lastRecoveryMs = nowMs;

    if (m_healthy) {
        m_healthy = false;
        emit healthChanged(false);
    }

    m_lastRecoveryReason = reason;
    emit recoveryStarted(reason);

    if (m_intervalMs < 500) {
        finishRecovery(m_backend->recoverPipeline());
        return;
    }

    if (m_recoveryThread.joinable()) {
        bool prevDone = false;
        {
            std::lock_guard<std::mutex> lk(m_recoverySync->mutex);
            prevDone = m_recoverySync->finished;
        }
        if (prevDone) {
            m_recoveryThread.join();
        } else {
            return;
        }
    }
    {
        std::lock_guard<std::mutex> lk(m_recoverySync->mutex);
        m_recoverySync->finished = false;
    }
    m_recoveryInProgress.store(true, std::memory_order_release);
    ICaptureBackend* backend = m_backend;
    m_recoveryThread = std::thread([this, backend, sync = m_recoverySync]() {
        const bool ok = !sync->stopping.load(std::memory_order_acquire) && backend->recoverPipeline();
        if (!sync->stopping.load(std::memory_order_acquire)) {
            QMetaObject::invokeMethod(this, [this, ok]() {
                m_recoveryInProgress.store(false, std::memory_order_release);
                if (!m_recoverySync->stopping.load(std::memory_order_acquire)) {
                    finishRecovery(ok);
                }
            }, Qt::QueuedConnection);
        }
        {
            std::lock_guard<std::mutex> lk(sync->mutex);
            sync->finished = true;
        }
        sync->cv.notify_all();
    });
}

void Watchdog::finishRecovery(bool ok)
{
    if (ok && m_backend) {
        ++m_recoveryCount;
        m_consecutiveFailures = 0;
        m_stalledTicks = 0;
        m_lastFrameCounter = m_backend->healthSnapshot().frameCounter;
        if (m_audioDirtyFlag) {
            m_audioDirtyFlag->store(false, std::memory_order_release);
        }
        m_lastAudioSignature = computeAudioTopologySignature();
        m_lastAudioCheckMs = QDateTime::currentMSecsSinceEpoch();
        if (!m_healthy) {
            m_healthy = true;
            emit healthChanged(true);
        }
    } else {
        ++m_consecutiveFailures;
    }

    emit recoveryCompleted(ok, m_recoveryCount);
}

}
