#include <unity.h>
#include <algorithm>
#include <initializer_list>

#include "ArduinoMock.h"
#include "I2cMock.h"
#include "core/BootState.h"
#include "core/Logger.h"
#include "drivers/Sen6x.h" // Load the native mocks before selecting the real drivers below.
#include "esp_system.h"
#include "../../src/ui/UiCo2Workflow.h"

#define private public
#define Sen66 RealSen66
#include "../../src/drivers/Sen66.h"
#undef private

#define Sen6x RealSen6x
#include "../../src/drivers/Sen6x.h"
#include "../../src/core/I2CHelper.cpp"
#include "../../src/drivers/Sen66.cpp"
#include "../../src/drivers/Sen69c.cpp"
#include "../../src/drivers/Sen6x.cpp"
#define SensorManager RealSensorManager
#include "../../src/modules/SensorManager.cpp"
#undef SensorManager
#undef Sen6x
#undef Sen66

namespace {

void encodeWords(const uint16_t *words, size_t word_count, uint8_t *out) {
    for (size_t i = 0; i < word_count; ++i) {
        out[i * 3] = static_cast<uint8_t>(words[i] >> 8);
        out[i * 3 + 1] = static_cast<uint8_t>(words[i] & 0xFF);
        out[i * 3 + 2] = I2C::crc8(&out[i * 3], 2);
    }
}

constexpr uint8_t addr = Config::SEN66_ADDR;

void setWords(uint16_t cmd, const uint16_t *words, size_t count) {
    uint8_t frame[48]{};
    encodeWords(words, count, frame);
    I2cMock::setCommandRead(addr, cmd, frame, count * 3);
}

void setWord(uint16_t cmd, uint16_t value) {
    setWords(cmd, &value, 1);
}

void setString(uint16_t cmd, const char *value) {
    char padded[32]{};
    strncpy(padded, value, sizeof(padded) - 1);
    uint16_t words[16]{};
    for (size_t i = 0; i < 16; ++i) {
        words[i] = (uint16_t(uint8_t(padded[2 * i])) << 8) | uint8_t(padded[2 * i + 1]);
    }
    setWords(cmd, words, 16);
}

void setMeasurements(uint16_t humidity = 5000) {
    const uint16_t values[] = {10, 20, 30, 40, humidity, 4800, 1000, 10, 650};
    const uint16_t numbers[] = {100, 0, 0, 0, 0};
    const uint16_t status[] = {0, 0};
    setWord(Config::SEN66_CMD_DATA_READY, 1);
    setWords(Config::SEN66_CMD_READ_VALUES, values, 9);
    setWords(Config::SEN66_CMD_READ_NUM_CONC, numbers, 5);
    setWords(Config::SEN66_CMD_READ_STATUS, status, 2);
}

struct ManagerRig {
    StorageManager storage;
    PressureHistory history;
    RealSensorManager manager;
    SensorData data{};
    bool asc = true;

    void poll() {
        manager.poll(data, storage, history, asc);
        advanceMillis(20);
    }
    void run(uint64_t duration_ms) {
        const auto until = getMillis() + duration_ms;
        while (getMillis() < until) poll();
    }
    void begin(float humidity_offset = 0, bool sen69c = false) {
        I2cMock::setDevicePresent(addr, true);
        I2cMock::trackSen6xAscWrites();
        setString(0xD002, sen69c ? "00085900" : "00085300");
        setString(0xD033, "ABCD");
        setWord(Config::SEN66_CMD_ASC, 1);
        setWord(Config::SEN66_CMD_FRC, 0x8000);
        setMeasurements();
        manager.begin(storage, 0, humidity_offset);
    }
    void boot(float humidity_offset = 0) {
        begin(humidity_offset);
        setMillis(manager.sen66NextRetryMsForTest());
        run(5000);
        TEST_ASSERT_TRUE(manager.isOk());
        TEST_ASSERT_TRUE(data.co2_valid);
    }
    // Step past the hold on temperature, humidity and particles that follows
    // every START, then take one frame.
    void settle() {
        advanceMillis(Config::SEN6X_CLIMATE_SETTLE_MS);
        poll();
    }
};

constexpr uint8_t saved_voc[] = {1, 2, 3, 4, 5, 6, 7, 8};

uint64_t lastStartWriteMs() {
    const auto &writes = I2cMock::sen6xWrites();
    const auto start = std::find_if(writes.rbegin(), writes.rend(), [](const auto &write) {
        return write.command == Config::SEN66_CMD_START;
    });
    return start == writes.rend() ? 0 : start->at_ms;
}

void assertManagerRecovers(ManagerRig &rig) {
    const auto first_recovery_write = I2cMock::sen6xWrites().size();
    rig.poll();
    TEST_ASSERT_FALSE(rig.data.co2_valid);
    rig.run(8000);
    TEST_ASSERT_TRUE_MESSAGE(rig.manager.isOk(), "manager completed bounded reinitialization");
    TEST_ASSERT_TRUE(rig.data.co2_valid);
    TEST_ASSERT_FALSE_MESSAGE(rig.data.temp_valid,
                              "temperature is held back after the recovery START");
    TEST_ASSERT_TRUE(first_recovery_write < I2cMock::sen6xWrites().size());
    TEST_ASSERT_EQUAL_HEX16(Config::SEN66_CMD_STOP,
                            I2cMock::sen6xWrites()[first_recovery_write].command);
}

} // namespace

void setUp() {
    setMillis(0);
    I2cMock::reset();
    StorageManager::resetTestPersistence();
    Logger::begin(Serial, Logger::Debug);
    Logger::setSerialOutputEnabled(false);
    Logger::setSensorsSerialOutputEnabled(false);
    boot_reset_reason = ESP_RST_POWERON;
    boot_board_cold_start = true;
    boot_peripherals_cold_start = true;
}

void tearDown() {}

void test_sen66_gas_warmup_expires_once_across_millis_wrap() {
    I2cMock::setDevicePresent(Config::SEN66_ADDR, true);
    RealSen66 sensor;
    TEST_ASSERT_TRUE(sensor.begin());
    sensor.beginLateStart(true);
    for (unsigned i = 0; i < 300 && sensor.isBusy(); ++i) {
        sensor.pollLateStart(millis());
        advanceMillis(20);
    }
    TEST_ASSERT_TRUE(sensor.isOk());
    TEST_ASSERT_TRUE(sensor.isWarmupActive());
    const uint64_t started = getMillis();
    setMillis(started + Config::SEN66_GAS_WARMUP_MS);
    TEST_ASSERT_FALSE(sensor.isWarmupActive());
    setMillis(started + (uint64_t{1} << 32));
    TEST_ASSERT_FALSE_MESSAGE(sensor.isWarmupActive(), "SEN66 repeated completed gas warmup");
}

void test_real_sen66_device_reset_clears_co2_smoother_ring() {
    I2cMock::setDevicePresent(Config::SEN66_ADDR, true);

    RealSen66 sen66;
    TEST_ASSERT_TRUE(sen66.begin());

    sen66.co2_first_ = false;
    sen66.co2_idx_ = 3;
    sen66.co2_readings_[0] = 1111;
    sen66.co2_readings_[1] = 1222;
    sen66.co2_readings_[2] = 1333;
    sen66.co2_readings_[3] = 1444;
    sen66.co2_readings_[4] = 1555;

    TEST_ASSERT_TRUE(sen66.deviceReset());
    TEST_ASSERT_TRUE(sen66.co2_first_);
    TEST_ASSERT_EQUAL(0, sen66.co2_idx_);
    for (int reading : sen66.co2_readings_) {
        TEST_ASSERT_EQUAL(400, reading);
    }
}

void test_real_sen66_apply_temp_offset_params_includes_base_self_heating() {
    I2cMock::setDevicePresent(Config::SEN66_ADDR, true);

    RealSen66 sen66;
    TEST_ASSERT_TRUE(sen66.begin());

    sen66.temp_offset_ = 1.5f;

    const float expected_hw_correction = 1.5f - Config::BASE_TEMP_OFFSET;
    TEST_ASSERT_FLOAT_WITHIN(0.001f, expected_hw_correction, sen66.desiredTempCorrectionC());
    TEST_ASSERT_TRUE(sen66.applyTempOffsetParams());
    TEST_ASSERT_TRUE(sen66.temp_offset_hw_active_);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, expected_hw_correction, sen66.temp_offset_hw_value_);
}

void test_real_sen66_read_values_applies_remaining_temp_correction_when_hw_offset_is_stale() {
    I2cMock::setDevicePresent(Config::SEN66_ADDR, true);

    const uint16_t read_values_words[9] = {
        0,
        0,
        0,
        0,
        5000,
        4800,
        0x7FFF,
        0x7FFF,
        500
    };
    uint8_t read_values_buf[27] = {};
    encodeWords(read_values_words, 9, read_values_buf);
    I2cMock::setCommandRead(Config::SEN66_ADDR,
                            Config::SEN66_CMD_READ_VALUES,
                            read_values_buf,
                            sizeof(read_values_buf));

    const uint16_t num_conc_words[5] = {
        0xFFFF,
        0,
        0,
        0,
        0
    };
    uint8_t num_conc_buf[15] = {};
    encodeWords(num_conc_words, 5, num_conc_buf);
    I2cMock::setCommandRead(Config::SEN66_ADDR,
                            Config::SEN66_CMD_READ_NUM_CONC,
                            num_conc_buf,
                            sizeof(num_conc_buf));

    RealSen66 sen66;
    TEST_ASSERT_TRUE(sen66.begin());
    sen66.temp_offset_ = 0.0f;
    sen66.temp_offset_hw_active_ = true;
    sen66.temp_offset_hw_value_ = -1.0f;

    SensorData data{};
    TEST_ASSERT_TRUE(sen66.readValues(data));

    TEST_ASSERT_TRUE(data.temp_valid);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 22.6f, data.temperature);
    TEST_ASSERT_TRUE(data.hum_valid);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 50.0f, data.humidity);
}

void test_real_sen66_cooperative_late_start_honors_config_and_start_delays() {
    I2cMock::setDevicePresent(Config::SEN66_ADDR, true);

    RealSen66 sen66;
    TEST_ASSERT_TRUE(sen66.begin());
    sen66.beginLateStart(true);

    TEST_ASSERT_EQUAL(static_cast<int>(CooperativeStart::Result::InProgress),
                      static_cast<int>(sen66.pollLateStart(getMillis()))); // Temp config.
    TEST_ASSERT_EQUAL_UINT32(0, getMillis());
    TEST_ASSERT_TRUE(sen66.isBusy());

    setMillis(Config::SEN66_CMD_DELAY_MS - 1U);
    TEST_ASSERT_EQUAL(static_cast<int>(CooperativeStart::Result::InProgress),
                      static_cast<int>(sen66.pollLateStart(getMillis())));
    setMillis(Config::SEN66_CMD_DELAY_MS);
    TEST_ASSERT_EQUAL(static_cast<int>(CooperativeStart::Result::InProgress),
                      static_cast<int>(sen66.pollLateStart(getMillis()))); // Advance to ASC.
    TEST_ASSERT_EQUAL(static_cast<int>(CooperativeStart::Result::InProgress),
                      static_cast<int>(sen66.pollLateStart(getMillis()))); // Default ASC.
    TEST_ASSERT_EQUAL(static_cast<int>(CooperativeStart::Result::InProgress),
                      static_cast<int>(sen66.pollLateStart(getMillis()))); // Start command.

    setMillis(Config::SEN66_CMD_DELAY_MS + Config::SEN66_START_DELAY_MS - 1U);
    TEST_ASSERT_EQUAL(static_cast<int>(CooperativeStart::Result::InProgress),
                      static_cast<int>(sen66.pollLateStart(getMillis())));
    setMillis(Config::SEN66_CMD_DELAY_MS + Config::SEN66_START_DELAY_MS);
    TEST_ASSERT_EQUAL(static_cast<int>(CooperativeStart::Result::Success),
                      static_cast<int>(sen66.pollLateStart(getMillis())));
    TEST_ASSERT_TRUE(sen66.isOk());
    TEST_ASSERT_FALSE(sen66.isBusy());
}

void test_real_sen66_cooperative_warm_resync_waits_after_third_stop_failure() {
    boot_reset_reason = ESP_RST_SW;
    boot_board_cold_start = false;
    boot_peripherals_cold_start = false;
    I2cMock::setDevicePresent(Config::SEN66_ADDR, true);
    I2cMock::setCommandFailure(Config::SEN66_ADDR,
                               Config::SEN66_CMD_STOP,
                               true);

    RealSen66 sen66;
    TEST_ASSERT_TRUE(sen66.begin());
    sen66.beginLateStart(true);

    TEST_ASSERT_EQUAL(static_cast<int>(CooperativeStart::Result::InProgress),
                      static_cast<int>(sen66.pollLateStart(getMillis())));
    setMillis(Config::SEN66_CMD_DELAY_MS);
    sen66.pollLateStart(getMillis());
    sen66.pollLateStart(getMillis());
    setMillis(Config::SEN66_CMD_DELAY_MS * 2U);
    sen66.pollLateStart(getMillis());
    sen66.pollLateStart(getMillis());

    TEST_ASSERT_EQUAL(
        static_cast<int>(RealSen66::LateStartPhase::DeviceResetRetryWait),
        static_cast<int>(sen66.late_start_phase_));
    setMillis(Config::SEN66_CMD_DELAY_MS * 3U - 1U);
    sen66.pollLateStart(getMillis());
    TEST_ASSERT_EQUAL(
        static_cast<int>(RealSen66::LateStartPhase::DeviceResetRetryWait),
        static_cast<int>(sen66.late_start_phase_));
    setMillis(Config::SEN66_CMD_DELAY_MS * 3U);
    sen66.pollLateStart(getMillis());
    TEST_ASSERT_EQUAL(
        static_cast<int>(RealSen66::LateStartPhase::DeviceResetWrite),
        static_cast<int>(sen66.late_start_phase_));
}

