// SPDX-FileCopyrightText: 2025-2026 Volodymyr Papush (21CNCStudio)
// SPDX-License-Identifier: GPL-3.0-or-later
// GPL-3.0-or-later: https://www.gnu.org/licenses/gpl-3.0.html
// Want to use this code in a commercial product while keeping modifications proprietary?
// Purchase a Commercial License: see COMMERCIAL_LICENSE_SUMMARY.md

#pragma once

#include "modules/TimeManager.h"

// The clock form owns a draft. Browsing must not change the process TZ,
// persist preferences, run I2C, or advance daily history to an intermediate day.
class UiTimeZoneDraft {
public:
    void begin(const TimeManager &manager) { selected_index_ = manager.getTimezoneIndex(); }

    int index(const TimeManager &manager) const {
        if (selected_index_ < 0 || selected_index_ >= static_cast<int>(TIME_ZONE_COUNT)) {
            return manager.getTimezoneIndex();
        }
        return selected_index_;
    }

    void adjust(const TimeManager &manager, int delta) {
        const int count = static_cast<int>(TIME_ZONE_COUNT);
        if (count == 0) return;
        selected_index_ = (index(manager) + delta % count + count) % count;
    }

    bool hasChanges(const TimeManager &manager) const {
        return index(manager) != manager.getTimezoneIndex();
    }

    const TimeZoneEntry &selection(const TimeManager &manager) const {
        return kTimeZones[index(manager)];
    }

    int utcOffsetMinutes(const TimeManager &manager) const {
        return manager.previewUtcOffsetMinutes(index(manager));
    }

    bool apply(TimeManager &manager) {
        if (!hasChanges(manager)) return false;
        manager.setTimezoneIndex(index(manager));
        begin(manager);
        return true;
    }

    bool save(TimeManager &manager, bool clock_edited, int year, int month, int day, int hour, int minute) {
        if (clock_edited) {
            return manager.setLocalTime(year, month, day, hour, minute, index(manager));
        }
        apply(manager);
        return true;
    }

private:
    int selected_index_ = -1;
};
