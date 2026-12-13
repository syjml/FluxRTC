//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <internal/util/sys/FluxTimer.h>

#include <condition_variable>
#include <mutex>
#include <utility>

namespace fluxrtc {

struct PeriodicTimer::State {
    explicit State(Task t) : task(std::move(t)) {}

    Task task;
    std::mutex mutex;
    std::condition_variable cv;
    bool running{false};
    bool stopRequested{false};
};

PeriodicTimer::PeriodicTimer(std::chrono::milliseconds interval, Task task)
    : interval_(interval.count() > 0 ? interval : std::chrono::milliseconds(1)),
      state_(std::make_shared<State>(std::move(task))) {}

PeriodicTimer::~PeriodicTimer() {
    stop();
}

void PeriodicTimer::start() {
    std::unique_lock<std::mutex> lock(state_->mutex);
    if (state_->running) {
        return;
    }
    if (thread_.joinable()) {
        // Previous run has finished its loop (running == false); reclaim the thread.
        lock.unlock();
        thread_.join();
        lock.lock();
        if (state_->running) {
            return;
        }
    }
    state_->running = true;
    state_->stopRequested = false;

    // Created while holding the mutex: the worker locks it first, so it cannot run the
    // task (which may call stop()/delete on this timer) until thread_ has been assigned.
    thread_ = std::thread([state = state_, interval = interval_] {
        auto deadline = std::chrono::steady_clock::now() + interval;
        std::unique_lock<std::mutex> lock(state->mutex);
        while (!state->stopRequested) {
            if (state->cv.wait_until(lock, deadline, [&] { return state->stopRequested; })) {
                break;
            }
            deadline += interval;
            const auto now = std::chrono::steady_clock::now();
            if (deadline < now) {
                deadline = now + interval; // skip missed ticks instead of bursting
            }

            lock.unlock();
            if (state->task) {
                state->task();
            }
            lock.lock();
        }
        state->running = false;
    });
}

void PeriodicTimer::stop() {
    {
        std::lock_guard<std::mutex> lock(state_->mutex);
        state_->stopRequested = true;
    }
    state_->cv.notify_all();

    if (!thread_.joinable()) {
        return;
    }
    if (thread_.get_id() == std::this_thread::get_id()) {
        thread_.detach(); // called from the task; the thread exits after the task returns
        return;
    }
    thread_.join();
}

bool PeriodicTimer::isRunning() const {
    std::lock_guard<std::mutex> lock(state_->mutex);
    return state_->running;
}

} // namespace fluxrtc
