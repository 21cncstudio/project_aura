// SPDX-FileCopyrightText: 2026 Volodymyr Papush (21CNCStudio)
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <cstdint>

namespace LvglLockDiagnostics {

enum class Purpose { Runtime, StartupLogo };

enum class Phase : uint8_t { Idle, Timer, Touch, Flush };
inline const char *phaseName(Phase phase) {
    switch (phase) {
        case Phase::Timer: return "timer";
        case Phase::Touch: return "touch";
        case Phase::Flush: return "flush";
        default: return "idle";
    }
}

// One writer: the serialized LVGL task, including its nested callbacks. Readers
// observe a current phase only; it is not proof of ownership over a whole wait.
class PhaseTracker {
public:
    class Scope {
    public:
        Scope(PhaseTracker &tracker, Phase phase)
            : tracker_(tracker), previous_(tracker.phase_.exchange(phase)) {}
        ~Scope() { tracker_.phase_.store(previous_); }
        Scope(const Scope &) = delete;
        Scope &operator=(const Scope &) = delete;
    private:
        PhaseTracker &tracker_;
        Phase previous_;
    };
    Phase snapshot() const { return phase_.load(); }
private:
    std::atomic<Phase> phase_{Phase::Idle};
};


struct Snapshot {
    uint32_t runtime_failures;
    uint32_t startup_logo_misses;
};

// Counts are retained for this boot. A startup retry must never clear or rebase
// failures from other callers, including runtime calls made during UI begin.
class Counters {
public:
    bool recordAttempt(Purpose purpose, bool acquired) {
        if (!acquired) {
            auto &counter = purpose == Purpose::StartupLogo
                ? startup_logo_misses_ : runtime_failures_;
            counter.fetch_add(1, std::memory_order_relaxed);
        }
        return acquired;
    }

    Snapshot snapshot() const {
        // These independent totals need not represent one atomic pair. The
        // counters carry no synchronization or mutex-ownership semantics.
        return {runtime_failures_.load(std::memory_order_relaxed),
                startup_logo_misses_.load(std::memory_order_relaxed)};
    }

private:
    std::atomic<uint32_t> runtime_failures_{0};
    std::atomic<uint32_t> startup_logo_misses_{0};
};

} // namespace LvglLockDiagnostics