void test_real_sen66_failed_known_stop_keeps_state_unknown_for_next_retry() {
    I2cMock::setDevicePresent(Config::SEN66_ADDR, true);
    I2cMock::setCommandFailure(Config::SEN66_ADDR,
                               Config::SEN66_CMD_STOP,
                               true);

    RealSen66 sen66;
    TEST_ASSERT_TRUE(sen66.begin());
    sen66.measuring_ = true;
    sen66.beginLateStart(true);

    TEST_ASSERT_EQUAL(static_cast<int>(CooperativeStart::Result::InProgress),
                      static_cast<int>(sen66.pollLateStart(getMillis())));
    setMillis(Config::SEN66_CMD_DELAY_MS);
    sen66.pollLateStart(getMillis());
    sen66.pollLateStart(getMillis());
    setMillis(Config::SEN66_CMD_DELAY_MS * 2U);
    sen66.pollLateStart(getMillis());
    TEST_ASSERT_EQUAL(static_cast<int>(CooperativeStart::Result::Failed),
                      static_cast<int>(sen66.pollLateStart(getMillis())));
    TEST_ASSERT_TRUE(sen66.measurement_state_unknown_);

    I2cMock::setCommandFailure(Config::SEN66_ADDR,
                               Config::SEN66_CMD_STOP,
                               false);
    sen66.beginLateStart(true);
    TEST_ASSERT_EQUAL(
        static_cast<int>(RealSen66::LateStartPhase::StopWrite),
        static_cast<int>(sen66.late_start_phase_));
    TEST_ASSERT_EQUAL(static_cast<int>(CooperativeStart::Result::InProgress),
                      static_cast<int>(sen66.pollLateStart(getMillis())));
    TEST_ASSERT_EQUAL(
        static_cast<int>(RealSen66::LateStartPhase::StopWait),
        static_cast<int>(sen66.late_start_phase_));
}

void test_real_sen66_failed_cooperative_start_forces_stop_on_next_retry() {
    I2cMock::setDevicePresent(Config::SEN66_ADDR, true);
    I2cMock::setCommandFailure(Config::SEN66_ADDR,
                               Config::SEN66_CMD_START,
                               true);

    RealSen66 sen66;
    TEST_ASSERT_TRUE(sen66.begin());
    sen66.beginLateStart(true);
    sen66.pollLateStart(getMillis()); // Temp config.
    setMillis(Config::SEN66_CMD_DELAY_MS);
    sen66.pollLateStart(getMillis()); // Advance to ASC.
    sen66.pollLateStart(getMillis()); // Default ASC, advance to START.

    TEST_ASSERT_EQUAL(static_cast<int>(CooperativeStart::Result::Failed),
                      static_cast<int>(sen66.pollLateStart(getMillis())));
    TEST_ASSERT_TRUE(sen66.measurement_state_unknown_);
    TEST_ASSERT_FALSE(sen66.isMeasuring());

    I2cMock::setCommandFailure(Config::SEN66_ADDR,
                               Config::SEN66_CMD_START,
                               false);
    sen66.beginLateStart(true);
    TEST_ASSERT_EQUAL(
        static_cast<int>(RealSen66::LateStartPhase::StopWrite),
        static_cast<int>(sen66.late_start_phase_));
}

void test_real_sen66_failed_synchronous_start_forces_stop_on_next_retry() {
    I2cMock::setDevicePresent(Config::SEN66_ADDR, true);
    I2cMock::setCommandFailure(Config::SEN66_ADDR,
                               Config::SEN66_CMD_START,
                               true);

    RealSen66 sen66;
    TEST_ASSERT_TRUE(sen66.begin());

    TEST_ASSERT_FALSE(sen66.startMeasurement());
    TEST_ASSERT_TRUE(sen66.measurement_state_unknown_);
    TEST_ASSERT_FALSE(sen66.isMeasuring());

    I2cMock::setCommandFailure(Config::SEN66_ADDR,
                               Config::SEN66_CMD_START,
                               false);
    sen66.beginLateStart(true);
    TEST_ASSERT_EQUAL(
        static_cast<int>(RealSen66::LateStartPhase::StopWrite),
        static_cast<int>(sen66.late_start_phase_));
}

void test_real_sen66_cooperative_final_asc_failure_waits_and_reads_status() {
    I2cMock::setDevicePresent(Config::SEN66_ADDR, true);
    I2cMock::setCommandFailure(Config::SEN66_ADDR,
                               Config::SEN66_CMD_ASC,
                               true);
    const uint16_t status_words[2] = {0, 0};
    uint8_t status_buf[6] = {};
    encodeWords(status_words, 2, status_buf);
    I2cMock::setCommandRead(Config::SEN66_ADDR,
                            Config::SEN66_CMD_READ_STATUS,
                            status_buf,
                            sizeof(status_buf));

    RealSen66 sen66;
    TEST_ASSERT_TRUE(sen66.begin());
    sen66.beginLateStart(false);
    sen66.pollLateStart(getMillis()); // Temp config.
    setMillis(Config::SEN66_CMD_DELAY_MS);
    sen66.pollLateStart(getMillis()); // Advance to ASC read.
    sen66.pollLateStart(getMillis()); // ASC read command fails.
    sen66.pollLateStart(getMillis()); // Apply write 1 fails.

    setMillis(Config::SEN66_CMD_DELAY_MS + Config::SEN66_ASC_RETRY_DELAY_MS);
    sen66.pollLateStart(getMillis()); // Retry wait expires.
    sen66.pollLateStart(getMillis()); // Apply write 2 fails.
    TEST_ASSERT_EQUAL(static_cast<int>(RealSen66::LateStartPhase::AscFinalDelay),
                      static_cast<int>(sen66.late_start_phase_));

    const uint32_t final_delay_due =
        Config::SEN66_CMD_DELAY_MS + 2U * Config::SEN66_ASC_RETRY_DELAY_MS;
    setMillis(final_delay_due - 1U);
    sen66.pollLateStart(getMillis());
    TEST_ASSERT_EQUAL(static_cast<int>(RealSen66::LateStartPhase::AscFinalDelay),
                      static_cast<int>(sen66.late_start_phase_));
    setMillis(final_delay_due);
    sen66.pollLateStart(getMillis());
    TEST_ASSERT_EQUAL(static_cast<int>(RealSen66::LateStartPhase::AscFinalStatusWrite),
                      static_cast<int>(sen66.late_start_phase_));
    sen66.pollLateStart(getMillis()); // Status command.
    setMillis(final_delay_due + Config::SEN66_CMD_DELAY_MS);
    sen66.pollLateStart(getMillis()); // Arm status response.
    sen66.pollLateStart(getMillis()); // Read status.
    sen66.pollLateStart(getMillis()); // Start command.
    setMillis(final_delay_due + Config::SEN66_CMD_DELAY_MS +
              Config::SEN66_START_DELAY_MS);
    TEST_ASSERT_EQUAL(static_cast<int>(CooperativeStart::Result::Success),
                      static_cast<int>(sen66.pollLateStart(getMillis())));
    TEST_ASSERT_TRUE(sen66.isOk());
}

void test_legacy_sen66_starts_and_persists_voc_without_serial() {
    constexpr uint8_t address = Config::SEN66_ADDR;
    I2cMock::setDevicePresent(address, true);
    I2cMock::setCommandFailure(address, 0xD002, true);
    I2cMock::setCommandFailure(address, 0xD033, true);
    const uint16_t name[16] = {0x5345, 0x4E36, 0x3600}; // SEN66
    uint8_t name_frame[48]{};
    encodeWords(name, 16, name_frame);
    I2cMock::setCommandRead(address, 0xD014, name_frame, sizeof(name_frame));
    const uint16_t asc = 1;
    uint8_t asc_frame[3]{};
    encodeWords(&asc, 1, asc_frame);
    I2cMock::setCommandRead(address, Config::SEN66_CMD_ASC, asc_frame, sizeof(asc_frame));

    StorageManager::resetTestPersistence();
    StorageManager storage;
    uint8_t old_state[Config::SEN66_VOC_STATE_LEN] = {1, 2, 3, 4, 5, 6, 7, 8};
    TEST_ASSERT_TRUE(storage.saveVocState(old_state, sizeof(old_state)));
    RealSensorManager sensors;
    PressureHistory history;
    SensorData data{};
    sensors.begin(storage, 0, 0);
    setMillis(sensors.sen66NextRetryMsForTest());
    for (unsigned i = 0; i < 150 && !sensors.isOk(); ++i) {
        sensors.poll(data, storage, history, true);
        advanceMillis(20);
    }
    TEST_ASSERT_TRUE(sensors.isOk());
    TEST_ASSERT_EQUAL_STRING("SEN66", sensors.mainSensorLabel());
    TEST_ASSERT_EQUAL_STRING("", sensors.mainSensorSerial());
    TEST_ASSERT_EQUAL(1, I2cMock::sensorCommandCount(address, Config::SEN66_CMD_START));
    TEST_ASSERT_EQUAL(1, I2cMock::sensorCommandCount(address, Config::SEN66_CMD_VOC_STATE));
    TEST_ASSERT_EQUAL(0, I2cMock::sensorCommandCount(address, 0xD304));

    const uint16_t new_words[] = {0x0910, 0x1112, 0x1314, 0x1516};
    uint8_t voc_frame[12]{};
    encodeWords(new_words, 4, voc_frame);
    I2cMock::setCommandRead(address, Config::SEN66_CMD_VOC_STATE, voc_frame, sizeof(voc_frame));
    advanceMillis(Config::SEN66_VOC_STATE_SAVE_MS);
    sensors.poll(data, storage, history, true);
    const uint8_t expected[] = {0x09, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16};
    uint8_t saved[Config::SEN66_VOC_STATE_LEN]{};
    TEST_ASSERT_TRUE(storage.loadVocState(saved, sizeof(saved)));
    TEST_ASSERT_EQUAL_MEMORY(expected, saved, sizeof(saved));
}

void test_sen66_failed_frc_write_restarts_and_publishes_samples() {
    ManagerRig rig;
    rig.boot();
    advanceMillis(181000);
    I2cMock::setCommandFailure(addr, Config::SEN66_CMD_FRC, true);
    uint16_t correction = 0;
    TEST_ASSERT_FALSE(rig.manager.calibrateFrc(420, false, 0, correction));
    TEST_ASSERT_TRUE(rig.manager.isOk());
    TEST_ASSERT_EQUAL_UINT32(1, I2cMock::sensorCommandCount(addr, Config::SEN66_CMD_STOP));
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(2, I2cMock::sensorCommandCount(addr, Config::SEN66_CMD_START),
                                     "SEN66 must Start even when the FRC write fails");
    rig.data = {};
    rig.run(5000);
    TEST_ASSERT_TRUE(rig.data.co2_valid);
    TEST_ASSERT_FALSE_MESSAGE(rig.data.temp_valid, "temperature is held back after the restart");
    rig.settle();
    TEST_ASSERT_TRUE(rig.data.temp_valid);
    TEST_ASSERT_TRUE(rig.data.pm_valid);
}

void test_sen66_failed_frc_and_restart_reinitialize_from_stop() {
    ManagerRig rig;
    rig.boot();
    advanceMillis(181000);
    I2cMock::setCommandFailure(addr, Config::SEN66_CMD_FRC, true);
    I2cMock::setCommandFailure(addr, Config::SEN66_CMD_START, true);
    uint16_t correction = 0;
    TEST_ASSERT_FALSE(rig.manager.calibrateFrc(420, false, 0, correction));
    TEST_ASSERT_FALSE(rig.manager.isOk());
    I2cMock::setCommandFailure(addr, Config::SEN66_CMD_FRC, false);
    I2cMock::setCommandFailure(addr, Config::SEN66_CMD_START, false);
    assertManagerRecovers(rig);
}

void test_sen66_failed_asc_restart_reapplies_saved_asc() {
    ManagerRig rig;
    rig.boot();
    rig.storage.config().asc_enabled = true;
    I2cMock::setCommandFailure(addr, Config::SEN66_CMD_START, true);
    const bool applied = rig.manager.setAscEnabled(false);
    const auto ui = UiCo2Workflow::finishAscApply(rig.asc, false, applied);
    rig.asc = ui.runtime_enabled;
    rig.storage.config().asc_enabled = ui.config_enabled;
    TEST_ASSERT_FALSE(applied);
    TEST_ASSERT_TRUE(rig.asc);
    TEST_ASSERT_TRUE(rig.storage.config().asc_enabled);
    const auto before = I2cMock::sensorCommandCount(addr, Config::SEN66_CMD_ASC);
    I2cMock::setCommandFailure(addr, Config::SEN66_CMD_START, false);
    assertManagerRecovers(rig);
    TEST_ASSERT_EQUAL_UINT32(before + 3, I2cMock::sensorCommandCount(addr, Config::SEN66_CMD_ASC));
    const auto actual_asc = I2cMock::sen6xAscWord();
    TEST_ASSERT_EQUAL(rig.storage.config().asc_enabled, actual_asc);
    TEST_ASSERT_EQUAL(rig.asc, actual_asc);
}

