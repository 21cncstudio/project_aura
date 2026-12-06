#include <unity.h>
#include <cstring>
#include "ArduinoMock.h"
#include "I2cMock.h"
#include "core/BootState.h"
#include "core/Logger.h"
#include "modules/StorageManager.h"

#define private public
#define Sen6x RealSen6x
#include "../../src/drivers/Sen6x.h"
#undef private
#include "../../src/core/I2CHelper.cpp"
#include "../../src/drivers/Sen69c.cpp"
#include "../../src/drivers/Sen6x.cpp"
#undef Sen6x

namespace {
void response(uint16_t command, const uint16_t *words, size_t count, bool corrupt = false) {
    uint8_t bytes[48]{};
    for (size_t i=0; i<count; ++i) {
        bytes[3*i] = words[i]>>8; bytes[3*i+1] = words[i];
        bytes[3*i+2] = I2C::crc8(bytes+3*i,2);
    }
    if (corrupt) bytes[count*3-1] ^= 1;
    I2cMock::setCommandRead(0x6B,command,bytes,count*3);
}
void word(uint16_t cmd, uint16_t value) { response(cmd,&value,1); }
void stringResponse(uint16_t command, const char *value, bool corrupt = false) {
    uint16_t words[16]{};
    char text[32]{}; strncpy(text,value,31);
    for (size_t i=0;i<16;++i) words[i]=(uint16_t(uint8_t(text[2*i]))<<8)|uint8_t(text[2*i+1]);
    response(command,words,16,corrupt);
}
void identity(const char *type = "0x00085900") {
    stringResponse(0xD002,type);
    stringResponse(0xD033,"ABCD");
}
CooperativeStart::Result runProbe(RealSen6x &sensor, bool asc = true) {
    sensor.beginLateStart(asc);
    for (unsigned i = 0; i < 1600; ++i) {
        const auto result = sensor.pollLateStart(millis());
        if (result != CooperativeStart::Result::InProgress) return result;
        advanceMillis(20);
    }
    return CooperativeStart::Result::InProgress;
}
void start(Sen69c &sensor) {
    sensor.begin();
    word(0x6711,1);
    sensor.beginLateStart(true);
    for (unsigned i=0;i<300 && sensor.isBusy();++i) {
        sensor.pollLateStart(millis()); advanceMillis(20);
    }
    TEST_ASSERT_TRUE(sensor.isOk());
}
void frame(uint16_t hcho=432,uint16_t co2=987,bool corrupt=false,uint16_t humidity=4567) {
    const uint16_t values[] = {12,34,56,78,humidity,5000,1230,40,hcho,co2};
    const uint16_t status[] = {0,0};
    const uint16_t number[] = {123,234,345,456,567};
    response(0x04B5,values,10,corrupt); response(0xD206,status,2);
    response(0xD210,status,2);
    response(0x0316,number,5); word(0x0202,1);
}
void pollFrame(Sen69c &sensor, SensorData &data) {
    for (unsigned i=0;i<10;++i) {
        bool changed; sensor.poll(data,changed); advanceMillis(20);
        if (sensor.poll_phase_ == Sen69c::PollPhase::Idle) break;
    }
}
}

void setUp() {
    setMillis(100);
    I2cMock::reset(); I2cMock::setDevicePresent(0x6B,true);
    Sen66::state() = Sen66TestState();
    boot_peripherals_cold_start = true;
    Logger::begin(Serial, Logger::Debug);
    Logger::setSerialOutputEnabled(false);
    StorageManager::resetTestPersistence();
}
void tearDown() {}

void test_model_probe_waits_and_selects_only_sen69c() {
    identity(); word(0x6711,1);
    RealSen6x sensor; sensor.begin(); sensor.beginLateStart(true);
    sensor.pollLateStart(millis());
    TEST_ASSERT_EQUAL(0,I2cMock::sensorCommandCount(0x6B,0xD304));
    TEST_ASSERT_EQUAL(0,Sen66::state().late_start_begin_count);
    advanceMillis(19); sensor.pollLateStart(millis());
    TEST_ASSERT_EQUAL(int(RealSen6x::Model::None),int(sensor.model()));
    advanceMillis(1); sensor.pollLateStart(millis());
    TEST_ASSERT_TRUE(sensor.isSen69c());
    for(unsigned i=0;i<300 && sensor.isBusy();++i) { sensor.pollLateStart(millis()); advanceMillis(20); }
    TEST_ASSERT_TRUE(sensor.isOk());
    TEST_ASSERT_EQUAL_STRING("ABCD",sensor.serial());
    TEST_ASSERT_EQUAL(0,Sen66::state().late_start_begin_count);
    TEST_ASSERT_EQUAL(1,I2cMock::sensorCommandCount(0x6B,0xD002));
    TEST_ASSERT_EQUAL(0,I2cMock::sensorCommandCount(0x6B,0xD014));
}
void test_model_probe_routes_sen66_to_existing_driver() {
    identity("00085300"); RealSen6x sensor; sensor.begin();
    TEST_ASSERT_EQUAL(int(CooperativeStart::Result::Success), int(runProbe(sensor, false)));
    TEST_ASSERT_TRUE(sensor.isOk()); TEST_ASSERT_FALSE(sensor.isSen69c());
    TEST_ASSERT_EQUAL(1,Sen66::state().late_start_begin_count);
    TEST_ASSERT_FALSE(Sen66::state().asc_enabled);
    TEST_ASSERT_EQUAL(0,I2cMock::sensorCommandCount(0x6B,0xD304));
    TEST_ASSERT_EQUAL(0,I2cMock::sensorCommandCount(0x6B,0xD014));
}
void test_sen69c_facade_reports_raw_co2_and_independent_number_acquisition() {
    identity(); word(0x6711, 1);
    RealSen6x sensor; sensor.begin(); sensor.beginLateStart(true);
    for (unsigned i = 0; i < 300 && sensor.isBusy(); ++i) {
        sensor.pollLateStart(millis()); advanceMillis(20);
    }
    TEST_ASSERT_TRUE(sensor.isOk());
    frame(); advanceMillis(61000);
    SensorData data;
    for (unsigned i = 0; i < 4; ++i) {
        bool changed; sensor.poll(data, changed); advanceMillis(20);
    }
    TEST_ASSERT_EQUAL(987, sensor.acquiredCo2());
    TEST_ASSERT_GREATER_THAN(0, sensor.lastDataMs());
    TEST_ASSERT_EQUAL(0, sensor.pm05LastDataMs());
    const uint32_t values_ms = sensor.lastDataMs();
    bool changed; sensor.poll(data, changed);
    TEST_ASSERT_EQUAL(values_ms, sensor.lastDataMs());
    TEST_ASSERT_GREATER_THAN(values_ms, sensor.pm05LastDataMs());
    TEST_ASSERT_FLOAT_WITHIN(.01f, 12.3f, data.pm05);
    const uint32_t numbers_ms = sensor.pm05LastDataMs();
    advanceMillis(20); sensor.poll(data, changed);
    TEST_ASSERT_EQUAL(numbers_ms, sensor.pm05LastDataMs());
}

