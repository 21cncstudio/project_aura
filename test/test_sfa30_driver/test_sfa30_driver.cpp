#include <unity.h>
#include <cstring>

#include "ArduinoMock.h"
#include "I2cMock.h"
#include "config/AppConfig.h"
#include "core/BootState.h"
#include "core/I2CHelper.h"
#include "core/Logger.h"
#include "drivers/Sfa30.h"
#include "esp_system.h"

namespace {

void encodeWordWithCrc(uint16_t word, uint8_t *dst) {
    dst[0] = static_cast<uint8_t>(word >> 8);
    dst[1] = static_cast<uint8_t>(word & 0xFF);
    dst[2] = I2C::crc8(dst, 2);
}

void encodeAsciiPair(char a, char b, uint8_t *dst) {
    encodeWordWithCrc((static_cast<uint16_t>(static_cast<uint8_t>(a)) << 8) |
                          static_cast<uint8_t>(b),
                      dst);
}

void setValidDeviceMarkingResponse() {
    static uint8_t marking_data[48];
    memset(marking_data, 0, sizeof(marking_data));
    const char kMarking[] = "SFA30-TEST";
    for (size_t i = 0; i < sizeof(marking_data) / 3; ++i) {
        const size_t char_index = i * 2U;
        const char a = (char_index < sizeof(kMarking) - 1U) ? kMarking[char_index] : '\0';
        const char b = ((char_index + 1U) < sizeof(kMarking) - 1U) ? kMarking[char_index + 1U] : '\0';
        encodeAsciiPair(a, b, &marking_data[i * 3U]);
    }
    I2cMock::setCommandRead(Config::SFA3X_ADDR,
                            Config::SFA30_CMD_GET_DEVICE_MARKING,
                            marking_data,
                            sizeof(marking_data));
}

bool recentContainsMessagePrefix(const char *prefix) {
    Logger::RecentEntry recent[16];
    const size_t count = Logger::copyRecent(recent, sizeof(recent) / sizeof(recent[0]));
    for (size_t i = 0; i < count; ++i) {
        if (strncmp(recent[i].message, prefix, strlen(prefix)) == 0) {
            return true;
        }
    }
    return false;
}

} // namespace

static_assert(Config::SFA3X_CMD_START == 0x0006, "SFA30 start opcode drifted from datasheet");
static_assert(Config::SFA3X_CMD_STOP == 0x0104, "SFA30 stop opcode drifted from datasheet");
static_assert(Config::SFA3X_CMD_READ_VALUES == 0x0327, "SFA30 read opcode drifted from datasheet");
static_assert(Config::SFA30_CMD_GET_DEVICE_MARKING == 0xD060,
              "SFA30 device-marking opcode drifted from datasheet");

void setUp() {
    setMillis(0);
    I2cMock::reset();
    Logger::begin(Serial, Logger::Debug);
    Logger::setSerialOutputEnabled(false);
    Logger::setSensorsSerialOutputEnabled(false);
    boot_reset_reason = ESP_RST_POWERON;
    boot_board_cold_start = true;
    boot_peripherals_cold_start = true;
    boot_peripherals_may_have_lost_power = true;
}

void tearDown() {}

void test_real_sfa30_start_keeps_absent_when_device_does_not_ack() {
    Sfa30 sfa;

    TEST_ASSERT_TRUE(sfa.begin());
    Logger::resetRecentForTest();
    sfa.start();

    TEST_ASSERT_FALSE(sfa.isPresent());
    TEST_ASSERT_FALSE(sfa.isOk());
    TEST_ASSERT_FALSE(sfa.hasFault());
    TEST_ASSERT_EQUAL(static_cast<int>(Sfa30::Status::Absent),
                      static_cast<int>(sfa.status()));
    TEST_ASSERT_FALSE(recentContainsMessagePrefix("detect failed ("));
}