void test_sen66_failed_stop_reinitializes_from_stop() {
    ManagerRig rig;
    rig.boot();
    I2cMock::setCommandFailure(addr, Config::SEN66_CMD_STOP, true);
    TEST_ASSERT_FALSE(rig.manager.setAscEnabled(false));
    TEST_ASSERT_FALSE(rig.manager.isOk());
    I2cMock::setCommandFailure(addr, Config::SEN66_CMD_STOP, false);
    assertManagerRecovers(rig);
}

void test_sen66_disconnected_after_control_failure_exhausts_recovery() {
    ManagerRig rig;
    rig.boot();
    I2cMock::setDevicePresent(addr, false);
    I2cMock::setCommandFailure(addr, Config::SEN66_CMD_STOP, true);
    const auto attempts_before = I2cMock::sen6xWrites().size();
    TEST_ASSERT_FALSE(rig.manager.setAscEnabled(false));
    TEST_ASSERT_FALSE(rig.manager.isOk());
    rig.run(120000);
    unsigned stops = 0;
    unsigned resets = 0;
    const auto &writes = I2cMock::sen6xWrites();
    for (auto i = attempts_before; i < writes.size(); ++i) {
        stops += writes[i].command == Config::SEN66_CMD_STOP;
        resets += writes[i].command == Config::SEN66_CMD_DEVICE_RESET;
    }
    TEST_ASSERT_EQUAL_UINT(1 + 3 * StartupProbePolicy::kMaxAttempts, stops);
    TEST_ASSERT_EQUAL_UINT(StartupProbePolicy::kMaxAttempts, resets);
    TEST_ASSERT_FALSE(rig.manager.setAscEnabled(false));
    const auto exhausted_writes = writes.size();
    rig.run(120000);
    TEST_ASSERT_EQUAL_UINT(exhausted_writes, writes.size());
    TEST_ASSERT_FALSE(rig.manager.isOk());
}

void test_sen66_recovery_retries_when_asc_cannot_be_verified() {
    ManagerRig rig;
    rig.boot();
    I2cMock::setCommandFailure(addr, Config::SEN66_CMD_STOP, true);
    TEST_ASSERT_FALSE(rig.manager.setAscEnabled(false));
    TEST_ASSERT_FALSE(rig.manager.isOk());
    I2cMock::setCommandFailure(addr, Config::SEN66_CMD_STOP, false);
    I2cMock::setCommandFailure(addr, Config::SEN66_CMD_ASC, true);
    rig.run(8000);
    TEST_ASSERT_FALSE(rig.manager.isOk());
    TEST_ASSERT_EQUAL_UINT32(1, I2cMock::sensorCommandCount(addr, Config::SEN66_CMD_START));
    I2cMock::setCommandFailure(addr, Config::SEN66_CMD_ASC, false);
    rig.run(8000);
    TEST_ASSERT_TRUE(rig.manager.isOk());
    TEST_ASSERT_TRUE(rig.data.co2_valid);
}

void test_sen66_frc_requires_three_minutes_since_each_start_across_wrap() {
    I2cMock::setDevicePresent(addr, true);
    I2cMock::trackSen6xAscWrites();
    setWord(Config::SEN66_CMD_ASC, 1);
    setWord(Config::SEN66_CMD_FRC, 0x8000);
    RealSen66 sensor;
    sensor.begin();

    // Exercise a low 32-bit clock that wraps during the first measurement,
    // then prove a restart resets the FRC timer at uptime beyond 49 days.
    setMillis((uint64_t{1} << 32) - 180000);
    TEST_ASSERT_TRUE(sensor.start(true));
    uint64_t started = MonotonicClock::millis64();
    uint16_t correction = 0;
    setMillis(started + 179000);
    const auto before_early_frc = I2cMock::transactionCount();
    TEST_ASSERT_FALSE_MESSAGE(sensor.calibrateFRC(420, false, 0, correction), "FRC at 179 s");
    TEST_ASSERT_EQUAL_UINT32(before_early_frc, I2cMock::transactionCount());
    TEST_ASSERT_TRUE(sensor.measuring_);
    setMillis(started + 181000);
    TEST_ASSERT_TRUE(sensor.calibrateFRC(420, false, 0, correction));
    TEST_ASSERT_EQUAL_HEX16(0x8000, correction);
    TEST_ASSERT_TRUE(MonotonicClock::millis64() > uint64_t{49} * 24 * 60 * 60 * 1000);

    started = MonotonicClock::millis64();
    setMillis(started + 179000);
    const auto before_second_frc = I2cMock::transactionCount();
    TEST_ASSERT_FALSE_MESSAGE(sensor.calibrateFRC(420, false, 0, correction),
                              "FRC at 179 s after the previous FRC restarted measurement");
    TEST_ASSERT_EQUAL_UINT32(before_second_frc, I2cMock::transactionCount());
    setMillis(started + 181000);
    TEST_ASSERT_TRUE(sensor.calibrateFRC(420, false, 0, correction));

    advanceMillis(179000);
    setMillis(MonotonicClock::millis64() + (uint64_t{1} << 32));
    TEST_ASSERT_TRUE_MESSAGE(sensor.calibrateFRC(420, false, 0, correction),
                             "continuous measurement can exceed the 32-bit clock's period");
}

void test_sen66_manager_frc_restarts_warmup_after_cooperative_start() {
    ManagerRig rig;
    rig.begin();
    uint16_t correction = 0;
    const auto rejectWithoutI2c = [&](const char *when) {
        const auto transactions = I2cMock::transactionCount();
        TEST_ASSERT_FALSE_MESSAGE(rig.manager.calibrateFrc(420, false, 0, correction), when);
        TEST_ASSERT_EQUAL_UINT32(transactions, I2cMock::transactionCount());
    };

    setMillis(2000);
    rejectWithoutI2c("FRC at 2 s after boot");

    setMillis(rig.manager.sen66NextRetryMsForTest());
    for (unsigned i = 0; i < 90 && !rig.manager.isOk(); ++i) rig.poll();
    TEST_ASSERT_TRUE(rig.manager.isOk());
    const auto first_start = lastStartWriteMs();
    TEST_ASSERT_TRUE(first_start > 0);
    TEST_ASSERT_TRUE(getMillis() < first_start + 2000);
    setMillis(first_start + 2000);
    rejectWithoutI2c("FRC at 2 s after the initial cooperative Start");

    setMillis(first_start + 180000);
    I2cMock::setCommandFailure(addr, Config::SEN66_CMD_STOP, true);
    TEST_ASSERT_FALSE(rig.manager.setAscEnabled(false));
    TEST_ASSERT_FALSE(rig.manager.isOk());
    I2cMock::setCommandFailure(addr, Config::SEN66_CMD_STOP, false);
    assertManagerRecovers(rig);
    const auto recovered_start = lastStartWriteMs();
    TEST_ASSERT_TRUE(recovered_start > first_start + 180000);
    rejectWithoutI2c("FRC immediately after cooperative recovery");
    setMillis(recovered_start + 179999);
    rejectWithoutI2c("FRC at 179999 ms after the recovery Start");
    setMillis(recovered_start + 180000);
    TEST_ASSERT_TRUE(rig.manager.calibrateFrc(420, false, 0, correction));
    TEST_ASSERT_EQUAL_HEX16(0x8000, correction);
}

void test_sen66_frc_ffff_is_rejected_and_measurements_resume() {
    ManagerRig rig;
    rig.boot();
    advanceMillis(181000);
    setWord(Config::SEN66_CMD_FRC, 0xFFFF);
    uint16_t correction = 0;
    TEST_ASSERT_FALSE_MESSAGE(rig.manager.calibrateFrc(420, false, 0, correction),
                              "SEN66 reports failed FRC as 0xFFFF");
    TEST_ASSERT_EQUAL_HEX16(0xFFFF, correction);
    TEST_ASSERT_TRUE(rig.manager.isOk());
    TEST_ASSERT_EQUAL_UINT32(1, I2cMock::sensorCommandCount(addr, Config::SEN66_CMD_STOP));
    TEST_ASSERT_EQUAL_UINT32(1, I2cMock::sensorCommandCount(addr, Config::SEN66_CMD_FRC));
    TEST_ASSERT_EQUAL_UINT32(2, I2cMock::sensorCommandCount(addr, Config::SEN66_CMD_START));
    rig.data = {};
    rig.run(5000);
    TEST_ASSERT_TRUE(rig.data.co2_valid);
    TEST_ASSERT_FALSE_MESSAGE(rig.data.temp_valid, "temperature is held back after the restart");
    TEST_ASSERT_TRUE(rig.data.voc_valid);
    TEST_ASSERT_TRUE(rig.data.nox_valid);
    rig.settle();
    TEST_ASSERT_TRUE(rig.data.temp_valid);
    TEST_ASSERT_TRUE(rig.data.hum_valid);
}

void test_sen66_voc_reset_is_cooperative_and_waits_for_stop() {
    ManagerRig rig;
    TEST_ASSERT_TRUE(rig.storage.saveVocState(saved_voc, sizeof(saved_voc)));
    I2cMock::enableSen6xBusyTiming();
    rig.boot();
    TEST_ASSERT_EQUAL_UINT32(1, I2cMock::sensorCommandCount(addr, Config::SEN66_CMD_VOC_STATE));

    // Make hourly VOC persistence due during the reset.
    const uint16_t voc_words[] = {0x0910, 0x1112, 0x1314, 0x1516};
    setWords(Config::SEN66_CMD_VOC_STATE, voc_words, 4);
    setMillis(lastStartWriteMs() + Config::SEN66_VOC_STATE_SAVE_MS - 200);
    rig.poll();
    TEST_ASSERT_TRUE(rig.data.voc_valid);
    TEST_ASSERT_TRUE(rig.data.nox_valid);
    const auto request_ms = getMillis();
    const auto transactions = I2cMock::transactionCount();
    const auto &writes = I2cMock::sen6xWrites();
    const auto first_reset_write = writes.size();
    TEST_ASSERT_TRUE(rig.manager.resetVocState(rig.storage, Config::SEN66_START_RETRY_MS));
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(transactions, I2cMock::transactionCount(),
                                     "the button must issue no I2C transaction");
    TEST_ASSERT_EQUAL_UINT64_MESSAGE(request_ms, getMillis(), "the button must not wait");
    uint8_t stored[sizeof(saved_voc)]{};
    TEST_ASSERT_FALSE(rig.storage.loadVocState(stored, sizeof(stored)));

    setWord(Config::SEN66_CMD_DATA_READY, 0);
    const auto first_poll = rig.manager.poll(rig.data, rig.storage, rig.history, rig.asc);
    TEST_ASSERT_TRUE(first_poll.data_changed);
    TEST_ASSERT_FALSE(rig.data.voc_valid);
    TEST_ASSERT_FALSE(rig.data.nox_valid);
    rig.run(100);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(first_reset_write + 1, writes.size(),
                                   "Stop must be written within 100 ms of the button");
    TEST_ASSERT_TRUE(writes[first_reset_write].at_ms - request_ms <= 100);
    TEST_ASSERT_FALSE(rig.storage.loadVocState(stored, sizeof(stored)));
    TEST_ASSERT_FALSE(rig.data.voc_valid);
    TEST_ASSERT_FALSE(rig.data.nox_valid);
    const auto deadline = getMillis() + 6000;
    while (!rig.manager.isOk() && getMillis() < deadline) {
        rig.poll();
        TEST_ASSERT_FALSE(rig.data.voc_valid);
        TEST_ASSERT_FALSE(rig.data.nox_valid);
    }
    TEST_ASSERT_TRUE(writes.size() >= first_reset_write + 4);
    const auto &stop = writes[first_reset_write];
    const auto &reset = writes[first_reset_write + 1];
    const auto &config = writes[first_reset_write + 2];
    const auto stop_to_reset_ms = reset.at_ms - stop.at_ms;
    const auto reset_to_config_ms = config.at_ms - reset.at_ms;
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(Config::SEN66_CMD_STOP, stop.command, "Stop must be first");
    TEST_ASSERT_EQUAL_HEX16(Config::SEN66_CMD_DEVICE_RESET, reset.command);
    TEST_ASSERT_TRUE_MESSAGE(stop_to_reset_ms >= 1400, "Stop to Device Reset < 1400 ms");
    TEST_ASSERT_EQUAL_HEX16(Config::SEN66_CMD_TEMP_OFFSET, config.command);
    TEST_ASSERT_TRUE_MESSAGE(reset_to_config_ms >= 1200, "Device Reset to config < 1200 ms");
    TEST_ASSERT_TRUE(rig.manager.isOk());
    const auto config_ms = config.at_ms;
    rig.run(1500);
    TEST_ASSERT_FALSE(rig.data.voc_valid);
    TEST_ASSERT_FALSE(rig.data.nox_valid);
    TEST_ASSERT_EQUAL_UINT32(1, I2cMock::sensorCommandCount(addr, Config::SEN66_CMD_STOP));
    TEST_ASSERT_EQUAL_UINT32(1, I2cMock::sensorCommandCount(addr, Config::SEN66_CMD_DEVICE_RESET));
    TEST_ASSERT_EQUAL_UINT32(2, I2cMock::sensorCommandCount(addr, Config::SEN66_CMD_START));
    TEST_ASSERT_TRUE(lastStartWriteMs() > config_ms);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(1, I2cMock::sensorCommandCount(addr, Config::SEN66_CMD_VOC_STATE),
                                     "the only 0x6181 must be the restore at boot");
    TEST_ASSERT_FALSE(rig.storage.loadVocState(stored, sizeof(stored)));

    setWord(Config::SEN66_CMD_DATA_READY, 1);
    for (unsigned i = 0; i < 75 && !rig.data.voc_valid; ++i) rig.poll();
    TEST_ASSERT_TRUE(rig.data.voc_valid);
    TEST_ASSERT_TRUE(rig.data.nox_valid);
    TEST_ASSERT_EQUAL_UINT32(0, I2cMock::sen6xBusyRejections());
    printf("SEN66 button reset: Stop to Reset %llu ms, Reset to config %llu ms, busy rejects %u\n",
           static_cast<unsigned long long>(stop_to_reset_ms),
           static_cast<unsigned long long>(reset_to_config_ms),
           unsigned(I2cMock::sen6xBusyRejections()));
}

