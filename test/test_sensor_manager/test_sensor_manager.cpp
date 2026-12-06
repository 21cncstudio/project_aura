#include <unity.h>
#include <cstring>

#include "ArduinoMock.h"
#include "I2cMock.h"
#include "TimeMock.h"
#include "config/AppConfig.h"
#include "core/BootState.h"
#include "core/Logger.h"
#include "modules/PressureHistory.h"
#include "modules/ChartsHistory.h"
#include "modules/SensorManager.h"
#include "modules/StorageManager.h"
#include "drivers/Bmp3xx.h"
#include "drivers/Bmp580.h"
#include "drivers/DfrOptionalGasSensor.h"
#include "drivers/Dps310.h"
#include "drivers/Sen0466.h"
#include "drivers/Sen66.h"
#include "drivers/Sfa30.h"
#include "drivers/Sfa40.h"

// The manager suite uses stub drivers. Compile the real SFA30 with a distinct
// name so this suite can feed its hardware-mocked samples through SensorManager.
#define Sfa30 RealSfa30
#include "../../src/drivers/Sfa30.cpp"
#undef Sfa30
#include "../../src/core/I2CHelper.cpp"

static void resetDriverStates() {
    Bmp3xx::state() = Bmp3xxTestState();
    Bmp3xx::variant_state() = Bmp3xx::Variant::BMP390;
    Bmp580::state() = Bmp580TestState();
    Bmp580::variant_state() = Bmp580::Variant::BMP580_581;
    Sen66::state() = Sen66TestState();
    Sen6x::selectedModel() = Sen6x::Model::Sen66;
    Sen6x::co2Warmup() = false;
    Sen6x::controlStartFailure() = false;
    Dps310::state() = Dps310TestState();
    Sfa30::state() = Sfa30TestState();
    Sfa40::state() = Sfa40TestState();
    Sen0321::state() = Sen0321TestState();
    Sen0466::state() = Sen0466TestState();
    DfrOptionalGasSensor::state() = DfrOptionalGasSensorTestState();
}

void setUp() {
    setMillis(0);
    setNowEpoch(Config::TIME_VALID_EPOCH + 1000);
    PressureHistory::setNowEpochFn(&mockNow);
    Logger::begin(Serial, Logger::Debug);
    Logger::setSerialOutputEnabled(false);
    Logger::setSensorsSerialOutputEnabled(false);
    Logger::resetRecentForTest();
    boot_reset_reason = ESP_RST_POWERON;
    boot_board_cold_start = true;
    boot_peripherals_cold_start = true;
    boot_peripherals_may_have_lost_power = true;
    resetDriverStates();
}

void tearDown() {
    Logger::resetRecentForTest();
    PressureHistory::setNowEpochFn(nullptr);
}

static bool recentContainsMessagePrefix(const char *prefix) {
    Logger::RecentEntry recent[16];
    const size_t count = Logger::copyRecent(recent, sizeof(recent) / sizeof(recent[0]));
    for (size_t i = 0; i < count; ++i) {
        if (strncmp(recent[i].message, prefix, strlen(prefix)) == 0) {
            return true;
        }
    }
    return false;
}

void test_sensor_manager_initializes_both_dfr_drivers() {
    StorageManager storage;
    storage.begin();

    SensorManager manager;
    manager.begin(storage, 0.0f, 0.0f);
    TEST_ASSERT_TRUE(Sen0466::state().begin_called);
    TEST_ASSERT_TRUE(DfrOptionalGasSensor::state().begin_called);
}

void test_sensor_manager_sen0466_start_log_does_not_claim_valid_measurement() {
    StorageManager storage;
    storage.begin();
    Sen0466::state().start_ok = true;
    Sen0466::state().data_valid = false;

    SensorManager manager;
    manager.begin(storage, 0.0f, 0.0f);

    TEST_ASSERT_TRUE(recentContainsMessagePrefix(
        "SEN0466 CO address detected at 0x74; measurement pending warmup"));
    TEST_ASSERT_FALSE(recentContainsMessagePrefix("SEN0466 CO OK"));
}

void test_sensor_manager_poll_updates_data() {
    setMillis(Config::PRESSURE_HISTORY_STEP_MS);

    StorageManager storage;
    storage.begin();
    PressureHistory history;
    SensorManager manager;
    SensorData data;

    auto &bmp = Bmp580::state();
    bmp.start_ok = false;
    auto &bmp3 = Bmp3xx::state();
    bmp3.start_ok = false;
    manager.begin(storage, 0.0f, 0.0f);

    auto &sen = Sen66::state();
    sen.provide_data = true;
    sen.poll_changed = true;
    sen.update_last_data_on_poll = true;
    sen.poll_data.temp_valid = true;
    sen.poll_data.temperature = 21.5f;
    sen.poll_data.hum_valid = true;
    sen.poll_data.humidity = 40.0f;

    auto &sfa = Sfa40::state();
    sfa.has_new_data = true;
    sfa.hcho_ppb = 12.3f;

    auto &dps = Dps310::state();
    dps.has_new_data = true;
    dps.pressure = 1012.5f;
    dps.temperature = 23.1f;

    SensorManager::PollResult result =
        manager.poll(data, storage, history, true);

    TEST_ASSERT_TRUE(result.data_changed);
    TEST_ASSERT_TRUE(data.hcho_sensor_present);
    TEST_ASSERT_FALSE(data.hcho_warmup);
    TEST_ASSERT_TRUE(data.hcho_valid);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 12.3f, data.hcho);
    TEST_ASSERT_TRUE(data.pressure_valid);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 1012.5f, data.pressure);
    TEST_ASSERT_TRUE(Sen66::state().update_pressure_called);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 1012.5f, Sen66::state().last_pressure);
}

void test_sensor_manager_warmup_change() {
    StorageManager storage;
    storage.begin();
    PressureHistory history;
    SensorManager manager;
    SensorData data;
    manager.begin(storage, 0.0f, 0.0f);

    auto &sen = Sen66::state();
    sen.warmup = false;
    SensorManager::PollResult first =
        manager.poll(data, storage, history, true);
    TEST_ASSERT_FALSE(first.warmup_changed);

    sen.warmup = true;
    SensorManager::PollResult second =
        manager.poll(data, storage, history, true);
    TEST_ASSERT_TRUE(second.warmup_changed);
}

void test_sensor_manager_stale_preserves_other_sensor_data() {
    StorageManager storage;
    storage.begin();
    PressureHistory history;
    SensorManager manager;
    SensorData data;
    Bmp580::state().start_ok = false;
    Bmp3xx::state().start_ok = false;
    Dps310::state().start_ok = false;
    manager.begin(storage, 0.0f, 0.0f);

    data.temp_valid = true;
    data.hum_valid = true;
    data.co2_valid = true;
    data.co2 = 500;
    data.voc_valid = true;
    data.voc_index = 123;
    data.nox_valid = true;
    data.nox_index = 87;
    data.pm1_valid = true;
    data.pm1 = 4.2f;
    data.pressure_valid = true;
    data.pressure = 1000.0f;
    data.hcho_valid = true;
    data.hcho = 8.5f;
    data.co_sensor_present = true;
    data.co_valid = true;
    data.co_warmup = false;
    data.co_ppm = 2.3f;

    setMillis(10000);
    auto &sen = Sen66::state();
    sen.last_data_ms = getMillis() - (Config::SEN66_STALE_MS + 1);
    sen.update_last_data_on_poll = false;
    auto &co = Sen0466::state();
    co.present = true;
    co.data_valid = true;
    co.warmup = false;
    co.co_ppm = 2.3f;

    SensorManager::PollResult result =
        manager.poll(data, storage, history, true);

    TEST_ASSERT_TRUE(result.data_changed);
    TEST_ASSERT_FALSE(data.temp_valid);
    TEST_ASSERT_FALSE(data.hum_valid);
    TEST_ASSERT_FALSE(data.co2_valid);
    TEST_ASSERT_FALSE(data.voc_valid);
    TEST_ASSERT_FALSE(data.nox_valid);
    TEST_ASSERT_FALSE(data.pm1_valid);
    TEST_ASSERT_FALSE(data.pm_valid);
    TEST_ASSERT_TRUE(data.pressure_valid);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 1000.0f, data.pressure);
    TEST_ASSERT_TRUE(data.hcho_valid);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 8.5f, data.hcho);
    TEST_ASSERT_TRUE(data.co_sensor_present);
    TEST_ASSERT_TRUE(data.co_valid);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 2.3f, data.co_ppm);
}

void test_sensor_manager_fresh_samples_are_not_invalidated_when_poll_crosses_millis_tick() {
    StorageManager storage;
    storage.begin();
    PressureHistory history;
    SensorManager manager;
    SensorData data;
    manager.begin(storage, 0.0f, 0.0f);

    auto &sen = Sen66::state();
    sen.provide_data = true;
    sen.poll_changed = true;
    sen.update_last_data_on_poll = true;
    sen.poll_delay_ms = 1U;
    sen.poll_data.temp_valid = true;
    sen.poll_data.temperature = 21.5f;
    sen.poll_data.hum_valid = true;
    sen.poll_data.humidity = 42.0f;
    sen.poll_data.co2_valid = true;
    sen.poll_data.co2 = 650U;
    sen.poll_data.voc_valid = true;
    sen.poll_data.voc_index = 80U;
    sen.poll_data.nox_valid = true;
    sen.poll_data.nox_index = 12U;
    sen.poll_data.pm05_valid = true;
    sen.poll_data.pm05 = 123.0f;
    sen.poll_data.pm1_valid = true;
    sen.poll_data.pm1 = 4.0f;
    sen.poll_data.pm_valid = true;
    sen.poll_data.pm25 = 5.0f;
    sen.poll_data.pm4 = 6.0f;
    sen.poll_data.pm10 = 7.0f;

    auto &sfa = Sfa40::state();
    sfa.has_new_data = true;
    sfa.hcho_ppb = 8.0f;

    setMillis(Config::SEN66_POLL_MS);
    const SensorManager::PollResult result =
        manager.poll(data, storage, history, true);

    TEST_ASSERT_TRUE(result.data_changed);
    TEST_ASSERT_TRUE(data.temp_valid);
    TEST_ASSERT_TRUE(data.hum_valid);
    TEST_ASSERT_TRUE(data.co2_valid);
    TEST_ASSERT_TRUE(data.voc_valid);
    TEST_ASSERT_TRUE(data.nox_valid);
    TEST_ASSERT_TRUE(data.pm05_valid);
    TEST_ASSERT_TRUE(data.pm1_valid);
    TEST_ASSERT_TRUE(data.pm_valid);
    TEST_ASSERT_TRUE(data.hcho_valid);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 21.5f, data.temperature);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 8.0f, data.hcho);
}

