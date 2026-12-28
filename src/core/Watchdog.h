#pragma once

#include <QObject>
#include <QString>
#include <QTimer>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>

namespace fragman {

class ICaptureBackend;

class Watchdog : public QObject {
    Q_OBJECT

public:
    explicit Watchdog(ICaptureBackend* backend, int intervalMs = 1000, QObject* parent = nullptr);
    ~Watchdog() override;

    void start();
    // False when a recovery is still stuck in the graphics driver.
    bool stop();
    bool isRunning() const;

    void setIntervalMs(int intervalMs);
    int intervalMs() const;

    bool isHealthy() const;
    int recoveryCount() const;
    QString lastRecoveryReason() const;
    int lastCheckDurationMs() const;

    Q_INVOKABLE void checkNow();
    Q_INVOKABLE void notifyDisplayOrPowerChange();
    bool isRecovering() const;
    void setReconfiguring(bool active);
    void resetHealthBaseline();

signals:
    void recoveryStarted(const QString& reason);
    void recoveryCompleted(bool success, int totalRecoveries);
    void healthChanged(bool healthy);

private slots:
    void onTimerTick();

private:
    void runCheck(bool forceAudioProbe);
    QString computeAudioTopologySignature() const;
    void connectDisplaySignals();
    void attemptRecovery(const QString& reason);
    void finishRecovery(bool ok);
#if defined(_WIN32) || (defined(__linux__) && defined(FRAGMAN_HAS_LIBPULSE))
    void startNativeAudioMonitor();
    void stopNativeAudioMonitor();
#endif

    ICaptureBackend* m_backend = nullptr;
    QTimer m_timer;
    int m_intervalMs = 1000;
    int m_minRecoveryIntervalMs = 500;
    bool m_healthy = true;
    int m_recoveryCount = 0;
    int m_consecutiveFailures = 0;
    int m_stalledTicks = 0;
    int m_lastCheckDurationMs = 0;
    std::uint64_t m_lastFrameCounter = 0;
    std::int64_t m_lastRecoveryMs = 0;
    std::int64_t m_lastAudioCheckMs = 0;
    bool m_pendingDisplayChange = false;
    bool m_displaySignalsConnected = false;
    std::atomic<bool> m_hasNativeAudioMonitor{false};
    std::shared_ptr<std::atomic<bool>> m_audioDirtyFlag;
#ifdef _WIN32
    void* m_audioEnumerator = nullptr;
    void* m_audioNotifyClient = nullptr;
    bool m_comInitialized = false;
#else
    void* m_pulseMonitor = nullptr;
#endif
    QString m_lastAudioSignature;
    QString m_lastRecoveryReason;
    std::atomic<bool> m_recoveryInProgress{false};
    std::atomic<bool> m_reconfiguring{false};
    struct RecoverySync {
        std::atomic<bool> stopping{false};
        std::mutex mutex;
        std::condition_variable cv;
        bool finished = true;
    };
    std::shared_ptr<RecoverySync> m_recoverySync;
    std::thread m_recoveryThread;
};

}