void test_sen66_voc_reset_retries_after_reset_nack() {
    ManagerRig rig;
    rig.boot();
    I2cMock::setCommandFailure(addr, Config::SEN66_CMD_DEVICE_RESET, true);
    TEST_ASSERT_TRUE_MESSAGE(rig.manager.resetVocState(rig.storage, 1000),
                             "the button must accept the request before the reset write");
    const auto &writes = I2cMock::sen6xWrites();
    const auto first = writes.size();
    for (unsigned i = 0; i < 200 && writes.size() < first + 2; ++i) rig.poll();
    TEST_ASSERT_EQUAL_UINT(first + 2, writes.size());
    TEST_ASSERT_EQUAL_HEX16(Config::SEN66_CMD_STOP, writes[first].command);
    TEST_ASSERT_EQUAL_HEX16(Config::SEN66_CMD_DEVICE_RESET, writes[first + 1].command);
    TEST_ASSERT_FALSE(rig.manager.isOk());
    TEST_ASSERT_FALSE(rig.data.voc_valid);
    TEST_ASSERT_FALSE(rig.data.nox_valid);

    I2cMock::setCommandFailure(addr, Config::SEN66_CMD_DEVICE_RESET, false);
    rig.run(6000);
    TEST_ASSERT_TRUE(rig.manager.isOk());
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(2, I2cMock::sensorCommandCount(addr, Config::SEN66_CMD_DEVICE_RESET),
                                     "the next attempt must still perform Device Reset");
    TEST_ASSERT_EQUAL_HEX16(Config::SEN66_CMD_STOP, writes[first + 2].command);
    TEST_ASSERT_EQUAL_HEX16(Config::SEN66_CMD_DEVICE_RESET, writes[first + 3].command);
    TEST_ASSERT_TRUE(writes[first + 3].at_ms - writes[first + 2].at_ms >= 1400);
    TEST_ASSERT_TRUE(rig.data.voc_valid);
    TEST_ASSERT_TRUE(rig.data.nox_valid);
}

void test_sen66_voc_reset_retries_after_start_nack() {
    ManagerRig rig;
    rig.boot();
    I2cMock::setCommandFailure(addr, Config::SEN66_CMD_START, true);
    TEST_ASSERT_TRUE(rig.manager.resetVocState(rig.storage, 1000));
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, I2cMock::sensorCommandCount(addr, Config::SEN66_CMD_DEVICE_RESET),
                                     "Device Reset runs after the button returns");
    for (unsigned i = 0; i < 250 &&
         I2cMock::sensorCommandCount(addr, Config::SEN66_CMD_START) == 1; ++i) rig.poll();
    TEST_ASSERT_EQUAL_UINT32(2, I2cMock::sensorCommandCount(addr, Config::SEN66_CMD_START));
    TEST_ASSERT_FALSE(rig.manager.isOk());
    TEST_ASSERT_FALSE(rig.data.voc_valid);
    TEST_ASSERT_FALSE(rig.data.nox_valid);

    I2cMock::setCommandFailure(addr, Config::SEN66_CMD_START, false);
    rig.run(6000);
    TEST_ASSERT_TRUE(rig.manager.isOk());
    TEST_ASSERT_EQUAL_UINT32(2, I2cMock::sensorCommandCount(addr, Config::SEN66_CMD_STOP));
    TEST_ASSERT_EQUAL_UINT32(2, I2cMock::sensorCommandCount(addr, Config::SEN66_CMD_DEVICE_RESET));
    TEST_ASSERT_EQUAL_UINT32(3, I2cMock::sensorCommandCount(addr, Config::SEN66_CMD_START));
    TEST_ASSERT_TRUE(rig.data.voc_valid);
    TEST_ASSERT_TRUE(rig.data.nox_valid);
}

void test_sen66_voc_reset_disconnected_sensor_exhausts_stop_retries() {
    ManagerRig rig;
    rig.boot();
    I2cMock::setDevicePresent(addr, false);
    TEST_ASSERT_TRUE_MESSAGE(rig.manager.resetVocState(rig.storage, 1000),
                             "a live driver can queue reset even if its next write will fail");
    const auto &writes = I2cMock::sen6xWrites();
    const auto first = writes.size();
    rig.run(120000);
    TEST_ASSERT_FALSE(rig.manager.isOk());
    TEST_ASSERT_FALSE(rig.data.voc_valid);
    TEST_ASSERT_FALSE(rig.data.nox_valid);
    auto next = first;
    for (unsigned attempt = 0; attempt < StartupProbePolicy::kMaxAttempts; ++attempt) {
        for (unsigned stop = 0; stop < 3; ++stop) {
            TEST_ASSERT_TRUE(next < writes.size());
            TEST_ASSERT_EQUAL_HEX16(Config::SEN66_CMD_STOP, writes[next++].command);
        }
        // The first attempt starts from a known measuring state. Only the later
        // attempts have ambiguous state and use the existing emergency Reset.
        if (attempt > 0) {
            TEST_ASSERT_TRUE(next < writes.size());
            TEST_ASSERT_EQUAL_HEX16(Config::SEN66_CMD_DEVICE_RESET, writes[next++].command);
        }
    }
    TEST_ASSERT_EQUAL_UINT(next, writes.size());
    TEST_ASSERT_FALSE(rig.manager.resetVocState(rig.storage, 0));
    rig.run(120000);
    TEST_ASSERT_EQUAL_UINT(next, writes.size());
}

void test_sen66_voc_reset_refuses_busy_or_unhealthy_driver() {
    ManagerRig rig;
    TEST_ASSERT_TRUE(rig.storage.saveVocState(saved_voc, sizeof(saved_voc)));
    rig.boot();
    const auto rejectWithoutSideEffects = [&](uint32_t expected_wait_ms) {
        const auto now = getMillis();
        const auto transactions = I2cMock::transactionCount();
        TEST_ASSERT_FALSE(rig.manager.resetVocState(rig.storage, 1000));
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(expected_wait_ms, getMillis() - now,
                                         "only an occupied bus consumes the control wait budget");
        TEST_ASSERT_EQUAL_UINT32(transactions, I2cMock::transactionCount());
        uint8_t stored[sizeof(saved_voc)]{};
        TEST_ASSERT_TRUE(rig.storage.loadVocState(stored, sizeof(stored)));
        TEST_ASSERT_EQUAL_MEMORY(saved_voc, stored, sizeof(stored));
    };
    rig.manager.setSharedI2cActiveUsersForTest(1);
    rejectWithoutSideEffects(500);
    rig.manager.setSharedI2cActiveUsersForTest(0);
    TEST_ASSERT_TRUE(rig.manager.isOk());

    I2cMock::setCommandFailure(addr, Config::SEN66_CMD_STOP, true);
    TEST_ASSERT_FALSE(rig.manager.setAscEnabled(false));
    TEST_ASSERT_FALSE(rig.manager.isOk());
    rejectWithoutSideEffects(0);
    for (unsigned i = 0; i < 150 && !rig.manager.isBusy(); ++i) rig.poll();
    TEST_ASSERT_TRUE(rig.manager.isBusy());
    rejectWithoutSideEffects(0);
}

void test_sen66_voc_reset_keeps_temperature_humidity_and_pm_until_restart() {
    for (const uint32_t phase_ms : {0U, 300U, 600U, 900U}) {
        setUp();
        I2cMock::enableSen6xBusyTiming();
        ManagerRig rig;
        rig.boot();
        advanceMillis(Config::SEN6X_CLIMATE_SETTLE_MS);
        const auto reads_before_poll = I2cMock::sensorCommandCount(addr, Config::SEN66_CMD_READ_VALUES);
        rig.manager.poll(rig.data, rig.storage, rig.history, rig.asc);
        const auto reads_before_reset = I2cMock::sensorCommandCount(addr, Config::SEN66_CMD_READ_VALUES);
        TEST_ASSERT_EQUAL_UINT32(reads_before_poll + 1, reads_before_reset);
        const auto environmentValid = [&] {
            return rig.data.temp_valid && rig.data.hum_valid && rig.data.pm_valid &&
                   rig.data.pm05_valid && rig.data.pm1_valid && rig.data.pm25_valid &&
                   rig.data.pm4_valid && rig.data.pm10_valid;
        };
        TEST_ASSERT_TRUE(environmentValid());
        TEST_ASSERT_TRUE(rig.data.voc_valid);
        TEST_ASSERT_TRUE(rig.data.nox_valid);

        advanceMillis(phase_ms);
        const auto request_ms = getMillis();
        const auto &writes = I2cMock::sen6xWrites();
        const auto first_reset_write = writes.size();
        TEST_ASSERT_TRUE(rig.manager.resetVocState(rig.storage, Config::SEN66_START_RETRY_MS));
        setWord(Config::SEN66_CMD_DATA_READY, 0);
        uint64_t start_ms = 0;
        uint32_t first_frame_ms = 0;
        uint32_t first_invalid_ms = 0;
        while (getMillis() - request_ms < 8000) {
            if (start_ms != 0 && getMillis() >= start_ms + 1100) {
                setWord(Config::SEN66_CMD_DATA_READY, 1);
            }
            rig.manager.poll(rig.data, rig.storage, rig.history, rig.asc);
            const auto now = getMillis();
            const auto last_start_ms = lastStartWriteMs();
            if (last_start_ms >= request_ms && start_ms == 0) {
                start_ms = last_start_ms;
                TEST_ASSERT_FALSE_MESSAGE(rig.data.temp_valid, "temperature must clear in the poll that sends START");
                TEST_ASSERT_FALSE(rig.data.hum_valid);
                TEST_ASSERT_FALSE(rig.data.pm_valid);
                TEST_ASSERT_FALSE(rig.data.pm05_valid);
                TEST_ASSERT_FALSE(rig.data.pm1_valid);
                TEST_ASSERT_FALSE(rig.data.pm25_valid);
                TEST_ASSERT_FALSE(rig.data.pm4_valid);
                TEST_ASSERT_FALSE(rig.data.pm10_valid);
            }
            if (!environmentValid() && first_invalid_ms == 0) first_invalid_ms = now;
            if (I2cMock::sensorCommandCount(addr, Config::SEN66_CMD_READ_VALUES) > reads_before_reset) {
                first_frame_ms = now;
                break;
            }
            TEST_ASSERT_FALSE(rig.data.voc_valid);
            TEST_ASSERT_FALSE(rig.data.nox_valid);
            advanceMillis(20);
        }
        TEST_ASSERT_TRUE_MESSAGE(start_ms != 0 && first_frame_ms != 0, "expected Start and a fresh frame");
        const auto &stop = writes[first_reset_write];
        const auto &reset = writes[first_reset_write + 1];
        TEST_ASSERT_EQUAL_HEX16(Config::SEN66_CMD_STOP, stop.command);
        TEST_ASSERT_EQUAL_HEX16(Config::SEN66_CMD_DEVICE_RESET, reset.command);
        printf("SEN66 VOC phase=%u ms: Stop=+%llu ms, Device Reset=+%llu ms, Start=+%llu ms, "
               "first frame=+%u ms, first invalid temperature/humidity/PM=+%u ms (0 means none)\n",
               unsigned(phase_ms), static_cast<unsigned long long>(stop.at_ms - request_ms),
               static_cast<unsigned long long>(reset.at_ms - request_ms),
               static_cast<unsigned long long>(start_ms - request_ms),
               unsigned(first_frame_ms - request_ms),
               unsigned(first_invalid_ms ? first_invalid_ms - request_ms : 0));
        // The values from before the reset stay on show while the sensor is
        // stopped, reset and configured; the new START then holds them back.
        TEST_ASSERT_TRUE_MESSAGE(first_invalid_ms != 0,
                                 "the restart must hold temperature, humidity and PM back");
        TEST_ASSERT_TRUE_MESSAGE(first_invalid_ms >= start_ms,
                                 "temperature, humidity and PM must stay valid until the restart");
        TEST_ASSERT_FALSE(environmentValid());
        TEST_ASSERT_TRUE(rig.data.co2_valid);
        TEST_ASSERT_TRUE(rig.data.voc_valid);
        TEST_ASSERT_TRUE(rig.data.nox_valid);
        TEST_ASSERT_EQUAL_UINT32(0, I2cMock::sen6xBusyRejections());
        setWord(Config::SEN66_CMD_DATA_READY, 1);
        rig.settle();
        TEST_ASSERT_TRUE_MESSAGE(environmentValid(), "values return once the sensor has settled");
    }
}