static void fillSen6xSample(SensorData &sample) {
    sample.temp_valid = true;
    sample.temperature = 25.1f; // About 3 C high right after a warm START.
    sample.hum_valid = true;
    sample.humidity = 54.0f;
    sample.co2_valid = true;
    sample.co2 = 650;
    sample.voc_valid = true;
    sample.voc_index = 80;
    sample.nox_valid = true;
    sample.nox_index = 12;
    sample.pm05_valid = true;
    sample.pm05 = 123.0f;
    sample.pm1_valid = true;
    sample.pm1 = 4.0f;
    sample.pm25_valid = true;
    sample.pm25 = 5.0f;
    sample.pm4_valid = true;
    sample.pm4 = 6.0f;
    sample.pm10_valid = true;
    sample.pm10 = 7.0f;
    sample.pm_valid = true;
}

void test_sensor_manager_holds_climate_and_particles_after_sen6x_start() {
    StorageManager storage;
    storage.begin();
    PressureHistory history;
    SensorManager manager;
    SensorData data;
    manager.begin(storage, 0.0f, 0.0f);

    auto &sen = Sen66::state();
    sen.provide_data = true;
    sen.poll_changed = true;
    sen.update_last_data_on_poll = true;
    fillSen6xSample(sen.poll_data);

    // Both holds active: only the gas channels of the sample get through.
    sen.climate_settle = true;
    sen.pm_startup = true;
    setMillis(Config::SEN66_POLL_MS);
    SensorManager::PollResult result = manager.poll(data, storage, history, true);
    TEST_ASSERT_TRUE(result.data_changed);
    TEST_ASSERT_FALSE(data.temp_valid);
    TEST_ASSERT_FALSE(data.hum_valid);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, data.temperature);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, data.humidity);
    TEST_ASSERT_FALSE(data.pm_valid);
    TEST_ASSERT_FALSE(data.pm05_valid);
    TEST_ASSERT_FALSE(data.pm1_valid);
    TEST_ASSERT_FALSE(data.pm25_valid);
    TEST_ASSERT_FALSE(data.pm4_valid);
    TEST_ASSERT_FALSE(data.pm10_valid);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, data.pm25);
    TEST_ASSERT_TRUE(data.co2_valid);
    TEST_ASSERT_EQUAL(650, data.co2);
    TEST_ASSERT_TRUE(data.voc_valid);
    TEST_ASSERT_TRUE(data.nox_valid);
    // History consumers must see the same held state, not the raw sample.
    TEST_ASSERT_FALSE(result.history_data.temp_valid);
    TEST_ASSERT_FALSE(result.history_data.hum_valid);
    TEST_ASSERT_FALSE(result.history_data.pm25_valid);
    TEST_ASSERT_TRUE(result.history_data.co2_valid);

    // Particle start-up over, climate still settling.
    sen.pm_startup = false;
    advanceMillis(Config::SEN66_POLL_MS);
    result = manager.poll(data, storage, history, true);
    TEST_ASSERT_TRUE(data.pm_valid);
    TEST_ASSERT_TRUE(data.pm05_valid);
    TEST_ASSERT_TRUE(data.pm25_valid);
    TEST_ASSERT_EQUAL_FLOAT(5.0f, data.pm25);
    TEST_ASSERT_FALSE(data.temp_valid);
    TEST_ASSERT_FALSE(data.hum_valid);
    TEST_ASSERT_FALSE(result.history_data.temp_valid);
    TEST_ASSERT_TRUE(result.history_data.pm25_valid);

    // Settled: the next sample is published unchanged.
    sen.climate_settle = false;
    sen.poll_data.temperature = 22.2f;
    sen.poll_data.humidity = 64.0f;
    advanceMillis(Config::SEN66_POLL_MS);
    result = manager.poll(data, storage, history, true);
    TEST_ASSERT_TRUE(result.data_changed);
    TEST_ASSERT_TRUE(data.temp_valid);
    TEST_ASSERT_TRUE(data.hum_valid);
    TEST_ASSERT_EQUAL_FLOAT(22.2f, data.temperature);
    TEST_ASSERT_EQUAL_FLOAT(64.0f, data.humidity);
    TEST_ASSERT_TRUE(result.history_data.temp_valid);
    TEST_ASSERT_EQUAL_FLOAT(22.2f, result.history_data.temperature);
}

void test_sensor_manager_sen6x_restart_hold_removes_previous_climate_values() {
    StorageManager storage;
    storage.begin();
    PressureHistory history;
    SensorManager manager;
    SensorData data;
    manager.begin(storage, 0.0f, 0.0f);

    auto &sen = Sen66::state();
    sen.provide_data = true;
    sen.poll_changed = true;
    sen.update_last_data_on_poll = true;
    fillSen6xSample(sen.poll_data);
    sen.poll_data.temperature = 22.2f;
    sen.poll_data.humidity = 64.0f;

    setMillis(Config::SEN66_POLL_MS);
    manager.poll(data, storage, history, true);
    TEST_ASSERT_TRUE(data.temp_valid);
    TEST_ASSERT_TRUE(data.pm_valid);

    // A runtime restart (ASC change, CO2 calibration, VOC reset) re-arms the
    // hold; the settled values from before the restart must not stay on show
    // next to a sensor that is reporting shifted ones.
    sen.climate_settle = true;
    sen.pm_startup = true;
    sen.provide_data = false; // No new sample has arrived yet.
    sen.poll_changed = false;
    advanceMillis(20);
    const SensorManager::PollResult result = manager.poll(data, storage, history, true);
    TEST_ASSERT_TRUE(result.data_changed);
    TEST_ASSERT_FALSE(data.temp_valid);
    TEST_ASSERT_FALSE(data.hum_valid);
    TEST_ASSERT_FALSE(data.pm_valid);
    TEST_ASSERT_TRUE(data.co2_valid);

    // Nothing left to clear: an idle pass must not report a change.
    advanceMillis(20);
    const SensorManager::PollResult idle = manager.poll(data, storage, history, true);
    TEST_ASSERT_FALSE(idle.data_changed);
}

void test_sensor_manager_before_begin_suppresses_poll_and_public_operations() {
    StorageManager storage;
    storage.begin();
    PressureHistory history;
    SensorManager manager;
    SensorData data{};
    uint16_t correction = 123;

    const SensorManager::PollResult result = manager.poll(data, storage, history, true);

    TEST_ASSERT_FALSE(result.data_changed);
    TEST_ASSERT_FALSE(result.warmup_changed);
    TEST_ASSERT_FALSE(Sen66::state().save_voc_called);
    TEST_ASSERT_FALSE(Sen66::state().update_pressure_called);
    TEST_ASSERT_FALSE(manager.deviceReset());
    TEST_ASSERT_FALSE(manager.start(true));
    TEST_ASSERT_FALSE(manager.setAscEnabled(true));
    TEST_ASSERT_FALSE(manager.calibrateFrc(400, false, 0.0f, correction));
    TEST_ASSERT_FALSE(manager.resetVocState(storage, 1000U));
    manager.scheduleRetry(1000);
    TEST_ASSERT_FALSE(Sen66::state().device_reset_called);
    TEST_ASSERT_FALSE(Sen66::state().start_called);
}

void test_sensor_manager_shared_i2c_gate_blocks_runtime_driver_paths() {
    StorageManager storage;
    storage.begin();
    PressureHistory history;
    SensorManager manager;
    SensorData data{};
    uint16_t correction = 123;

    Sen0466::state().start_ok = true;
    DfrOptionalGasSensor::state().start_ok = true;
    DfrOptionalGasSensor::state().gas_type =
        DfrOptionalGasSensor::OptionalGasType::NH3;
    manager.begin(storage, 0.0f, 0.0f);

    const uint32_t offsets_before = Sen66::state().set_offsets_call_count;
    const uint8_t start_before = Sen66::state().start_call_count;
    Sen66::state().save_voc_called = false;
    Sen66::state().clear_voc_called = false;
    Sen66::state().device_reset_called = false;
    Sfa40::state().has_new_data = true;
    Bmp580::state().has_new_data = true;

    manager.disableSharedI2c();
    manager.disableSharedI2c();
    TEST_ASSERT_FALSE(manager.isSharedI2cAvailable());

    const SensorManager::PollResult result = manager.poll(data, storage, history, true);
    manager.setOffsets(1.0f, 2.0f);
    TEST_ASSERT_FALSE(manager.deviceReset());
    manager.scheduleRetry(1000U);
    TEST_ASSERT_FALSE(manager.start(true));
    TEST_ASSERT_FALSE(manager.setAscEnabled(false));
    TEST_ASSERT_FALSE(manager.calibrateFrc(420U, false, 0.0f, correction));
    TEST_ASSERT_FALSE(manager.resetVocState(storage, 1000U));

    TEST_ASSERT_FALSE(result.data_changed);
    TEST_ASSERT_FALSE(result.warmup_changed);
    TEST_ASSERT_EQUAL_UINT32(offsets_before, Sen66::state().set_offsets_call_count);
    TEST_ASSERT_EQUAL_UINT8(start_before, Sen66::state().start_call_count);
    TEST_ASSERT_EQUAL_UINT32(0U, Sen66::state().poll_call_count);
    TEST_ASSERT_EQUAL_UINT32(0U, Sen66::state().frc_call_count);
    TEST_ASSERT_EQUAL_UINT32(0U, Sen66::state().asc_call_count);
    TEST_ASSERT_FALSE(Sen66::state().save_voc_called);
    TEST_ASSERT_FALSE(Sen66::state().clear_voc_called);
    TEST_ASSERT_FALSE(Sen66::state().device_reset_called);
    TEST_ASSERT_EQUAL_UINT32(0U, Bmp580::state().poll_call_count);
    TEST_ASSERT_EQUAL_UINT32(0U, Sfa40::state().poll_call_count);
    TEST_ASSERT_EQUAL_UINT32(0U, Sen0466::state().poll_call_count);
    TEST_ASSERT_EQUAL_UINT32(0U, DfrOptionalGasSensor::state().poll_call_count);
    TEST_ASSERT_TRUE(Bmp580::state().has_new_data);
    TEST_ASSERT_TRUE(Sfa40::state().has_new_data);
}

void test_sensor_manager_begin_is_only_path_that_reopens_shared_i2c_gate() {
    StorageManager storage;
    storage.begin();
    PressureHistory history;
    SensorManager manager;
    SensorData data{};

    Bmp580::state().start_ok = false;
    Bmp3xx::state().start_ok = false;
    Dps310::state().start_ok = false;
    Sfa40::state().status = Sfa40::Status::Absent;
    Sfa30::state().status = Sfa30::Status::Absent;
    manager.begin(storage, 0.0f, 0.0f);
    manager.disableSharedI2c();

    setMillis(1000U);
    manager.poll(data, storage, history, true);
    TEST_ASSERT_EQUAL_UINT8(0U, Bmp580::state().late_start_begin_count);
    TEST_ASSERT_EQUAL_UINT8(0U, Sfa40::state().late_start_begin_count);

    manager.begin(storage, 0.0f, 0.0f);
    TEST_ASSERT_TRUE(manager.isSharedI2cAvailable());
    setMillis(2000U);
    manager.poll(data, storage, history, true); // Select pressure retry.
    manager.poll(data, storage, history, true); // Begin BMP58x retry.
    TEST_ASSERT_EQUAL_UINT8(1U, Bmp580::state().late_start_begin_count);
}