void test_unsupported_type_cannot_be_overridden_by_name() {
    identity("00085400");
    stringResponse(0xD014,"SEN66");
    RealSen6x sensor; sensor.begin();
    TEST_ASSERT_EQUAL(int(CooperativeStart::Result::Failed),int(runProbe(sensor)));
    TEST_ASSERT_EQUAL(int(RealSen6x::Model::Unsupported),int(sensor.model()));
    TEST_ASSERT_FALSE(sensor.isOk()); TEST_ASSERT_FALSE(sensor.isBusy());
    TEST_ASSERT_EQUAL(0,I2cMock::sensorCommandCount(0x6B,0xD014));
    TEST_ASSERT_EQUAL(0,I2cMock::sensorCommandCount(0x6B,0xD033));
    TEST_ASSERT_EQUAL(0,Sen66::state().late_start_begin_count);
    TEST_ASSERT_EQUAL(0,I2cMock::sensorCommandCount(0x6B,0x0021));
}
void test_unsupported_legacy_name_is_reported_without_starting() {
    I2cMock::setCommandFailure(0x6B,0xD002,true);
    stringResponse(0xD014,"SEN68");
    RealSen6x sensor; sensor.begin();
    TEST_ASSERT_EQUAL(int(CooperativeStart::Result::Failed),int(runProbe(sensor)));
    TEST_ASSERT_EQUAL(int(RealSen6x::Model::Unsupported),int(sensor.model()));
    TEST_ASSERT_EQUAL(0,Sen66::state().late_start_begin_count);
    TEST_ASSERT_EQUAL(0,I2cMock::sensorCommandCount(0x6B,0x0021));
}
void test_identity_bad_crc_never_configures_sensor() {
    stringResponse(0xD002,"00085900",true);
    stringResponse(0xD014,"SEN69C",true);
    RealSen6x sensor; sensor.begin();
    TEST_ASSERT_EQUAL(int(CooperativeStart::Result::Failed),int(runProbe(sensor)));
    TEST_ASSERT_EQUAL(int(RealSen6x::Model::None),int(sensor.model()));
    TEST_ASSERT_EQUAL(1,I2cMock::sensorCommandCount(0x6B,0xD014));
    TEST_ASSERT_EQUAL(0,I2cMock::sensorCommandCount(0x6B,0xD033));
    TEST_ASSERT_EQUAL(0,I2cMock::sensorCommandCount(0x6B,0xD304));
}
void test_unterminated_identity_is_rejected() {
    uint16_t words[16]; for(auto &w:words) w=0x4141;
    response(0xD002,words,16);
    response(0xD014,words,16);
    RealSen6x sensor; sensor.begin();
    TEST_ASSERT_EQUAL(int(CooperativeStart::Result::Failed),int(runProbe(sensor)));
    TEST_ASSERT_EQUAL(int(RealSen6x::Model::None),int(sensor.model()));
}
void test_type_read_failure_can_fall_back_to_legacy_sen69c() {
    word(0xD002,0x0008); // The mock fails a 48-byte read on this short response.
    stringResponse(0xD014,"SEN69C");
    stringResponse(0xD033,"ABCD");
    word(0x6711,1);
    RealSen6x sensor; sensor.begin();
    TEST_ASSERT_EQUAL(int(CooperativeStart::Result::Success),int(runProbe(sensor)));
    TEST_ASSERT_TRUE(sensor.isSen69c());
    TEST_ASSERT_EQUAL_STRING("ABCD",sensor.serial());
}
void test_malformed_type_can_fall_back_to_name() {
    identity("not-a-type");
    stringResponse(0xD014,"SEN66");
    RealSen6x sensor; sensor.begin();
    TEST_ASSERT_EQUAL(int(CooperativeStart::Result::Success),int(runProbe(sensor)));
    TEST_ASSERT_EQUAL(int(RealSen6x::Model::Sen66),int(sensor.model()));
}
void test_bad_serial_allows_sen69c_measurements_without_voc_persistence() {
    identity(); word(0x6711,1);
    StorageManager storage;
    Sen69c::VocRecord record;
    strcpy(record.serial,"ABCD");
    memset(record.state,0x5A,sizeof(record.state));
    TEST_ASSERT_TRUE(storage.saveBlobAtomic(StorageManager::kSen69cVocStatePath,&record,sizeof(record)));

    RealSen6x sensor; sensor.begin(); sensor.loadVocState(storage);
    TEST_ASSERT_EQUAL(int(CooperativeStart::Result::Success),int(runProbe(sensor)));
    const auto voc_commands = I2cMock::sensorCommandCount(0x6B,0x6181);
    TEST_ASSERT_EQUAL(1,voc_commands); // Matching serial restored the persisted state.

    stringResponse(0xD033,"ABCD",true);
    TEST_ASSERT_EQUAL(int(CooperativeStart::Result::Success),int(runProbe(sensor)));
    TEST_ASSERT_TRUE(sensor.isOk());
    TEST_ASSERT_EQUAL_STRING("",sensor.serial());
    frame(); advanceMillis(Config::SEN66_VOC_STATE_SAVE_MS + 1);
    SensorData data{};
    for (unsigned i = 0; i < 10; ++i) {
        bool changed;
        sensor.poll(data,changed);
        advanceMillis(20);
    }
    TEST_ASSERT_TRUE(data.co2_valid);
    TEST_ASSERT_EQUAL(987,sensor.acquiredCo2());
    sensor.saveVocState(storage);
    TEST_ASSERT_EQUAL(voc_commands,I2cMock::sensorCommandCount(0x6B,0x6181));
    Sen69c::VocRecord saved{};
    TEST_ASSERT_TRUE(storage.loadBlob(StorageManager::kSen69cVocStatePath,&saved,sizeof(saved)));
    TEST_ASSERT_EQUAL_MEMORY(&record,&saved,sizeof(record));
}
void test_transport_rejects_oversize_without_transaction() {
    uint16_t words[17]{};
    const auto before=I2cMock::transactionCount();
    TEST_ASSERT_FALSE(Sen6xTransport::receive(words,17));
    TEST_ASSERT_EQUAL(before,I2cMock::transactionCount());
}
void test_warm_mcu_restart_waits_before_stop_and_reset() {
    boot_peripherals_cold_start=false;
    Sen69c sensor; sensor.begin(); sensor.beginLateStart(true);
    const auto begin=millis();
    sensor.pollLateStart(millis()); setMillis(begin+23999); sensor.pollLateStart(millis());
    TEST_ASSERT_EQUAL(begin+23999,millis()); // no blocking delay
    TEST_ASSERT_EQUAL(0,I2cMock::sensorCommandCount(0x6B,0x0104));
    TEST_ASSERT_EQUAL(0,I2cMock::sensorCommandCount(0x6B,0xD304));
    advanceMillis(1); sensor.pollLateStart(millis()); sensor.pollLateStart(millis());
    TEST_ASSERT_EQUAL(1,I2cMock::sensorCommandCount(0x6B,0x0104));
    TEST_ASSERT_EQUAL(0,I2cMock::sensorCommandCount(0x6B,0xD304));
}
void test_start_reads_asc_even_after_cold_boot() {
    Sen69c sensor; start(sensor);
    TEST_ASSERT_GREATER_THAN(0,I2cMock::sensorCommandCount(0x6B,0x6711));
}
void test_asc_mismatch_fails_start_instead_of_claiming_success() {
    Sen69c sensor; sensor.begin(); word(0x6711,0); sensor.beginLateStart(true);
    for(unsigned i=0;i<300 && sensor.isBusy();++i) {sensor.pollLateStart(millis());advanceMillis(20);}
    TEST_ASSERT_FALSE(sensor.isOk()); TEST_ASSERT_EQUAL(0,I2cMock::sensorCommandCount(0x6B,0x0021));
}
void test_decode_sen69c_hcho_and_co2_are_separate_words() {
    Sen69c sensor; start(sensor); frame(); setMillis(sensor.start_ms_+61000);
    SensorData data; data.pressure=1010; data.pressure_valid=true;
    pollFrame(sensor,data);
    TEST_ASSERT_TRUE(data.co2_valid); TEST_ASSERT_EQUAL(987,data.co2);
    TEST_ASSERT_EQUAL(987, sensor.acquiredCo2());
    TEST_ASSERT_TRUE(data.hcho_valid); TEST_ASSERT_FLOAT_WITHIN(.01f,43.2f,data.hcho);
    TEST_ASSERT_FLOAT_WITHIN(.01f,45.67f,data.humidity);
    TEST_ASSERT_FLOAT_WITHIN(.01f,25,data.temperature);
    TEST_ASSERT_FLOAT_WITHIN(.01f,12.3f,data.pm05);
    TEST_ASSERT_TRUE(data.pressure_valid); TEST_ASSERT_EQUAL_FLOAT(1010,data.pressure);
}
void test_co2_signed_invalid_marker_does_not_become_32767ppm() {
    Sen69c sensor; start(sensor); frame(0x7FFF,0x7FFF); setMillis(sensor.start_ms_+61000);
    SensorData data; pollFrame(sensor,data);
    TEST_ASSERT_FALSE(data.co2_valid); TEST_ASSERT_EQUAL(0,data.co2);
    TEST_ASSERT_EQUAL(0, sensor.acquiredCo2());
    TEST_ASSERT_TRUE(data.hcho_valid); TEST_ASSERT_FLOAT_WITHIN(.01f,3276.7f,data.hcho);
}
void test_co2_and_hcho_warmup_are_independent() {
    setMillis((uint64_t{1} << 32) + 100);
    Sen69c sensor; start(sensor); frame();
    TEST_ASSERT_TRUE(sensor.isCo2WarmupActive()); TEST_ASSERT_TRUE(sensor.isHchoWarmupActive());
    setMillis(sensor.start_ms_+25000); SensorData data; pollFrame(sensor,data);
    TEST_ASSERT_TRUE(data.co2_valid); TEST_ASSERT_FALSE(data.hcho_valid);
    TEST_ASSERT_FALSE(sensor.isCo2WarmupActive()); TEST_ASSERT_TRUE(sensor.isHchoWarmupActive());
    TEST_ASSERT_TRUE(sensor.isWarmupActive());
}
void test_sen69c_continuous_samples_survive_millis_wrap() {
    Sen69c sensor;
    start(sensor);
    frame();
    SensorData data;
    for (const uint64_t elapsed : {uint64_t{400000}, (uint64_t{1} << 32) + 2000}) {
        setMillis(sensor.start_ms_ + elapsed);
        pollFrame(sensor, data);
        TEST_ASSERT_TRUE_MESSAGE(data.co2_valid, "SEN69C suppressed a healthy CO2 sample");
        TEST_ASSERT_TRUE_MESSAGE(data.hcho_valid, "SEN69C suppressed a healthy HCHO sample");
        TEST_ASSERT_FALSE(sensor.isWarmupActive());
        TEST_ASSERT_FALSE(sensor.conditioning());
    }
}

