#pragma once
#include <Arduino.h>
#include <ctype.h>
#include "AuraI2c.h"
#include <string.h>
#include <time.h>

// Optional local secrets (ignored by git). See include/secrets.h.example.
#if defined(__has_include)
#if __has_include("secrets.h")
#include "secrets.h"
#else
namespace Secrets {
    constexpr const char *WIFI_SSID = "";
    constexpr const char *WIFI_PASS = "";
    constexpr bool WIFI_ENABLED = false;
    constexpr const char *MQTT_HOST = "mqtt.local";
    constexpr uint16_t MQTT_PORT = 1883;
    constexpr const char *MQTT_USER = "";
    constexpr const char *MQTT_PASS = "";
    constexpr const char *MQTT_BASE = "project_aura";
    constexpr const char *MQTT_NAME = "Project Aura";
    constexpr bool MQTT_USER_ENABLED = false;
    constexpr bool MQTT_DISCOVERY = true;
    constexpr bool MQTT_ANONYMOUS = false;
} // namespace Secrets
#endif
#else
namespace Secrets {
    constexpr const char *WIFI_SSID = "";
    constexpr const char *WIFI_PASS = "";
    constexpr bool WIFI_ENABLED = false;
    constexpr const char *MQTT_HOST = "mqtt.local";
    constexpr uint16_t MQTT_PORT = 1883;
    constexpr const char *MQTT_USER = "";
    constexpr const char *MQTT_PASS = "";
    constexpr const char *MQTT_BASE = "project_aura";
    constexpr const char *MQTT_NAME = "Project Aura";
    constexpr bool MQTT_USER_ENABLED = false;
    constexpr bool MQTT_DISCOVERY = true;
    constexpr bool MQTT_ANONYMOUS = false;
} // namespace Secrets
#endif

namespace Config {
    constexpr uint8_t I2C_SDA_PIN = 8;
    constexpr uint8_t I2C_SCL_PIN = 9;
    constexpr i2c_port_t I2C_PORT = I2C_NUM_0;
    constexpr uint32_t I2C_FREQ_HZ = 100000;
    constexpr uint32_t I2C_TIMEOUT_MS = 50;

    // The Waveshare panel keeps its vendor I2C0 wiring on both hardware
    // profiles. The 7-inch Aura profile moves only the external sensor chain
    // to I2C1: SDA is H3 EX_RXD/GPIO44 and SCL is J8 Sensor AD/GPIO6. Keep
    // GPIO43 disconnected: the old H3 EX_TXD SCL route failed under the
    // combined sensor load. R107 (499 ohms) is the leading electrical
    // explanation, but it was not isolated from the rest of that route.
#ifndef AURA_HARDWARE_PROFILE_7
#define AURA_HARDWARE_PROFILE_7 0
#endif
#if AURA_HARDWARE_PROFILE_7 != 0 && AURA_HARDWARE_PROFILE_7 != 1
#error "AURA_HARDWARE_PROFILE_7 must be 0 or 1"
#endif
    constexpr bool SCREEN_FLIP_180_DEFAULT = AURA_HARDWARE_PROFILE_7 != 0;

    constexpr bool resolveScreenFlip180(bool persisted_value_present,
                                        bool persisted_value) {
        return persisted_value_present ? persisted_value
                                       : SCREEN_FLIP_180_DEFAULT;
    }
#if AURA_HARDWARE_PROFILE_7
    constexpr bool SENSOR_I2C_SEPARATE = true;
    constexpr i2c_port_t SENSOR_I2C_PORT = I2C_NUM_1;
    constexpr uint8_t SENSOR_I2C_SDA_PIN = 44;
    constexpr uint8_t SENSOR_I2C_SCL_PIN = 6;
    constexpr bool SENSOR_I2C_INTERNAL_PULLUPS = false;
#else
    constexpr bool SENSOR_I2C_SEPARATE = false;
    constexpr i2c_port_t SENSOR_I2C_PORT = I2C_PORT;
    constexpr uint8_t SENSOR_I2C_SDA_PIN = I2C_SDA_PIN;
    constexpr uint8_t SENSOR_I2C_SCL_PIN = I2C_SCL_PIN;
    constexpr bool SENSOR_I2C_INTERNAL_PULLUPS = true;
#endif
    constexpr uint32_t SENSOR_I2C_FREQ_HZ = 100000;
    constexpr uint32_t SENSOR_I2C_TIMEOUT_MS = I2C_TIMEOUT_MS;
    static_assert(I2C_PORT == I2C_NUM_0,
                  "Panel I2C must remain on the vendor I2C0 host");
    static_assert(I2C_SDA_PIN == 8 && I2C_SCL_PIN == 9,
                  "Panel I2C must remain on GPIO8/GPIO9");
#if AURA_HARDWARE_PROFILE_7
    static_assert(SENSOR_I2C_PORT == I2C_NUM_1,
                  "The 7-inch sensor bus must use I2C1");
    static_assert(SENSOR_I2C_SDA_PIN == 44 && SENSOR_I2C_SCL_PIN == 6,
                  "The 7-inch sensor bus must use GPIO44/GPIO6");
    static_assert(SENSOR_I2C_SDA_PIN != I2C_SDA_PIN &&
                      SENSOR_I2C_SDA_PIN != I2C_SCL_PIN &&
                      SENSOR_I2C_SCL_PIN != I2C_SDA_PIN &&
                      SENSOR_I2C_SCL_PIN != I2C_SCL_PIN,
                  "Panel and sensor buses must not share pins");
    static_assert(!SENSOR_I2C_INTERNAL_PULLUPS,
                  "The 7-inch sensor chain provides its own pull-ups");
#endif
    static_assert(SENSOR_I2C_FREQ_HZ == 100000,
                  "Validated sensor I2C frequency is 100 kHz");

    // Keep production startup on the vendor-owned panel path. Earlier COM7
    // experiments added an extra CH422G host/write sequence and GPIO clock
    // recovery before Board::begin(); neither action stabilized the physical
    // fault, and both can change panel power/reset state before vendor init.
    // The implementations remain available for controlled diagnostic work.
    constexpr bool PANEL_CH422G_STARTUP_PREFLIGHT_ENABLED = false;
    constexpr bool PANEL_PREINIT_BUS_RECOVERY_ENABLED = false;