void test_real_sfa30_start_marks_fault_when_present_but_start_fails() {
    I2cMock::setDevicePresent(Config::SFA3X_ADDR, true);
    setValidDeviceMarkingResponse();
    I2cMock::setCommandFailure(Config::SFA3X_ADDR, Config::SFA3X_CMD_START, true);

    Sfa30 sfa;

    TEST_ASSERT_TRUE(sfa.begin());
    sfa.start();

    TEST_ASSERT_TRUE(sfa.isPresent());
    TEST_ASSERT_FALSE(sfa.isOk());
    TEST_ASSERT_TRUE(sfa.hasFault());
    TEST_ASSERT_EQUAL(static_cast<int>(Sfa30::Status::Fault),
                      static_cast<int>(sfa.status()));
}

void test_real_sfa30_warm_restart_stop_failure_marks_fault_when_device_acks() {
    I2cMock::setDevicePresent(Config::SFA3X_ADDR, true);
    setValidDeviceMarkingResponse();
    I2cMock::setCommandFailure(Config::SFA3X_ADDR, Config::SFA3X_CMD_STOP, true);
    boot_reset_reason = ESP_RST_SW;
    boot_board_cold_start = false;
    boot_peripherals_cold_start = false;
    boot_peripherals_may_have_lost_power = false;

    Sfa30 sfa;

    TEST_ASSERT_TRUE(sfa.begin());
    sfa.start();

    TEST_ASSERT_TRUE(sfa.isPresent());
    TEST_ASSERT_FALSE(sfa.isOk());
    TEST_ASSERT_TRUE(sfa.hasFault());
    TEST_ASSERT_EQUAL(static_cast<int>(Sfa30::Status::Fault),
                      static_cast<int>(sfa.status()));
}

void test_real_sfa30_reads_hcho_from_valid_frame() {
    uint8_t read_data[9];

    encodeWordWithCrc(50, &read_data[0]);
    encodeWordWithCrc(0x8000, &read_data[3]);
    encodeWordWithCrc(0x6666, &read_data[6]);

    I2cMock::setDevicePresent(Config::SFA3X_ADDR, true);
    setValidDeviceMarkingResponse();
    I2cMock::setCommandRead(Config::SFA3X_ADDR,
                            Config::SFA3X_CMD_READ_VALUES,
                            read_data,
                            sizeof(read_data));

    Sfa30 sfa;

    TEST_ASSERT_TRUE(sfa.begin());
    sfa.start();
    TEST_ASSERT_TRUE(sfa.isOk());

    setMillis(Config::SFA3X_POLL_MS);
    sfa.poll();

    float hcho_ppb = 0.0f;
    TEST_ASSERT_TRUE(sfa.takeNewData(hcho_ppb));
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 10.0f, hcho_ppb);
}

void test_real_sfa30_crc_errors_mark_fault_after_three_polls() {
    uint8_t read_data[9];

    encodeWordWithCrc(50, &read_data[0]);
    encodeWordWithCrc(0x8000, &read_data[3]);
    encodeWordWithCrc(0x6666, &read_data[6]);
    read_data[2] ^= 0xFF;

    I2cMock::setDevicePresent(Config::SFA3X_ADDR, true);
    setValidDeviceMarkingResponse();
    I2cMock::setCommandRead(Config::SFA3X_ADDR,
                            Config::SFA3X_CMD_READ_VALUES,
                            read_data,
                            sizeof(read_data));

    Sfa30 sfa;

    TEST_ASSERT_TRUE(sfa.begin());
    sfa.start();
    TEST_ASSERT_TRUE(sfa.isOk());

    setMillis(Config::SFA3X_POLL_MS);
    sfa.poll();
    TEST_ASSERT_FALSE(sfa.hasFault());

    setMillis(Config::SFA3X_POLL_MS * 2U);
    sfa.poll();
    TEST_ASSERT_FALSE(sfa.hasFault());

    setMillis(Config::SFA3X_POLL_MS * 3U);
    sfa.poll();
    TEST_ASSERT_TRUE(sfa.hasFault());
    TEST_ASSERT_FALSE(sfa.isOk());
    TEST_ASSERT_EQUAL(static_cast<int>(Sfa30::Status::Fault),
                      static_cast<int>(sfa.status()));
}