void test_sen69c_start_hold_follows_each_start_and_ignores_millis_wrap() {
    identity(); word(0x6711, 1);
    setMillis((uint64_t{1} << 32) - 10000); // Both windows cross the 32-bit wrap.
    RealSen6x sensor; sensor.begin();
    TEST_ASSERT_FALSE_MESSAGE(sensor.isClimateSettleActive(), "no hold before the first START");
    TEST_ASSERT_FALSE(sensor.isPmStartupActive());
    sensor.beginLateStart(true);
    for (unsigned i = 0; i < 300 && sensor.isBusy(); ++i) {
        sensor.pollLateStart(millis()); advanceMillis(20);
    }
    TEST_ASSERT_TRUE(sensor.isOk()); TEST_ASSERT_TRUE(sensor.isSen69c());
    const uint64_t started = static_cast<uint64_t>(sensor.sen69c_.start_ms_);
    TEST_ASSERT_TRUE(sensor.isPmStartupActive()); TEST_ASSERT_TRUE(sensor.isClimateSettleActive());
    setMillis(started + Config::SEN6X_PM_STARTUP_MS - 1);
    TEST_ASSERT_TRUE(sensor.isPmStartupActive());
    setMillis(started + Config::SEN6X_PM_STARTUP_MS);
    TEST_ASSERT_FALSE(sensor.isPmStartupActive()); TEST_ASSERT_TRUE(sensor.isClimateSettleActive());
    setMillis(started + Config::SEN6X_CLIMATE_SETTLE_MS - 1);
    TEST_ASSERT_TRUE(sensor.isClimateSettleActive());
    setMillis(started + Config::SEN6X_CLIMATE_SETTLE_MS);
    TEST_ASSERT_FALSE(sensor.isClimateSettleActive());
    setMillis(started + (uint64_t{1} << 32) + 1000);
    TEST_ASSERT_FALSE_MESSAGE(sensor.isClimateSettleActive(),
                              "a finished hold came back after the 32-bit clock wrapped");
    TEST_ASSERT_FALSE(sensor.isPmStartupActive());

    TEST_ASSERT_TRUE(sensor.sen69c_.stop());
    TEST_ASSERT_FALSE_MESSAGE(sensor.isClimateSettleActive(), "a stopped sensor delivers nothing to hold");
    TEST_ASSERT_TRUE(sensor.sen69c_.startMeasurement());
    TEST_ASSERT_TRUE_MESSAGE(sensor.isClimateSettleActive(), "every START begins a new hold");
    TEST_ASSERT_TRUE(sensor.isPmStartupActive());
}

