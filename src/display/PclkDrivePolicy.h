// SPDX-FileCopyrightText: 2025-2026 Volodymyr Papush (21CNCStudio)
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

namespace PclkDrivePolicy {

// A negative setting leaves the panel driver's output drive alone.
inline constexpr int kBootDrive = AURA_HARDWARE_PROFILE_7 ? -1 : 0;

template <typename Apply>
void applyAtBoot(Apply apply) {
    if constexpr (kBootDrive >= 0) {
        apply(kBootDrive);
    }
}

} // namespace PclkDrivePolicy
