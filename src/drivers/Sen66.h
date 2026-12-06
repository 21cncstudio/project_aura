// SPDX-FileCopyrightText: 2025-2026 Volodymyr Papush (21CNCStudio)
// SPDX-License-Identifier: GPL-3.0-or-later
// GPL-3.0-or-later: https://www.gnu.org/licenses/gpl-3.0.html
// Want to use this code in a commercial product while keeping modifications proprietary?
// Purchase a Commercial License: see COMMERCIAL_LICENSE_SUMMARY.md

#pragma once
#include <Arduino.h>
#include "core/CooperativeStart.h"

class StorageManager;
#include "config/AppConfig.h"
#include "config/AppData.h"

class Sen66 {
public:
    bool begin();
    void setOffsets(float temp_offset, float hum_offset);
    void loadVocState(StorageManager &storage);
    void saveVocState(StorageManager &storage);
    void clearVocState(StorageManager &storage);
    void requestVocReset(StorageManager &storage);
    bool start(bool asc_enabled);
    void beginLateStart(bool asc_enabled);
    void setLateStartAsc(bool enabled);
    CooperativeStart::Result pollLateStart(uint32_t now_ms);
    bool isLateStartActive() const { return late_start_phase_ != LateStartPhase::Idle; }
    bool stop();
    void poll(SensorData &data, bool &changed);
    bool readValues(SensorData &out);
    bool calibrateFRC(uint16_t ref_ppm, bool has_pressure, float pressure_hpa, uint16_t &correction);
    void updatePressure(float pressure_hpa);
    bool setAscEnabled(bool enabled);
    bool deviceReset();

    bool isOk() const { return ok_; }
    bool isBusy() const { return busy_; }
    bool isMeasuring() const { return measuring_; }
    bool needsControlRecovery() const { return control_recovery_pending_; }
    bool vocResetPending() const { return voc_reset_pending_; }
    bool isWarmupActive() const;
    // True while the latest START command is younger than window_ms.
    bool startedWithin(uint32_t window_ms) const;
    bool hasClimateFault() const;
    bool hasPmFault() const;
    int acquiredCo2() const { return acquired_co2_; }
    uint32_t lastDataMs() const { return last_data_ms_; }

private:
    enum class LateStartPhase : uint8_t {
        Idle = 0,
        StopWrite,
        StopWait,
        StopRetryWait,
        DeviceResetRetryWait,
        DeviceResetWrite,
        DeviceResetWait,
        TempWrite,
        TempWait,
        VocWrite,
        VocWait,
        AscReadWrite,
        AscReadResponse,
        AscApplyWrite,
        AscVerifyWrite,
        AscVerifyResponse,
        AscRetryWait,
        AscFinalDelay,
        AscFinalStatusWrite,
        AscFinalStatusWait,
        AscFinalStatusResponse,
        StartWrite,
        StartWait,
    };

    CooperativeStart::Result finishLateStart(bool success, uint32_t now_ms);
    CooperativeStart::Result finishLateAscFailure(uint32_t now_ms);
    bool readLateWord(uint16_t &value);
    bool writeCmdWithWord(uint16_t cmd, uint16_t word);
    bool writeCmdWithWords(uint16_t cmd, const uint16_t *words, size_t count);
    bool setAmbientPressure(uint16_t hpa);
    bool getDataReady(bool &ready);
    bool readWords(uint16_t cmd, uint16_t *out, size_t words, uint32_t delay_ms);
    bool getVocState(uint8_t *state, size_t len);
    bool setVocState(const uint8_t *state, size_t len);
    bool readStatus(uint32_t &status);
    bool setTemperatureOffsetParams(float offset_c, float slope, uint16_t time_constant_s, uint16_t slot);
    bool applyTempOffsetParams();
    void markControlFailure();
    bool restartAfterControl();
    bool startMeasurement();
    void recordMeasurementStart();
    bool forceIdle();
    void resetCo2Smoother();
    bool setAscRaw(bool enabled);
    bool getAsc(bool &enabled);
    bool performFrc(uint16_t ref_ppm, uint16_t &correction);
    bool readNumberConcentration(SensorData &out);
    int smoothCo2(int new_val);
    float desiredTempCorrectionC() const;

    float temp_offset_ = 0.0f;
    float hum_offset_ = 0.0f;
    bool ok_ = false;
    bool busy_ = false;
    bool measuring_ = false;
    int64_t next_poll_ms_ = 0;
    uint32_t last_status_ms_ = 0;
    uint8_t fail_count_ = 0;
    bool measurement_transport_fault_ = false;
    uint32_t status_last_ = 0;
    int64_t measure_start_ms_ = -1;
    int64_t last_measurement_start_ms_ = -1;
    uint32_t last_pressure_ms_ = 0;
    uint16_t last_pressure_hpa_ = 0;
    uint8_t pressure_fail_count_ = 0;
    uint32_t last_data_ms_ = 0;
    bool temp_offset_hw_active_ = false;
    float temp_offset_hw_value_ = 0.0f;

    uint8_t voc_state_[Config::SEN66_VOC_STATE_LEN] = {};
    bool voc_state_valid_ = false;
    bool voc_reset_pending_ = false;
    uint32_t last_voc_state_save_ms_ = 0;

    bool co2_invalid_logged_ = false;
    uint32_t co2_invalid_since_ms_ = 0;
    int acquired_co2_ = 0;
    bool co2_first_ = true;
    int co2_readings_[5] = { 400, 400, 400, 400, 400 };
    int co2_idx_ = 0;
    bool asc_default_known_ = false;
    bool measurement_state_unknown_ = false;
    bool control_recovery_pending_ = false;
    LateStartPhase late_start_phase_ = LateStartPhase::Idle;
    uint32_t late_start_due_ms_ = 0;
    bool late_start_asc_enabled_ = true;
    bool late_start_asc_target_ = true;
    bool late_start_asc_changed_ = false;
    bool late_start_asc_reconfigure_ = false;
    uint8_t late_start_stop_attempt_ = 0;
    uint8_t late_start_asc_write_attempt_ = 0;
    uint8_t late_start_asc_verify_attempt_ = 0;
};
