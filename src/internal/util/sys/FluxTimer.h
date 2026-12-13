//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <thread>

namespace fluxrtc {

/// Periodic timer running a task on a dedicated thread.
///
/// Scheduling is drift-free (next deadline = previous deadline + interval) and uses
/// std::condition_variable so stop() wakes the thread immediately. Replaces the former
/// platform-specific C timer (timerfd/epoll, Win32 timer queue, GCD) with portable C++20.
///
/// The timer may be stopped or destroyed from inside its own task: the worker thread keeps
/// the shared state alive until it observes the stop request and exits.
class PeriodicTimer {
public:
    using Task = std::function<void()>;

    PeriodicTimer(std::chrono::milliseconds interval, Task task);
    ~PeriodicTimer();

    PeriodicTimer(const PeriodicTimer&) = delete;
    PeriodicTimer& operator=(const PeriodicTimer&) = delete;

    /// Starts the timer thread. No-op if already running.
    void start();

    /// Stops the timer and joins the thread (detaches instead when called from the task).
    void stop();

    [[nodiscard]] bool isRunning() const;
    [[nodiscard]] std::chrono::milliseconds interval() const noexcept { return interval_; }

private:
    struct State;

    const std::chrono::milliseconds interval_;
    std::shared_ptr<State> state_;
    std::thread thread_;
};

} // namespace fluxrtc