void test_sensor_manager_disable_closes_gate_without_waiting_for_active_user() {
    SensorManager manager;
    manager.setSharedI2cActiveUsersForTest(1U);
    setMillis(1234U);

    manager.disableSharedI2c();

    TEST_ASSERT_FALSE(manager.isSharedI2cAvailable());
    TEST_ASSERT_EQUAL_UINT32(1234U, getMillis());
    manager.setSharedI2cActiveUsersForTest(0U);
}

void test_sensor_manager_exclusive_lease_blocks_poll_without_waiting() {
    StorageManager storage;
    storage.begin();
    PressureHistory history;
    SensorManager manager;
    SensorData data{};
    manager.begin(storage, 0.0f, 0.0f);
    manager.setSharedI2cActiveUsersForTest(1U);
    setMillis(1234U);

    const SensorManager::PollResult result =
        manager.poll(data, storage, history, true);

    TEST_ASSERT_FALSE(result.data_changed);
    TEST_ASSERT_EQUAL_UINT32(0U, Sen66::state().poll_call_count);
    TEST_ASSERT_EQUAL_UINT32(1234U, getMillis());
    manager.setSharedI2cActiveUsersForTest(0U);
}

void test_sensor_manager_command_lease_timeout_is_bounded_across_rollover() {
    StorageManager storage;
    storage.begin();
    SensorManager manager;
    manager.begin(storage, 0.0f, 0.0f);
    manager.setSharedI2cActiveUsersForTest(1U);
    setMillis(UINT32_MAX - 200U);

    TEST_ASSERT_FALSE(manager.setAscEnabled(false));
    TEST_ASSERT_EQUAL_UINT32(299U, getMillis());
    TEST_ASSERT_EQUAL_UINT32(0U, Sen66::state().asc_call_count);

    manager.setSharedI2cActiveUsersForTest(0U);
    TEST_ASSERT_TRUE(manager.setAscEnabled(false));
    TEST_ASSERT_EQUAL_UINT32(1U, Sen66::state().asc_call_count);
}

void test_sensor_manager_voc_reset_is_one_exclusive_operation() {
    Sen6x::selectedModel() = Sen6x::Model::Sen69c;
    StorageManager storage;
    storage.begin();
    SensorManager manager;
    manager.begin(storage, 0.0f, 0.0f);

    setMillis(250U);
    TEST_ASSERT_TRUE(manager.resetVocState(storage, 1000U));
    TEST_ASSERT_TRUE(Sen66::state().clear_voc_called);
    TEST_ASSERT_TRUE(Sen66::state().device_reset_called);
    TEST_ASSERT_EQUAL_UINT32(1250U, manager.sen66NextRetryMsForTest());

    Sen66::state().clear_voc_called = false;
    Sen66::state().device_reset_called = false;
    manager.setSharedI2cActiveUsersForTest(1U);
    TEST_ASSERT_FALSE(manager.resetVocState(storage, 1000U));
    TEST_ASSERT_FALSE(Sen66::state().clear_voc_called);
    TEST_ASSERT_FALSE(Sen66::state().device_reset_called);
    manager.setSharedI2cActiveUsersForTest(0U);

    Sen66::state().device_reset_ok = false;
    Sen66::state().clear_voc_called = false;
    setMillis(500U);
    TEST_ASSERT_FALSE(manager.resetVocState(storage, 2000U));
    TEST_ASSERT_FALSE(Sen66::state().clear_voc_called);
    TEST_ASSERT_EQUAL_UINT32(1250U, manager.sen66NextRetryMsForTest());
}

void test_sensor_manager_wait_for_shared_i2c_idle_handles_idle_and_zero_timeout() {
    SensorManager manager;

    TEST_ASSERT_TRUE(manager.waitForSharedI2cIdle(0U));

    manager.setSharedI2cActiveUsersForTest(1U);
    TEST_ASSERT_FALSE(manager.waitForSharedI2cIdle(0U));
    TEST_ASSERT_EQUAL_UINT32(0U, getMillis());
    manager.setSharedI2cActiveUsersForTest(0U);
}

void test_sensor_manager_wait_for_shared_i2c_idle_is_bounded_across_rollover() {
    SensorManager manager;
    manager.setSharedI2cActiveUsersForTest(1U);
    setMillis(UINT32_MAX - 2U);

    TEST_ASSERT_FALSE(manager.waitForSharedI2cIdle(5U));
    TEST_ASSERT_EQUAL_UINT32(2U, getMillis());
    manager.setSharedI2cActiveUsersForTest(0U);
}

void test_sensor_manager_pm05_clamps_to_sensor_limit() {
    StorageManager storage;
    storage.begin();
    PressureHistory history;
    SensorManager manager;
    SensorData data;

    manager.begin(storage, 0.0f, 0.0f);

    data.pm05_valid = true;
    data.pm05 = Config::SEN66_PM_NUM_MAX_PPCM3 + 500.0f;

    SensorManager::PollResult result =
        manager.poll(data, storage, history, true);

    TEST_ASSERT_TRUE(result.data_changed);
    TEST_ASSERT_TRUE(data.pm05_valid);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, Config::SEN66_PM_NUM_MAX_PPCM3, data.pm05);
}

void test_sensor_manager_pm1_invalid_resets_stale_value() {
    StorageManager storage;
    storage.begin();
    PressureHistory history;
    SensorManager manager;
    SensorData data;

    manager.begin(storage, 0.0f, 0.0f);

    data.pm1_valid = false;
    data.pm1 = 17.5f;

    SensorManager::PollResult result =
        manager.poll(data, storage, history, true);

    TEST_ASSERT_TRUE(result.data_changed);
    TEST_ASSERT_FALSE(data.pm1_valid);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, data.pm1);
}

void test_sensor_manager_without_co_sensor_keeps_pm1_and_clears_co() {
    StorageManager storage;
    storage.begin();
    PressureHistory history;
    SensorManager manager;
    SensorData data;

    auto &co = Sen0466::state();
    co.start_ok = false;

    manager.begin(storage, 0.0f, 0.0f);

    data.pm1_valid = true;
    data.pm1 = 6.0f;
    data.co_sensor_present = true;
    data.co_valid = true;
    data.co_warmup = true;
    data.co_ppm = 3.5f;

    SensorManager::PollResult result =
        manager.poll(data, storage, history, true);

    TEST_ASSERT_TRUE(result.data_changed);
    TEST_ASSERT_FALSE(data.co_sensor_present);
    TEST_ASSERT_FALSE(data.co_valid);
    TEST_ASSERT_FALSE(data.co_warmup);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, data.co_ppm);
    TEST_ASSERT_TRUE(data.pm1_valid);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 6.0f, data.pm1);
}

void test_sensor_manager_optional_gas_nh3_updates_generic_and_legacy_fields() {
    StorageManager storage;
    storage.begin();
    PressureHistory history;
    SensorManager manager;
    SensorData data;

    auto &optional_gas = DfrOptionalGasSensor::state();
    optional_gas.start_ok = true;
    optional_gas.present = true;
    optional_gas.data_valid = true;
    optional_gas.warmup = false;
    optional_gas.ppm = 12.5f;
    optional_gas.gas_type = DfrOptionalGasSensor::OptionalGasType::NH3;

    manager.begin(storage, 0.0f, 0.0f);

    SensorManager::PollResult result =
        manager.poll(data, storage, history, true);

    TEST_ASSERT_TRUE(result.data_changed);
    TEST_ASSERT_TRUE(data.optional_gas_sensor_present);
    TEST_ASSERT_TRUE(data.optional_gas_valid);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 12.5f, data.optional_gas_ppm);
    TEST_ASSERT_EQUAL(static_cast<uint8_t>(DfrOptionalGasSensor::OptionalGasType::NH3),
                      data.optional_gas_type);
    TEST_ASSERT_TRUE(data.nh3_sensor_present);
    TEST_ASSERT_TRUE(data.nh3_valid);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 12.5f, data.nh3_ppm);
}

void test_sensor_manager_optional_gas_so2_does_not_populate_nh3_compat_fields() {
    StorageManager storage;
    storage.begin();
    PressureHistory history;
    SensorManager manager;
    SensorData data;

    auto &optional_gas = DfrOptionalGasSensor::state();
    optional_gas.start_ok = true;
    optional_gas.present = true;
    optional_gas.data_valid = true;
    optional_gas.warmup = false;
    optional_gas.ppm = 7.5f;
    optional_gas.gas_type = DfrOptionalGasSensor::OptionalGasType::SO2;

    manager.begin(storage, 0.0f, 0.0f);

    SensorManager::PollResult result =
        manager.poll(data, storage, history, true);

    TEST_ASSERT_TRUE(result.data_changed);
    TEST_ASSERT_TRUE(data.optional_gas_sensor_present);
    TEST_ASSERT_TRUE(data.optional_gas_valid);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 7.5f, data.optional_gas_ppm);
    TEST_ASSERT_EQUAL(static_cast<uint8_t>(DfrOptionalGasSensor::OptionalGasType::SO2),
                      data.optional_gas_type);
    TEST_ASSERT_FALSE(data.nh3_sensor_present);
    TEST_ASSERT_FALSE(data.nh3_valid);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, data.nh3_ppm);
}

void test_sensor_manager_optional_gas_h2s_updates_generic_without_nh3_compat_fields() {
    StorageManager storage;
    storage.begin();
    PressureHistory history;
    SensorManager manager;
    SensorData data;

    auto &optional_gas = DfrOptionalGasSensor::state();
    optional_gas.start_ok = true;
    optional_gas.present = true;
    optional_gas.data_valid = true;
    optional_gas.warmup = false;
    optional_gas.ppm = 18.0f;
    optional_gas.gas_type = DfrOptionalGasSensor::OptionalGasType::H2S;

    manager.begin(storage, 0.0f, 0.0f);

    SensorManager::PollResult result =
        manager.poll(data, storage, history, true);

    TEST_ASSERT_TRUE(result.data_changed);
    TEST_ASSERT_TRUE(data.optional_gas_sensor_present);
    TEST_ASSERT_TRUE(data.optional_gas_valid);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 18.0f, data.optional_gas_ppm);
    TEST_ASSERT_EQUAL(static_cast<uint8_t>(DfrOptionalGasSensor::OptionalGasType::H2S),
                      data.optional_gas_type);
    TEST_ASSERT_FALSE(data.nh3_sensor_present);
    TEST_ASSERT_FALSE(data.nh3_valid);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, data.nh3_ppm);
}

