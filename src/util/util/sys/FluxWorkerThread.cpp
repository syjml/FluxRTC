//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <internal/util/sys/FluxWorkerThread.h>
#include <internal/util/sys/FluxLog.h>

#include <system_error>

namespace fluxrtc {

WorkerThread::~WorkerThread() {
    if (thread_.joinable()) {
        // Subclasses stop their loop (requestStop + waitUntilStopped) before destruction;
        // the OS thread may still be unwinding, so release it instead of blocking here.
        thread_.detach();
    }
}

int32_t WorkerThread::start() {
    if (thread_.joinable()) {
        thread_.detach();
    }
    try {
        thread_ = std::thread([this] { run(); });
    } catch (const std::system_error& e) {
        log::error("WorkerThread::start could not start thread: %s", e.what());
        return -1;
    }
    return 0;
}

void WorkerThread::join() {
    if (thread_.joinable() && thread_.get_id() != std::this_thread::get_id()) {
        thread_.join();
    }
}

} // namespace fluxrtc
