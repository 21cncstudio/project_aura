// SPDX-FileCopyrightText: 2025-2026 Volodymyr Papush (21CNCStudio)
// SPDX-License-Identifier: GPL-3.0-or-later
// GPL-3.0-or-later: https://www.gnu.org/licenses/gpl-3.0.html
// Want to use this code in a commercial product while keeping modifications proprietary?
// Purchase a Commercial License: see COMMERCIAL_LICENSE_SUMMARY.md

#pragma once

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "config/AppData.h"
#include "config/AppConfig.h"
#include "modules/DacAutoConfig.h"
#include "web/OtaUiLineagePolicy.h"

class WebUiBridge {
public:
    enum class DispatchMode : uint8_t {
        DirectCallback = 0,
        DeferredReply,
    };

    enum class FirmwareUpdateScreenMode : uint8_t {
        Hidden = 0,
        ConfirmPending,
        ConfirmAllowed,
        ConfirmDenied,
        Installing,
    };

    struct FirmwareUpdateScreenRequest {
        FirmwareUpdateScreenMode mode = FirmwareUpdateScreenMode::Hidden;
        uint32_t confirm_id = 0;
    };

    struct Snapshot {
        bool available = false;
        bool night_mode = false;
        bool night_mode_locked = false;
        bool backlight_on = false;
        bool backlight_transition_pending = false;
        bool backlight_target_on = false;
        bool ntp_enabled = true;
        bool ntp_active = false;
        bool ntp_syncing = false;
        bool ntp_error = false;
        bool units_c = true;
        bool time_format_24h = true;
        float temp_offset = 0.0f;
        float hum_offset = 0.0f;
        bool pressure_altitude_set = false;
        int16_t pressure_altitude_m = 0;
        uint32_t ntp_last_sync_ms = 0;
        String ntp_server;
        String display_name;
        bool mqtt_screen_open = false;
        bool theme_screen_open = false;
        bool theme_custom_screen_open = false;
        ThemeColors theme_preview_colors{};
    };

    struct SettingsUpdate {
        bool has_night_mode = false;
        bool night_mode = false;
        bool has_backlight = false;
        bool backlight_on = false;
        bool has_ntp_enabled = false;
        bool ntp_enabled = true;
        bool has_units_c = false;
        bool units_c = true;
        bool has_temp_offset = false;
        float temp_offset = 0.0f;
        bool has_hum_offset = false;
        float hum_offset = 0.0f;
        bool has_ntp_server = false;
        String ntp_server;
        bool has_display_name = false;
        String display_name;
        bool restart_requested = false;
    };

    struct ApplyResult {
        bool success = false;
        uint16_t status_code = 503;
        String error_message;
        bool restart_requested = false;
        bool wifi_settings_written = false;
        bool pending = false;
        Snapshot snapshot;
    };

    struct ThemeUpdate {
        ThemeColors colors{};
    };

    struct DacActionUpdate {
        enum class Type : uint8_t {
            SetMode = 0,
            SetManualStep,
            SetTimerSeconds,
            Start,
            Stop,
            StartAuto,
        };

        Type type = Type::Start;
        bool auto_mode = false;
        uint8_t manual_step = 1;
        uint32_t timer_seconds = 0;
    };

    struct DacAutoUpdate {
        DacAutoConfig config{};
        bool rearm = false;
    };

    struct WifiSaveUpdate {
        Config::WifiSettings settings{};
        bool can_reuse = false;
    };

    struct MqttSaveUpdate {
        String host;
        uint16_t port = 1883;
        String user;
        String pass;
        String base_topic;
        String device_name;
        String ca_cert_pem;
        bool discovery = true;
        bool anonymous = false;
        bool tls_enabled = false;
    };