void test_sensor_manager_optional_gas_o3_updates_generic_without_nh3_compat_fields() {
    StorageManager storage;
    storage.begin();
    PressureHistory history;
    SensorManager manager;
    SensorData data;

    auto &optional_gas = DfrOptionalGasSensor::state();
    optional_gas.start_ok = true;
    optional_gas.present = true;
    optional_gas.data_valid = true;
    optional_gas.warmup = false;
    optional_gas.ppm = 0.23f;
    optional_gas.ppm_decimals = 2;
    optional_gas.gas_type = DfrOptionalGasSensor::OptionalGasType::O3;

    manager.begin(storage, 0.0f, 0.0f);

    SensorManager::PollResult result =
        manager.poll(data, storage, history, true);

    TEST_ASSERT_TRUE(result.data_changed);
    TEST_ASSERT_TRUE(data.optional_gas_sensor_present);
    TEST_ASSERT_TRUE(data.optional_gas_valid);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.23f, data.optional_gas_ppm);
    TEST_ASSERT_EQUAL_UINT8(2, data.optional_gas_ppm_decimals);
    TEST_ASSERT_EQUAL(static_cast<uint8_t>(DfrOptionalGasSensor::OptionalGasType::O3),
                      data.optional_gas_type);
    TEST_ASSERT_FALSE(data.nh3_sensor_present);
    TEST_ASSERT_FALSE(data.nh3_valid);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, data.nh3_ppm);
}

void test_sensor_manager_optional_gas_publishes_one_two_decimal_step() {
    StorageManager storage;
    storage.begin();
    PressureHistory history;
    SensorManager manager;
    SensorData data;

    auto &optional_gas = DfrOptionalGasSensor::state();
    optional_gas.start_ok = true;
    optional_gas.present = true;
    optional_gas.data_valid = true;
    optional_gas.warmup = false;
    optional_gas.ppm = 0.23f;
    optional_gas.ppm_decimals = 2;
    optional_gas.gas_type = DfrOptionalGasSensor::OptionalGasType::O3;

    manager.begin(storage, 0.0f, 0.0f);
    const SensorManager::PollResult first =
        manager.poll(data, storage, history, true);
    TEST_ASSERT_TRUE(first.data_changed);
    TEST_ASSERT_FLOAT_WITHIN(0.0001f, 0.23f, data.optional_gas_ppm);

    optional_gas.ppm = 0.24f;
    const SensorManager::PollResult second =
        manager.poll(data, storage, history, true);

    TEST_ASSERT_TRUE(second.data_changed);
    TEST_ASSERT_FLOAT_WITHIN(0.0001f, 0.24f, data.optional_gas_ppm);
    TEST_ASSERT_EQUAL_UINT8(2, data.optional_gas_ppm_decimals);
}

void test_sensor_manager_optional_gas_o2_updates_generic_without_nh3_compat_fields() {
    StorageManager storage;
    storage.begin();
    PressureHistory history;
    SensorManager manager;
    SensorData data;

    auto &optional_gas = DfrOptionalGasSensor::state();
    optional_gas.start_ok = true;
    optional_gas.present = true;
    optional_gas.data_valid = true;
    optional_gas.warmup = false;
    optional_gas.ppm = 20.9f;
    optional_gas.ppm_decimals = 1;
    optional_gas.gas_type = DfrOptionalGasSensor::OptionalGasType::O2;

    manager.begin(storage, 0.0f, 0.0f);
    SensorManager::PollResult result = manager.poll(data, storage, history, true);

    TEST_ASSERT_TRUE(result.data_changed);
    TEST_ASSERT_TRUE(data.optional_gas_sensor_present);
    TEST_ASSERT_TRUE(data.optional_gas_valid);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 20.9f, data.optional_gas_ppm);
    TEST_ASSERT_EQUAL_UINT8(1, data.optional_gas_ppm_decimals);
    TEST_ASSERT_EQUAL(static_cast<uint8_t>(DfrOptionalGasSensor::OptionalGasType::O2),
                      data.optional_gas_type);
    TEST_ASSERT_FALSE(data.nh3_sensor_present);
    TEST_ASSERT_FALSE(data.nh3_valid);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, data.nh3_ppm);
}

void test_sensor_manager_sfa_absent_is_not_fault() {
    StorageManager storage;
    storage.begin();
    PressureHistory history;
    SensorManager manager;
    SensorData data;

    auto &sfa = Sfa40::state();
    sfa.status = Sfa40::Status::Absent;

    manager.begin(storage, 0.0f, 0.0f);

    TEST_ASSERT_FALSE(manager.isSfaPresent());
    TEST_ASSERT_FALSE(manager.isSfaOk());
    TEST_ASSERT_FALSE(manager.hasSfaFault());

    SensorManager::PollResult result =
        manager.poll(data, storage, history, true);
    TEST_ASSERT_FALSE(result.data_changed);
}

void test_sensor_manager_falls_back_to_sfa30_when_sfa40_probe_is_rejected() {
    StorageManager storage;
    storage.begin();
    PressureHistory history;
    SensorManager manager;
    SensorData data;

    auto &sfa40 = Sfa40::state();
    sfa40.status = Sfa40::Status::Fault;
    sfa40.fallback_to_sfa30 = true;

    auto &sfa30 = Sfa30::state();
    sfa30.status = Sfa30::Status::Ok;
    sfa30.has_new_data = true;
    sfa30.hcho_ppb = 14.2f;

    manager.begin(storage, 0.0f, 0.0f);

    TEST_ASSERT_TRUE(manager.isSfaPresent());
    TEST_ASSERT_TRUE(manager.isSfaOk());
    TEST_ASSERT_FALSE(manager.hasSfaFault());
    TEST_ASSERT_FALSE(manager.isSfaWarmupActive());

    SensorManager::PollResult result =
        manager.poll(data, storage, history, true);
    TEST_ASSERT_TRUE(result.data_changed);
    TEST_ASSERT_TRUE(data.hcho_valid);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 14.2f, data.hcho);
}

void test_sensor_manager_warm_restart_prefers_confirmed_sfa30_before_sfa40() {
    StorageManager storage;
    storage.begin();
    SensorManager manager;

    boot_reset_reason = ESP_RST_SW;
    boot_board_cold_start = false;
    boot_peripherals_cold_start = false;

    auto &sfa30 = Sfa30::state();
    sfa30.probe_ok = true;
    sfa30.status = Sfa30::Status::Ok;

    auto &sfa40 = Sfa40::state();
    sfa40.status = Sfa40::Status::Ok;

    manager.begin(storage, 0.0f, 0.0f);

    TEST_ASSERT_TRUE(sfa30.probe_called);
    TEST_ASSERT_TRUE(sfa30.start_called);
    TEST_ASSERT_FALSE(sfa40.start_called);
    TEST_ASSERT_TRUE(manager.isSfaPresent());
    TEST_ASSERT_TRUE(manager.isSfaOk());
}

void test_sensor_manager_sfa30_software_restart_reports_warmup_then_valid_hcho() {
    boot_reset_reason = ESP_RST_SW;
    boot_board_cold_start = false;
    boot_peripherals_cold_start = false;
    boot_peripherals_may_have_lost_power = false;
    I2cMock::reset();
    I2cMock::setDevicePresent(Config::SFA3X_ADDR, true);

    uint8_t marking[48] = {'S', 'F'};
    for (size_t offset = 0; offset < sizeof(marking); offset += 3) {
        marking[offset + 2] = I2C::crc8(&marking[offset], 2);
    }
    I2cMock::setCommandRead(Config::SFA3X_ADDR, Config::SFA30_CMD_GET_DEVICE_MARKING,
                            marking, sizeof(marking));

    setMillis(12000);
    RealSfa30 driver;
    TEST_ASSERT_TRUE(driver.begin());
    driver.start();
    TEST_ASSERT_TRUE(driver.isOk());

    StorageManager storage;
    storage.begin();
    PressureHistory history;
    SensorManager manager;
    auto &sfa30 = Sfa30::state();
    sfa30.probe_ok = driver.isPresent();
    sfa30.status = static_cast<Sfa30::Status>(driver.status());
    manager.begin(storage, 0.0f, 0.0f);
    TEST_ASSERT_EQUAL(SensorManager::HCHO_SENSOR_SFA30, manager.hchoSensorType());

    SensorData data{};
    const auto pollHcho = [&](uint8_t raw_hcho) {
        uint8_t frame[9] = {0, raw_hcho};
        for (size_t offset = 0; offset < sizeof(frame); offset += 3) {
            frame[offset + 2] = I2C::crc8(&frame[offset], 2);
        }
        I2cMock::setCommandRead(Config::SFA3X_ADDR, Config::SFA3X_CMD_READ_VALUES,
                                frame, sizeof(frame));
        driver.poll();
        sfa30.warmup_active = driver.isWarmupActive();
        sfa30.has_new_data = driver.takeNewData(sfa30.hcho_ppb);
        manager.poll(data, storage, history, true);
    };

    pollHcho(0);
    TEST_ASSERT_TRUE(data.hcho_sensor_present);
    TEST_ASSERT_FALSE_MESSAGE(data.hcho_valid, "Manager published the startup zero");
    TEST_ASSERT_TRUE(data.hcho_warmup);

    advanceMillis(Config::SFA3X_POLL_MS);
    pollHcho(89);
    TEST_ASSERT_TRUE(data.hcho_valid);
    TEST_ASSERT_FALSE(data.hcho_warmup);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 17.8f, data.hcho);
}

void test_sensor_manager_restart_stops_only_active_sfa30_after_bus_drain() {
    StorageManager storage;
    storage.begin();
    SensorManager manager;

    boot_reset_reason = ESP_RST_SW;
    boot_board_cold_start = false;
    boot_peripherals_cold_start = false;

    auto &sfa30 = Sfa30::state();
    sfa30.probe_ok = true;
    sfa30.status = Sfa30::Status::Ok;
    Sfa40::state().status = Sfa40::Status::Ok;

    manager.begin(storage, 0.0f, 0.0f);
    TEST_ASSERT_FALSE(manager.stopHchoForRestart());
    TEST_ASSERT_EQUAL_UINT8(0U, sfa30.stop_call_count);

    manager.disableSharedI2c();
    TEST_ASSERT_TRUE(manager.waitForSharedI2cIdle(0U));
    TEST_ASSERT_TRUE(manager.stopHchoForRestart());
    TEST_ASSERT_EQUAL_UINT8(1U, sfa30.stop_call_count);
    TEST_ASSERT_EQUAL_UINT8(0U, Sfa40::state().stop_call_count);
}

