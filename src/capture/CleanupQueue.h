#pragma once

#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>

namespace fragman {

// Runs clean-up jobs one after the other in the background. Whoever adds one waits only as long as it likes to.
// Lives until the process ends, because a job that hangs cannot be stopped.
class CleanupQueue {
public:
    using Milliseconds = std::chrono::milliseconds;

    // 'onStuck' is called once for every job that takes longer than 'patience'.
    CleanupQueue(Milliseconds patience, std::function<void()> onStuck)
        : m_patience(patience), m_onStuck(std::move(onStuck))
    {
    }

    CleanupQueue(const CleanupQueue&) = delete;
    CleanupQueue& operator=(const CleanupQueue&) = delete;

    void add(std::function<void()> job)
    {
        const std::lock_guard<std::mutex> lock(m_mutex);
        m_jobs.push_back(std::move(job));
        if (!m_running) {
            m_running = true;
            m_busySince = Clock::now();
            std::thread([this] { run(); }).detach();
        }
    }

    bool waitUntilIdle(Milliseconds timeout)
    {
        std::unique_lock<std::mutex> lock(m_mutex);
        return m_idle.wait_for(lock, timeout, [this] { return !m_running; });
    }

    bool busy() const
    {
        const std::lock_guard<std::mutex> lock(m_mutex);
        return m_running;
    }

    // Since the first job that is not done yet was added.
    Milliseconds busyFor() const
    {
        const std::lock_guard<std::mutex> lock(m_mutex);
        return m_running ? std::chrono::duration_cast<Milliseconds>(Clock::now() - m_busySince) : Milliseconds(0);
    }

private:
    using Clock = std::chrono::steady_clock;

    void run()
    {
        std::unique_lock<std::mutex> lock(m_mutex);
        while (!m_jobs.empty()) {
            const std::function<void()> job = std::move(m_jobs.front());
            m_jobs.pop_front();
            lock.unlock();
            runWatched(job);
            lock.lock();
        }
        m_running = false;
        // Under the lock: afterwards nothing here is touched any more.
        m_idle.notify_all();
    }

    void runWatched(const std::function<void()>& job) const
    {
        std::mutex mutex;
        std::condition_variable changed;
        bool done = false;
        std::thread guard([&] {
            std::unique_lock<std::mutex> lock(mutex);
            if (!changed.wait_for(lock, m_patience, [&] { return done; })) {
                lock.unlock();
                m_onStuck();
            }
        });
        job();
        {
            const std::lock_guard<std::mutex> lock(mutex);
            done = true;
        }
        changed.notify_all();
        guard.join();
    }

    const Milliseconds m_patience;
    const std::function<void()> m_onStuck;
    mutable std::mutex m_mutex;
    std::condition_variable m_idle;
    std::deque<std::function<void()>> m_jobs;
    bool m_running = false;
    Clock::time_point m_busySince;
};

}