void test_real_sfa30_can_restart_after_runtime_stop_failure_once_bus_recovers() {
    uint8_t read_data[9];

    encodeWordWithCrc(75, &read_data[0]);
    encodeWordWithCrc(0x8000, &read_data[3]);
    encodeWordWithCrc(0x6666, &read_data[6]);

    I2cMock::setDevicePresent(Config::SFA3X_ADDR, true);
    setValidDeviceMarkingResponse();
    I2cMock::setCommandRead(Config::SFA3X_ADDR,
                            Config::SFA3X_CMD_READ_VALUES,
                            read_data,
                            sizeof(read_data));

    Sfa30 sfa;

    TEST_ASSERT_TRUE(sfa.begin());
    sfa.start();
    TEST_ASSERT_TRUE(sfa.isOk());

    I2cMock::setCommandFailure(Config::SFA3X_ADDR, Config::SFA3X_CMD_STOP, true);
    sfa.stop();

    I2cMock::setCommandFailure(Config::SFA3X_ADDR, Config::SFA3X_CMD_STOP, false);
    sfa.start();

    TEST_ASSERT_TRUE(sfa.isPresent());
    TEST_ASSERT_TRUE(sfa.isOk());
    TEST_ASSERT_FALSE(sfa.hasFault());

    setMillis(Config::SFA3X_POLL_MS);
    sfa.poll();

    float hcho_ppb = 0.0f;
    TEST_ASSERT_TRUE(sfa.takeNewData(hcho_ppb));
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 15.0f, hcho_ppb);
}

void test_real_sfa30_reports_warmup_only_during_first_powerup_10_seconds() {
    I2cMock::setDevicePresent(Config::SFA3X_ADDR, true);
    setValidDeviceMarkingResponse();

    Sfa30 sfa;

    TEST_ASSERT_TRUE(sfa.begin());
    sfa.start();

    setMillis(Config::SFA30_POWERUP_SUPPRESS_MS - 1U);
    TEST_ASSERT_TRUE(sfa.isWarmupActive());

    setMillis(Config::SFA30_POWERUP_SUPPRESS_MS);
    TEST_ASSERT_FALSE(sfa.isWarmupActive());

    const uint32_t half_range = uint32_t{1} << 31;
    setMillis(Config::SFA30_POWERUP_SUPPRESS_MS + half_range - Config::SFA3X_POLL_MS);
    sfa.poll();
    TEST_ASSERT_FALSE(sfa.isWarmupActive());
    setMillis(Config::SFA30_POWERUP_SUPPRESS_MS + half_range);
    sfa.poll();
    TEST_ASSERT_FALSE_MESSAGE(sfa.isWarmupActive(), "SFA30 re-entered power-up warmup at the half-range boundary");
    setMillis((uint64_t{1} << 32) + 0x100U);
    TEST_ASSERT_FALSE(sfa.isWarmupActive());
}

void test_real_sfa30_warm_restart_does_not_report_powerup_warmup() {
    I2cMock::setDevicePresent(Config::SFA3X_ADDR, true);
    setValidDeviceMarkingResponse();
    boot_reset_reason = ESP_RST_SW;
    boot_board_cold_start = false;
    boot_peripherals_cold_start = false;
    boot_peripherals_may_have_lost_power = false;

    Sfa30 sfa;

    TEST_ASSERT_TRUE(sfa.begin());
    sfa.start();

    TEST_ASSERT_FALSE(sfa.isWarmupActive());
}

void test_real_sfa30_brownout_preserves_unknown_state_and_applies_warmup() {
    I2cMock::setDevicePresent(Config::SFA3X_ADDR, true);
    setValidDeviceMarkingResponse();
    boot_reset_reason = ESP_RST_BROWNOUT;
    boot_board_cold_start = true;
    boot_peripherals_cold_start = false;
    boot_peripherals_may_have_lost_power = true;

    Sfa30 sfa;

    TEST_ASSERT_TRUE(sfa.begin());
    sfa.start();
    TEST_ASSERT_TRUE(sfa.isOk());

    setMillis(Config::SFA30_POWERUP_SUPPRESS_MS - 1U);
    TEST_ASSERT_TRUE(sfa.isWarmupActive());

    setMillis(Config::SFA30_POWERUP_SUPPRESS_MS);
    TEST_ASSERT_FALSE(sfa.isWarmupActive());
}