    using SettingsApplyFn = ApplyResult (*)(const SettingsUpdate &update, void *ctx);
    using ThemeApplyFn = ApplyResult (*)(const ThemeUpdate &update, void *ctx);
    using DacActionApplyFn = ApplyResult (*)(const DacActionUpdate &update, void *ctx);
    using DacAutoApplyFn = ApplyResult (*)(const DacAutoUpdate &update, void *ctx);
    using WifiSaveApplyFn = ApplyResult (*)(const WifiSaveUpdate &update, void *ctx);
    using MqttSaveApplyFn = ApplyResult (*)(const MqttSaveUpdate &update, void *ctx);

    WebUiBridge();

    void bindSettingsApplier(void *ctx, SettingsApplyFn fn);
    void bindThemeApplier(void *ctx, ThemeApplyFn fn);
    void bindDacActionApplier(void *ctx, DacActionApplyFn fn);
    void bindDacAutoApplier(void *ctx, DacAutoApplyFn fn);
    void bindWifiSaveApplier(void *ctx, WifiSaveApplyFn fn);
    void bindMqttSaveApplier(void *ctx, MqttSaveApplyFn fn);
    void setDispatchMode(DispatchMode mode);
    void publishSnapshot(const Snapshot &snapshot);
    Snapshot snapshot() const;
    bool isAvailable() const;
    ApplyResult applySettings(const SettingsUpdate &update);
    ApplyResult applyTheme(const ThemeUpdate &update);
    ApplyResult applyDacAction(const DacActionUpdate &update);
    ApplyResult applyDacAuto(const DacAutoUpdate &update);
    ApplyResult applyWifiSave(const WifiSaveUpdate &update);
    ApplyResult applyMqttSave(const MqttSaveUpdate &update);
    bool consumePendingSettingsRequest(SettingsUpdate &update, uint32_t &request_id);
    void completePendingSettingsRequest(uint32_t request_id, const ApplyResult &result);
    bool consumePendingThemeRequest(ThemeUpdate &update, uint32_t &request_id);
    void completePendingThemeRequest(uint32_t request_id, const ApplyResult &result);
    bool consumePendingDacActionRequest(DacActionUpdate &update, uint32_t &request_id);
    void completePendingDacActionRequest(uint32_t request_id, const ApplyResult &result);
    bool consumePendingDacAutoRequest(DacAutoUpdate &update, uint32_t &request_id);
    void completePendingDacAutoRequest(uint32_t request_id, const ApplyResult &result);
    bool consumePendingWifiSaveRequest(WifiSaveUpdate &update, uint32_t &request_id);
    void completePendingWifiSaveRequest(uint32_t request_id, const ApplyResult &result);
    bool consumePendingMqttSaveRequest(MqttSaveUpdate &update, uint32_t &request_id);
    void completePendingMqttSaveRequest(uint32_t request_id, const ApplyResult &result);

    void requestFirmwareUpdateScreen(FirmwareUpdateScreenMode mode, uint32_t confirm_id);
    bool consumePendingFirmwareUpdateScreen(FirmwareUpdateScreenRequest &request);
    void setMqttScreenOpen(bool open);
    void setThemeScreenOpen(bool open, bool custom_open);

private:
    enum class DeferredRequestState : uint8_t {
        Idle = 0,
        Queued,
        InFlight,
        Completed,
    };

    void lock() const;
    void unlock() const;
    ApplyResult waitForDeferredReply(DeferredRequestState &state,
                                     uint32_t request_id,
                                     uint32_t &active_request_id,
                                     ApplyResult &stored_result,
                                     uint32_t &stored_result_id,
                                     SemaphoreHandle_t reply_semaphore,
                                     const char *timeout_message,
                                     const char *mismatch_message);
    void completeDeferredReply(DeferredRequestState &state,
                               uint32_t request_id,
                               const uint32_t &active_request_id,
                               ApplyResult &stored_result,
                               uint32_t &stored_result_id,
                               SemaphoreHandle_t reply_semaphore,
                               const ApplyResult &result);