    // Touch-offline and startup failures remain health and diagnostic signals,
    // but do not authorize CH422G hard recovery, shared-bus shutdown, or
    // restart through these paths. Raw GPIO samples taken while normal panel
    // owners are active are not proof of a stuck bus: they can land inside a
    // valid I2C transaction. Keep them unqualified until a future monitor can
    // close owner admission, drain the fault domain, and sample a quiet window.
    // The guarded UI display-sync/stall policy is separate and remains
    // unchanged pending a dedicated product decision.
    constexpr bool PANEL_RUNTIME_GT911_HARD_RECOVERY_ENABLED = false;
    constexpr bool PANEL_RUNTIME_TOUCH_AUTO_RESTART_ENABLED = false;
    constexpr bool PANEL_RUNTIME_STUCK_LINE_CONFIRMATION_QUALIFIED = false;
    constexpr bool PANEL_RUNTIME_STUCK_BUS_AUTO_RECOVERY_ENABLED = false;
    constexpr bool PANEL_STARTUP_AUTO_RESTART_ENABLED = false;
    static_assert(!PANEL_RUNTIME_STUCK_BUS_AUTO_RECOVERY_ENABLED ||
                      PANEL_RUNTIME_STUCK_LINE_CONFIRMATION_QUALIFIED,
                  "Stuck-bus recovery requires owner-qualified line confirmation");
    constexpr uint8_t LOG_LEVEL = 3; // 0=error, 1=warn, 2=info, 3=debug
    constexpr bool LOG_SERIAL_OUTPUT = true;
    constexpr bool LOG_SERIAL_SENSORS_OUTPUT = false;
#ifndef AURA_PERIODIC_MEMORY_MONITOR_ENABLED
// Full heap walks are opt-in. Production records the boot snapshot only.
#define AURA_PERIODIC_MEMORY_MONITOR_ENABLED 0
#endif
#if AURA_PERIODIC_MEMORY_MONITOR_ENABLED != 0 && \
    AURA_PERIODIC_MEMORY_MONITOR_ENABLED != 1
#error "AURA_PERIODIC_MEMORY_MONITOR_ENABLED must be 0 or 1"
#endif
    constexpr uint32_t MEM_LOG_INTERVAL_MS =
        AURA_PERIODIC_MEMORY_MONITOR_ENABLED ? 15UL * 60UL * 1000UL : 0UL;
    constexpr uint32_t SAFE_BOOT_STABLE_MS = 60UL * 1000UL;
    constexpr uint8_t SAFE_BOOT_MAX_REBOOTS = 5;
    constexpr uint32_t LAST_GOOD_COMMIT_DELAY_MS = 3UL * 60UL * 1000UL;
    constexpr uint32_t LAST_GOOD_HEALTH_SAMPLE_MAX_GAP_MS = 5UL * 1000UL;
    constexpr uint32_t LAST_GOOD_RETRY_INITIAL_DELAY_MS = 5UL * 1000UL;
    constexpr uint32_t LAST_GOOD_RETRY_MAX_DELAY_MS = 5UL * 60UL * 1000UL;

    enum class Language : uint8_t {
        EN = 0,
        DE = 1,
        ES = 2,
        FR = 3,
        IT = 4,
        PT = 5,
        NL = 6,
        ZH = 7,
        JA = 8,
        PL = 9,
        FI = 10,
        COUNT
    };

    inline Language clampLanguage(int value) {
        if (value < 0 || value >= static_cast<int>(Language::COUNT)) {
            return Language::EN;
        }
        return static_cast<Language>(value);
    }

    enum class DateFormat : uint8_t {
        MDY = 0,  // MM/DD/YYYY
        DMY = 1,  // DD.MM.YYYY
        ISO = 2,  // YYYY-MM-DD
        COUNT
    };

    inline DateFormat clampDateFormat(int value) {
        if (value < 0 || value >= static_cast<int>(DateFormat::COUNT)) {
            return DateFormat::DMY;
        }
        return static_cast<DateFormat>(value);
    }

    inline DateFormat defaultDateFormat(Language language, bool units_c) {
        if (language == Language::JA) {
            return DateFormat::ISO;
        }
        return units_c ? DateFormat::DMY : DateFormat::MDY;
    }

    enum class RtcMode : uint8_t {
        Auto = 0,
        Pcf8523 = 1,
        Ds3231 = 2,
    };

    inline RtcMode clampRtcMode(int value) {
        switch (value) {
            case static_cast<int>(RtcMode::Pcf8523):
                return RtcMode::Pcf8523;
            case static_cast<int>(RtcMode::Ds3231):
                return RtcMode::Ds3231;
            default:
                return RtcMode::Auto;
        }
    }

    enum class WifiAuthMode : uint8_t {
        Personal = 0,
        Enterprise = 1,
    };

    enum class WifiEapMethod : uint8_t {
        Peap = 0,
        Ttls = 1,
        Tls = 2,
    };

    enum class WifiTtlsPhase2 : uint8_t {
        Mschapv2 = 0,
        Pap = 1,
        Chap = 2,
        Mschap = 3,
        Eap = 4,
    };

    inline const char *wifiAuthModeToString(WifiAuthMode mode) {
        return mode == WifiAuthMode::Enterprise ? "enterprise" : "personal";
    }

    inline bool configStringEqualsIgnoreCase(const String &value, const char *expected) {
        const char *lhs = value.c_str();
        const char *rhs = expected;
        if (!lhs || !rhs) {
            return false;
        }
        while (*lhs != '\0' && *rhs != '\0') {
            const unsigned char lhs_ch = static_cast<unsigned char>(*lhs);
            const unsigned char rhs_ch = static_cast<unsigned char>(*rhs);
            if (tolower(lhs_ch) != tolower(rhs_ch)) {
                return false;
            }
            ++lhs;
            ++rhs;
        }
        return *lhs == '\0' && *rhs == '\0';
    }

    inline WifiAuthMode parseWifiAuthMode(const String &value) {
        return configStringEqualsIgnoreCase(value, "enterprise") ? WifiAuthMode::Enterprise
                                                                 : WifiAuthMode::Personal;
    }

    inline const char *wifiEapMethodToString(WifiEapMethod method) {
        switch (method) {
            case WifiEapMethod::Ttls:
                return "ttls";
            case WifiEapMethod::Tls:
                return "tls";
            case WifiEapMethod::Peap:
            default:
                return "peap";
        }
    }

    inline WifiEapMethod parseWifiEapMethod(const String &value) {
        if (configStringEqualsIgnoreCase(value, "ttls")) {
            return WifiEapMethod::Ttls;
        }
        if (configStringEqualsIgnoreCase(value, "tls")) {
            return WifiEapMethod::Tls;
        }
        return WifiEapMethod::Peap;
    }