void test_real_sfa30_start_marks_fault_when_device_marking_read_fails() {
    I2cMock::setDevicePresent(Config::SFA3X_ADDR, true);
    I2cMock::setCommandFailure(Config::SFA3X_ADDR, Config::SFA30_CMD_GET_DEVICE_MARKING, true);

    Sfa30 sfa;

    TEST_ASSERT_TRUE(sfa.begin());
    Logger::resetRecentForTest();
    sfa.start();

    TEST_ASSERT_TRUE(sfa.isPresent());
    TEST_ASSERT_FALSE(sfa.isOk());
    TEST_ASSERT_TRUE(sfa.hasFault());
    TEST_ASSERT_EQUAL(static_cast<int>(Sfa30::Status::Fault),
                      static_cast<int>(sfa.status()));
    TEST_ASSERT_TRUE(recentContainsMessagePrefix("detect failed ("));
}

void test_real_sfa30_start_marks_fault_when_device_marking_is_empty() {
    static uint8_t empty_marking[48];
    memset(empty_marking, 0, sizeof(empty_marking));
    for (size_t i = 0; i < sizeof(empty_marking) / 3; ++i) {
        encodeWordWithCrc(0x0000, &empty_marking[i * 3U]);
    }

    I2cMock::setDevicePresent(Config::SFA3X_ADDR, true);
    I2cMock::setCommandRead(Config::SFA3X_ADDR,
                            Config::SFA30_CMD_GET_DEVICE_MARKING,
                            empty_marking,
                            sizeof(empty_marking));

    Sfa30 sfa;

    TEST_ASSERT_TRUE(sfa.begin());
    sfa.start();

    TEST_ASSERT_TRUE(sfa.isPresent());
    TEST_ASSERT_FALSE(sfa.isOk());
    TEST_ASSERT_TRUE(sfa.hasFault());
    TEST_ASSERT_EQUAL(static_cast<int>(Sfa30::Status::Fault),
                      static_cast<int>(sfa.status()));
}

void test_real_sfa30_cooperative_late_start_honors_command_delays() {
    I2cMock::setDevicePresent(Config::SFA3X_ADDR, true);
    setValidDeviceMarkingResponse();

    Sfa30 sfa;
    TEST_ASSERT_TRUE(sfa.begin());
    sfa.beginLateStart();

    TEST_ASSERT_EQUAL(static_cast<int>(CooperativeStart::Result::InProgress),
                      static_cast<int>(sfa.pollLateStart(getMillis()))); // Ping.
    TEST_ASSERT_EQUAL(static_cast<int>(CooperativeStart::Result::InProgress),
                      static_cast<int>(sfa.pollLateStart(getMillis()))); // Marking command.
    TEST_ASSERT_EQUAL(static_cast<int>(CooperativeStart::Result::InProgress),
                      static_cast<int>(sfa.pollLateStart(getMillis()))); // Wait.
    TEST_ASSERT_FALSE(sfa.isOk());

    setMillis(Config::SFA3X_READ_DELAY_MS);
    TEST_ASSERT_EQUAL(static_cast<int>(CooperativeStart::Result::InProgress),
                      static_cast<int>(sfa.pollLateStart(getMillis()))); // Arm read.
    TEST_ASSERT_EQUAL(static_cast<int>(CooperativeStart::Result::InProgress),
                      static_cast<int>(sfa.pollLateStart(getMillis()))); // Read marking.
    TEST_ASSERT_TRUE(sfa.lateStartIdentified());
    TEST_ASSERT_EQUAL(static_cast<int>(CooperativeStart::Result::InProgress),
                      static_cast<int>(sfa.pollLateStart(getMillis()))); // Start command.

    setMillis(Config::SFA3X_READ_DELAY_MS + Config::SFA30_START_SETTLE_MS - 1U);
    TEST_ASSERT_EQUAL(static_cast<int>(CooperativeStart::Result::InProgress),
                      static_cast<int>(sfa.pollLateStart(getMillis())));
    setMillis(Config::SFA3X_READ_DELAY_MS + Config::SFA30_START_SETTLE_MS);
    TEST_ASSERT_EQUAL(static_cast<int>(CooperativeStart::Result::Success),
                      static_cast<int>(sfa.pollLateStart(getMillis())));
    TEST_ASSERT_TRUE(sfa.isOk());
}