void test_sensor_manager_restart_propagates_active_sfa40_stop_failure() {
    StorageManager storage;
    storage.begin();
    SensorManager manager;

    auto &sfa40 = Sfa40::state();
    sfa40.status = Sfa40::Status::Ok;
    sfa40.stop_ok = false;
    Sfa30::state().status = Sfa30::Status::Absent;

    manager.begin(storage, 0.0f, 0.0f);
    manager.disableSharedI2c();
    TEST_ASSERT_TRUE(manager.waitForSharedI2cIdle(0U));
    TEST_ASSERT_FALSE(manager.stopHchoForRestart());
    TEST_ASSERT_EQUAL_UINT8(1U, sfa40.stop_call_count);
    TEST_ASSERT_EQUAL_UINT8(0U, Sfa30::state().stop_call_count);
}

void test_sensor_manager_warm_restart_tries_sfa40_when_sfa30_probe_does_not_confirm() {
    StorageManager storage;
    storage.begin();
    SensorManager manager;

    boot_reset_reason = ESP_RST_SW;
    boot_board_cold_start = false;
    boot_peripherals_cold_start = false;

    auto &sfa30 = Sfa30::state();
    sfa30.probe_ok = false;
    sfa30.status = Sfa30::Status::Fault;

    auto &sfa40 = Sfa40::state();
    sfa40.status = Sfa40::Status::Ok;

    manager.begin(storage, 0.0f, 0.0f);

    TEST_ASSERT_TRUE(sfa30.probe_called);
    TEST_ASSERT_FALSE(sfa30.start_called);
    TEST_ASSERT_TRUE(sfa40.start_called);
    TEST_ASSERT_TRUE(manager.isSfaPresent());
    TEST_ASSERT_TRUE(manager.isSfaOk());
}

void test_sensor_manager_hcho_sensor_label_reports_sfa30_when_active() {
    StorageManager storage;
    storage.begin();
    SensorManager manager;

    auto &sfa40 = Sfa40::state();
    sfa40.status = Sfa40::Status::Fault;
    sfa40.fallback_to_sfa30 = true;

    auto &sfa30 = Sfa30::state();
    sfa30.status = Sfa30::Status::Ok;

    manager.begin(storage, 0.0f, 0.0f);

    TEST_ASSERT_EQUAL_STRING("SFA30", manager.hchoSensorLabel());
}

void test_sensor_manager_cold_start_reported_as_sw_still_tries_sfa40_first() {
    StorageManager storage;
    storage.begin();
    SensorManager manager;

    // The 7-inch board can report ESP_RST_SW after a real power removal.
    boot_reset_reason = ESP_RST_SW;
    boot_board_cold_start = true;
    boot_peripherals_cold_start = true;

    auto &sfa30 = Sfa30::state();
    sfa30.probe_ok = true;
    sfa30.status = Sfa30::Status::Ok;

    auto &sfa40 = Sfa40::state();
    sfa40.status = Sfa40::Status::Ok;

    manager.begin(storage, 0.0f, 0.0f);

    TEST_ASSERT_FALSE(sfa30.probe_called);
    TEST_ASSERT_FALSE(sfa30.start_called);
    TEST_ASSERT_TRUE(sfa40.start_called);
    TEST_ASSERT_EQUAL_UINT8(SensorManager::HCHO_SENSOR_SFA40,
                            manager.hchoSensorType());
}

void test_sensor_manager_hcho_sensor_label_reports_sfa40_when_active() {
    StorageManager storage;
    storage.begin();
    SensorManager manager;

    auto &sfa40 = Sfa40::state();
    sfa40.status = Sfa40::Status::Ok;

    auto &sfa30 = Sfa30::state();
    sfa30.status = Sfa30::Status::Absent;

    manager.begin(storage, 0.0f, 0.0f);

    TEST_ASSERT_EQUAL_STRING("SFA40", manager.hchoSensorLabel());
}

void test_sensor_manager_sfa30_warmup_keeps_new_hcho_data_invalid() {
    StorageManager storage;
    storage.begin();
    PressureHistory history;
    SensorManager manager;
    SensorData data;

    boot_reset_reason = ESP_RST_SW;
    boot_board_cold_start = false;
    boot_peripherals_cold_start = false;

    auto &sfa30 = Sfa30::state();
    sfa30.probe_ok = true;
    sfa30.status = Sfa30::Status::Ok;
    sfa30.warmup_active = true;

    manager.begin(storage, 0.0f, 0.0f);

    sfa30.has_new_data = true;
    sfa30.hcho_ppb = 0.0f;
    SensorManager::PollResult result =
        manager.poll(data, storage, history, true);

    TEST_ASSERT_TRUE(manager.isSfaWarmupActive());
    TEST_ASSERT_TRUE(result.data_changed);
    TEST_ASSERT_TRUE(data.hcho_sensor_present);
    TEST_ASSERT_TRUE(data.hcho_warmup);
    TEST_ASSERT_FALSE(data.hcho_valid);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, data.hcho);
}

void test_sensor_manager_sfa_fault_is_reported() {
    StorageManager storage;
    storage.begin();
    SensorManager manager;

    auto &sfa = Sfa40::state();
    sfa.status = Sfa40::Status::Fault;

    manager.begin(storage, 0.0f, 0.0f);

    TEST_ASSERT_TRUE(manager.isSfaPresent());
    TEST_ASSERT_FALSE(manager.isSfaOk());
    TEST_ASSERT_TRUE(manager.hasSfaFault());
}

void test_sensor_manager_sfa_state_change_marks_data_changed() {
    StorageManager storage;
    storage.begin();
    PressureHistory history;
    SensorManager manager;
    SensorData data;

    auto &sfa = Sfa40::state();
    sfa.status = Sfa40::Status::Ok;
    sfa.warmup_active = false;

    manager.begin(storage, 0.0f, 0.0f);

    SensorManager::PollResult first =
        manager.poll(data, storage, history, true);
    TEST_ASSERT_TRUE(first.data_changed);
    TEST_ASSERT_TRUE(data.hcho_sensor_present);
    TEST_ASSERT_FALSE(data.hcho_warmup);

    sfa.warmup_active = true;
    SensorManager::PollResult second =
        manager.poll(data, storage, history, true);
    TEST_ASSERT_TRUE(second.data_changed);
    TEST_ASSERT_TRUE(data.hcho_sensor_present);
    TEST_ASSERT_TRUE(data.hcho_warmup);

    sfa.warmup_active = false;
    sfa.status = Sfa40::Status::Fault;
    SensorManager::PollResult third =
        manager.poll(data, storage, history, true);
    TEST_ASSERT_TRUE(third.data_changed);
    TEST_ASSERT_TRUE(data.hcho_sensor_present);
    TEST_ASSERT_FALSE(data.hcho_warmup);
}

void test_sensor_manager_sfa_fault_invalidates_previous_hcho_value() {
    StorageManager storage;
    storage.begin();
    PressureHistory history;
    SensorManager manager;
    SensorData data;

    auto &sfa = Sfa40::state();
    sfa.status = Sfa40::Status::Ok;
    sfa.warmup_active = false;

    manager.begin(storage, 0.0f, 0.0f);

    sfa.has_new_data = true;
    sfa.hcho_ppb = 18.4f;
    SensorManager::PollResult first =
        manager.poll(data, storage, history, true);
    TEST_ASSERT_TRUE(first.data_changed);
    TEST_ASSERT_TRUE(data.hcho_valid);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 18.4f, data.hcho);

    sfa.status = Sfa40::Status::Fault;
    sfa.has_new_data = false;
    SensorManager::PollResult second =
        manager.poll(data, storage, history, true);
    TEST_ASSERT_TRUE(second.data_changed);
    TEST_ASSERT_FALSE(data.hcho_valid);
    TEST_ASSERT_TRUE(sfa.invalidate_called);
}

void test_sensor_manager_sfa_warmup_keeps_new_hcho_data_invalid() {
    StorageManager storage;
    storage.begin();
    PressureHistory history;
    SensorManager manager;
    SensorData data;

    auto &sfa = Sfa40::state();
    sfa.status = Sfa40::Status::Ok;
    sfa.warmup_active = true;

    manager.begin(storage, 0.0f, 0.0f);

    sfa.has_new_data = true;
    sfa.hcho_ppb = 22.7f;
    SensorManager::PollResult result =
        manager.poll(data, storage, history, true);
    TEST_ASSERT_TRUE(result.data_changed);
    TEST_ASSERT_FALSE(data.hcho_valid);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 22.7f, data.hcho);
}

void test_sensor_manager_sfa_warmup_invalidates_previous_hcho_value() {
    StorageManager storage;
    storage.begin();
    PressureHistory history;
    SensorManager manager;
    SensorData data;

    auto &sfa = Sfa40::state();
    sfa.status = Sfa40::Status::Ok;
    sfa.warmup_active = false;

    manager.begin(storage, 0.0f, 0.0f);

    sfa.has_new_data = true;
    sfa.hcho_ppb = 19.1f;
    SensorManager::PollResult first =
        manager.poll(data, storage, history, true);
    TEST_ASSERT_TRUE(first.data_changed);
    TEST_ASSERT_TRUE(data.hcho_valid);

    sfa.warmup_active = true;
    sfa.has_new_data = false;
    SensorManager::PollResult second =
        manager.poll(data, storage, history, true);
    TEST_ASSERT_TRUE(second.data_changed);
    TEST_ASSERT_FALSE(data.hcho_valid);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 19.1f, data.hcho);
}

void test_sensor_manager_clamps_hcho_to_sfa40_max_range() {
    StorageManager storage;
    storage.begin();
    PressureHistory history;
    SensorManager manager;
    SensorData data;

    manager.begin(storage, 0.0f, 0.0f);

    data.hcho_valid = true;
    data.hcho = Config::SFA40_HCHO_MAX_PPB + 500.0f;

    SensorManager::PollResult result =
        manager.poll(data, storage, history, true);

    TEST_ASSERT_TRUE(result.data_changed);
    TEST_ASSERT_TRUE(data.hcho_valid);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, Config::SFA40_HCHO_MAX_PPB, data.hcho);
}

void test_sensor_manager_bmp58x_label_reports_bmp580_581_family() {
    StorageManager storage;
    storage.begin();
    SensorManager manager;

    Bmp580::variant_state() = Bmp580::Variant::BMP580_581;

    manager.begin(storage, 0.0f, 0.0f);

    TEST_ASSERT_EQUAL(SensorManager::PRESSURE_BMP58X, manager.pressureSensorType());
    TEST_ASSERT_EQUAL_STRING("BMP580/581:", manager.pressureSensorLabel());
}

void test_sensor_manager_bmp58x_label_reports_bmp585() {
    StorageManager storage;
    storage.begin();
    SensorManager manager;

    Bmp580::variant_state() = Bmp580::Variant::BMP585;

    manager.begin(storage, 0.0f, 0.0f);

    TEST_ASSERT_EQUAL(SensorManager::PRESSURE_BMP58X, manager.pressureSensorType());
    TEST_ASSERT_EQUAL_STRING("BMP585:", manager.pressureSensorLabel());
}