void test_sen66_busy_timing_during_start_poll_and_live_controls() {
    I2cMock::enableSen6xBusyTiming();
    ManagerRig rig;
    rig.boot();
    const auto start_rejections = I2cMock::sen6xBusyRejections();
    rig.run(60000);
    const auto poll_rejections = I2cMock::sen6xBusyRejections() - start_rejections;
    const bool asc_ok = rig.manager.setAscEnabled(false);
    const auto asc_rejections = I2cMock::sen6xBusyRejections() - start_rejections - poll_rejections;
    advanceMillis(181000);
    uint16_t correction = 0;
    const bool frc_ok = rig.manager.calibrateFrc(420, true, 1000, correction);
    const auto after_frc = I2cMock::sen6xBusyRejections();
    const bool reset_ok = rig.manager.resetVocState(rig.storage, 1000);
    rig.run(6000);
    const auto reset_rejections = I2cMock::sen6xBusyRejections() - after_frc;
    printf("SEN66 startup: %u, minute of polls: %u, ASC: %u, FRC: %u, VOC reset: %u busy rejections\n",
           unsigned(start_rejections), unsigned(poll_rejections), unsigned(asc_rejections),
           unsigned(after_frc - start_rejections - poll_rejections - asc_rejections),
           unsigned(reset_rejections));
    TEST_ASSERT_EQUAL_UINT(0, I2cMock::sen6xBusyRejections());
    TEST_ASSERT_TRUE(asc_ok);
    TEST_ASSERT_TRUE(frc_ok);
    TEST_ASSERT_TRUE(reset_ok);
}

void test_sen66_humidity_offset_preserves_validity_only_for_in_range_raw_values() {
    ManagerRig rig;
    rig.boot(10);
    rig.settle();
    setMeasurements(9500);
    rig.run(2000);
    TEST_ASSERT_TRUE_MESSAGE(rig.data.hum_valid, "95% RH plus 10% must stay valid");
    TEST_ASSERT_EQUAL_FLOAT(100, rig.data.humidity);

    rig.manager.setOffsets(0, -10);
    setMeasurements(300);
    rig.run(2000);
    TEST_ASSERT_TRUE(rig.data.hum_valid);
    TEST_ASSERT_EQUAL_FLOAT(0, rig.data.humidity);

    for (uint16_t invalid : {0x7FFF, 10500, 0xFFFF}) {
        rig.manager.setOffsets(0, invalid == 10500 ? -10 : 10);
        setMeasurements(invalid);
        rig.run(2000);
        TEST_ASSERT_FALSE(rig.data.hum_valid);
    }

    rig.manager.setOffsets(0, NAN);
    setMeasurements(5000);
    rig.run(2000);
    TEST_ASSERT_FALSE(rig.data.hum_valid);
}

namespace {

unsigned commandCount(uint16_t command) {
    return I2cMock::sensorCommandCount(addr, command);
}

void pollUntilReady(ManagerRig &rig, uint32_t limit_ms) {
    const auto started = getMillis();
    while (!rig.manager.isOk() && getMillis() - started < limit_ms) {
        const auto pass = getMillis();
        rig.poll();
        TEST_ASSERT_EQUAL_UINT64(pass + 20, getMillis());
    }
    TEST_ASSERT_TRUE(rig.manager.isOk());
}

void checkAscDuringSen66VocReset(bool initial, std::initializer_list<bool> settings,
                               uint16_t phase_command = Config::SEN66_CMD_STOP) {
    I2cMock::resetSen6xAscOnDeviceReset();
    I2cMock::enableSen6xBusyTiming();
    ManagerRig rig;
    rig.asc = initial;
    rig.boot();
    const auto starts = commandCount(Config::SEN66_CMD_START);
    const auto resets = commandCount(Config::SEN66_CMD_DEVICE_RESET);
    const auto phase_count = commandCount(phase_command);
    TEST_ASSERT_TRUE(rig.manager.resetVocState(rig.storage, Config::SEN66_START_RETRY_MS));
    const auto began = getMillis();
    while (commandCount(phase_command) == phase_count && getMillis() - began < 5000) rig.poll();
    TEST_ASSERT_EQUAL_UINT32(phase_count + 1, commandCount(phase_command));
    TEST_ASSERT_FALSE(rig.manager.isOk());
    const auto changed_at = getMillis();
    for (bool setting : settings) {
        rig.asc = setting;
        rig.poll();
    }
    const bool after_start = phase_command == Config::SEN66_CMD_START;
    pollUntilReady(rig, 15000 - (getMillis() - changed_at));
    if (after_start) {
        printf("SEN66 ASC after Start: complete in %u ms\n", unsigned(getMillis() - 20 - changed_at));
    }
    TEST_ASSERT_EQUAL_UINT16(rig.asc, I2cMock::sen6xAscWord());
    TEST_ASSERT_EQUAL_UINT32(starts + (after_start ? 2 : 1), commandCount(Config::SEN66_CMD_START));
    TEST_ASSERT_EQUAL_UINT32(resets + 1, commandCount(Config::SEN66_CMD_DEVICE_RESET));
    TEST_ASSERT_EQUAL_UINT32(0, I2cMock::sen6xBusyRejections());
}

void useSen69c(ManagerRig &rig) {
    I2cMock::resetSen6xAscOnDeviceReset();
    rig.begin(0, true);
}

} // namespace

void test_sen66_applies_asc_turned_off_during_voc_reset() {
    checkAscDuringSen66VocReset(true, {false});
}

void test_sen66_applies_asc_turned_on_during_voc_reset() {
    checkAscDuringSen66VocReset(false, {true});
}

void test_sen66_uses_latest_of_two_asc_updates_before_start() {
    I2cMock::resetSen6xAscOnDeviceReset();
    I2cMock::enableSen6xBusyTiming();
    ManagerRig rig;
    rig.boot();
    const auto starts = commandCount(0x0021);
    TEST_ASSERT_TRUE(rig.manager.resetVocState(rig.storage, Config::SEN66_START_RETRY_MS));
    rig.run(200);
    rig.asc = false;
    const auto changed_at = getMillis();
    while (I2cMock::sen6xAscWord() != 0 && getMillis() - changed_at < 5000) rig.poll();
    TEST_ASSERT_EQUAL_UINT16(0, I2cMock::sen6xAscWord());
    TEST_ASSERT_EQUAL_UINT32(starts, commandCount(0x0021));
    rig.asc = true;
    pollUntilReady(rig, 5000);
    TEST_ASSERT_EQUAL_UINT16(1, I2cMock::sen6xAscWord());
    TEST_ASSERT_EQUAL_UINT32(starts + 1, commandCount(0x0021));
    TEST_ASSERT_EQUAL_UINT32(1, commandCount(0xD304));
    TEST_ASSERT_EQUAL_UINT32(0, I2cMock::sen6xBusyRejections());
}

void test_sen66_restarts_without_reset_if_asc_changes_after_start_write() {
    checkAscDuringSen66VocReset(true, {false}, Config::SEN66_CMD_START);
}

void test_sen69c_uses_latest_asc_during_voc_restart() {
    ManagerRig rig;
    useSen69c(rig);
    pollUntilReady(rig, 12000);
    setMillis(lastStartWriteMs() + 24000);
    TEST_ASSERT_TRUE(rig.manager.resetVocState(rig.storage, Config::SEN66_START_RETRY_MS));
    setMillis(rig.manager.sen66NextRetryMsForTest());
    const auto resets = commandCount(0xD304);
    const auto starts = commandCount(0x0021);
    const auto before = getMillis();
    while (commandCount(0xD304) == resets && getMillis() - before < 5000) rig.poll();
    TEST_ASSERT_EQUAL_UINT32(resets + 1, commandCount(0xD304));
    TEST_ASSERT_FALSE(rig.manager.isOk());
    rig.asc = false;
    pollUntilReady(rig, 5000);
    TEST_ASSERT_EQUAL_UINT16(0, I2cMock::sen6xAscWord());
    TEST_ASSERT_EQUAL_UINT32(starts + 1, commandCount(0x0021));
    TEST_ASSERT_EQUAL_UINT32(resets + 1, commandCount(0xD304));
}

void test_sen69c_applies_asc_changed_at_15_seconds_after_warm_reboot() {
    boot_reset_reason = ESP_RST_SW;
    boot_peripherals_cold_start = false;
    ManagerRig rig;
    useSen69c(rig);
    rig.run(15000);
    TEST_ASSERT_FALSE(rig.manager.isOk());
    TEST_ASSERT_EQUAL_UINT32(0, commandCount(0x0104));
    rig.asc = false;
    pollUntilReady(rig, 35000);
    TEST_ASSERT_EQUAL_UINT16(0, I2cMock::sen6xAscWord());
    TEST_ASSERT_EQUAL_UINT32(1, commandCount(0x0021));
    TEST_ASSERT_EQUAL_UINT32(1, commandCount(0xD304));
}

void test_sen69c_post_start_asc_waits_for_conditioning_and_avoids_reset() {
    ManagerRig rig;
    useSen69c(rig);
    I2cMock::enableSen6xBusyTiming();
    while (commandCount(0x0021) == 0 && getMillis() < 12000) rig.poll();
    TEST_ASSERT_EQUAL_UINT32(1, commandCount(0x0021));
    TEST_ASSERT_FALSE(rig.manager.isOk());
    const auto start = lastStartWriteMs();
    const auto changed_at = getMillis();
    rig.asc = false;
    while (getMillis() < start + 24000) rig.poll();
    TEST_ASSERT_EQUAL_UINT32(0, commandCount(0x0104));
    pollUntilReady(rig, 5000);
    printf("SEN69C ASC after Start: complete in %u ms\n", unsigned(getMillis() - 20 - changed_at));
    TEST_ASSERT_EQUAL_UINT16(0, I2cMock::sen6xAscWord());
    TEST_ASSERT_EQUAL_UINT32(1, commandCount(0x0104));
    TEST_ASSERT_EQUAL_UINT32(2, commandCount(0x0021));
    TEST_ASSERT_EQUAL_UINT32(1, commandCount(0xD304));
    TEST_ASSERT_EQUAL_UINT32(0, I2cMock::sen6xBusyRejections());
}

void test_sen6x_uses_asc_selected_before_start() {
    for (bool sen69c : {false, true}) {
        I2cMock::reset();
        setMillis(0);
        ManagerRig rig;
        rig.asc = false;
        rig.begin(0, sen69c);
        pollUntilReady(rig, 12000);
        TEST_ASSERT_EQUAL_UINT16(0, I2cMock::sen6xAscWord());
        TEST_ASSERT_EQUAL_UINT32(1, commandCount(0x0021));
    }
}

namespace {
void checkPressureAfterDeviceReset(bool cooperative) {
    I2cMock::setDevicePresent(addr, true);
    setMillis(100);
    RealSen66 sensor;
    sensor.begin();
    TEST_ASSERT_TRUE(sensor.start(true));
    sensor.updatePressure(968);
    TEST_ASSERT_EQUAL_UINT32(1, commandCount(Config::SEN66_CMD_AMBIENT_PRESSURE));
    if (cooperative) {
        StorageManager storage;
        sensor.requestVocReset(storage);
        sensor.beginLateStart(true);
        for (unsigned i = 0; i < 300 && sensor.isBusy(); ++i) {
            sensor.pollLateStart(millis());
            advanceMillis(20);
        }
        TEST_ASSERT_TRUE(sensor.isOk());
    } else {
        TEST_ASSERT_TRUE(sensor.stop());
        TEST_ASSERT_TRUE(sensor.deviceReset());
        TEST_ASSERT_TRUE(sensor.start(true));
    }
    TEST_ASSERT_EQUAL_UINT32(1, commandCount(Config::SEN66_CMD_DEVICE_RESET));
    TEST_ASSERT_EQUAL_UINT32(1, commandCount(Config::SEN66_CMD_AMBIENT_PRESSURE));
    sensor.updatePressure(969);
    TEST_ASSERT_EQUAL_UINT32(2, commandCount(Config::SEN66_CMD_AMBIENT_PRESSURE));
    sensor.updatePressure(970);
    TEST_ASSERT_EQUAL_UINT32(2, commandCount(Config::SEN66_CMD_AMBIENT_PRESSURE));
}
} // namespace

void test_sen66_resends_pressure_after_cooperative_device_reset() {
    checkPressureAfterDeviceReset(true);
}

void test_sen66_resends_pressure_after_direct_device_reset() {
    checkPressureAfterDeviceReset(false);
}

void test_sen66_frc_pressure_failure_keeps_measurement_running() {
    ManagerRig rig;
    rig.boot();
    advanceMillis(180000);
    I2cMock::setCommandFailure(addr, Config::SEN66_CMD_AMBIENT_PRESSURE, true);
    uint16_t correction = 0;
    TEST_ASSERT_FALSE(rig.manager.calibrateFrc(420, true, 968, correction));
    TEST_ASSERT_EQUAL_UINT32(1, commandCount(Config::SEN66_CMD_AMBIENT_PRESSURE));
    TEST_ASSERT_EQUAL_UINT32(0, commandCount(Config::SEN66_CMD_STOP));
    TEST_ASSERT_EQUAL_UINT32(0, commandCount(Config::SEN66_CMD_FRC));
    TEST_ASSERT_TRUE(rig.manager.isOk());
    rig.data = {};
    rig.run(2000);
    TEST_ASSERT_EQUAL_UINT32(1, commandCount(Config::SEN66_CMD_START));
    TEST_ASSERT_TRUE(rig.data.co2_valid);
    I2cMock::setCommandFailure(addr, Config::SEN66_CMD_AMBIENT_PRESSURE, false);
    const auto next_write = I2cMock::sen6xWrites().size();
    TEST_ASSERT_TRUE(rig.manager.calibrateFrc(420, true, 968, correction));
    const auto &writes = I2cMock::sen6xWrites();
    TEST_ASSERT_EQUAL_HEX16(Config::SEN66_CMD_AMBIENT_PRESSURE, writes[next_write].command);
    TEST_ASSERT_EQUAL_HEX16(Config::SEN66_CMD_STOP, writes[next_write + 1].command);
    TEST_ASSERT_GREATER_OR_EQUAL_UINT64(20, writes[next_write + 1].at_ms - writes[next_write].at_ms);
}

