// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace UiPmCardPresentation {
enum class State { Value, Warmup, Missing };

inline State resolve(bool valid, bool warming_up) {
    if (warming_up) {
        return State::Warmup;
    }
    return valid ? State::Value : State::Missing;
}
}