void test_missing_measurements_do_not_show_warmup_forever() {
    Sen69c sensor; start(sensor); setMillis(sensor.start_ms_+63000);
    TEST_ASSERT_FALSE(sensor.isCo2WarmupActive()); TEST_ASSERT_FALSE(sensor.isHchoWarmupActive());
}
void test_bad_measurement_crc_preserves_last_sample() {
    Sen69c sensor; start(sensor); frame(432,987,true); setMillis(sensor.start_ms_+61000);
    SensorData data; data.co2=777; data.co2_valid=true;
    pollFrame(sensor,data);
    TEST_ASSERT_EQUAL(777,data.co2); TEST_ASSERT_EQUAL(0,sensor.lastDataMs());
}
void test_co2_error_bit_12_does_not_invalidate_healthy_hcho() {
    Sen69c sensor; start(sensor); frame(); const uint16_t status[]={0,1U<<12};
    response(0xD206,status,2); setMillis(sensor.start_ms_+61000);
    SensorData data; pollFrame(sensor,data);
    TEST_ASSERT_FALSE(data.co2_valid); TEST_ASSERT_TRUE(data.hcho_valid);
    TEST_ASSERT_FALSE(data.temp_valid); TEST_ASSERT_FALSE(data.hum_valid);
}
void test_frc_rejects_conditioning_and_resumes_after_failed_calibration() {
    Sen69c sensor; start(sensor); uint16_t correction;
    TEST_ASSERT_FALSE(sensor.calibrateFRC(420,false,0,correction));
    TEST_ASSERT_EQUAL(0,I2cMock::sensorCommandCount(0x6B,0x6707));
    setMillis(sensor.start_ms_+180000); word(0x6707,0xFFFF);
    TEST_ASSERT_FALSE(sensor.calibrateFRC(420,false,0,correction));
    TEST_ASSERT_TRUE(sensor.measuring_); TEST_ASSERT_TRUE(sensor.isCo2WarmupActive());
}
void test_voc_identity_mismatch_is_not_restored() {
    StorageManager storage; storage.begin();
    Sen69c sensor; sensor.begin(); sensor.setIdentity("SENSOR-B");
    Sen69c::VocRecord record; strcpy(record.serial,"SENSOR-A");
    TEST_ASSERT_TRUE(storage.saveBlobAtomic(StorageManager::kSen69cVocStatePath,&record,sizeof(record)));
    sensor.loadVocState(storage); TEST_ASSERT_FALSE(sensor.voc_valid_);
    sensor.setIdentity("SENSOR-A"); sensor.loadVocState(storage);
    TEST_ASSERT_TRUE(sensor.voc_valid_);
    record.version = 2;
    TEST_ASSERT_TRUE(storage.saveBlobAtomic(StorageManager::kSen69cVocStatePath,&record,sizeof(record)));
    sensor.loadVocState(storage); TEST_ASSERT_FALSE(sensor.voc_valid_);
}
void test_factory_reset_discards_sen69c_voc_state_and_atomic_files() {
    StorageManager storage; storage.begin();
    Sen69c::VocRecord record; strcpy(record.serial, "SENSOR-A");
    record.state[0] = 123;
    const String path(StorageManager::kSen69cVocStatePath);
    const String backup = path + ".bak", temporary = path + ".tmp";
    TEST_ASSERT_TRUE(storage.saveBlobAtomic(path.c_str(), &record, sizeof(record)));
    TEST_ASSERT_TRUE(storage.saveBlobAtomic(backup.c_str(), &record, sizeof(record)));
    TEST_ASSERT_TRUE(storage.saveBlobAtomic(temporary.c_str(), &record, sizeof(record)));
    Sen69c before; before.begin(); before.setIdentity("SENSOR-A");
    before.loadVocState(storage);
    TEST_ASSERT_TRUE(before.voc_valid_);
    TEST_ASSERT_EQUAL_UINT8(123, before.voc_.state[0]);

    storage.clearAll();

    // Do not begin StorageManager again: its default test setup clears persistence.
    Sen69c after; after.begin(); after.setIdentity("SENSOR-A");
    after.loadVocState(storage);
    TEST_ASSERT_FALSE(after.voc_valid_);
    TEST_ASSERT_FALSE(storage.blobExists(path.c_str()));
    TEST_ASSERT_FALSE(storage.blobExists(backup.c_str()));
    TEST_ASSERT_FALSE(storage.blobExists(temporary.c_str()));
}
void test_safe_factory_reset_does_not_recover_sen69c_voc_backup() {
    StorageManager storage; storage.begin();
    Sen69c::VocRecord record; strcpy(record.serial, "SENSOR-A");
    const String backup = String(StorageManager::kSen69cVocStatePath) + ".bak";
    // Power loss may leave only the backup, which loadBlob would normally recover.
    TEST_ASSERT_TRUE(storage.saveBlobAtomic(backup.c_str(), &record, sizeof(record)));
    StorageManager::preserveTestPersistenceForNextBegin();
    StorageManager rebooted;
    rebooted.begin(StorageManager::BootAction::SafeFactoryReset);

    Sen69c sensor; sensor.begin(); sensor.setIdentity("SENSOR-A");
    sensor.loadVocState(rebooted);
    TEST_ASSERT_FALSE(sensor.voc_valid_);
    TEST_ASSERT_FALSE(rebooted.blobExists(StorageManager::kSen69cVocStatePath));
    TEST_ASSERT_FALSE(rebooted.blobExists(backup.c_str()));
}
void test_failed_stop_allows_recovery_after_conditioning_guard() {
    Sen69c sensor; start(sensor); setMillis(sensor.start_ms_+61000);
    I2cMock::setCommandFailure(0x6B,0x0104,true);
    TEST_ASSERT_FALSE(sensor.stop());
    I2cMock::setCommandFailure(0x6B,0x0104,false);
    TEST_ASSERT_FALSE(sensor.stop());
    advanceMillis(24000);
    TEST_ASSERT_TRUE(sensor.stop());
    TEST_ASSERT_TRUE(sensor.deviceReset());
}
void test_failed_reprobe_does_not_keep_previous_model_ready() {
    identity("00085300"); RealSen6x sensor; sensor.begin(); sensor.beginLateStart(true);
    for(unsigned i=0;i<20 && sensor.isBusy();++i) {sensor.pollLateStart(millis());advanceMillis(20);}
    TEST_ASSERT_TRUE(sensor.isOk());
    stringResponse(0xD002,"00085300",true);
    I2cMock::setCommandFailure(0x6B,0xD014,true);
    TEST_ASSERT_EQUAL(int(CooperativeStart::Result::Failed),int(runProbe(sensor)));
    TEST_ASSERT_FALSE(sensor.isOk());
    TEST_ASSERT_EQUAL_STRING("",sensor.serial());
}
void test_pressure_does_not_overwrite_pending_identity_response() {
    identity(); word(0x6711,1);
    RealSen6x sensor; sensor.begin(); sensor.beginLateStart(true);
    for(unsigned i=0;i<300 && sensor.isBusy();++i) {sensor.pollLateStart(millis());advanceMillis(20);}
    TEST_ASSERT_TRUE(sensor.isOk());
    sensor.beginLateStart(true); sensor.pollLateStart(millis());
    sensor.updatePressure(1010);
    TEST_ASSERT_EQUAL(0,I2cMock::sensorCommandCount(0x6B,0x6720));
    advanceMillis(20); sensor.pollLateStart(millis());
    TEST_ASSERT_TRUE(sensor.isSen69c());
}
void test_offsets_changed_during_start_apply_before_first_sample() {
    boot_peripherals_cold_start = false;
    identity(); word(0x6711, 1);
    RealSen6x sensor; sensor.begin(); sensor.setOffsets(0, 0);
    sensor.beginLateStart(true);
    for (unsigned i=0; i<20 && sensor.phase_ != RealSen6x::Phase::Driver; ++i) {
        sensor.pollLateStart(millis()); advanceMillis(20);
    }
    TEST_ASSERT_EQUAL(int(RealSen6x::Phase::Driver), int(sensor.phase_));
    sensor.setOffsets(1, 2);
    sensor.setOffsets(2, 3);
    for (unsigned i=0; i<1600 && sensor.isBusy(); ++i) {
        sensor.pollLateStart(millis()); advanceMillis(20);
    }
    TEST_ASSERT_TRUE(sensor.isOk());
    TEST_ASSERT_EQUAL_FLOAT(2, sensor.sen69c_.temp_offset_);
    TEST_ASSERT_EQUAL_FLOAT(3, sensor.sen69c_.humidity_offset_);
    TEST_ASSERT_FALSE(sensor.offsets_pending_);
}
void test_sen66_offsets_changed_during_start_are_replayed() {
    identity("00085300");
    RealSen6x sensor; sensor.begin(); sensor.beginLateStart(true);
    for (unsigned i=0; i<20 && sensor.phase_ != RealSen6x::Phase::Driver; ++i) {
        sensor.pollLateStart(millis()); advanceMillis(20);
    }
    const auto writes = Sen66::state().set_offsets_call_count;
    sensor.setOffsets(2, 3);
    TEST_ASSERT_EQUAL(writes, Sen66::state().set_offsets_call_count);
    sensor.pollLateStart(millis());
    TEST_ASSERT_TRUE(sensor.isOk());
    TEST_ASSERT_EQUAL(writes + 1, Sen66::state().set_offsets_call_count);
}
void test_healthy_pm05_remains_valid_between_poll_stages() {
    Sen69c sensor; start(sensor); frame(); setMillis(sensor.start_ms_ + 61000);
    SensorData data; pollFrame(sensor, data);
    TEST_ASSERT_TRUE(data.pm05_valid);
    advanceMillis(1000);
    for (unsigned i=0; i<4; ++i) {
        bool changed; sensor.poll(data, changed); advanceMillis(20);
    }
    TEST_ASSERT_EQUAL(int(Sen69c::PollPhase::Numbers), int(sensor.poll_phase_));
    TEST_ASSERT_TRUE(data.pm05_valid);
    TEST_ASSERT_FLOAT_WITHIN(.01f, 12.3f, data.pm05);
}
void test_failed_number_command_invalidates_only_number_sample() {
    Sen69c sensor; start(sensor); frame(); setMillis(sensor.start_ms_ + 61000);
    SensorData data; pollFrame(sensor, data); advanceMillis(1000);
    I2cMock::setCommandFailure(0x6B, 0x0316, true);
    pollFrame(sensor, data);
    TEST_ASSERT_FALSE(data.pm05_valid); TEST_ASSERT_EQUAL_FLOAT(0, data.pm05);
    TEST_ASSERT_TRUE(data.co2_valid); TEST_ASSERT_TRUE(data.pm25_valid);
}
void test_failed_number_crc_invalidates_only_number_sample() {
    Sen69c sensor; start(sensor); frame(); setMillis(sensor.start_ms_ + 61000);
    SensorData data; pollFrame(sensor, data); advanceMillis(1000);
    const uint16_t numbers[] = {12, 34, 56, 78, 90};
    response(0x0316, numbers, 5, true);
    pollFrame(sensor, data);
    TEST_ASSERT_FALSE(data.pm05_valid); TEST_ASSERT_EQUAL_FLOAT(0, data.pm05);
    TEST_ASSERT_TRUE(data.co2_valid);
}
void test_post_control_restart_failure_obeys_guard_then_recovers() {
    identity(); word(0x6711, 1);
    RealSen6x sensor; sensor.begin(); sensor.beginLateStart(true);
    for (unsigned i=0; i<300 && sensor.isBusy(); ++i) {
        sensor.pollLateStart(millis()); advanceMillis(20);
    }
    TEST_ASSERT_TRUE(sensor.isOk());
    advanceMillis(180000); word(0x6707, 0x8000);
    I2cMock::setCommandFailure(0x6B, 0x0021, true);
    uint16_t correction;
    TEST_ASSERT_FALSE(sensor.calibrateFRC(420, false, 0, correction));
    TEST_ASSERT_FALSE(sensor.isOk()); TEST_ASSERT_FALSE(sensor.isBusy());
    I2cMock::setCommandFailure(0x6B, 0x0021, false);
    const auto stops = I2cMock::sensorCommandCount(0x6B, 0x0104);
    sensor.beginLateStart(true);
    for (unsigned i=0; i<1100; ++i) {
        sensor.pollLateStart(millis()); advanceMillis(20);
    }
    TEST_ASSERT_EQUAL(stops, I2cMock::sensorCommandCount(0x6B, 0x0104));
    for (unsigned i=0; i<500 && sensor.isBusy(); ++i) {
        sensor.pollLateStart(millis()); advanceMillis(20);
    }
    TEST_ASSERT_TRUE(sensor.isOk()); TEST_ASSERT_TRUE(sensor.isCo2WarmupActive());
}
void test_sticky_co2_error_recovers_after_clear_and_two_clean_status_reads() {
    Sen69c sensor; start(sensor); frame(); setMillis(sensor.start_ms_ + (uint64_t{1} << 31));
    const uint16_t fault[] = {0, 1U << 12};
    response(0xD206, fault, 2); response(0xD210, fault, 2);
    const auto resets = I2cMock::sensorCommandCount(0x6B, 0xD304);
    SensorData data; pollFrame(sensor, data);
    TEST_ASSERT_FALSE(data.co2_valid); TEST_ASSERT_TRUE(data.hcho_valid);
    TEST_ASSERT_EQUAL(1, I2cMock::sensorCommandCount(0x6B, 0xD210));
    frame(); advanceMillis(1000); pollFrame(sensor, data);
    TEST_ASSERT_FALSE(data.co2_valid); // First clean status is not enough.
    advanceMillis(1000); pollFrame(sensor, data);
    TEST_ASSERT_TRUE(data.co2_valid); TEST_ASSERT_TRUE(data.temp_valid);
    TEST_ASSERT_EQUAL(resets, I2cMock::sensorCommandCount(0x6B, 0xD304));
}
void test_persistent_error_stays_masked_and_clear_attempts_are_throttled() {
    Sen69c sensor; start(sensor); frame(); setMillis(sensor.start_ms_ + 61000);
    const uint16_t fault[] = {0, 1U << 10};
    response(0xD206, fault, 2); response(0xD210, fault, 2);
    const auto begin = millis(); SensorData data;
    for (unsigned i=0; i<20; ++i) {
        pollFrame(sensor, data); advanceMillis(1000);
        TEST_ASSERT_FALSE(data.hcho_valid); TEST_ASSERT_TRUE(sensor.hasHchoFault());
        TEST_ASSERT_TRUE(data.co2_valid);
    }
    TEST_ASSERT_EQUAL(1, I2cMock::sensorCommandCount(0x6B, 0xD210));
    setMillis(begin + 31000); pollFrame(sensor, data);
    TEST_ASSERT_EQUAL(2, I2cMock::sensorCommandCount(0x6B, 0xD210));
    TEST_ASSERT_FALSE(data.hcho_valid);
}
void test_failed_status_clear_keeps_fault_and_does_not_retry_every_poll() {
    Sen69c sensor; start(sensor); frame(); setMillis(sensor.start_ms_ + 61000);
    const uint16_t fault[] = {0, 1U << 12};
    response(0xD206, fault, 2);
    I2cMock::setCommandFailure(0x6B, 0xD210, true);
    SensorData data; pollFrame(sensor, data); advanceMillis(1000);
    pollFrame(sensor, data);
    TEST_ASSERT_EQUAL(1, I2cMock::sensorCommandCount(0x6B, 0xD210));
    TEST_ASSERT_FALSE(data.co2_valid);
}
namespace {

enum class Control { Stop, Asc, Frc, VocReset };

void assertControlsRespectPollTiming(Control control, const char *label) {
    unsigned successful = 0;
    unsigned bad_deadlines = 0;
    unsigned unfinished = 0;
    unsigned rejections = 0;
    for (const auto pending : {Sen69c::PollPhase::Status, Sen69c::PollPhase::ClearedStatus,
                              Sen69c::PollPhase::Ready, Sen69c::PollPhase::Values,
                              Sen69c::PollPhase::Numbers}) {
        I2cMock::reset();
        setMillis(100);
        I2cMock::setDevicePresent(0x6B, true);
        I2cMock::enableSen6xBusyTiming();
        I2cMock::trackSen6xAscWrites();
        Sen69c sensor;
        start(sensor);
        frame();
        word(0x6707, 0x8000);
        if (pending == Sen69c::PollPhase::ClearedStatus) {
            const uint16_t fault[] = {0, 1U << 12};
            response(0xD206, fault, 2);
        }

        // Numbers exercises a deadline only one millisecond away across millis() wrap.
        setMillis(pending == Sen69c::PollPhase::Numbers
                      ? (uint64_t{1} << 32) - 70
                      : sensor.start_ms_ + 181000);
        SensorData data{};
        for (unsigned step = 0; step < 5; ++step) {
            bool changed = false;
            sensor.poll(data, changed);
            if (sensor.poll_phase_ == pending) break;
            advanceMillis(20);
        }
        TEST_ASSERT_EQUAL(int(pending), int(sensor.poll_phase_));
        const uint16_t pending_cmd = I2cMock::sen6xWrites().back().command;
        const uint64_t deadline = MonotonicClock::millis64() + 20;
        const auto first_control = I2cMock::sen6xWrites().size();
        if (pending == Sen69c::PollPhase::Numbers) advanceMillis(19);

        uint16_t correction = 0;
        bool success = false;
        switch (control) {
            case Control::Stop: success = sensor.stop(); break;
            case Control::Asc: success = sensor.setAscEnabled(false); break;
            case Control::Frc: success = sensor.calibrateFRC(420, true, 1000, correction); break;
            case Control::VocReset: success = sensor.deviceReset(); break;
        }
        successful += success;
        unfinished += sensor.poll_phase_ != Sen69c::PollPhase::Idle;
        const auto &writes = I2cMock::sen6xWrites();
        TEST_ASSERT_TRUE(first_control < writes.size());
        const uint16_t first_command = control == Control::Frc ? 0x6720 : 0x0104;
        TEST_ASSERT_EQUAL_HEX16(first_command, writes[first_control].command);
        bad_deadlines += writes[first_control].at_ms != deadline;
        rejections += I2cMock::sen6xBusyRejections();
        printf("SEN69C %s after %04X: busy rejections=%lu\n", label, pending_cmd,
               static_cast<unsigned long>(I2cMock::sen6xBusyRejections()));
    }
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0, rejections, "control write hit the busy sensor");
    TEST_ASSERT_EQUAL_UINT(5, successful);
    TEST_ASSERT_EQUAL_UINT(0, bad_deadlines);
    TEST_ASSERT_EQUAL_UINT(0, unfinished);
}

} // namespace

