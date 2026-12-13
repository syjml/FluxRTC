//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <chrono>
#include <cstdint>
#include <thread>

namespace fluxrtc {

/// Base class for long-running worker loops (capture, encode, decode, publish...).
///
/// Subclasses implement run() (the loop body, typically setting a public m_isStart flag)
/// and stop() (asks the loop to exit). Backed by std::thread.
class WorkerThread {
public:
    WorkerThread() = default;
    virtual ~WorkerThread();

    WorkerThread(const WorkerThread&) = delete;
    WorkerThread& operator=(const WorkerThread&) = delete;

    /// Launches run() on a new thread. Returns Flux_Ok (0) on success, -1 on failure.
    int32_t start();

    /// Blocks until run() has returned.
    void join();

    [[nodiscard]] bool isJoinable() const noexcept { return thread_.joinable(); }

    /// Asks the run loop to exit.
    virtual void stop() = 0;

protected:
    virtual void run() = 0;

private:
    std::thread thread_;
};

/// Requests @p worker to stop if its loop is running.
template <typename Worker>
void requestStop(Worker* worker) {
    if (worker != nullptr && worker->m_isStart) {
        worker->stop();
    }
}

/// Blocks until @p worker's loop has exited (its m_isStart flag drops to 0).
template <typename Worker>
void waitUntilStopped(Worker* worker) {
    if (worker == nullptr) {
        return;
    }
    while (worker->m_isStart) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

} // namespace fluxrtc