    inline const char *wifiTtlsPhase2ToString(WifiTtlsPhase2 phase2) {
        switch (phase2) {
            case WifiTtlsPhase2::Pap:
                return "pap";
            case WifiTtlsPhase2::Chap:
                return "chap";
            case WifiTtlsPhase2::Mschap:
                return "mschap";
            case WifiTtlsPhase2::Eap:
                return "eap";
            case WifiTtlsPhase2::Mschapv2:
            default:
                return "mschapv2";
        }
    }

    inline WifiTtlsPhase2 parseWifiTtlsPhase2(const String &value) {
        if (configStringEqualsIgnoreCase(value, "pap")) {
            return WifiTtlsPhase2::Pap;
        }
        if (configStringEqualsIgnoreCase(value, "chap")) {
            return WifiTtlsPhase2::Chap;
        }
        if (configStringEqualsIgnoreCase(value, "mschap")) {
            return WifiTtlsPhase2::Mschap;
        }
        if (configStringEqualsIgnoreCase(value, "eap")) {
            return WifiTtlsPhase2::Eap;
        }
        return WifiTtlsPhase2::Mschapv2;
    }

    struct WifiSettings {
        String ssid = Secrets::WIFI_SSID;
        String pass = Secrets::WIFI_PASS;
        bool enabled = Secrets::WIFI_ENABLED;
        WifiAuthMode auth_mode = WifiAuthMode::Personal;
        WifiEapMethod eap_method = WifiEapMethod::Peap;
        WifiTtlsPhase2 ttls_phase2 = WifiTtlsPhase2::Mschapv2;
        String identity = "";
        String username = "";
        String enterprise_password = "";
        String ca_cert_pem = "";
        String client_cert_pem = "";
        String client_key_pem = "";
    };

