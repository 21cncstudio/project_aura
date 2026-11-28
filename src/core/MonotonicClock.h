// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <esp_timer.h>
#include <stdint.h>

namespace MonotonicClock {
inline int64_t millis64() {
    return esp_timer_get_time() / 1000;
}
} // namespace MonotonicClock
