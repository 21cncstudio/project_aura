// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace UiTempCardPresentation {
enum class State { Value, Warmup, Missing };

inline State resolve(bool valid, bool warming_up) {
    if (valid) {
        return State::Value;
    }
    return warming_up ? State::Warmup : State::Missing;
}
}