void test_real_sfa30_cooperative_warm_stop_failure_preserves_identification() {
    boot_reset_reason = ESP_RST_SW;
    boot_board_cold_start = false;
    boot_peripherals_cold_start = false;
    boot_peripherals_may_have_lost_power = false;
    I2cMock::setDevicePresent(Config::SFA3X_ADDR, true);
    setValidDeviceMarkingResponse();
    I2cMock::setCommandFailure(Config::SFA3X_ADDR,
                               Config::SFA3X_CMD_STOP,
                               true);

    Sfa30 sfa;
    TEST_ASSERT_TRUE(sfa.begin());
    sfa.beginLateStart();
    sfa.pollLateStart(getMillis()); // Ping.
    sfa.pollLateStart(getMillis()); // Marking command.
    setMillis(Config::SFA3X_READ_DELAY_MS);
    sfa.pollLateStart(getMillis()); // Arm read.
    sfa.pollLateStart(getMillis()); // Read marking.
    TEST_ASSERT_TRUE(sfa.lateStartIdentified());
    TEST_ASSERT_EQUAL(static_cast<int>(CooperativeStart::Result::Failed),
                      static_cast<int>(sfa.pollLateStart(getMillis())));
    TEST_ASSERT_TRUE(sfa.hasFault());
}

namespace {
void checkLateSfa30Warmup(uint64_t first_ack, bool cooperative) {
    Sfa30 sfa;
    TEST_ASSERT_TRUE(sfa.begin());
    TEST_ASSERT_FALSE(sfa.probe());
    setMillis(first_ack);
    I2cMock::setDevicePresent(Config::SFA3X_ADDR, true);
    setValidDeviceMarkingResponse();
    if (cooperative) {
        sfa.beginLateStart();
        auto result = CooperativeStart::Result::InProgress;
        for (unsigned i = 0; i < 200 && result == CooperativeStart::Result::InProgress; ++i) {
            result = sfa.pollLateStart(millis());
            advanceMillis(20);
        }
        TEST_ASSERT_EQUAL(int(CooperativeStart::Result::Success), int(result));
    } else {
        TEST_ASSERT_TRUE(sfa.probe());
        advanceMillis(1000);
        sfa.start(); // This second ACK must not shift the warmup window.
    }
    TEST_ASSERT_TRUE(sfa.isOk());
    TEST_ASSERT_TRUE(sfa.isWarmupActive());
    setMillis(first_ack + 9999);
    TEST_ASSERT_TRUE(sfa.isWarmupActive());
    setMillis(first_ack + 10000);
    TEST_ASSERT_FALSE(sfa.isWarmupActive());
    setMillis(first_ack + 10000 + (uint64_t{1} << 32));
    TEST_ASSERT_FALSE(sfa.isWarmupActive());
}
} // namespace

void test_sfa30_late_first_response_starts_warmup_at_10_seconds() {
    checkLateSfa30Warmup(10000, true);
}

void test_sfa30_late_first_response_starts_warmup_at_30_seconds_after_warm_reboot() {
    boot_reset_reason = ESP_RST_SW;
    boot_peripherals_cold_start = false;
    boot_peripherals_may_have_lost_power = false;
    checkLateSfa30Warmup(30000, true);
}