void test_sen69c_stop_waits_for_every_pending_poll_command() {
    assertControlsRespectPollTiming(Control::Stop, "Stop");
}

void test_sen69c_asc_waits_for_every_pending_poll_command() {
    assertControlsRespectPollTiming(Control::Asc, "ASC");
}

void test_sen69c_frc_pressure_waits_for_every_pending_poll_command() {
    assertControlsRespectPollTiming(Control::Frc, "FRC + pressure");
}

void test_sen69c_voc_reset_waits_for_every_pending_poll_command() {
    assertControlsRespectPollTiming(Control::VocReset, "VOC reset");
}

void test_sen69c_busy_timing_at_start_and_during_one_minute_of_polling() {
    I2cMock::enableSen6xBusyTiming();
    Sen69c sensor;
    start(sensor);
    const auto start_rejections = I2cMock::sen6xBusyRejections();
    frame();
    SensorData data{};
    unsigned samples = 0;
    for (unsigned i = 0; i < 60; ++i) {
        advanceMillis(1000);
        pollFrame(sensor, data);
        samples += data.pm05_valid;
    }
    const auto poll_rejections = I2cMock::sen6xBusyRejections() - start_rejections;
    printf("SEN69C startup: %u, minute of polls: %u busy rejections\n",
           unsigned(start_rejections), unsigned(poll_rejections));
    TEST_ASSERT_EQUAL_UINT(0, start_rejections);
    TEST_ASSERT_EQUAL_UINT(0, poll_rejections);
    TEST_ASSERT_EQUAL_UINT(60, samples);
    TEST_ASSERT_TRUE(data.co2_valid);
}

