// SPDX-FileCopyrightText: 2025-2026 Volodymyr Papush (21CNCStudio)
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <stdint.h>

namespace BacklightScheduleGrace {

class Window {
public:
    void arm(int64_t now_ms, uint32_t duration_ms) {
        started_ms_ = now_ms;
        duration_ms_ = duration_ms;
    }

    bool active(int64_t now_ms) const {
        // The caller may have read the clock just before the window was armed.
        // After the start, unsigned subtraction also handles the full int64_t range.
        return duration_ms_ != 0 &&
               (now_ms < started_ms_ ||
                static_cast<uint64_t>(now_ms) - static_cast<uint64_t>(started_ms_) < duration_ms_);
    }

private:
    int64_t started_ms_ = 0;
    uint32_t duration_ms_ = 0;
};

} // namespace BacklightScheduleGrace
