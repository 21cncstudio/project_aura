// SPDX-FileCopyrightText: 2025-2026 Volodymyr Papush (21CNCStudio)
// SPDX-License-Identifier: GPL-3.0-or-later
// GPL-3.0-or-later: https://www.gnu.org/licenses/gpl-3.0.html
// Want to use this code in a commercial product while keeping modifications proprietary?
// Purchase a Commercial License: see COMMERCIAL_LICENSE_SUMMARY.md

#pragma once

#include <stdint.h>

#ifdef UNIT_TEST
#include <mutex>
#else
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#endif

struct WebDeferredActionsDue {
    bool wifi_start_sta = false;
    bool mqtt_sync = false;
};

class WebDeferredActionsState {
public:
    WebDeferredActionsState();

    void reset();
    // Hold a scheduled reconnect while the UI owner persists replacement settings.
    bool beginWifiSave(uint64_t attempt, uint32_t now_ms, bool &can_reuse);
    uint64_t finishWifiSave(uint64_t attempt, bool applied, bool settings_written, uint32_t now_ms);
    bool confirmWifiSave(uint64_t receipt, uint32_t now_ms, uint32_t delay_ms);
    void cancelWifiSave();
    // Called after the HTTP response. The grace period starts only after
    // the network owner confirms scan completion, never after a stop request.
    void scheduleWifiStartSta(uint32_t delay_ms);
    void scheduleMqttSync(uint32_t now_ms, uint32_t delay_ms);
    // prepare_wifi runs on the network owner under this state lock; it must
    // not call back into WebDeferredActionsState. Null keeps Wi-Fi pending.
    WebDeferredActionsDue pollDue(uint32_t now_ms, bool (*prepare_wifi)() = nullptr);

private:
    struct State {
        uint64_t wifi_receipt = 0;
        uint32_t wifi_receipt_due_ms = 0;
        uint64_t wifi_save_attempt = 0;
        bool wifi_receipt_confirmed = false;
        bool wifi_start_sta = false;
        bool mqtt_sync = false;
        uint32_t wifi_start_sta_due_ms = 0;
        uint32_t wifi_grace_ms = 0;
        bool wifi_grace_started = false;
        uint32_t mqtt_sync_due_ms = 0;
    };

    static bool deadlineReached(uint32_t now_ms, uint32_t due_ms);
    void lock() const;
    void unlock() const;

#ifdef UNIT_TEST
    mutable std::mutex mutex_;
#else
    mutable StaticSemaphore_t mutex_buffer_{};
    mutable SemaphoreHandle_t mutex_ = nullptr;
#endif
    State state_{};
};
