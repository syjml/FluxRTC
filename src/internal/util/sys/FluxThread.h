//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#ifndef INCLUDE_FLUXUTIL_SYS_FLUXTHREAD_H_
#define INCLUDE_FLUXUTIL_SYS_FLUXTHREAD_H_

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>

namespace fluxrtc::thread {

inline void sleepMicros(uint64_t us) {
    std::this_thread::sleep_for(std::chrono::microseconds(us));
}

inline void sleepMillis(uint64_t ms) {
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

inline void sleepSeconds(uint64_t s) {
    std::this_thread::sleep_for(std::chrono::seconds(s));
}

// Joins and deletes a heap-allocated std::thread pointer if present.
inline void joinAndDelete(std::thread*& t) noexcept {
    if (t != nullptr) {
        if (t->joinable()) {
            t->join();
        }
        delete t;
        t = nullptr;
    }
}

}  // namespace fluxrtc::thread

#endif /* INCLUDE_FLUXUTIL_SYS_FLUXTHREAD_H_ */