void test_sensor_manager_bmp3xx_label_reports_bmp388() {
    StorageManager storage;
    storage.begin();
    SensorManager manager;

    Bmp580::state().start_ok = false;
    Bmp3xx::variant_state() = Bmp3xx::Variant::BMP388;

    manager.begin(storage, 0.0f, 0.0f);

    TEST_ASSERT_EQUAL(SensorManager::PRESSURE_BMP3XX, manager.pressureSensorType());
    TEST_ASSERT_EQUAL_STRING("BMP388:", manager.pressureSensorLabel());
}

void test_sensor_manager_bmp3xx_label_reports_bmp390() {
    StorageManager storage;
    storage.begin();
    SensorManager manager;

    Bmp580::state().start_ok = false;
    Bmp3xx::variant_state() = Bmp3xx::Variant::BMP390;

    manager.begin(storage, 0.0f, 0.0f);

    TEST_ASSERT_EQUAL(SensorManager::PRESSURE_BMP3XX, manager.pressureSensorType());
    TEST_ASSERT_EQUAL_STRING("BMP390:", manager.pressureSensorLabel());
}

void test_sensor_manager_falls_back_to_dps310_after_bmp_families_fail() {
    StorageManager storage;
    storage.begin();
    SensorManager manager;

    Bmp580::state().start_ok = false;
    Bmp3xx::state().start_ok = false;
    Dps310::state().start_ok = true;

    manager.begin(storage, 0.0f, 0.0f);

    TEST_ASSERT_EQUAL(SensorManager::PRESSURE_DPS310, manager.pressureSensorType());
    TEST_ASSERT_EQUAL_STRING("DPS310:", manager.pressureSensorLabel());
}

void test_sensor_manager_stale_resets_temp_warning_state() {
    StorageManager storage;
    storage.begin();
    PressureHistory history;
    SensorManager manager;
    SensorData data;

    manager.begin(storage, 0.0f, 0.0f);
    Logger::resetRecentForTest();

    auto &sen = Sen66::state();
    sen.provide_data = true;
    sen.poll_changed = true;
    sen.update_last_data_on_poll = true;
    sen.poll_data = SensorData{};
    sen.poll_data.temp_valid = true;
    sen.poll_data.temperature = 45.0f;

    setMillis(Config::SEN66_POLL_MS);
    SensorManager::PollResult first =
        manager.poll(data, storage, history, true);
    TEST_ASSERT_TRUE(first.data_changed);
    TEST_ASSERT_TRUE(recentContainsMessagePrefix("Temperature outside recommended range:"));

    Logger::resetRecentForTest();
    sen.provide_data = false;
    sen.poll_changed = false;
    sen.update_last_data_on_poll = false;
    setMillis(sen.last_data_ms + Config::SEN66_STALE_MS + 1);
    SensorManager::PollResult stale =
        manager.poll(data, storage, history, true);
    TEST_ASSERT_TRUE(stale.data_changed);
    TEST_ASSERT_FALSE(data.temp_valid);

    Logger::resetRecentForTest();
    sen.provide_data = true;
    sen.poll_changed = true;
    sen.update_last_data_on_poll = true;
    sen.poll_data = SensorData{};
    sen.poll_data.temp_valid = true;
    sen.poll_data.temperature = 45.0f;
    setMillis(getMillis() + Config::SEN66_POLL_MS);
    SensorManager::PollResult second =
        manager.poll(data, storage, history, true);
    TEST_ASSERT_TRUE(second.data_changed);
    TEST_ASSERT_TRUE(recentContainsMessagePrefix("Temperature outside recommended range:"));
}

static SensorManager::PollResult driveStartupSequences(
    SensorManager &manager,
    SensorData &data,
    StorageManager &storage,
    PressureHistory &history,
    uint32_t now_ms,
    size_t polls = 64U) {
    SensorManager::PollResult aggregate;
    setMillis(now_ms);
    for (size_t i = 0; i < polls; ++i) {
        const SensorManager::PollResult current =
            manager.poll(data, storage, history, true);
        aggregate.data_changed = aggregate.data_changed || current.data_changed;
        aggregate.warmup_changed = aggregate.warmup_changed || current.warmup_changed;
    }
    return aggregate;
}

void test_sensor_manager_pressure_probe_follows_bounded_startup_schedule() {
    StorageManager storage;
    storage.begin();
    PressureHistory history;
    SensorManager manager;
    SensorData data;

    Bmp580::state().start_ok = false;
    Bmp3xx::state().start_ok = false;
    Dps310::state().start_ok = false;
    manager.begin(storage, 0.0f, 0.0f);

    TEST_ASSERT_TRUE(manager.isPressureDetecting());
    TEST_ASSERT_EQUAL_UINT8(1, Bmp580::state().start_call_count);
    TEST_ASSERT_EQUAL_UINT8(1, Bmp3xx::state().start_call_count);
    TEST_ASSERT_EQUAL_UINT8(1, Dps310::state().start_call_count);

    setMillis(999);
    manager.poll(data, storage, history, true);
    TEST_ASSERT_EQUAL_UINT8(1, Bmp580::state().start_call_count);

    const uint32_t retry_times[] = {1000U, 3000U, 10000U, 30000U};
    SensorManager::PollResult final_attempt;
    for (uint32_t retry_time : retry_times) {
        final_attempt = driveStartupSequences(manager, data, storage, history, retry_time);
    }

    TEST_ASSERT_TRUE(final_attempt.data_changed);
    TEST_ASSERT_FALSE(manager.isPressureDetecting());
    TEST_ASSERT_EQUAL(SensorManager::PRESSURE_NONE, manager.pressureSensorType());
    TEST_ASSERT_EQUAL_UINT8(1, Bmp580::state().start_call_count);
    TEST_ASSERT_EQUAL_UINT8(1, Bmp3xx::state().start_call_count);
    TEST_ASSERT_EQUAL_UINT8(1, Dps310::state().start_call_count);
    TEST_ASSERT_EQUAL_UINT8(4, Bmp580::state().late_start_begin_count);
    TEST_ASSERT_EQUAL_UINT8(4, Bmp3xx::state().late_start_begin_count);
    TEST_ASSERT_EQUAL_UINT8(4, Dps310::state().late_start_begin_count);

    setMillis(60000);
    manager.poll(data, storage, history, true);
    TEST_ASSERT_EQUAL_UINT8(4, Bmp580::state().late_start_begin_count);
}

void test_sensor_manager_late_pressure_and_sfa_detection_stop_remaining_probes() {
    StorageManager storage;
    storage.begin();
    PressureHistory history;
    SensorManager manager;
    SensorData data;

    Bmp580::state().start_ok = false;
    Bmp3xx::state().start_ok = false;
    Dps310::state().start_ok = false;
    Sfa40::state().status = Sfa40::Status::Absent;
    Sfa30::state().status = Sfa30::Status::Absent;
    manager.begin(storage, 0.0f, 0.0f);

    TEST_ASSERT_TRUE(manager.isPressureDetecting());
    TEST_ASSERT_TRUE(manager.isSfaDetecting());

    Bmp580::state().start_ok = true;
    Sfa40::state().status = Sfa40::Status::Ok;
    const SensorManager::PollResult detected =
        driveStartupSequences(manager, data, storage, history, 1000U);

    TEST_ASSERT_TRUE(detected.data_changed);
    TEST_ASSERT_FALSE(manager.isPressureDetecting());
    TEST_ASSERT_EQUAL(SensorManager::PRESSURE_BMP58X, manager.pressureSensorType());
    TEST_ASSERT_FALSE(manager.isSfaDetecting());
    TEST_ASSERT_EQUAL(SensorManager::HCHO_SENSOR_SFA40, manager.hchoSensorType());

    const uint8_t pressure_attempts = Bmp580::state().late_start_begin_count;
    const uint8_t sfa_attempts = Sfa40::state().late_start_begin_count;
    setMillis(30000);
    manager.poll(data, storage, history, true);
    TEST_ASSERT_EQUAL_UINT8(pressure_attempts, Bmp580::state().late_start_begin_count);
    TEST_ASSERT_EQUAL_UINT8(sfa_attempts, Sfa40::state().late_start_begin_count);
}

void test_sensor_manager_hcho_probe_stops_after_five_attempts() {
    StorageManager storage;
    storage.begin();
    PressureHistory history;
    SensorManager manager;
    SensorData data;

    Sfa40::state().status = Sfa40::Status::Absent;
    Sfa30::state().status = Sfa30::Status::Absent;
    manager.begin(storage, 0.0f, 0.0f);

    TEST_ASSERT_TRUE(manager.isSfaDetecting());
    const uint32_t retry_times[] = {1000U, 3000U, 10000U, 30000U};
    SensorManager::PollResult final_attempt;
    for (uint32_t retry_time : retry_times) {
        final_attempt = driveStartupSequences(manager, data, storage, history, retry_time);
    }

    TEST_ASSERT_TRUE(final_attempt.data_changed);
    TEST_ASSERT_FALSE(manager.isSfaDetecting());
    TEST_ASSERT_EQUAL_UINT8(1, Sfa40::state().start_call_count);
    TEST_ASSERT_EQUAL_UINT8(1, Sfa30::state().start_call_count);
    TEST_ASSERT_EQUAL_UINT8(4, Sfa40::state().late_start_begin_count);
    TEST_ASSERT_EQUAL_UINT8(4, Sfa30::state().late_start_begin_count);

    setMillis(60000);
    manager.poll(data, storage, history, true);
    TEST_ASSERT_EQUAL_UINT8(4, Sfa40::state().late_start_begin_count);
    TEST_ASSERT_EQUAL_UINT8(4, Sfa30::state().late_start_begin_count);
}

void test_sensor_manager_sen66_uses_grace_then_bounded_startup_schedule() {
    StorageManager storage;
    storage.begin();
    PressureHistory history;
    SensorManager manager;
    SensorData data;

    Sen66::state().ok = false;
    Sen66::state().start_ok = false;
    manager.begin(storage, 0.0f, 0.0f);

    TEST_ASSERT_TRUE(manager.isSen66Detecting());
    setMillis(Config::SEN66_STARTUP_GRACE_MS - 1U);
    manager.poll(data, storage, history, true);
    TEST_ASSERT_EQUAL_UINT8(0, Sen66::state().start_call_count);

    const uint32_t start_ms = Config::SEN66_STARTUP_GRACE_MS;
    const uint32_t attempts[] = {
        start_ms,
        start_ms + 1000U,
        start_ms + 3000U,
        start_ms + 10000U,
        start_ms + 30000U,
    };
    SensorManager::PollResult final_attempt;
    for (uint32_t attempt_ms : attempts) {
        final_attempt = driveStartupSequences(manager, data, storage, history, attempt_ms, 8U);
    }

    TEST_ASSERT_TRUE(final_attempt.data_changed);
    TEST_ASSERT_FALSE(manager.isSen66Detecting());
    TEST_ASSERT_EQUAL_UINT8(0, Sen66::state().start_call_count);
    TEST_ASSERT_EQUAL_UINT8(5, Sen66::state().late_start_begin_count);
    setMillis(start_ms + 60000U);
    manager.poll(data, storage, history, true);
    TEST_ASSERT_EQUAL_UINT8(5, Sen66::state().late_start_begin_count);
}

