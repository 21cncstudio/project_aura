// SPDX-FileCopyrightText: 2026 Volodymyr Papush (21CNCStudio)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

namespace LvglFrameTimings {
enum class Stage : uint8_t { Other, Prepare, Draw, Flush, Switch, Vsync, Sync, Touch, Count };
constexpr size_t StageCount = static_cast<size_t>(Stage::Count);
struct Record {
    uint64_t start_us = 0;
    uint64_t total_us = 0;
    std::array<uint64_t, StageCount> us{};
    uint16_t renders = 0, flushes = 0;
    bool valid = false;
    uint64_t time(Stage s) const { return us[static_cast<size_t>(s)]; }
};
// Keep exceptional timing evidence without evicting the 64-entry recent log.
// This only gates informational profiling; lock/driver fault alerts are separate.
class ReportPolicy {
public:
    bool shouldReport(const Record &record) {
        if (record.valid && record.total_us < 500000) return false;
        if (reported_ && record.start_us - last_report_us_ < 60000000) return false;
        reported_ = true;
        last_report_us_ = record.start_us;
        return true;
    }
private:
    uint64_t last_report_us_ = 0;
    bool reported_ = false;
};

// One serialized writer. Exclusive elapsed time (including preemption), not CPU
// runtime. Nested driver/VSYNC time is excluded from Draw and Flush buckets.
// No heap, locks, log output or platform clock in this accounting helper.
class Recorder {
public:
    void begin(uint64_t now) {
        record_ = {}; record_.start_us = now;
        last_ = now; stage_ = Stage::Other; depth_ = 0;
        active_ = true; valid_ = true;
    }
    bool active() const { return active_; }
    void enter(Stage stage, uint64_t now) {
        if (!active_) return;
        charge(now);
        if (stage >= Stage::Count || depth_ == stack_.size()) { valid_ = false; return; }
        stack_[depth_++] = stage_; stage_ = stage;
        if (stage == Stage::Draw) ++record_.renders;
        if (stage == Stage::Flush) ++record_.flushes;
    }
    void leave(Stage expected, uint64_t now) {
        if (!active_) return;
        charge(now);
        if (depth_ == 0 || stage_ != expected) { valid_ = false; return; }
        stage_ = stack_[--depth_];
    }
    Record finish(uint64_t now) {
        if (!active_) return {};
        charge(now); active_ = false;
        record_.total_us = now >= record_.start_us ? now - record_.start_us : 0;
        record_.valid = valid_ && depth_ == 0;
        return record_;
    }
private:
    void charge(uint64_t now) {
        if (now < last_) valid_ = false;
        else record_.us[static_cast<size_t>(stage_)] += now - last_;
        last_ = now;
    }
    Record record_{};
    std::array<Stage, 8> stack_{};
    uint64_t last_ = 0;
    Stage stage_ = Stage::Other;
    size_t depth_ = 0;
    bool active_ = false, valid_ = false;
};
} // namespace LvglFrameTimings