    mutable StaticSemaphore_t mutex_buffer_{};
    mutable SemaphoreHandle_t mutex_ = nullptr;
    StaticSemaphore_t settings_reply_semaphore_buffer_{};
    SemaphoreHandle_t settings_reply_semaphore_ = nullptr;
    StaticSemaphore_t theme_reply_semaphore_buffer_{};
    SemaphoreHandle_t theme_reply_semaphore_ = nullptr;
    StaticSemaphore_t dac_action_reply_semaphore_buffer_{};
    SemaphoreHandle_t dac_action_reply_semaphore_ = nullptr;
    StaticSemaphore_t dac_auto_reply_semaphore_buffer_{};
    SemaphoreHandle_t dac_auto_reply_semaphore_ = nullptr;
    StaticSemaphore_t wifi_save_reply_semaphore_buffer_{};
    SemaphoreHandle_t wifi_save_reply_semaphore_ = nullptr;
    StaticSemaphore_t mqtt_save_reply_semaphore_buffer_{};
    SemaphoreHandle_t mqtt_save_reply_semaphore_ = nullptr;
    Snapshot snapshot_{};
    DispatchMode dispatch_mode_ = DispatchMode::DirectCallback;
    void *settings_ctx_ = nullptr;
    SettingsApplyFn settings_apply_fn_ = nullptr;
    void *theme_ctx_ = nullptr;
    ThemeApplyFn theme_apply_fn_ = nullptr;
    void *dac_action_ctx_ = nullptr;
    DacActionApplyFn dac_action_apply_fn_ = nullptr;
    void *dac_auto_ctx_ = nullptr;
    DacAutoApplyFn dac_auto_apply_fn_ = nullptr;
    void *wifi_save_ctx_ = nullptr;
    WifiSaveApplyFn wifi_save_apply_fn_ = nullptr;
    void *mqtt_save_ctx_ = nullptr;
    MqttSaveApplyFn mqtt_save_apply_fn_ = nullptr;
    SettingsUpdate pending_settings_update_{};
    uint32_t pending_settings_request_id_ = 0;
    DeferredRequestState pending_settings_state_ = DeferredRequestState::Idle;
    ApplyResult pending_settings_result_{};
    uint32_t pending_settings_result_id_ = 0;
    ThemeUpdate pending_theme_update_{};
    uint32_t pending_theme_request_id_ = 0;
    DeferredRequestState pending_theme_state_ = DeferredRequestState::Idle;
    ApplyResult pending_theme_result_{};
    uint32_t pending_theme_result_id_ = 0;
    DacActionUpdate pending_dac_action_update_{};
    uint32_t pending_dac_action_request_id_ = 0;
    DeferredRequestState pending_dac_action_state_ = DeferredRequestState::Idle;
    ApplyResult pending_dac_action_result_{};
    uint32_t pending_dac_action_result_id_ = 0;
    DacAutoUpdate pending_dac_auto_update_{};
    uint32_t pending_dac_auto_request_id_ = 0;
    DeferredRequestState pending_dac_auto_state_ = DeferredRequestState::Idle;
    ApplyResult pending_dac_auto_result_{};
    uint32_t pending_dac_auto_result_id_ = 0;
    WifiSaveUpdate pending_wifi_save_update_{};
    uint32_t pending_wifi_save_request_id_ = 0;
    DeferredRequestState pending_wifi_save_state_ = DeferredRequestState::Idle;
    ApplyResult pending_wifi_save_result_{};
    uint32_t pending_wifi_save_result_id_ = 0;
    MqttSaveUpdate pending_mqtt_save_update_{};
    uint32_t pending_mqtt_save_request_id_ = 0;
    DeferredRequestState pending_mqtt_save_state_ = DeferredRequestState::Idle;
    ApplyResult pending_mqtt_save_result_{};
    uint32_t pending_mqtt_save_result_id_ = 0;
    bool firmware_update_screen_pending_ = false;
    FirmwareUpdateScreenRequest firmware_update_screen_request_{};
    OtaUiLineagePolicy::ScreenLineage firmware_update_screen_lineage_{};
};