    constexpr uint8_t SEN66_ADDR = 0x6B;
    constexpr uint16_t SEN66_CMD_START = 0x0021;
    constexpr uint16_t SEN66_CMD_STOP = 0x0104;
    constexpr uint16_t SEN66_CMD_DATA_READY = 0x0202;
    constexpr uint16_t SEN66_CMD_READ_VALUES = 0x0300;
    constexpr uint16_t SEN66_CMD_READ_NUM_CONC = 0x0316;
    constexpr uint16_t SEN66_CMD_READ_STATUS = 0xD206;
    constexpr uint16_t SEN66_CMD_FRC = 0x6707;
    constexpr uint16_t SEN66_CMD_ASC = 0x6711;
    constexpr uint16_t SEN66_CMD_AMBIENT_PRESSURE = 0x6720;
    constexpr uint16_t SEN66_CMD_VOC_STATE = 0x6181;
    constexpr uint16_t SEN66_CMD_TEMP_OFFSET = 0x60B2;
    constexpr uint16_t SEN66_CMD_DEVICE_RESET = 0xD304;
    constexpr uint8_t GT911_ADDR_PRIMARY = 0x5D;
    constexpr uint8_t GT911_ADDR_ALT = 0x14;
    constexpr uint16_t GT911_REG_PRODUCT_ID = 0x8140;
    constexpr uint8_t SFA3X_ADDR = 0x5D;
    constexpr uint16_t SFA3X_CMD_START = 0x0006;
    constexpr uint16_t SFA3X_CMD_STOP = 0x0104;
    constexpr uint16_t SFA3X_CMD_READ_VALUES = 0x0327;
    constexpr uint16_t SFA30_CMD_GET_DEVICE_MARKING = 0xD060;
    constexpr uint16_t SFA40_CMD_START = 0x00AC;
    constexpr uint16_t SFA40_CMD_STOP = 0x50D2;
    constexpr uint16_t SFA40_CMD_READ_VALUES = 0xC0EB;
    constexpr uint16_t SFA40_CMD_ID = 0x02CE;
    constexpr uint16_t SFA40_B4_CMD_READ_VALUES = 0xE06D;
    constexpr uint16_t SFA40_B4_CMD_ID = 0x0559;
    constexpr uint16_t SFA40_CMD_START_SELFTEST = 0x060A;
    constexpr uint16_t SFA40_CMD_READ_SELFTEST = 0xC0EB;
    constexpr uint16_t SFA40_SELFTEST_RUNNING_RAW = 0xFFFF;
    constexpr uint8_t DFR_GAS_CMD_CHANGE_MODE = 0x78;
    constexpr uint8_t DFR_GAS_CMD_READ_GAS = 0x86;
    constexpr uint8_t DFR_GAS_MODE_PASSIVE = 0x04;
    constexpr uint8_t DFR_GAS_TYPE_NH3 = 0x02;
    constexpr uint8_t DFR_GAS_TYPE_H2S = 0x03;
    constexpr uint8_t DFR_GAS_TYPE_CO = 0x04;
    constexpr uint8_t DFR_GAS_TYPE_O2 = 0x05;
    constexpr uint8_t DFR_GAS_TYPE_O3 = 0x2A;
    constexpr uint8_t DFR_GAS_TYPE_SO2 = 0x2B;
    constexpr uint8_t DFR_GAS_TYPE_NO2 = 0x2C;
    constexpr uint8_t SEN0466_ADDR = 0x74;
    constexpr uint8_t SEN0466_GAS_TYPE_CO = DFR_GAS_TYPE_CO;
    constexpr uint8_t DFR_OPTIONAL_GAS_ADDR = 0x75;
    constexpr uint8_t SEN0465_GAS_TYPE_O2 = DFR_GAS_TYPE_O2;
    constexpr uint8_t SEN0469_ADDR = DFR_OPTIONAL_GAS_ADDR;
    constexpr uint8_t SEN0467_GAS_TYPE_H2S = DFR_GAS_TYPE_H2S;
    constexpr uint8_t SEN0469_GAS_TYPE_NH3 = DFR_GAS_TYPE_NH3;
    constexpr uint8_t SEN0472_GAS_TYPE_O3 = DFR_GAS_TYPE_O3;
    constexpr uint8_t SEN0470_GAS_TYPE_SO2 = DFR_GAS_TYPE_SO2;
    constexpr uint8_t SEN0471_GAS_TYPE_NO2 = DFR_GAS_TYPE_NO2;
    constexpr uint8_t PCF8523_ADDR = 0x68;
    constexpr uint8_t PCF8523_REG_CONTROL_1 = 0x00;
    constexpr uint8_t PCF8523_REG_CONTROL_2 = 0x01;
    constexpr uint8_t PCF8523_REG_CONTROL_3 = 0x02;
    constexpr uint8_t PCF8523_REG_SECONDS = 0x03;
    constexpr uint8_t PCF8523_REG_OFFSET = 0x0E;
    constexpr uint8_t PCF8523_REG_TMR_CLKOUT_CTRL = 0x0F;
    constexpr uint8_t PCF8523_REG_TMR_A_FREQ_CTRL = 0x10;
    constexpr uint8_t PCF8523_REG_TMR_A_REG = 0x11;
    constexpr uint8_t PCF8523_REG_TMR_B_FREQ_CTRL = 0x12;
    constexpr uint8_t PCF8523_REG_TMR_B_REG = 0x13;
    constexpr uint8_t PCF8523_TMR_FREQ_RESET = 0x07;
    constexpr uint8_t DS3231_ADDR = 0x68;
    constexpr uint8_t DS3231_REG_SECONDS = 0x00;
    constexpr uint8_t DS3231_REG_CONTROL = 0x0E;
    constexpr uint8_t DS3231_REG_STATUS = 0x0F;
    constexpr uint8_t DS3231_REG_AGING = 0x10;
    constexpr uint8_t DS3231_REG_TEMP_MSB = 0x11;
    constexpr uint8_t DS3231_REG_TEMP_LSB = 0x12;
    constexpr uint8_t DS3231_STATUS_OSF = 0x80;
    constexpr uint8_t DS3231_STATUS_RESERVED_MASK = 0x70;
    constexpr uint8_t DS3231_TEMP_LSB_UNUSED_MASK = 0x3F;
    constexpr uint8_t DPS310_ADDR_PRIMARY = 0x77;
    constexpr uint8_t DPS310_ADDR_ALT = 0x76;
    constexpr uint8_t DPS310_PRSB2 = 0x00;
    constexpr uint8_t DPS310_TMPB2 = 0x03;
    constexpr uint8_t DPS310_PRSCFG = 0x06;
    constexpr uint8_t DPS310_TMPCFG = 0x07;
    constexpr uint8_t DPS310_MEASCFG = 0x08;
    constexpr uint8_t DPS310_CFGREG = 0x09;
    constexpr uint8_t DPS310_RESET = 0x0C;
    constexpr uint8_t DPS310_PRODREVID = 0x0D;
    constexpr uint8_t DPS310_TMPCOEFSRCE = 0x28;
    constexpr uint8_t DPS310_MODE_CONT_PRESTEMP = 0x07;
    constexpr uint8_t BMP3XX_ADDR_PRIMARY = 0x77;
    constexpr uint8_t BMP3XX_ADDR_ALT = 0x76;
    constexpr uint8_t BMP3XX_REG_CHIP_ID = 0x00;
    constexpr uint8_t BMP3XX_REG_ERR = 0x02;
    constexpr uint8_t BMP3XX_REG_STATUS = 0x03;
    constexpr uint8_t BMP3XX_REG_DATA = 0x04;
    constexpr uint8_t BMP3XX_REG_PWR_CTRL = 0x1B;
    constexpr uint8_t BMP3XX_REG_OSR = 0x1C;
    constexpr uint8_t BMP3XX_REG_ODR = 0x1D;
    constexpr uint8_t BMP3XX_REG_CONFIG = 0x1F;
    constexpr uint8_t BMP3XX_REG_CALIB_DATA = 0x31;
    constexpr uint8_t BMP3XX_REG_CMD = 0x7E;
    constexpr uint8_t BMP3XX_CHIP_ID_BMP388 = 0x50;
    constexpr uint8_t BMP3XX_CHIP_ID_BMP390 = 0x60;
    constexpr uint8_t BMP3XX_STATUS_CMD_RDY = 0x10;
    constexpr uint8_t BMP3XX_STATUS_DRDY_PRESS = 0x20;
    constexpr uint8_t BMP3XX_STATUS_DRDY_TEMP = 0x40;
    constexpr uint8_t BMP3XX_ERR_FATAL = 0x01;
    constexpr uint8_t BMP3XX_ERR_CMD = 0x02;
    constexpr uint8_t BMP3XX_ERR_CONF = 0x04;
    constexpr uint8_t BMP3XX_CMD_SOFT_RESET = 0xB6;
    constexpr uint8_t BMP3XX_MODE_NORMAL = 0x03;
    constexpr uint8_t BMP3XX_PRESS_EN = 0x01;
    constexpr uint8_t BMP3XX_TEMP_EN = 0x02;
    constexpr uint8_t BMP3XX_PRESS_OS_4X = 0x02;
    constexpr uint8_t BMP3XX_TEMP_OS_2X = 0x01;
    constexpr uint8_t BMP3XX_ODR_0P78_HZ = 0x08;
    constexpr uint8_t BMP3XX_IIR_BYPASS = 0x00;
    constexpr size_t BMP3XX_CALIB_DATA_LEN = 21;
    constexpr uint8_t BMP580_ADDR_PRIMARY = 0x46;
    constexpr uint8_t BMP580_ADDR_ALT = 0x47;
    constexpr uint8_t BMP580_REG_CHIP_ID = 0x01;
    constexpr uint8_t BMP580_REG_STATUS = 0x28;
    constexpr uint8_t BMP580_REG_DSP_IIR = 0x31;
    constexpr uint8_t BMP580_REG_TEMP_XLSB = 0x1D;
    constexpr uint8_t BMP580_REG_PRESS_XLSB = 0x20;
    constexpr uint8_t BMP580_REG_OSR_CONFIG = 0x36;
    constexpr uint8_t BMP580_REG_ODR_CONFIG = 0x37;
    constexpr uint8_t BMP580_REG_CMD = 0x7E;
    constexpr uint8_t BMP580_CHIP_ID_PRIMARY = 0x50;
    constexpr uint8_t BMP580_CHIP_ID_SECONDARY = 0x51;
    constexpr uint8_t BMP580_SOFT_RESET_CMD = 0xB6;
    constexpr uint8_t BMP580_STATUS_NVM_RDY = 0x02;
    constexpr uint8_t BMP580_ODR_1_HZ = 0x1C;
    constexpr uint8_t BMP580_OSR_4X = 0x02;
    constexpr uint8_t BMP580_IIR_BYPASS = 0x00;
    constexpr uint8_t BMP580_POWERMODE_CONTINUOUS = 0x03;
    constexpr bool DAC_FEATURE_ENABLED = true;
    constexpr uint8_t DAC_I2C_ADDR_DEFAULT = 0x58;
    constexpr uint8_t DAC_REG_OUTPUT_RANGE = 0x01;
    constexpr uint8_t DAC_REG_CHANNEL_0 = 0x02;
    constexpr uint8_t DAC_REG_CHANNEL_1 = 0x04;
    constexpr uint8_t DAC_RANGE_5V = 0x00;
    constexpr uint8_t DAC_RANGE_10V = 0x11;
    constexpr uint8_t DAC_CHANNEL_VOUT0 = 0;
    constexpr uint8_t DAC_CHANNEL_VOUT1 = 1;
    constexpr uint16_t DAC_VOUT_MIN_MV = 0;
    constexpr uint16_t DAC_VOUT_FULL_SCALE_MV = 10000;
    constexpr uint16_t DAC_SAFE_DEFAULT_MV = 0;
    constexpr uint16_t DAC_SAFE_ERROR_MV = 0;
    constexpr uint32_t DAC_AUTO_BOOT_RESUME_DELAY_MS = 15000UL;
    constexpr uint32_t DAC_TIMER_NONE_S = 0U;
    constexpr uint32_t DAC_TIMER_PRESETS_S[] = {600U, 1800U, 3600U, 7200U, 14400U, 28800U};
    constexpr size_t DAC_TIMER_PRESETS_COUNT =
        sizeof(DAC_TIMER_PRESETS_S) / sizeof(DAC_TIMER_PRESETS_S[0]);
    inline bool isDacTimerPresetSeconds(uint32_t seconds) {
        if (seconds == DAC_TIMER_NONE_S) {
            return true;
        }
        for (size_t i = 0; i < DAC_TIMER_PRESETS_COUNT; ++i) {
            if (DAC_TIMER_PRESETS_S[i] == seconds) {
                return true;
            }
        }
        return false;
    }