void test_sen69c_humidity_offset_preserves_validity_only_for_in_range_raw_values() {
    Sen69c sensor;
    start(sensor);
    SensorData data{};
    auto sample = [&](float offset, uint16_t humidity) {
        sensor.setOffsets(0, offset);
        frame(432, 987, false, humidity);
        advanceMillis(1000);
        pollFrame(sensor, data);
    };
    sample(10, 9500);
    TEST_ASSERT_TRUE(data.hum_valid);
    TEST_ASSERT_EQUAL_FLOAT(100, data.humidity);
    sample(-10, 300);
    TEST_ASSERT_TRUE(data.hum_valid);
    TEST_ASSERT_EQUAL_FLOAT(0, data.humidity);
    sample(10, 0x7FFF);
    TEST_ASSERT_FALSE(data.hum_valid);
    sample(-10, 10500);
    TEST_ASSERT_FALSE(data.hum_valid);
    sample(10, 0xFFFF);
    TEST_ASSERT_FALSE(data.hum_valid);
}

void test_sen69c_starts_when_saved_voc_restore_is_rejected() {
    identity();
    word(0x6711, 1);
    StorageManager storage;
    Sen69c::VocRecord record;
    strcpy(record.serial, "ABCD");
    memset(record.state, 0x5A, sizeof(record.state));
    TEST_ASSERT_TRUE(storage.saveBlobAtomic(StorageManager::kSen69cVocStatePath, &record, sizeof(record)));
    I2cMock::setCommandFailure(0x6B, 0x6181, true);

    RealSen6x sensor;
    sensor.begin();
    sensor.loadVocState(storage);
    TEST_ASSERT_EQUAL(int(CooperativeStart::Result::Success), int(runProbe(sensor)));
    TEST_ASSERT_TRUE(sensor.isOk());
    TEST_ASSERT_EQUAL_UINT32(1, I2cMock::sensorCommandCount(0x6B, 0x6181));
    const auto &writes = I2cMock::sen6xWrites();
    for (size_t i = 0; i + 1 < writes.size(); ++i) {
        if (writes[i].command == 0x6181) {
            TEST_ASSERT_GREATER_OR_EQUAL_UINT64(20, writes[i + 1].at_ms - writes[i].at_ms);
        }
    }
    frame();
    advanceMillis(25000);
    SensorData data{};
    for (unsigned i = 0; i < 10; ++i) {
        bool changed;
        sensor.poll(data, changed);
        advanceMillis(20);
    }
    TEST_ASSERT_TRUE(data.co2_valid);
    TEST_ASSERT_TRUE(data.voc_valid);
    Sen69c::VocRecord saved{};
    TEST_ASSERT_TRUE(storage.loadBlob(StorageManager::kSen69cVocStatePath, &saved, sizeof(saved)));
    TEST_ASSERT_EQUAL_MEMORY(&record, &saved, sizeof(record));
}