void test_sensor_manager_late_probes_are_serialized_round_robin() {
    StorageManager storage;
    storage.begin();
    PressureHistory history;
    SensorManager manager;
    SensorData data;

    Bmp580::state().start_ok = false;
    Bmp3xx::state().start_ok = false;
    Dps310::state().start_ok = false;
    Sfa40::state().status = Sfa40::Status::Absent;
    Sfa30::state().status = Sfa30::Status::Absent;
    manager.begin(storage, 0.0f, 0.0f);

    setMillis(1000U);
    manager.poll(data, storage, history, true); // Select pressure.
    manager.poll(data, storage, history, true); // Begin BMP58x.
    TEST_ASSERT_EQUAL_UINT8(1, Bmp580::state().late_start_begin_count);
    TEST_ASSERT_EQUAL_UINT8(0, Sfa40::state().late_start_begin_count);

    for (size_t i = 0; i < 5U; ++i) {
        manager.poll(data, storage, history, true);
    }
    TEST_ASSERT_EQUAL_UINT8(1, Bmp3xx::state().late_start_begin_count);
    TEST_ASSERT_EQUAL_UINT8(1, Dps310::state().late_start_begin_count);
    TEST_ASSERT_EQUAL_UINT8(0, Sfa40::state().late_start_begin_count);

    manager.poll(data, storage, history, true); // Select HCHO next.
    manager.poll(data, storage, history, true); // Begin SFA40.
    TEST_ASSERT_EQUAL_UINT8(1, Sfa40::state().late_start_begin_count);
}


void test_history_freshness_counts_equal_new_acquisitions_once() {
    StorageManager storage; storage.begin(); PressureHistory pressure; SensorManager manager; SensorData data;
    manager.begin(storage,0,0);
    auto &sen=Sen66::state(); sen.provide_data=true; sen.update_last_data_on_poll=true;
    sen.poll_data.temp_valid=true; sen.poll_data.temperature=20;
    sen.poll_data.co2_valid=true; sen.poll_data.co2=700;
    setMillis(100000); auto first=manager.poll(data,storage,pressure,true,true);
    TEST_ASSERT_TRUE(first.history_fresh_mask & ChartsHistory::metricBit(ChartsHistory::METRIC_TEMPERATURE));
    sen.update_last_data_on_poll=false;
    setMillis(100001); auto cached=manager.poll(data,storage,pressure,true,true);
    TEST_ASSERT_FALSE(cached.history_fresh_mask & ChartsHistory::metricBit(ChartsHistory::METRIC_TEMPERATURE));
    sen.update_last_data_on_poll=true;
    setMillis(101000); auto equal=manager.poll(data,storage,pressure,true,true);
    TEST_ASSERT_TRUE(equal.history_fresh_mask & ChartsHistory::metricBit(ChartsHistory::METRIC_TEMPERATURE));
    TEST_ASSERT_FLOAT_WITHIN(.001,20,equal.history_data.temperature);
}

void test_sen69c_history_counts_values_and_particle_numbers_separately() {
    Sen6x::selectedModel() = Sen6x::Model::Sen69c;
    StorageManager storage; storage.begin(); PressureHistory pressure; SensorManager manager; SensorData data;
    manager.begin(storage, 0, 0);
    auto &sen = Sen66::state(); sen.provide_data = true; sen.update_last_data_on_poll = true;
    sen.poll_data.co2_valid = true; sen.poll_data.co2 = 987;
    sen.poll_data.pm05_valid = true; sen.poll_data.pm05 = 12.3f;
    const auto co2 = ChartsHistory::metricBit(ChartsHistory::METRIC_CO2);
    const auto pm05 = ChartsHistory::metricBit(ChartsHistory::METRIC_PM05);
    setMillis(100000); auto values = manager.poll(data, storage, pressure, true, true);
    TEST_ASSERT_TRUE(values.history_fresh_mask & co2);
    TEST_ASSERT_EQUAL(987, values.history_data.co2);
    TEST_ASSERT_FALSE(values.history_fresh_mask & pm05);
    sen.update_last_data_on_poll = false; sen.update_pm05_on_poll = true;
    setMillis(100020); auto numbers = manager.poll(data, storage, pressure, true, true);
    TEST_ASSERT_FALSE(numbers.history_fresh_mask & co2);
    TEST_ASSERT_TRUE(numbers.history_fresh_mask & pm05);
    TEST_ASSERT_FLOAT_WITHIN(.001f, 12.3f, numbers.history_data.pm05);
    sen.update_pm05_on_poll = false;
    setMillis(100040); auto cached = manager.poll(data, storage, pressure, true, true);
    TEST_ASSERT_FALSE(cached.history_fresh_mask & (co2 | pm05));
    sen.update_pm05_on_poll = true;
    setMillis(101020); auto equal = manager.poll(data, storage, pressure, true, true);
    TEST_ASSERT_TRUE(equal.history_fresh_mask & pm05);
}

void test_sensor_manager_sen69c_uses_integrated_hcho_without_sfa_probes() {
    Sen6x::selectedModel() = Sen6x::Model::Sen69c;
    StorageManager storage; storage.begin();
    PressureHistory history; SensorManager manager; SensorData data;
    manager.begin(storage, 0, 0);
    Sen66::state().poll_data.hcho = 43.2f;
    Sen66::state().poll_data.hcho_valid = true;
    Sen66::state().last_data_ms = 1000;
    setMillis(1000);
    manager.poll(data,storage,history,true);
    TEST_ASSERT_EQUAL(SensorManager::HCHO_SENSOR_SEN69C,manager.hchoSensorType());
    TEST_ASSERT_EQUAL_STRING("SEN69C",manager.mainSensorLabel());
    TEST_ASSERT_TRUE(data.hcho_sensor_present);
    TEST_ASSERT_TRUE(data.hcho_valid);
    TEST_ASSERT_FLOAT_WITHIN(.01f,43.2f,data.hcho);
    TEST_ASSERT_FALSE(Sfa40::state().start_called);
    TEST_ASSERT_FALSE(Sfa30::state().start_called);
    TEST_ASSERT_EQUAL(0,Sfa40::state().late_start_begin_count);
    TEST_ASSERT_EQUAL(0,Sfa30::state().late_start_begin_count);
}
void test_sensor_manager_co2_warmup_does_not_depend_on_gas_warmup() {
    Sen6x::selectedModel() = Sen6x::Model::Sen69c;
    Sen6x::co2Warmup() = true;
    StorageManager storage; storage.begin();
    PressureHistory history; SensorManager manager; SensorData data;
    manager.begin(storage,0,0);
    data.co2_valid=true; data.co2=900;
    auto result=manager.poll(data,storage,history,true);
    TEST_ASSERT_FALSE(data.co2_valid);
    TEST_ASSERT_TRUE(result.data_changed); TEST_ASSERT_TRUE(data.co2_warmup);
    TEST_ASSERT_FALSE(manager.isWarmupActive());
    Sen6x::co2Warmup() = false; Sen66::state().warmup = true;
    result=manager.poll(data,storage,history,true);
    TEST_ASSERT_TRUE(result.data_changed); TEST_ASSERT_FALSE(data.co2_warmup);
    TEST_ASSERT_TRUE(manager.isWarmupActive());
}
void test_sensor_manager_sen69c_fault_does_not_switch_to_sfa() {
    Sen6x::selectedModel() = Sen6x::Model::Sen69c;
    StorageManager storage; storage.begin();
    PressureHistory history; SensorManager manager; SensorData data;
    manager.begin(storage,0,0);
    manager.poll(data,storage,history,true);
    Sen66::state().ok=false; data.hcho_valid=true;
    manager.poll(data,storage,history,true);
    TEST_ASSERT_FALSE(data.hcho_valid); TEST_ASSERT_TRUE(manager.hasSfaFault());
    TEST_ASSERT_EQUAL(SensorManager::HCHO_SENSOR_SEN69C,manager.hchoSensorType());
    TEST_ASSERT_FALSE(Sfa40::state().start_called);
    TEST_ASSERT_FALSE(Sfa30::state().start_called);
}

static void start_sen69c_manager(SensorManager &manager, StorageManager &storage,
                                PressureHistory &history, SensorData &data) {
    Sen6x::selectedModel() = Sen6x::Model::Sen69c;
    Sen66::state().ok = false;
    manager.begin(storage, 0, 0);
    setMillis(Config::SEN66_STARTUP_GRACE_MS + 1000);
    for (unsigned i=0; i<100 && !manager.isOk(); ++i) {
        manager.poll(data, storage, history, true); advanceMillis(20);
    }
    TEST_ASSERT_TRUE(manager.isOk());
    TEST_ASSERT_EQUAL(1, Sen66::state().late_start_begin_count);
}
void test_sensor_manager_recovers_after_failed_asc_restart() {
    StorageManager storage; storage.begin(); PressureHistory history;
    SensorManager manager; SensorData data;
    start_sen69c_manager(manager, storage, history, data);
    Sen6x::controlStartFailure() = true;
    TEST_ASSERT_FALSE(manager.setAscEnabled(false));
    TEST_ASSERT_FALSE(manager.isOk());
    data.co2_valid = true; data.co2 = 900;
    manager.poll(data, storage, history, true);
    TEST_ASSERT_FALSE(data.co2_valid); // Also works when lastDataMs() is zero.
    Sen6x::controlStartFailure() = false;
    for (unsigned i=0; i<100 && !manager.isOk(); ++i) {
        advanceMillis(20); manager.poll(data, storage, history, true);
    }
    TEST_ASSERT_TRUE(manager.isOk());
    TEST_ASSERT_EQUAL(2, Sen66::state().late_start_begin_count);
    TEST_ASSERT_EQUAL(0, Sfa40::state().late_start_begin_count);
}
void test_sensor_manager_recovers_after_failed_frc_restart() {
    StorageManager storage; storage.begin(); PressureHistory history;
    SensorManager manager; SensorData data;
    start_sen69c_manager(manager, storage, history, data);
    Sen6x::controlStartFailure() = true;
    uint16_t correction;
    TEST_ASSERT_FALSE(manager.calibrateFrc(420, false, 0, correction));
    Sen6x::controlStartFailure() = false;
    for (unsigned i=0; i<100 && !manager.isOk(); ++i) {
        advanceMillis(20); manager.poll(data, storage, history, true);
    }
    TEST_ASSERT_TRUE(manager.isOk());
    TEST_ASSERT_EQUAL(2, Sen66::state().late_start_begin_count);
}
void test_sensor_manager_control_recovery_stops_after_five_attempts() {
    StorageManager storage; storage.begin(); PressureHistory history;
    SensorManager manager; SensorData data;
    start_sen69c_manager(manager, storage, history, data);
    Sen6x::controlStartFailure() = true;
    TEST_ASSERT_FALSE(manager.setAscEnabled(false));
    Sen66::state().start_ok = false;
    for (unsigned i=0; i<120; ++i) {
        advanceMillis(1000); manager.poll(data, storage, history, true);
    }
    TEST_ASSERT_EQUAL(1 + StartupProbePolicy::kMaxAttempts, Sen66::state().late_start_begin_count);
    TEST_ASSERT_FALSE(manager.setAscEnabled(false));
    for (unsigned i=0; i<120; ++i) {
        advanceMillis(1000); manager.poll(data, storage, history, true);
    }
    TEST_ASSERT_EQUAL(1 + StartupProbePolicy::kMaxAttempts, Sen66::state().late_start_begin_count);
    TEST_ASSERT_FALSE(manager.isOk());
}
void test_sen0321_manager_keeps_ppm_precision_and_invalidates_stale() {
    StorageManager storage; storage.begin();
    PressureHistory history; SensorManager manager; SensorData data{};
    Sen0321::state().present = true;
    manager.begin(storage, 0.0f, 0.0f);
    setMillis(1000); Sen0321::state().valid = true;
    Sen0321::state().ppm = 0.037f; Sen0321::state().last_data_ms = getMillis();
    manager.poll(data, storage, history, true);
    TEST_ASSERT_TRUE(data.optional_gas_sensor_present); TEST_ASSERT_TRUE(data.optional_gas_valid);
    TEST_ASSERT_EQUAL_UINT8(7, data.optional_gas_type);
    TEST_ASSERT_EQUAL_UINT8(3, data.optional_gas_ppm_decimals);
    TEST_ASSERT_FLOAT_WITHIN(0.00001f, 0.037f, data.optional_gas_ppm);
    Sen0321::state().ppm = 0.038f; advanceMillis(1000); Sen0321::state().last_data_ms = getMillis();
    manager.poll(data, storage, history, true);
    TEST_ASSERT_FLOAT_WITHIN(0.00001f, 0.038f, data.optional_gas_ppm);
    advanceMillis(600000); manager.poll(data, storage, history, true);
    TEST_ASSERT_FALSE(data.optional_gas_valid);
    TEST_ASSERT_FALSE(data.nh3_valid);
}