    constexpr uint32_t SEN66_START_DELAY_MS = 50;
    constexpr uint32_t SEN66_FIRST_POLL_DELAY_MS = 1150; // First sample is ready about 1.1 s after Start.
    constexpr uint32_t SEN66_STOP_DELAY_MS = 1400;
    constexpr uint32_t SEN66_CMD_DELAY_MS = 20;
    constexpr uint32_t SEN66_ASC_SETTLE_DELAY_MS = 120;
    constexpr uint32_t SEN66_ASC_RETRY_DELAY_MS = 100;
    constexpr uint8_t SEN66_ASC_WRITE_ATTEMPTS = 2;
    constexpr uint8_t SEN66_ASC_VERIFY_ATTEMPTS = 6;
    constexpr uint32_t SEN66_FRC_DELAY_MS = 500;
    constexpr uint32_t SEN66_DEVICE_RESET_DELAY_MS = 1200;
    constexpr uint32_t SEN66_START_RETRY_MS = 2000;
    constexpr uint32_t SEN66_STARTUP_GRACE_MS = 5000;
    constexpr uint8_t SEN66_MAX_START_ATTEMPTS = 3;
    constexpr uint32_t SEN66_POLL_MS = 1000;
    constexpr uint32_t SEN66_STALE_MS = 6000;
    constexpr uint32_t SEN66_STATUS_MS = 5000;
    constexpr uint32_t SEN66_CO2_INVALID_MS = 15000;
    constexpr uint16_t SEN66_FRC_REF_PPM = 420;
    constexpr uint32_t SEN66_PRESSURE_UPDATE_MS = 60000;
    constexpr uint16_t SEN66_PRESSURE_MIN_HPA = 700;
    constexpr uint16_t SEN66_PRESSURE_MAX_HPA = 1200;
    constexpr uint32_t SEN66_VOC_STATE_SAVE_MS = 60UL * 60UL * 1000UL;
    constexpr size_t SEN66_VOC_STATE_LEN = 8;
    constexpr uint32_t SEN66_GAS_WARMUP_MS = 300UL * 1000UL;
    // After every measurement start on a module that is already warm, the SEN6x
    // reports temperature about 3 C high and humidity about 10 %RH low until its
    // compensation engine has recognised the warm start (Sensirion, "SEN6x -
    // Temperature Acceleration and Compensation Instructions", section 2.4.2).
    // Bench logs sampled about once a minute: the 7-inch board was within
    // 0.3 C and 1 %RH of its later level 81.3 s after estimated START.
    // The 4.3-inch board was still 3.2 %RH low at 63.3 s and within those
    // limits at 124.3 s. The 7-inch temperature rose another 0.18 C over
    // the next ten minutes.
    constexpr uint32_t SEN6X_CLIMATE_SETTLE_MS = 120UL * 1000UL;
    // The display can wait up to three 1 s polls for the first valid temperature.
    constexpr uint32_t SEN6X_CLIMATE_WARMUP_GRACE_MS = 3000;
    // SEN6x datasheet, table 2: particle start-up time, "until a stable
    // measurement is obtained". The first samples can also be a valid-looking 0.
    constexpr uint32_t SEN6X_PM_STARTUP_MS = 30UL * 1000UL;
    constexpr uint32_t SEN6X_PM_WARMUP_GRACE_MS = SEN6X_CLIMATE_WARMUP_GRACE_MS;
    constexpr float SEN66_TEMP_OFFSET_SLOPE = 0.0f;
    constexpr uint16_t SEN66_TEMP_OFFSET_TIME_S = 0;
    constexpr uint16_t SEN66_TEMP_OFFSET_SLOT = 0;
    constexpr uint32_t SFA3X_START_DELAY_MS = 1;
    constexpr uint32_t SFA3X_STOP_DELAY_MS = 50;
    constexpr uint32_t SFA3X_READ_DELAY_MS = 5;
    constexpr uint32_t SFA30_START_SETTLE_MS = 200;
    constexpr uint32_t SFA40_START_SETTLE_MS = 200;
    // Match Sensirion SFA4x 1.0.0 in every STOP path; SFA30 has its own timing.
    constexpr uint32_t SFA40_PROTOCOL_STOP_DELAY_MS = 700;
    constexpr uint32_t SFA40_COMMAND_READ_DELAY_MS = 1;
    constexpr uint32_t SFA3X_POLL_MS = 1000;
    constexpr uint32_t SFA30_POWERUP_SUPPRESS_MS = 10000;
    constexpr uint32_t SFA40_POLL_MS = 1000;
    constexpr uint32_t SFA3X_STALE_MS = 10000;
    constexpr uint32_t SFA40_FIRST_READ_DELAY_MS = 1000;
    constexpr uint32_t DFR_GAS_CMD_DELAY_MS = 20;
    constexpr uint32_t DFR_GAS_POLL_MS = 3000;
    constexpr uint32_t DFR_GAS_STALE_MS = 18000;
    constexpr uint32_t DFR_GAS_RETRY_MS = 5000;
    constexpr uint32_t DFR_GAS_ABSENT_RETRY_MS = 5UL * 60UL * 1000UL;
    constexpr uint8_t DFR_GAS_MAX_ABSENT_RETRIES = 3;
    constexpr uint8_t DFR_GAS_MAX_START_ATTEMPTS = 3;
    constexpr uint32_t DFR_GAS_I2C_TIMEOUT_MS = 50;
    constexpr uint32_t SEN0466_RUNTIME_TRANSPORT_RETRY_DELAY_MS = 150;
    constexpr uint32_t DFR_GAS_FAIL_COOLDOWN_MS = 30UL * 1000UL;
    constexpr uint8_t DFR_GAS_MAX_COOLDOWN_RECOVERY_FAILS = 3;
    constexpr uint32_t DFR_GAS_WARMUP_MS = 300UL * 1000UL;
    constexpr uint32_t DFR_GAS_STARTUP_FAULT_GRACE_MS = 10UL * 60UL * 1000UL;
    constexpr uint8_t DFR_GAS_MAX_FAILS = 3;
    // Sensor sanity filter ranges (hard limits from datasheets).
    constexpr float SEN66_TEMP_MIN_C = -10.0f;
    constexpr float SEN66_TEMP_MAX_C = 60.0f;
    constexpr float SEN66_TEMP_RECOMM_MIN_C = 10.0f;
    constexpr float SEN66_TEMP_RECOMM_MAX_C = 40.0f;
    constexpr float SEN66_HUM_MIN = 0.0f;
    constexpr float SEN66_HUM_MAX = 100.0f;
    constexpr float SEN66_HUM_RECOMM_MIN = 20.0f;
    constexpr float SEN66_HUM_RECOMM_MAX = 80.0f;
    constexpr float SEN66_PM_MIN_UGM3 = 0.0f;
    constexpr float SEN66_PM_MAX_UGM3 = 999.0f;
    constexpr float SEN66_PM_NUM_MIN_PPCM3 = 0.0f;
    constexpr float SEN66_PM_NUM_MAX_PPCM3 = 3000.0f;
    constexpr int SEN66_CO2_MIN_PPM = 0;
    constexpr int SEN66_CO2_MAX_PPM = 40000;
    constexpr int SEN66_VOC_MIN = 1;
    constexpr int SEN66_VOC_MAX = 500;
    constexpr int SEN66_NOX_MIN = 1;
    constexpr int SEN66_NOX_MAX = 500;
    constexpr float DPS310_PRESSURE_MIN_HPA = 300.0f;
    constexpr float DPS310_PRESSURE_MAX_HPA = 1200.0f;
    constexpr float BMP3XX_PRESSURE_MIN_HPA = 300.0f;
    constexpr float BMP3XX_PRESSURE_MAX_HPA = 1250.0f;
    constexpr float SFA30_HCHO_MIN_PPB = 0.0f;
    constexpr float SFA30_HCHO_MAX_PPB = 1000.0f;
    constexpr float SFA40_HCHO_MIN_PPB = 0.0f;
    constexpr float SFA40_HCHO_MAX_PPB = 2000.0f;
    constexpr float SEN0466_CO_MIN_PPM = 0.0f;
    constexpr float SEN0466_CO_MAX_PPM = 1000.0f;
    constexpr float SEN0465_O2_MIN_PERCENT_VOL = 0.0f;
    constexpr float SEN0465_O2_MAX_PERCENT_VOL = 25.0f;
    constexpr float SEN0465_O2_NORMAL_MIN_PERCENT_VOL = 19.5f;
    constexpr float SEN0465_O2_NORMAL_MAX_PERCENT_VOL = 23.5f;
    constexpr float SEN0467_H2S_MIN_PPM = 0.0f;
    constexpr float SEN0467_H2S_MAX_PPM = 100.0f;
    constexpr float SEN0469_NH3_MIN_PPM = 0.0f;
    constexpr float SEN0469_NH3_MAX_PPM = 100.0f;
    constexpr float SEN0472_O3_MIN_PPM = 0.0f;
    constexpr float SEN0472_O3_MAX_PPM = 10.0f;
    constexpr float SEN0470_SO2_MIN_PPM = 0.0f;
    constexpr float SEN0470_SO2_MAX_PPM = 20.0f;
    constexpr float SEN0471_NO2_MIN_PPM = 0.0f;
    constexpr float SEN0471_NO2_MAX_PPM = 20.0f;