namespace {
bool environmentValid(const SensorData &data) {
    return data.temp_valid && data.hum_valid && data.pm_valid && data.pm05_valid &&
           data.pm1_valid && data.pm25_valid && data.pm4_valid && data.pm10_valid;
}

struct VocResetTiming {
    uint32_t frame_delay_ms;
    uint32_t maximum_age_ms;
    bool hid_environment; // Before the restart; afterwards the hold applies.
};

VocResetTiming measureVocReset(bool asc, uint32_t press_phase, uint32_t pass_ms) {
    setUp();
    I2cMock::resetSen6xAscOnDeviceReset();
    I2cMock::enableSen6xBusyTiming();
    ManagerRig rig;
    rig.asc = asc;
    rig.boot();
    advanceMillis(Config::SEN6X_CLIMATE_SETTLE_MS);
    const auto previous_frame = getMillis();
    auto reads = commandCount(Config::SEN66_CMD_READ_VALUES);
    rig.manager.poll(rig.data, rig.storage, rig.history, rig.asc);
    TEST_ASSERT_EQUAL_UINT32(++reads, commandCount(Config::SEN66_CMD_READ_VALUES));
    TEST_ASSERT_TRUE(environmentValid(rig.data));
    advanceMillis(press_phase);
    const auto pressed = getMillis();
    const auto previous_start = lastStartWriteMs();
    TEST_ASSERT_TRUE(rig.manager.resetVocState(rig.storage, Config::SEN66_START_RETRY_MS));
    setWord(Config::SEN66_CMD_DATA_READY, 0);
    bool hid_environment = false;
    while (getMillis() - pressed < 9000) {
        const auto start = lastStartWriteMs();
        if (start != previous_start && getMillis() >= start + 1100) {
            setWord(Config::SEN66_CMD_DATA_READY, 1);
        }
        rig.manager.poll(rig.data, rig.storage, rig.history, rig.asc);
        if (lastStartWriteMs() == previous_start) hid_environment |= !environmentValid(rig.data);
        if (commandCount(Config::SEN66_CMD_READ_VALUES) > reads) {
            TEST_ASSERT_EQUAL_UINT32(0, I2cMock::sen6xBusyRejections());
            TEST_ASSERT_FALSE_MESSAGE(environmentValid(rig.data),
                                      "the first frame after a restart is held back");
            TEST_ASSERT_TRUE(rig.data.co2_valid);
            return {uint32_t(getMillis() - pressed), uint32_t(getMillis() - previous_frame), hid_environment};
        }
        advanceMillis(pass_ms);
    }
    TEST_FAIL_MESSAGE("No fresh frame after VOC reset");
    return {};
}

void checkFirstReadyPoll(RealSen66 &sensor) {
    const auto start = lastStartWriteMs();
    SensorData data{};
    bool changed = false;
    const auto before = commandCount(Config::SEN66_CMD_DATA_READY);
    setMillis(start + 1149);
    sensor.poll(data, changed);
    TEST_ASSERT_EQUAL_UINT32(before, commandCount(Config::SEN66_CMD_DATA_READY));
    setMillis(start + 1150);
    sensor.poll(data, changed);
    TEST_ASSERT_EQUAL_UINT32(before + 1, commandCount(Config::SEN66_CMD_DATA_READY));
    const auto &writes = I2cMock::sen6xWrites();
    const auto ready = std::find_if(writes.rbegin(), writes.rend(), [](const auto &write) {
        return write.command == Config::SEN66_CMD_DATA_READY;
    });
    TEST_ASSERT_EQUAL_UINT64(start + 1150, ready->at_ms);
    setMillis(start + 2149);
    sensor.poll(data, changed);
    TEST_ASSERT_EQUAL_UINT32(before + 1, commandCount(Config::SEN66_CMD_DATA_READY));
    setMillis(start + 2150);
    sensor.poll(data, changed);
    TEST_ASSERT_EQUAL_UINT32(before + 2, commandCount(Config::SEN66_CMD_DATA_READY));
}
} // namespace

void test_sen66_voc_reset_leaves_half_a_second_of_staleness_margin() {
    unsigned total_hidden = 0;
    uint32_t maximum_age = 0;
    for (bool asc : {true, false}) {
        for (uint32_t pass_ms : {5U, 20U, 50U}) {
            uint32_t latest_frame = 0;
            uint32_t oldest_previous_frame = 0;
            unsigned hidden = 0;
            for (uint32_t phase = 0; phase < 1000; phase += 20) {
                const auto timing = measureVocReset(asc, phase, pass_ms);
                latest_frame = std::max(latest_frame, timing.frame_delay_ms);
                oldest_previous_frame = std::max(oldest_previous_frame, timing.maximum_age_ms);
                hidden += timing.hid_environment;
            }
            printf("SEN66 VOC sweep: ASC=%u step=%u latest_frame=%u margin=%d hidden=%u/50\n",
                   unsigned(asc), unsigned(pass_ms), unsigned(latest_frame),
                   int(Config::SEN66_STALE_MS) - int(oldest_previous_frame), hidden);
            total_hidden += hidden;
            maximum_age = std::max(maximum_age, oldest_previous_frame);
        }
    }
    TEST_ASSERT_EQUAL_UINT32(0, total_hidden);
    TEST_ASSERT_LESS_OR_EQUAL_UINT32(Config::SEN66_STALE_MS - 500, maximum_age);
}

void test_sen66_first_ready_poll_is_1150ms_after_cooperative_start() {
    I2cMock::setDevicePresent(addr, true);
    setMeasurements();
    setMillis((uint64_t{1} << 32) - 800); // First readiness deadline crosses zero.
    RealSen66 sensor;
    sensor.begin();
    sensor.beginLateStart(true);
    for (unsigned i = 0; i < 300 && sensor.isBusy(); ++i) {
        sensor.pollLateStart(millis());
        advanceMillis(20);
    }
    TEST_ASSERT_TRUE(sensor.isOk());
    checkFirstReadyPoll(sensor);
}

void test_sen66_first_ready_poll_is_1150ms_after_frc_and_asc() {
    I2cMock::setDevicePresent(addr, true);
    I2cMock::trackSen6xAscWrites();
    setMeasurements();
    setWord(Config::SEN66_CMD_ASC, 1);
    setWord(Config::SEN66_CMD_FRC, 0x8000);
    RealSen66 sensor;
    sensor.begin();
    TEST_ASSERT_TRUE(sensor.start(true));
    advanceMillis(180000);
    uint16_t correction = 0;
    TEST_ASSERT_TRUE(sensor.calibrateFRC(420, false, 0, correction));
    checkFirstReadyPoll(sensor);
    TEST_ASSERT_TRUE(sensor.setAscEnabled(false));
    checkFirstReadyPoll(sensor);
}

void test_sen66_start_hold_follows_each_start_and_ignores_millis_wrap() {
    I2cMock::setDevicePresent(addr, true);
    I2cMock::trackSen6xAscWrites();
    setMeasurements();
    setWord(Config::SEN66_CMD_ASC, 1);
    RealSen66 sensor;
    sensor.begin();
    TEST_ASSERT_FALSE_MESSAGE(sensor.startedWithin(Config::SEN6X_CLIMATE_SETTLE_MS),
                              "no hold before the first START");

    // Both windows cross the wrap of the 32-bit millisecond clock.
    setMillis((uint64_t{1} << 32) - 10000);
    TEST_ASSERT_TRUE(sensor.start(true));
    const uint64_t started = static_cast<uint64_t>(sensor.last_measurement_start_ms_);
    TEST_ASSERT_TRUE(sensor.startedWithin(Config::SEN6X_PM_STARTUP_MS));
    TEST_ASSERT_TRUE(sensor.startedWithin(Config::SEN6X_CLIMATE_SETTLE_MS));
    setMillis(started + Config::SEN6X_PM_STARTUP_MS - 1);
    TEST_ASSERT_TRUE(sensor.startedWithin(Config::SEN6X_PM_STARTUP_MS));
    setMillis(started + Config::SEN6X_PM_STARTUP_MS);
    TEST_ASSERT_FALSE(sensor.startedWithin(Config::SEN6X_PM_STARTUP_MS));
    TEST_ASSERT_TRUE(sensor.startedWithin(Config::SEN6X_CLIMATE_SETTLE_MS));
    setMillis(started + Config::SEN6X_CLIMATE_SETTLE_MS - 1);
    TEST_ASSERT_TRUE(sensor.startedWithin(Config::SEN6X_CLIMATE_SETTLE_MS));
    setMillis(started + Config::SEN6X_CLIMATE_SETTLE_MS);
    TEST_ASSERT_FALSE(sensor.startedWithin(Config::SEN6X_CLIMATE_SETTLE_MS));

    // 49.7 days later the 32-bit clock reads the same again.
    setMillis(started + (uint64_t{1} << 32) + 1000);
    TEST_ASSERT_FALSE_MESSAGE(sensor.startedWithin(Config::SEN6X_CLIMATE_SETTLE_MS),
                              "a finished hold came back after the 32-bit clock wrapped");
    TEST_ASSERT_FALSE(sensor.startedWithin(Config::SEN6X_PM_STARTUP_MS));

    // An ASC change restarts the measurement without a reset; the sensor's
    // compensation starts over, and so does the hold.
    const auto starts_before = I2cMock::sensorCommandCount(addr, Config::SEN66_CMD_START);
    TEST_ASSERT_TRUE(sensor.setAscEnabled(false));
    TEST_ASSERT_EQUAL_UINT32(starts_before + 1,
                             I2cMock::sensorCommandCount(addr, Config::SEN66_CMD_START));
    TEST_ASSERT_EQUAL_UINT32(0, I2cMock::sensorCommandCount(addr, Config::SEN66_CMD_DEVICE_RESET));
    TEST_ASSERT_TRUE(sensor.startedWithin(Config::SEN6X_PM_STARTUP_MS));
    TEST_ASSERT_TRUE(sensor.startedWithin(Config::SEN6X_CLIMATE_SETTLE_MS));

    TEST_ASSERT_TRUE(sensor.stop());
    TEST_ASSERT_FALSE_MESSAGE(sensor.startedWithin(Config::SEN6X_CLIMATE_SETTLE_MS),
                              "a stopped sensor delivers nothing to hold");
}

void test_sen66_manager_holds_climate_and_particles_after_boot_and_after_restart() {
    ManagerRig rig;
    rig.boot(); // Five seconds of frames after the first START.
    const auto boot_start = lastStartWriteMs();
    TEST_ASSERT_TRUE(boot_start > 0);
    TEST_ASSERT_TRUE(rig.data.co2_valid);
    TEST_ASSERT_FALSE_MESSAGE(rig.data.temp_valid, "temperature five seconds after START");
    TEST_ASSERT_FALSE_MESSAGE(rig.data.hum_valid, "humidity five seconds after START");
    TEST_ASSERT_FALSE_MESSAGE(rig.data.pm_valid, "particles five seconds after START");
    TEST_ASSERT_FALSE(rig.data.pm05_valid);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, rig.data.temperature);

    // Particles come back after their start-up time, climate stays held.
    setMillis(boot_start + Config::SEN6X_PM_STARTUP_MS - 100);
    rig.run(60);
    TEST_ASSERT_FALSE_MESSAGE(rig.data.pm_valid, "particles just before 30 s");
    setMillis(boot_start + Config::SEN6X_PM_STARTUP_MS);
    rig.run(1100); // At least one fresh frame.
    TEST_ASSERT_TRUE_MESSAGE(rig.data.pm_valid, "particles after 30 s");
    TEST_ASSERT_TRUE(rig.data.pm05_valid);
    TEST_ASSERT_TRUE(rig.data.pm25_valid);
    TEST_ASSERT_EQUAL_FLOAT(2.0f, rig.data.pm25);
    TEST_ASSERT_FALSE_MESSAGE(rig.data.temp_valid, "temperature at 31 s");
    TEST_ASSERT_FALSE(rig.data.hum_valid);

    setMillis(boot_start + Config::SEN6X_CLIMATE_SETTLE_MS - 100);
    rig.run(60);
    TEST_ASSERT_FALSE_MESSAGE(rig.data.temp_valid, "temperature just before 120 s");
    TEST_ASSERT_FALSE(rig.data.hum_valid);
    setMillis(boot_start + Config::SEN6X_CLIMATE_SETTLE_MS);
    rig.run(1100);
    TEST_ASSERT_TRUE_MESSAGE(rig.data.temp_valid, "temperature after 120 s");
    TEST_ASSERT_TRUE(rig.data.hum_valid);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 24.0f, rig.data.temperature);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 50.0f, rig.data.humidity);

    // A runtime restart (here an ASC change: STOP, ASC, START, no reset)
    // puts the sensor back into the same transient.
    TEST_ASSERT_TRUE(rig.manager.setAscEnabled(false));
    rig.asc = false;
    const auto restart = lastStartWriteMs();
    TEST_ASSERT_TRUE(restart > boot_start);
    rig.run(3000);
    TEST_ASSERT_TRUE(rig.manager.isOk());
    TEST_ASSERT_TRUE(rig.data.co2_valid);
    TEST_ASSERT_FALSE_MESSAGE(rig.data.temp_valid, "temperature after a runtime restart");
    TEST_ASSERT_FALSE(rig.data.hum_valid);
    TEST_ASSERT_FALSE(rig.data.pm_valid);
    setMillis(restart + Config::SEN6X_CLIMATE_SETTLE_MS);
    rig.run(1100);
    TEST_ASSERT_TRUE(rig.data.temp_valid);
    TEST_ASSERT_TRUE(rig.data.hum_valid);
    TEST_ASSERT_TRUE(rig.data.pm_valid);
}