void test_sfa30_synchronous_retry_counts_warmup_from_first_ack() {
    checkLateSfa30Warmup(30000, false);
}

void test_sfa30_first_attempt_retains_boot_warmup_policy() {
    for (bool warm_reboot : {false, true}) {
        boot_peripherals_cold_start = !warm_reboot;
        boot_peripherals_may_have_lost_power = !warm_reboot;
        setMillis(2000);
        I2cMock::setDevicePresent(Config::SFA3X_ADDR, true);
        setValidDeviceMarkingResponse();
        Sfa30 sfa;
        TEST_ASSERT_TRUE(sfa.begin());
        sfa.start();
        TEST_ASSERT_TRUE(sfa.isOk());
        TEST_ASSERT_EQUAL(!warm_reboot, sfa.isWarmupActive());
        setMillis(10000);
        TEST_ASSERT_FALSE(sfa.isWarmupActive());
    }
}

namespace {

constexpr uint64_t kStartMs = 12000;

void setHchoResponse(uint16_t raw_hcho) {
    uint8_t frame[9];
    encodeWordWithCrc(raw_hcho, &frame[0]);
    encodeWordWithCrc(0, &frame[3]);
    encodeWordWithCrc(0, &frame[6]);
    I2cMock::setCommandRead(Config::SFA3X_ADDR, Config::SFA3X_CMD_READ_VALUES,
                            frame, sizeof(frame));
}

void startAfterSoftwareRestart(Sfa30 &sfa, uint64_t start_ms = kStartMs) {
    boot_reset_reason = ESP_RST_SW;
    boot_board_cold_start = false;
    boot_peripherals_cold_start = false;
    boot_peripherals_may_have_lost_power = false;
    I2cMock::setDevicePresent(Config::SFA3X_ADDR, true);
    setValidDeviceMarkingResponse();

    setMillis(start_ms - Config::SFA3X_READ_DELAY_MS - Config::SFA3X_STOP_DELAY_MS);
    TEST_ASSERT_TRUE(sfa.begin());
    sfa.start();
    TEST_ASSERT_TRUE(sfa.isOk());
    TEST_ASSERT_EQUAL_UINT32(start_ms + Config::SFA30_START_SETTLE_MS, millis());
    TEST_ASSERT_EQUAL_UINT32(1, I2cMock::addressOnlyProbeCount(Config::SFA3X_ADDR));
    TEST_ASSERT_EQUAL_UINT32(1, I2cMock::sensorCommandCount(Config::SFA3X_ADDR,
                                                           Config::SFA3X_CMD_START));
}

void assertZeroSuppressed(Sfa30 &sfa) {
    float hcho_ppb = 0.0f;
    TEST_ASSERT_FALSE_MESSAGE(sfa.isDataValid(), "Startup zero marked as valid");
    TEST_ASSERT_FALSE(sfa.takeNewData(hcho_ppb));
    TEST_ASSERT_TRUE(sfa.isWarmupActive());
    TEST_ASSERT_TRUE(sfa.isOk());
}

void assertAccepted(Sfa30 &sfa, float expected_ppb) {
    float hcho_ppb = -1.0f;
    TEST_ASSERT_TRUE(sfa.isDataValid());
    TEST_ASSERT_TRUE(sfa.takeNewData(hcho_ppb));
    TEST_ASSERT_FLOAT_WITHIN(0.01f, expected_ppb, hcho_ppb);
    TEST_ASSERT_FALSE(sfa.isWarmupActive());
}

} // namespace

void test_sfa30_software_restart_suppresses_zero_then_accepts_17_8_ppb() {
    Sfa30 sfa;
    startAfterSoftwareRestart(sfa);
    TEST_ASSERT_FALSE(sfa.isWarmupActive());

    setHchoResponse(0);
    sfa.poll();
    assertZeroSuppressed(sfa);

    setHchoResponse(89);
    setMillis(kStartMs + Config::SFA30_START_SETTLE_MS + Config::SFA3X_POLL_MS);
    sfa.poll();
    assertAccepted(sfa, 17.8f);
}