void test_sensor_manager_leaves_optional_absence_summary_to_drivers() {
    Logger::begin(Serial, Logger::Info);
    Logger::setSerialOutputEnabled(false);
    StorageManager storage;
    storage.begin();
    SensorManager manager;
    manager.begin(storage, 0.0f, 0.0f);
    Logger::RecentEntry recent[64];
    const size_t count = Logger::copyRecent(recent, 64);
    for (size_t i = 0; i < count; ++i) {
        if (recent[i].level != Logger::Info || std::strcmp(recent[i].tag, "Sensors") != 0) {
            continue;
        }
        TEST_ASSERT_FALSE(std::strncmp(recent[i].message, "SEN0466 CO", 10) == 0);
        TEST_ASSERT_NULL(std::strstr(recent[i].message, "slot not installed"));
    }
}

void test_sensor_manager_schedules_recovery_after_sen66_control_failure() {
    StorageManager storage;
    storage.begin();
    PressureHistory history;
    SensorManager manager;
    SensorData data{};
    Sen66::state().ok = false;
    manager.begin(storage, 0, 0);
    setMillis(Config::SEN66_STARTUP_GRACE_MS + 1000);
    for (unsigned i = 0; i < 100 && !manager.isOk(); ++i) {
        manager.poll(data, storage, history, true);
        advanceMillis(20);
    }
    TEST_ASSERT_TRUE(manager.isOk());

    Sen6x::controlStartFailure() = true;
    TEST_ASSERT_FALSE(manager.setAscEnabled(false));
    TEST_ASSERT_FALSE(manager.isOk());
    Sen6x::controlStartFailure() = false;
    for (unsigned i = 0; i < 100 && !manager.isOk(); ++i) {
        manager.poll(data, storage, history, true);
        advanceMillis(20);
    }
    TEST_ASSERT_TRUE_MESSAGE(manager.isOk(), "SEN66 recovered from failed control operation");
    TEST_ASSERT_EQUAL_UINT(2, Sen66::state().late_start_begin_count);
    TEST_ASSERT_TRUE(Sen66::state().asc_enabled);
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_sensor_manager_leaves_optional_absence_summary_to_drivers);
    RUN_TEST(test_sen0321_manager_keeps_ppm_precision_and_invalidates_stale);
    RUN_TEST(test_history_freshness_counts_equal_new_acquisitions_once);
    RUN_TEST(test_sen69c_history_counts_values_and_particle_numbers_separately);
    RUN_TEST(test_sensor_manager_recovers_after_failed_asc_restart);
    RUN_TEST(test_sensor_manager_recovers_after_failed_frc_restart);
    RUN_TEST(test_sensor_manager_control_recovery_stops_after_five_attempts);
    RUN_TEST(test_sensor_manager_sen69c_uses_integrated_hcho_without_sfa_probes);
    RUN_TEST(test_sensor_manager_co2_warmup_does_not_depend_on_gas_warmup);
    RUN_TEST(test_sensor_manager_sen69c_fault_does_not_switch_to_sfa);
    RUN_TEST(test_sensor_manager_initializes_both_dfr_drivers);
    RUN_TEST(test_sensor_manager_sen0466_start_log_does_not_claim_valid_measurement);
    RUN_TEST(test_sensor_manager_poll_updates_data);
    RUN_TEST(test_sensor_manager_warmup_change);
    RUN_TEST(test_sensor_manager_stale_preserves_other_sensor_data);
    RUN_TEST(test_sensor_manager_fresh_samples_are_not_invalidated_when_poll_crosses_millis_tick);
    RUN_TEST(test_sensor_manager_holds_climate_and_particles_after_sen6x_start);
    RUN_TEST(test_sensor_manager_sen6x_restart_hold_removes_previous_climate_values);
    RUN_TEST(test_sensor_manager_before_begin_suppresses_poll_and_public_operations);
    RUN_TEST(test_sensor_manager_shared_i2c_gate_blocks_runtime_driver_paths);
    RUN_TEST(test_sensor_manager_begin_is_only_path_that_reopens_shared_i2c_gate);
    RUN_TEST(test_sensor_manager_disable_closes_gate_without_waiting_for_active_user);
    RUN_TEST(test_sensor_manager_exclusive_lease_blocks_poll_without_waiting);
    RUN_TEST(test_sensor_manager_command_lease_timeout_is_bounded_across_rollover);
    RUN_TEST(test_sensor_manager_voc_reset_is_one_exclusive_operation);
    RUN_TEST(test_sensor_manager_wait_for_shared_i2c_idle_handles_idle_and_zero_timeout);
    RUN_TEST(test_sensor_manager_wait_for_shared_i2c_idle_is_bounded_across_rollover);
    RUN_TEST(test_sensor_manager_pm05_clamps_to_sensor_limit);
    RUN_TEST(test_sensor_manager_pm1_invalid_resets_stale_value);
    RUN_TEST(test_sensor_manager_without_co_sensor_keeps_pm1_and_clears_co);
    RUN_TEST(test_sensor_manager_optional_gas_nh3_updates_generic_and_legacy_fields);
    RUN_TEST(test_sensor_manager_optional_gas_so2_does_not_populate_nh3_compat_fields);
    RUN_TEST(test_sensor_manager_optional_gas_h2s_updates_generic_without_nh3_compat_fields);
    RUN_TEST(test_sensor_manager_optional_gas_o3_updates_generic_without_nh3_compat_fields);
    RUN_TEST(test_sensor_manager_optional_gas_publishes_one_two_decimal_step);
    RUN_TEST(test_sensor_manager_optional_gas_o2_updates_generic_without_nh3_compat_fields);
    RUN_TEST(test_sensor_manager_sfa_absent_is_not_fault);
    RUN_TEST(test_sensor_manager_falls_back_to_sfa30_when_sfa40_probe_is_rejected);
    RUN_TEST(test_sensor_manager_warm_restart_prefers_confirmed_sfa30_before_sfa40);
    RUN_TEST(test_sensor_manager_sfa30_software_restart_reports_warmup_then_valid_hcho);
    RUN_TEST(test_sensor_manager_restart_stops_only_active_sfa30_after_bus_drain);
    RUN_TEST(test_sensor_manager_restart_propagates_active_sfa40_stop_failure);
    RUN_TEST(test_sensor_manager_warm_restart_tries_sfa40_when_sfa30_probe_does_not_confirm);
    RUN_TEST(test_sensor_manager_hcho_sensor_label_reports_sfa30_when_active);
    RUN_TEST(test_sensor_manager_cold_start_reported_as_sw_still_tries_sfa40_first);
    RUN_TEST(test_sensor_manager_hcho_sensor_label_reports_sfa40_when_active);
    RUN_TEST(test_sensor_manager_sfa30_warmup_keeps_new_hcho_data_invalid);
    RUN_TEST(test_sensor_manager_sfa_fault_is_reported);
    RUN_TEST(test_sensor_manager_sfa_state_change_marks_data_changed);
    RUN_TEST(test_sensor_manager_sfa_fault_invalidates_previous_hcho_value);
    RUN_TEST(test_sensor_manager_sfa_warmup_keeps_new_hcho_data_invalid);
    RUN_TEST(test_sensor_manager_sfa_warmup_invalidates_previous_hcho_value);
    RUN_TEST(test_sensor_manager_clamps_hcho_to_sfa40_max_range);
    RUN_TEST(test_sensor_manager_bmp58x_label_reports_bmp580_581_family);
    RUN_TEST(test_sensor_manager_bmp58x_label_reports_bmp585);
    RUN_TEST(test_sensor_manager_bmp3xx_label_reports_bmp388);
    RUN_TEST(test_sensor_manager_bmp3xx_label_reports_bmp390);
    RUN_TEST(test_sensor_manager_falls_back_to_dps310_after_bmp_families_fail);
    RUN_TEST(test_sensor_manager_stale_resets_temp_warning_state);
    RUN_TEST(test_sensor_manager_pressure_probe_follows_bounded_startup_schedule);
    RUN_TEST(test_sensor_manager_late_pressure_and_sfa_detection_stop_remaining_probes);
    RUN_TEST(test_sensor_manager_hcho_probe_stops_after_five_attempts);
    RUN_TEST(test_sensor_manager_sen66_uses_grace_then_bounded_startup_schedule);
    RUN_TEST(test_sensor_manager_late_probes_are_serialized_round_robin);
    RUN_TEST(test_sensor_manager_schedules_recovery_after_sen66_control_failure);
    return UNITY_END();
}