void test_sen66_manager_climate_warmup_follows_start_and_expires_after_grace_across_wrap() {
    ManagerRig rig;
    setMillis((uint64_t{1} << 32) - 30000);
    rig.begin();
    rig.poll();
    TEST_ASSERT_FALSE(rig.data.climate_warmup);

    setMillis(rig.manager.sen66NextRetryMsForTest());
    const auto deadline = getMillis() + 3000;
    while (lastStartWriteMs() == 0 && getMillis() < deadline) {
        rig.poll();
    }
    const auto started = lastStartWriteMs();
    TEST_ASSERT_TRUE(started > 0 && started < (uint64_t{1} << 32));
    TEST_ASSERT_TRUE(rig.data.climate_warmup);
    setWord(Config::SEN66_CMD_DATA_READY, 0);
    rig.run(5000);

    // Do the scheduled I2C reads before the boundary: their command delays
    // advance the mock clock during a poll.
    setMillis(started + Config::SEN6X_CLIMATE_SETTLE_MS - 100);
    rig.poll();
    setMillis(started + Config::SEN6X_CLIMATE_SETTLE_MS - 1);
    rig.manager.poll(rig.data, rig.storage, rig.history, rig.asc);
    TEST_ASSERT_TRUE(rig.data.climate_warmup);
    TEST_ASSERT_FALSE(rig.data.temp_valid);
    setMillis(started + Config::SEN6X_CLIMATE_SETTLE_MS);
    const auto settling_ended = rig.manager.poll(rig.data, rig.storage, rig.history, rig.asc);
    TEST_ASSERT_FALSE(settling_ended.warmup_changed);
    TEST_ASSERT_FALSE(settling_ended.data_changed);
    TEST_ASSERT_TRUE(rig.data.climate_warmup);
    TEST_ASSERT_FALSE(rig.data.temp_valid);

    const auto grace_end = started + Config::SEN6X_CLIMATE_SETTLE_MS +
                           Config::SEN6X_CLIMATE_WARMUP_GRACE_MS;
    setMillis(grace_end - 100);
    rig.poll();
    setMillis(grace_end - 1);
    rig.manager.poll(rig.data, rig.storage, rig.history, rig.asc);
    TEST_ASSERT_TRUE(rig.data.climate_warmup);
    setMillis(grace_end);
    const auto expired = rig.manager.poll(rig.data, rig.storage, rig.history, rig.asc);
    TEST_ASSERT_TRUE(expired.warmup_changed);
    TEST_ASSERT_FALSE(expired.data_changed);
    TEST_ASSERT_FALSE(rig.data.climate_warmup);
    TEST_ASSERT_FALSE(rig.data.temp_valid);

    setMillis(started + (uint64_t{1} << 32) + 1000);
    rig.manager.poll(rig.data, rig.storage, rig.history, rig.asc);
    TEST_ASSERT_FALSE(rig.data.climate_warmup);
}

namespace {

uint64_t enterClimateWarmupGrace(ManagerRig &rig) {
    setWord(Config::SEN66_CMD_DATA_READY, 0);
    const auto settle_end = lastStartWriteMs() + Config::SEN6X_CLIMATE_SETTLE_MS;
    // Let the scheduled read start before the boundary with no data ready.
    setMillis(settle_end - 200);
    rig.run(120);
    setMillis(settle_end);
    const auto result = rig.manager.poll(rig.data, rig.storage, rig.history, rig.asc);
    TEST_ASSERT_FALSE(result.warmup_changed);
    TEST_ASSERT_TRUE(rig.data.climate_warmup);
    TEST_ASSERT_FALSE(rig.data.temp_valid);
    TEST_ASSERT_FALSE(rig.data.hum_valid);
    return settle_end + Config::SEN6X_CLIMATE_WARMUP_GRACE_MS;
}

void assertClimateWarmupEndsWithFirstTemperature(ManagerRig &rig) {
    const auto grace_end = enterClimateWarmupGrace(rig);
    setWord(Config::SEN66_CMD_DATA_READY, 1);
    while (getMillis() < grace_end) {
        const auto result = rig.manager.poll(rig.data, rig.storage, rig.history, rig.asc);
        if (rig.data.temp_valid) {
            TEST_ASSERT_TRUE(result.data_changed);
            TEST_ASSERT_TRUE(result.warmup_changed);
            TEST_ASSERT_TRUE(rig.data.hum_valid);
            TEST_ASSERT_FALSE(rig.data.climate_warmup);
            return;
        }
        TEST_ASSERT_FALSE(result.warmup_changed);
        TEST_ASSERT_TRUE(rig.data.climate_warmup);
        advanceMillis(20);
    }
    TEST_FAIL_MESSAGE("No valid temperature before the display grace expired");
}

void bootSen69cForClimateWarmup(ManagerRig &rig) {
    useSen69c(rig);
    const uint16_t values[] = {10, 20, 30, 40, 5000, 4800, 1000, 10, 12, 650};
    setWords(0x04B5, values, 10);
    setMillis(rig.manager.sen66NextRetryMsForTest());
    rig.run(5000);
    TEST_ASSERT_TRUE(rig.manager.isOk());
    TEST_ASSERT_TRUE(rig.data.climate_warmup);
}

} // namespace

void test_sen66_manager_climate_warmup_ends_with_first_temperature() {
    ManagerRig rig;
    rig.boot();
    assertClimateWarmupEndsWithFirstTemperature(rig);
}

void test_sen69c_manager_climate_warmup_ends_with_first_temperature() {
    ManagerRig rig;
    bootSen69cForClimateWarmup(rig);
    assertClimateWarmupEndsWithFirstTemperature(rig);
}

void test_sen69c_manager_climate_warmup_expires_without_new_data() {
    ManagerRig rig;
    bootSen69cForClimateWarmup(rig);
    const auto grace_end = enterClimateWarmupGrace(rig);
    setMillis(grace_end - 1);
    rig.manager.poll(rig.data, rig.storage, rig.history, rig.asc);
    TEST_ASSERT_TRUE(rig.data.climate_warmup);
    setMillis(grace_end);
    const auto expired = rig.manager.poll(rig.data, rig.storage, rig.history, rig.asc);
    TEST_ASSERT_TRUE(expired.warmup_changed);
    TEST_ASSERT_FALSE(expired.data_changed);
    TEST_ASSERT_FALSE(rig.data.climate_warmup);
    TEST_ASSERT_FALSE(rig.data.temp_valid);
}

void test_sen66_manager_climate_warmup_clears_on_reset_during_grace() {
    ManagerRig rig;
    rig.boot();
    const auto grace_end = enterClimateWarmupGrace(rig);
    TEST_ASSERT_TRUE(rig.manager.deviceReset());
    TEST_ASSERT_TRUE(getMillis() < grace_end);
    const auto stopped = rig.manager.poll(rig.data, rig.storage, rig.history, rig.asc);
    TEST_ASSERT_TRUE(stopped.warmup_changed);
    TEST_ASSERT_FALSE(rig.data.climate_warmup);
}

void test_sen69c_manager_climate_warmup_clears_on_fault_during_grace() {
    ManagerRig rig;
    bootSen69cForClimateWarmup(rig);
    const auto grace_end = enterClimateWarmupGrace(rig);
    const uint16_t fault[] = {0, Sen66Status::kRhTemperatureError};
    setWords(Config::SEN66_CMD_READ_STATUS, fault, 2);
    while (getMillis() < grace_end) {
        const auto result = rig.manager.poll(rig.data, rig.storage, rig.history, rig.asc);
        if (!rig.data.climate_warmup) {
            TEST_ASSERT_TRUE(result.warmup_changed);
            TEST_ASSERT_FALSE(rig.data.temp_valid);
            return;
        }
        advanceMillis(20);
    }
    TEST_FAIL_MESSAGE("Climate fault did not end the display grace");
}

void test_sen66_manager_climate_warmup_clears_on_fault_and_when_measurement_stops() {
    ManagerRig rig;
    rig.boot();
    TEST_ASSERT_TRUE(rig.data.climate_warmup);

    // A reported RHT fault suppresses the hint while the same hold still masks readings.
    const uint16_t fault[] = {0, Sen66Status::kRhTemperatureError};
    setWords(Config::SEN66_CMD_READ_STATUS, fault, 2);
    rig.run(Config::SEN66_STATUS_MS + Config::SEN66_POLL_MS);
    TEST_ASSERT_FALSE(rig.data.climate_warmup);
    TEST_ASSERT_FALSE(rig.data.temp_valid);
    TEST_ASSERT_FALSE(rig.data.hum_valid);

    setMeasurements();
    rig.run(Config::SEN66_STATUS_MS + Config::SEN66_POLL_MS);
    TEST_ASSERT_TRUE(rig.data.climate_warmup);

    I2cMock::setDevicePresent(addr, false);
    rig.run(5 * Config::SEN66_POLL_MS);
    TEST_ASSERT_FALSE(rig.data.climate_warmup);
    TEST_ASSERT_FALSE(rig.data.temp_valid);

    I2cMock::setDevicePresent(addr, true);
    rig.run(2 * Config::SEN66_POLL_MS);
    TEST_ASSERT_TRUE(rig.data.climate_warmup);
    TEST_ASSERT_TRUE(rig.manager.deviceReset());
    rig.poll();
    TEST_ASSERT_FALSE(rig.data.climate_warmup);
    TEST_ASSERT_FALSE(rig.data.temp_valid);
}

void test_sen69c_manager_climate_warmup_clears_on_fault_and_stop() {
    ManagerRig rig;
    bootSen69cForClimateWarmup(rig);

    const uint16_t fault[] = {0, Sen66Status::kRhTemperatureError};
    setWords(Config::SEN66_CMD_READ_STATUS, fault, 2);
    rig.run(2000);
    TEST_ASSERT_FALSE(rig.data.climate_warmup);
    TEST_ASSERT_FALSE(rig.data.temp_valid);

    setMeasurements();
    const uint16_t values[] = {10, 20, 30, 40, 5000, 4800, 1000, 10, 12, 650};
    setWords(0x04B5, values, 10);
    rig.run(4000);
    TEST_ASSERT_TRUE(rig.data.climate_warmup);
    rig.run(Sen69c::Co2ConditioningMs);
    TEST_ASSERT_TRUE(rig.data.climate_warmup);
    enterClimateWarmupGrace(rig);
    rig.manager.disableSharedI2c();
    TEST_ASSERT_TRUE(rig.manager.stopHchoForRestart());
    const auto stopped = rig.manager.poll(rig.data, rig.storage, rig.history, rig.asc);
    TEST_ASSERT_TRUE(stopped.warmup_changed);
    TEST_ASSERT_FALSE(stopped.data_changed);
    TEST_ASSERT_FALSE(rig.data.climate_warmup);
}