void test_sfa30_suppresses_repeated_zeros_then_accepts_100_ppb_before_timeout() {
    Sfa30 sfa;
    startAfterSoftwareRestart(sfa);
    setHchoResponse(0);
    for (uint32_t elapsed = Config::SFA30_START_SETTLE_MS; elapsed < 9000;
         elapsed += Config::SFA3X_POLL_MS) {
        setMillis(kStartMs + elapsed);
        sfa.poll();
        assertZeroSuppressed(sfa);
    }

    setHchoResponse(500);
    setMillis(kStartMs + Config::SFA30_START_SETTLE_MS + 9000);
    sfa.poll();
    assertAccepted(sfa, 100.0f);
}

void test_sfa30_accepts_zero_at_start_timeout_across_32_bit_rollover() {
    constexpr uint64_t start_ms = (uint64_t{1} << 32) - 5000;
    Sfa30 sfa;
    startAfterSoftwareRestart(sfa, start_ms);
    setHchoResponse(0);
    for (uint32_t elapsed = 1000; elapsed < Config::SFA30_POWERUP_SUPPRESS_MS;
         elapsed += Config::SFA3X_POLL_MS) {
        setMillis(start_ms + elapsed);
        sfa.poll();
        assertZeroSuppressed(sfa);
    }

    setMillis(start_ms + Config::SFA30_POWERUP_SUPPRESS_MS - 1);
    TEST_ASSERT_TRUE(sfa.isWarmupActive());
    advanceMillis(1);
    TEST_ASSERT_FALSE(sfa.isWarmupActive());
    sfa.poll();
    assertAccepted(sfa, 0.0f);
    advanceMillis(Config::SFA3X_POLL_MS);
    sfa.poll();
    assertAccepted(sfa, 0.0f);
}

void test_sfa30_accepts_positive_first_poll_and_zero_on_next_poll() {
    Sfa30 sfa;
    startAfterSoftwareRestart(sfa);
    setHchoResponse(100);
    sfa.poll();
    assertAccepted(sfa, 20.0f);

    setHchoResponse(0);
    setMillis(kStartMs + Config::SFA30_START_SETTLE_MS + Config::SFA3X_POLL_MS);
    sfa.poll();
    assertAccepted(sfa, 0.0f);
}

void test_sfa30_accepts_zero_one_minute_after_positive_sample() {
    Sfa30 sfa;
    startAfterSoftwareRestart(sfa);
    setHchoResponse(100);
    sfa.poll();
    assertAccepted(sfa, 20.0f);

    setHchoResponse(0);
    setMillis(kStartMs + Config::SFA30_START_SETTLE_MS + 60000);
    sfa.poll();
    assertAccepted(sfa, 0.0f);
}

void test_sfa30_stop_and_start_arms_zero_suppression_again() {
    Sfa30 sfa;
    startAfterSoftwareRestart(sfa);
    setHchoResponse(100);
    sfa.poll();
    assertAccepted(sfa, 20.0f);

    setMillis(kStartMs + 60000);
    TEST_ASSERT_TRUE(sfa.stop());
    sfa.start();
    TEST_ASSERT_TRUE(sfa.isOk());
    TEST_ASSERT_EQUAL_UINT32(2, I2cMock::sensorCommandCount(Config::SFA3X_ADDR,
                                                           Config::SFA3X_CMD_START));
    TEST_ASSERT_FALSE(sfa.isWarmupActive());
    setHchoResponse(0);
    sfa.poll();
    assertZeroSuppressed(sfa);

    setHchoResponse(100);
    advanceMillis(Config::SFA3X_POLL_MS);
    sfa.poll();
    assertAccepted(sfa, 20.0f);
}