    // Shared air-quality thresholds used by auto-demand logic and UI diagnostics.
    constexpr float AQ_CO2_GREEN_MAX_PPM = 800.0f;
    constexpr float AQ_CO2_YELLOW_MAX_PPM = 1000.0f;
    constexpr float AQ_CO2_ORANGE_MAX_PPM = 1500.0f;
    constexpr float AQ_CO_GREEN_MAX_PPM = 9.0f;
    constexpr float AQ_CO_YELLOW_MAX_PPM = 35.0f;
    constexpr float AQ_CO_ORANGE_MAX_PPM = 100.0f;
    constexpr float AQ_PM25_GREEN_MAX_UGM3 = 12.0f;
    constexpr float AQ_PM25_YELLOW_MAX_UGM3 = 35.0f;
    constexpr float AQ_PM25_ORANGE_MAX_UGM3 = 55.0f;
    constexpr float AQ_PM1_GREEN_MAX_UGM3 = 10.0f;
    constexpr float AQ_PM1_YELLOW_MAX_UGM3 = 25.0f;
    constexpr float AQ_PM1_ORANGE_MAX_UGM3 = 50.0f;
    constexpr float AQ_PM4_GREEN_MAX_UGM3 = 25.0f;
    constexpr float AQ_PM4_YELLOW_MAX_UGM3 = 50.0f;
    constexpr float AQ_PM4_ORANGE_MAX_UGM3 = 75.0f;
    constexpr float AQ_PM10_GREEN_MAX_UGM3 = 54.0f;
    constexpr float AQ_PM10_YELLOW_MAX_UGM3 = 154.0f;
    constexpr float AQ_PM10_ORANGE_MAX_UGM3 = 254.0f;
    constexpr float AQ_PM05_GREEN_MAX_PPCM3 = 250.0f;
    constexpr float AQ_PM05_YELLOW_MAX_PPCM3 = 600.0f;
    constexpr float AQ_PM05_ORANGE_MAX_PPCM3 = 1200.0f;
    constexpr float AQ_HCHO_GREEN_MAX_PPB = 30.0f;
    constexpr float AQ_HCHO_YELLOW_MAX_PPB = 60.0f;
    constexpr float AQ_HCHO_ORANGE_MAX_PPB = 100.0f;
    constexpr int AQ_VOC_GREEN_MAX_INDEX = 150;
    constexpr int AQ_VOC_YELLOW_MAX_INDEX = 250;
    constexpr int AQ_VOC_ORANGE_MAX_INDEX = 350;
    constexpr int AQ_NOX_GREEN_MAX_INDEX = 50;
    constexpr int AQ_NOX_YELLOW_MAX_INDEX = 100;
    constexpr int AQ_NOX_ORANGE_MAX_INDEX = 200;

