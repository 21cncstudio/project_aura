#pragma once
#include <Arduino.h>
#include "config/AppConfig.h"
class WebUiBridge {
public:
    struct WifiSaveUpdate { Config::WifiSettings settings{}; bool can_reuse = false; };
    struct ApplyResult {
        bool success = true;
        uint16_t status_code = 503;
        String error_message;
        bool wifi_settings_written = false;
    };
    bool fail = false;
    unsigned saves = 0;
    String last_ssid, last_pass;
    ApplyResult applyWifiSave(const WifiSaveUpdate &update) {
        ApplyResult result;
        result.success = !fail;
        if (result.success && (!update.can_reuse || last_ssid != update.settings.ssid ||
                               last_pass != update.settings.pass)) {
            ++saves;
            result.wifi_settings_written = true;
            last_ssid = update.settings.ssid;
            last_pass = update.settings.pass;
        }
        return result;
    }
};