void test_sfa30_cooperative_recovery_arms_zero_suppression_again() {
    Sfa30 sfa;
    startAfterSoftwareRestart(sfa);
    setHchoResponse(100);
    sfa.poll();
    assertAccepted(sfa, 20.0f);

    setMillis(kStartMs + 60000);
    I2cMock::setCommandFailure(Config::SFA3X_ADDR, Config::SFA3X_CMD_READ_VALUES, true);
    for (int attempt = 0; attempt < 3; ++attempt) {
        sfa.poll();
        advanceMillis(Config::SFA3X_POLL_MS);
    }
    TEST_ASSERT_TRUE(sfa.hasFault());
    I2cMock::setCommandFailure(Config::SFA3X_ADDR, Config::SFA3X_CMD_READ_VALUES, false);

    sfa.beginLateStart();
    sfa.pollLateStart(millis()); // Ping.
    sfa.pollLateStart(millis()); // Write marking command.
    advanceMillis(Config::SFA3X_READ_DELAY_MS);
    sfa.pollLateStart(millis()); // Arm read.
    sfa.pollLateStart(millis()); // Read marking.
    const uint32_t start_ms = millis();
    sfa.pollLateStart(millis()); // Write Start.
    advanceMillis(Config::SFA30_START_SETTLE_MS);
    TEST_ASSERT_EQUAL(int(CooperativeStart::Result::Success), int(sfa.pollLateStart(millis())));
    TEST_ASSERT_EQUAL_UINT32(2, I2cMock::sensorCommandCount(Config::SFA3X_ADDR,
                                                           Config::SFA3X_CMD_START));
    TEST_ASSERT_FALSE(sfa.isWarmupActive());
    setHchoResponse(0);
    sfa.poll();
    assertZeroSuppressed(sfa);

    setMillis(start_ms + Config::SFA30_POWERUP_SUPPRESS_MS);
    sfa.poll();
    assertAccepted(sfa, 0.0f);
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_sfa30_software_restart_suppresses_zero_then_accepts_17_8_ppb);
    RUN_TEST(test_sfa30_suppresses_repeated_zeros_then_accepts_100_ppb_before_timeout);
    RUN_TEST(test_sfa30_accepts_zero_at_start_timeout_across_32_bit_rollover);
    RUN_TEST(test_sfa30_accepts_positive_first_poll_and_zero_on_next_poll);
    RUN_TEST(test_sfa30_accepts_zero_one_minute_after_positive_sample);
    RUN_TEST(test_sfa30_stop_and_start_arms_zero_suppression_again);
    RUN_TEST(test_sfa30_cooperative_recovery_arms_zero_suppression_again);
    RUN_TEST(test_sfa30_late_first_response_starts_warmup_at_10_seconds);
    RUN_TEST(test_sfa30_late_first_response_starts_warmup_at_30_seconds_after_warm_reboot);
    RUN_TEST(test_sfa30_synchronous_retry_counts_warmup_from_first_ack);
    RUN_TEST(test_sfa30_first_attempt_retains_boot_warmup_policy);
    RUN_TEST(test_real_sfa30_start_keeps_absent_when_device_does_not_ack);
    RUN_TEST(test_real_sfa30_start_marks_fault_when_present_but_start_fails);
    RUN_TEST(test_real_sfa30_warm_restart_stop_failure_marks_fault_when_device_acks);
    RUN_TEST(test_real_sfa30_reads_hcho_from_valid_frame);
    RUN_TEST(test_real_sfa30_crc_errors_mark_fault_after_three_polls);
    RUN_TEST(test_real_sfa30_can_restart_after_runtime_stop_failure_once_bus_recovers);
    RUN_TEST(test_real_sfa30_reports_warmup_only_during_first_powerup_10_seconds);
    RUN_TEST(test_real_sfa30_warm_restart_does_not_report_powerup_warmup);
    RUN_TEST(test_real_sfa30_brownout_preserves_unknown_state_and_applies_warmup);
    RUN_TEST(test_real_sfa30_start_marks_fault_when_device_marking_read_fails);
    RUN_TEST(test_real_sfa30_start_marks_fault_when_device_marking_is_empty);
    RUN_TEST(test_real_sfa30_cooperative_late_start_honors_command_delays);
    RUN_TEST(test_real_sfa30_cooperative_warm_stop_failure_preserves_identification);
    return UNITY_END();
}