    constexpr uint32_t CLOCK_TICK_MS = 1000;
    constexpr uint32_t NTP_SYNC_INTERVAL_MS = 6UL * 60UL * 60UL * 1000UL;
    constexpr uint32_t NTP_FRESH_MS = 12UL * 60UL * 60UL * 1000UL;
    constexpr uint32_t NTP_SYNC_TIMEOUT_MS = 10000;
    constexpr uint32_t NTP_RETRY_MS = 5UL * 60UL * 1000UL;
    constexpr uint8_t RTC_INIT_ATTEMPTS = 3;
    constexpr uint32_t RTC_INIT_RETRY_MS = 250;
    constexpr uint32_t RTC_RESTORE_INTERVAL_MS = 5000;
    constexpr uint8_t RTC_STATUS_READ_FAIL_LIMIT = 3;
    constexpr uint32_t RTC_STATUS_POLL_MS = 30000;
    constexpr time_t TIME_VALID_EPOCH = 1577836800;
    constexpr uint32_t MQTT_PUBLISH_MS = 30000;
    constexpr uint32_t MQTT_RETRY_MS = 30000;
    constexpr uint32_t MQTT_RETRY_MEDIUM_MS = 2UL * 60UL * 1000UL;
    constexpr uint32_t MQTT_RETRY_LONG_MS = 10UL * 60UL * 1000UL;
    // The retained state payload includes the physical backlight state plus
    // guarded-transition target metadata. Keep enough headroom for the full
    // sensor/fan payload instead of failing the entire publish near 1 KiB.
    constexpr uint16_t MQTT_BUFFER_SIZE = 1280;
    constexpr uint16_t MQTT_DEFAULT_PORT = Secrets::MQTT_PORT;
    constexpr uint16_t MQTT_TLS_DEFAULT_PORT = 8883;
    constexpr size_t MQTT_CA_CERT_MAX_BYTES = 16UL * 1024UL;
    constexpr size_t WIFI_EAP_PEM_MAX_BYTES = 8UL * 1024UL;
    constexpr size_t WIFI_EAP_PRIVATE_KEY_MAX_BYTES = 4096UL;
    constexpr const char *MQTT_DEFAULT_HOST = Secrets::MQTT_HOST;
    constexpr const char *MQTT_DEFAULT_USER = Secrets::MQTT_USER;
    constexpr const char *MQTT_DEFAULT_BASE = Secrets::MQTT_BASE;
    constexpr const char *MQTT_DEFAULT_NAME = Secrets::MQTT_NAME;
    constexpr char MQTT_AVAIL_ONLINE[] = "online";
    constexpr char MQTT_AVAIL_OFFLINE[] = "offline";
    constexpr uint32_t BACKLIGHT_TIMEOUT_30S = 30UL * 1000UL;
    constexpr uint32_t BACKLIGHT_TIMEOUT_1M = 60UL * 1000UL;
    constexpr uint32_t BACKLIGHT_SCHEDULE_WAKE_MS = 30UL * 1000UL;
    constexpr uint32_t BACKLIGHT_BOOT_GRACE_MS = 30UL * 1000UL;
    constexpr uint32_t BACKLIGHT_WAKE_BLOCK_MS = 400;
    constexpr uint32_t BACKLIGHT_WAKE_PRE_QUIET_MIN_MS = 100;
    constexpr uint32_t BACKLIGHT_WAKE_PRE_QUIET_WARN_MS = 500;
    constexpr uint32_t BACKLIGHT_WAKE_DRIVER_SETTLE_MS = 500;
    constexpr uint32_t BACKLIGHT_WAKE_SETTLE_MS = 200;
    constexpr uint32_t AUTO_NIGHT_POLL_MS = 1000;
    constexpr uint32_t BLINK_PERIOD_MS = 500;
    constexpr uint32_t UI_TICK_MS = 30;
    constexpr uint32_t BOOT_LOGO_MS = 5000;
    constexpr uint32_t BOOT_DIAG_MS = 3000;
    // If the display board rejects its first initialization, finish the
    // headless boot and use the normal controlled restart path at most once.
    // This is containment, not proof that restart repairs the hardware fault.
    constexpr uint32_t BOARD_RECOVERY_RESTART_DELAY_MS = 15UL * 1000UL;
    constexpr uint32_t WIFI_CONNECT_TIMEOUT_MS = 45000;
    constexpr uint32_t WIFI_CONNECT_RETRY_DELAY_MS = 1000;
    constexpr uint8_t WIFI_CONNECT_MAX_RETRIES = 3;
    constexpr uint32_t WIFI_UI_UPDATE_MS = 500;
    constexpr char WIFI_AP_SSID[] = "ProjectAura-Setup";
    constexpr uint32_t DPS310_POLL_MS = 10000;
    constexpr uint32_t DPS310_STALE_MS = 30000;
    constexpr uint32_t DPS310_RECOVER_MS = 30UL * 1000UL;
    constexpr uint32_t DPS310_RECOVER_COOLDOWN_MS = 60UL * 1000UL;
    constexpr float DPS310_PRESSURE_ALPHA = 0.12f;
    constexpr uint32_t BMP580_POLL_MS = 10000;
    constexpr uint32_t BMP580_STALE_MS = 30000;
    constexpr uint32_t BMP580_RECOVER_MS = 30UL * 1000UL;
    constexpr uint32_t BMP580_RECOVER_COOLDOWN_MS = 60UL * 1000UL;
    constexpr float BMP580_PRESSURE_ALPHA = 0.12f;
    constexpr uint32_t BMP3XX_POLL_MS = 10000;
    constexpr uint32_t BMP3XX_STALE_MS = 30000;
    constexpr uint32_t BMP3XX_RECOVER_MS = 30UL * 1000UL;
    constexpr uint32_t BMP3XX_RECOVER_COOLDOWN_MS = 60UL * 1000UL;
    constexpr float BMP3XX_PRESSURE_ALPHA = 0.12f;
    constexpr uint32_t DAC_HEALTH_CHECK_MS = 5000;
    constexpr uint8_t DAC_HEALTH_FAIL_THRESHOLD = 3;
    constexpr uint32_t DAC_RECOVER_COOLDOWN_MS = 30UL * 1000UL;
    constexpr uint32_t CHART_HISTORY_STEP_MS = 5UL * 60UL * 1000UL;
    constexpr int CHART_HISTORY_24H_SAMPLES = 288;
    constexpr int CHART_HISTORY_3H_STEPS = 36;
    constexpr int CHART_HISTORY_1H_STEPS = 12;
    constexpr uint32_t CHART_HISTORY_SAVE_MS = 30UL * 60UL * 1000UL;
    constexpr uint32_t CHART_HISTORY_MAX_AGE_S =
        (CHART_HISTORY_STEP_MS / 1000UL) * CHART_HISTORY_24H_SAMPLES;
    constexpr uint32_t PRESSURE_HISTORY_STEP_MS = 5UL * 60UL * 1000UL;
    constexpr int PRESSURE_HISTORY_24H_SAMPLES = 288;
    constexpr int PRESSURE_HISTORY_3H_STEPS = 36;
    constexpr uint32_t PRESSURE_HISTORY_SAVE_MS = 30UL * 60UL * 1000UL;
    constexpr uint32_t PRESSURE_HISTORY_MAX_AGE_S =
        (PRESSURE_HISTORY_STEP_MS / 1000UL) * PRESSURE_HISTORY_24H_SAMPLES;
    constexpr uint32_t PRESSURE_HISTORY_FILL_SHORT_S = 15UL * 60UL;
    constexpr uint32_t PRESSURE_HISTORY_FILL_LONG_S = 4UL * 60UL * 60UL;
    constexpr int16_t PRESSURE_ALTITUDE_MIN_M = -500;
    constexpr int16_t PRESSURE_ALTITUDE_MAX_M = 5000;
    constexpr int16_t PRESSURE_ALTITUDE_DEFAULT_M = 0;
    constexpr size_t THEME_SWATCH_COUNT = 12;