namespace {

void bootForPmWarmup(ManagerRig &rig, bool sen69c) {
    if (sen69c) {
        useSen69c(rig);
        const uint16_t values[] = {10, 20, 30, 40, 5000, 4800, 1000, 10, 12, 650};
        setWords(0x04B5, values, 10);
    } else {
        rig.begin();
    }
    rig.poll();
    TEST_ASSERT_FALSE(rig.data.pm_warmup);
    setMillis(rig.manager.sen66NextRetryMsForTest());
    rig.run(5000);
    TEST_ASSERT_TRUE(rig.manager.isOk());
    TEST_ASSERT_TRUE(rig.data.pm_warmup);
    TEST_ASSERT_FALSE(rig.data.pm_valid);
    TEST_ASSERT_FALSE(rig.data.pm05_valid);
}

uint64_t enterPmWarmupGrace(ManagerRig &rig) {
    setWord(Config::SEN66_CMD_DATA_READY, 0);
    const auto startup_end = lastStartWriteMs() + Config::SEN6X_PM_STARTUP_MS;
    setMillis(startup_end - 200);
    rig.run(150);
    setMillis(startup_end - 1);
    rig.manager.poll(rig.data, rig.storage, rig.history, rig.asc);
    TEST_ASSERT_TRUE(rig.data.pm_warmup);
    TEST_ASSERT_FALSE(rig.data.pm_valid);
    setMillis(startup_end);
    const auto boundary = rig.manager.poll(rig.data, rig.storage, rig.history, rig.asc);
    TEST_ASSERT_TRUE(rig.data.pm_warmup);
    TEST_ASSERT_FALSE(boundary.warmup_changed);
    return startup_end + Config::SEN6X_PM_WARMUP_GRACE_MS;
}

void checkPmWarmupWaitsForCount(bool sen69c) {
    ManagerRig rig;
    bootForPmWarmup(rig, sen69c);
    const auto deadline = enterPmWarmupGrace(rig);
    const uint16_t unavailable[] = {0xFFFF, 0, 0, 0, 0};
    setWords(Config::SEN66_CMD_READ_NUM_CONC, unavailable, 5);
    setWord(Config::SEN66_CMD_DATA_READY, 1);
    bool saw_masses = false;
    while (getMillis() < deadline) {
        const auto result = rig.manager.poll(rig.data, rig.storage, rig.history, rig.asc);
        if (rig.data.pm05_valid) {
            TEST_ASSERT_TRUE(saw_masses);
            TEST_ASSERT_FALSE(rig.data.pm_warmup);
            TEST_ASSERT_TRUE(result.warmup_changed);
            TEST_ASSERT_TRUE(result.history_fresh_mask & ChartsHistory::metricBit(ChartsHistory::METRIC_PM05));
            TEST_ASSERT_TRUE(rig.data.climate_warmup);
            return;
        }
        TEST_ASSERT_TRUE(rig.data.pm_warmup);
        TEST_ASSERT_FALSE(result.warmup_changed);
        if (rig.data.pm25_valid && !saw_masses) {
            TEST_ASSERT_TRUE(rig.data.pm1_valid && rig.data.pm4_valid && rig.data.pm10_valid);
            TEST_ASSERT_TRUE(result.history_data.pm25_valid);
            TEST_ASSERT_TRUE(result.history_fresh_mask & ChartsHistory::metricBit(ChartsHistory::METRIC_PM25));
            TEST_ASSERT_FALSE(result.history_data.pm05_valid);
            if (sen69c) {
                TEST_ASSERT_FALSE(result.history_fresh_mask & ChartsHistory::metricBit(ChartsHistory::METRIC_PM05));
            }
            const uint16_t counts[] = {123, 0, 0, 0, 0};
            setWords(Config::SEN66_CMD_READ_NUM_CONC, counts, 5);
            saw_masses = true;
        }
        advanceMillis(20);
    }
    TEST_FAIL_MESSAGE("PM0.5 did not release the particle warmup before the deadline");
}

void checkPmWarmupDeadlineAcrossWrap(bool sen69c) {
    constexpr uint64_t wrap = uint64_t{1} << 32;
    setMillis(wrap - 30000);
    ManagerRig rig;
    bootForPmWarmup(rig, sen69c);
    TEST_ASSERT_TRUE(lastStartWriteMs() < wrap);
    const auto deadline = enterPmWarmupGrace(rig);
    TEST_ASSERT_TRUE(deadline > wrap);
    setMillis(deadline - 200);
    rig.run(150);
    setMillis(deadline - 1);
    rig.manager.poll(rig.data, rig.storage, rig.history, rig.asc);
    TEST_ASSERT_TRUE(rig.data.pm_warmup);
    setMillis(deadline);
    const auto expired = rig.manager.poll(rig.data, rig.storage, rig.history, rig.asc);
    TEST_ASSERT_TRUE(expired.warmup_changed);
    TEST_ASSERT_FALSE(expired.data_changed);
    TEST_ASSERT_EQUAL_UINT32(0, expired.history_fresh_mask);
    TEST_ASSERT_FALSE(rig.data.pm_warmup);
    TEST_ASSERT_FALSE(rig.data.pm_valid);
    setMillis(lastStartWriteMs() + wrap + 1000);
    rig.poll();
    TEST_ASSERT_FALSE(rig.data.pm_warmup);
}

void checkPmWarmupStatusFaults(bool sen69c) {
    ManagerRig rig;
    bootForPmWarmup(rig, sen69c);
    const uint16_t warning[] = {static_cast<uint16_t>(Sen66Status::kFanSpeedWarning >> 16),
                                Sen66Status::kGasSensorError};
    setWords(Config::SEN66_CMD_READ_STATUS, warning, 2);
    rig.run(Config::SEN66_STATUS_MS + Config::SEN66_POLL_MS);
    TEST_ASSERT_TRUE(rig.data.pm_warmup);
    for (const uint16_t fault_bit : {Sen66Status::kFanError, Sen66Status::kPmSensorError}) {
        const uint16_t fault[] = {0, fault_bit};
        setWords(Config::SEN66_CMD_READ_STATUS, fault, 2);
        const auto until = getMillis() + Config::SEN66_STATUS_MS + Config::SEN66_POLL_MS;
        while (rig.data.pm_warmup && getMillis() < until) {
            const auto result = rig.manager.poll(rig.data, rig.storage, rig.history, rig.asc);
            if (!rig.data.pm_warmup) {
                TEST_ASSERT_TRUE(result.warmup_changed);
                TEST_ASSERT_FALSE(rig.data.pm_valid);
            }
            advanceMillis(20);
        }
        TEST_ASSERT_FALSE(rig.data.pm_warmup);
        if (fault_bit == Sen66Status::kFanError) {
            const uint16_t clear[] = {0, 0};
            setWords(Config::SEN66_CMD_READ_STATUS, clear, 2);
            rig.run(Config::SEN66_STATUS_MS + Config::SEN66_POLL_MS);
            TEST_ASSERT_TRUE(rig.data.pm_warmup);
        }
    }
}

void checkPmWarmupTransportFault(bool sen69c) {
    ManagerRig rig;
    bootForPmWarmup(rig, sen69c);
    rig.run(200);
    I2cMock::setDevicePresent(addr, false);
    for (unsigned i = 1; i <= 3; ++i) {
        advanceMillis(Config::SEN66_POLL_MS);
        const auto result = rig.manager.poll(rig.data, rig.storage, rig.history, rig.asc);
        TEST_ASSERT_EQUAL(i < 3, rig.data.pm_warmup);
        TEST_ASSERT_EQUAL(i == 3, result.warmup_changed);
        TEST_ASSERT_EQUAL_UINT32(0, result.history_fresh_mask);
    }
}

void checkPmWarmupStopsDuringGrace(bool sen69c) {
    ManagerRig rig;
    bootForPmWarmup(rig, sen69c);
    const auto deadline = enterPmWarmupGrace(rig);
    if (sen69c) {
        rig.manager.disableSharedI2c();
        TEST_ASSERT_TRUE(rig.manager.stopHchoForRestart());
    } else {
        TEST_ASSERT_TRUE(rig.manager.deviceReset());
    }
    TEST_ASSERT_TRUE(getMillis() < deadline);
    const auto stopped = rig.manager.poll(rig.data, rig.storage, rig.history, rig.asc);
    TEST_ASSERT_TRUE(stopped.warmup_changed);
    TEST_ASSERT_FALSE(rig.data.pm_warmup);
}

} // namespace

void test_sen66_pm_warmup_waits_for_pm05() { checkPmWarmupWaitsForCount(false); }
void test_sen69c_pm_warmup_waits_for_pm05() { checkPmWarmupWaitsForCount(true); }
void test_sen66_pm_warmup_deadline_across_wrap() { checkPmWarmupDeadlineAcrossWrap(false); }
void test_sen69c_pm_warmup_deadline_across_wrap() { checkPmWarmupDeadlineAcrossWrap(true); }
void test_sen66_pm_warmup_status_faults() { checkPmWarmupStatusFaults(false); }
void test_sen69c_pm_warmup_status_faults() { checkPmWarmupStatusFaults(true); }
void test_sen66_pm_warmup_transport_fault() { checkPmWarmupTransportFault(false); }
void test_sen69c_pm_warmup_transport_fault() { checkPmWarmupTransportFault(true); }
void test_sen66_pm_warmup_stops_during_grace() { checkPmWarmupStopsDuringGrace(false); }
void test_sen69c_pm_warmup_stops_during_grace() { checkPmWarmupStopsDuringGrace(true); }

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_sen66_voc_reset_leaves_half_a_second_of_staleness_margin);
    RUN_TEST(test_sen66_first_ready_poll_is_1150ms_after_cooperative_start);
    RUN_TEST(test_sen66_first_ready_poll_is_1150ms_after_frc_and_asc);
    RUN_TEST(test_sen66_start_hold_follows_each_start_and_ignores_millis_wrap);
    RUN_TEST(test_sen66_manager_holds_climate_and_particles_after_boot_and_after_restart);
    RUN_TEST(test_sen66_manager_climate_warmup_follows_start_and_expires_after_grace_across_wrap);
    RUN_TEST(test_sen66_manager_climate_warmup_ends_with_first_temperature);
    RUN_TEST(test_sen69c_manager_climate_warmup_ends_with_first_temperature);
    RUN_TEST(test_sen69c_manager_climate_warmup_expires_without_new_data);
    RUN_TEST(test_sen66_manager_climate_warmup_clears_on_reset_during_grace);
    RUN_TEST(test_sen69c_manager_climate_warmup_clears_on_fault_during_grace);
    RUN_TEST(test_sen66_manager_climate_warmup_clears_on_fault_and_when_measurement_stops);
    RUN_TEST(test_sen69c_manager_climate_warmup_clears_on_fault_and_stop);
    RUN_TEST(test_sen66_pm_warmup_waits_for_pm05);
    RUN_TEST(test_sen69c_pm_warmup_waits_for_pm05);
    RUN_TEST(test_sen66_pm_warmup_deadline_across_wrap);
    RUN_TEST(test_sen69c_pm_warmup_deadline_across_wrap);
    RUN_TEST(test_sen66_pm_warmup_status_faults);
    RUN_TEST(test_sen69c_pm_warmup_status_faults);
    RUN_TEST(test_sen66_pm_warmup_transport_fault);
    RUN_TEST(test_sen69c_pm_warmup_transport_fault);
    RUN_TEST(test_sen66_pm_warmup_stops_during_grace);
    RUN_TEST(test_sen69c_pm_warmup_stops_during_grace);
    RUN_TEST(test_sen66_frc_pressure_failure_keeps_measurement_running);
    RUN_TEST(test_sen66_resends_pressure_after_cooperative_device_reset);
    RUN_TEST(test_sen66_resends_pressure_after_direct_device_reset);
    RUN_TEST(test_sen66_applies_asc_turned_off_during_voc_reset);
    RUN_TEST(test_sen66_applies_asc_turned_on_during_voc_reset);
    RUN_TEST(test_sen66_uses_latest_of_two_asc_updates_before_start);
    RUN_TEST(test_sen66_restarts_without_reset_if_asc_changes_after_start_write);
    RUN_TEST(test_sen69c_uses_latest_asc_during_voc_restart);
    RUN_TEST(test_sen69c_applies_asc_changed_at_15_seconds_after_warm_reboot);
    RUN_TEST(test_sen69c_post_start_asc_waits_for_conditioning_and_avoids_reset);
    RUN_TEST(test_sen6x_uses_asc_selected_before_start);
    RUN_TEST(test_sen66_gas_warmup_expires_once_across_millis_wrap);
    RUN_TEST(test_real_sen66_device_reset_clears_co2_smoother_ring);
    RUN_TEST(test_real_sen66_apply_temp_offset_params_includes_base_self_heating);
    RUN_TEST(test_real_sen66_read_values_applies_remaining_temp_correction_when_hw_offset_is_stale);
    RUN_TEST(test_real_sen66_cooperative_late_start_honors_config_and_start_delays);
    RUN_TEST(test_real_sen66_cooperative_warm_resync_waits_after_third_stop_failure);
    RUN_TEST(test_real_sen66_failed_known_stop_keeps_state_unknown_for_next_retry);
    RUN_TEST(test_real_sen66_failed_cooperative_start_forces_stop_on_next_retry);
    RUN_TEST(test_real_sen66_failed_synchronous_start_forces_stop_on_next_retry);
    RUN_TEST(test_real_sen66_cooperative_final_asc_failure_waits_and_reads_status);
    RUN_TEST(test_legacy_sen66_starts_and_persists_voc_without_serial);
    RUN_TEST(test_sen66_failed_frc_write_restarts_and_publishes_samples);
    RUN_TEST(test_sen66_failed_frc_and_restart_reinitialize_from_stop);
    RUN_TEST(test_sen66_failed_asc_restart_reapplies_saved_asc);
    RUN_TEST(test_sen66_failed_stop_reinitializes_from_stop);
    RUN_TEST(test_sen66_disconnected_after_control_failure_exhausts_recovery);
    RUN_TEST(test_sen66_recovery_retries_when_asc_cannot_be_verified);
    RUN_TEST(test_sen66_frc_requires_three_minutes_since_each_start_across_wrap);
    RUN_TEST(test_sen66_manager_frc_restarts_warmup_after_cooperative_start);
    RUN_TEST(test_sen66_frc_ffff_is_rejected_and_measurements_resume);
    RUN_TEST(test_sen66_voc_reset_is_cooperative_and_waits_for_stop);
    RUN_TEST(test_sen66_voc_reset_retries_after_reset_nack);
    RUN_TEST(test_sen66_voc_reset_retries_after_start_nack);
    RUN_TEST(test_sen66_voc_reset_disconnected_sensor_exhausts_stop_retries);
    RUN_TEST(test_sen66_voc_reset_refuses_busy_or_unhealthy_driver);
    RUN_TEST(test_sen66_voc_reset_keeps_temperature_humidity_and_pm_until_restart);
    RUN_TEST(test_sen66_busy_timing_during_start_poll_and_live_controls);
    RUN_TEST(test_sen66_humidity_offset_preserves_validity_only_for_in_range_raw_values);
    return UNITY_END();
}