int main(int,char**) {
    UNITY_BEGIN();
    RUN_TEST(test_sen69c_starts_when_saved_voc_restore_is_rejected);
    RUN_TEST(test_offsets_changed_during_start_apply_before_first_sample);
    RUN_TEST(test_sen66_offsets_changed_during_start_are_replayed);
    RUN_TEST(test_healthy_pm05_remains_valid_between_poll_stages);
    RUN_TEST(test_failed_number_command_invalidates_only_number_sample);
    RUN_TEST(test_failed_number_crc_invalidates_only_number_sample);
    RUN_TEST(test_post_control_restart_failure_obeys_guard_then_recovers);
    RUN_TEST(test_sticky_co2_error_recovers_after_clear_and_two_clean_status_reads);
    RUN_TEST(test_persistent_error_stays_masked_and_clear_attempts_are_throttled);
    RUN_TEST(test_failed_status_clear_keeps_fault_and_does_not_retry_every_poll);
    RUN_TEST(test_failed_stop_allows_recovery_after_conditioning_guard);
    RUN_TEST(test_failed_reprobe_does_not_keep_previous_model_ready);
    RUN_TEST(test_pressure_does_not_overwrite_pending_identity_response);
    RUN_TEST(test_model_probe_waits_and_selects_only_sen69c);
    RUN_TEST(test_model_probe_routes_sen66_to_existing_driver);
    RUN_TEST(test_sen69c_facade_reports_raw_co2_and_independent_number_acquisition);
    RUN_TEST(test_unsupported_type_cannot_be_overridden_by_name);
    RUN_TEST(test_unsupported_legacy_name_is_reported_without_starting);
    RUN_TEST(test_identity_bad_crc_never_configures_sensor);
    RUN_TEST(test_unterminated_identity_is_rejected);
    RUN_TEST(test_type_read_failure_can_fall_back_to_legacy_sen69c);
    RUN_TEST(test_malformed_type_can_fall_back_to_name);
    RUN_TEST(test_bad_serial_allows_sen69c_measurements_without_voc_persistence);
    RUN_TEST(test_transport_rejects_oversize_without_transaction);
    RUN_TEST(test_warm_mcu_restart_waits_before_stop_and_reset);
    RUN_TEST(test_start_reads_asc_even_after_cold_boot);
    RUN_TEST(test_asc_mismatch_fails_start_instead_of_claiming_success);
    RUN_TEST(test_decode_sen69c_hcho_and_co2_are_separate_words);
    RUN_TEST(test_co2_signed_invalid_marker_does_not_become_32767ppm);
    RUN_TEST(test_co2_and_hcho_warmup_are_independent);
    RUN_TEST(test_sen69c_continuous_samples_survive_millis_wrap);
    RUN_TEST(test_sen69c_start_hold_follows_each_start_and_ignores_millis_wrap);
    RUN_TEST(test_missing_measurements_do_not_show_warmup_forever);
    RUN_TEST(test_bad_measurement_crc_preserves_last_sample);
    RUN_TEST(test_co2_error_bit_12_does_not_invalidate_healthy_hcho);
    RUN_TEST(test_frc_rejects_conditioning_and_resumes_after_failed_calibration);
    RUN_TEST(test_voc_identity_mismatch_is_not_restored);
    RUN_TEST(test_factory_reset_discards_sen69c_voc_state_and_atomic_files);
    RUN_TEST(test_safe_factory_reset_does_not_recover_sen69c_voc_backup);
    RUN_TEST(test_sen69c_stop_waits_for_every_pending_poll_command);
    RUN_TEST(test_sen69c_asc_waits_for_every_pending_poll_command);
    RUN_TEST(test_sen69c_frc_pressure_waits_for_every_pending_poll_command);
    RUN_TEST(test_sen69c_voc_reset_waits_for_every_pending_poll_command);
    RUN_TEST(test_sen69c_busy_timing_at_start_and_during_one_minute_of_polling);
    RUN_TEST(test_sen69c_humidity_offset_preserves_validity_only_for_in_range_raw_values);
    return UNITY_END();
}