    constexpr float BASE_TEMP_OFFSET = 2.4f;
    constexpr float HUM_OFFSET_STEP = 1.0f;
    constexpr float HUM_OFFSET_MIN = -10.0f;
    constexpr float HUM_OFFSET_MAX = 10.0f;
    constexpr uint8_t MQTT_MAX_FAILS = 1;
    constexpr uint8_t MQTT_RETRY_SHORT_ATTEMPTS = 6;
    constexpr uint8_t MQTT_RETRY_MEDIUM_ATTEMPTS = 12;

    struct ThemeConfig {
        bool valid = false;
        uint32_t screen_bg = 0;
        uint32_t card_bg = 0;
        uint32_t card_border = 0;
        uint32_t text_primary = 0;
        uint32_t shadow_color = 0;
        bool shadow_enabled = true;
        bool gradient_enabled = false;
        uint32_t gradient_color = 0;
        uint32_t gradient_direction = 0;
        bool screen_gradient_enabled = false;
        uint32_t screen_gradient_color = 0;
        uint32_t screen_gradient_direction = 0;
    };

    struct StoredConfig {
        String wifi_ssid = Secrets::WIFI_SSID;
        String wifi_pass = Secrets::WIFI_PASS;
        bool wifi_enabled = Secrets::WIFI_ENABLED;
        WifiAuthMode wifi_auth_mode = WifiAuthMode::Personal;
        WifiEapMethod wifi_eap_method = WifiEapMethod::Peap;
        WifiTtlsPhase2 wifi_ttls_phase2 = WifiTtlsPhase2::Mschapv2;
        String wifi_identity = "";
        String wifi_username = "";
        String wifi_enterprise_pass = "";

        String mqtt_host = MQTT_DEFAULT_HOST;
        uint16_t mqtt_port = MQTT_DEFAULT_PORT;
        String mqtt_user = MQTT_DEFAULT_USER;
        String mqtt_pass = Secrets::MQTT_PASS;
        String mqtt_base_topic = MQTT_DEFAULT_BASE;
        String mqtt_device_name = MQTT_DEFAULT_NAME;
        bool mqtt_user_enabled = Secrets::MQTT_USER_ENABLED;
        bool mqtt_discovery = Secrets::MQTT_DISCOVERY;
        bool mqtt_anonymous = Secrets::MQTT_ANONYMOUS;
        bool mqtt_tls_enabled = false;

        float temp_offset = 0.0f;
        float hum_offset = 0.0f;
        bool units_c = true;
        DateFormat date_format = DateFormat::DMY;
        bool night_mode = false;
        bool header_status_enabled = true;
        bool led_indicators = true;
        bool alert_blink = true;
        bool screen_flip_180 = SCREEN_FLIP_180_DEFAULT;
        bool asc_enabled = true;
        bool pressure_altitude_set = false;
        int16_t pressure_altitude_m = 0;
        String web_display_name = "";
        Language language = Language::EN;

        uint32_t backlight_timeout_s = 0;
        bool backlight_schedule_enabled = false;
        bool backlight_alarm_wake = true;
        int backlight_sleep_hour = 23;
        int backlight_sleep_minute = 0;
        int backlight_wake_hour = 6;
        int backlight_wake_minute = 0;

        bool auto_night_enabled = false;
        int auto_night_start_hour = 21;
        int auto_night_start_minute = 0;
        int auto_night_end_hour = 7;
        int auto_night_end_minute = 0;

        bool ntp_enabled = true;
        String ntp_server;
        String tz_name;
        int tz_index = -1;
        bool time_format_24h = true;
        RtcMode rtc_mode = RtcMode::Auto;
        bool dac_auto_mode = false;
        bool dac_auto_armed = false;

        ThemeConfig theme{};
    };
}
