#include <unity.h>
#include "web/WebDeferredActionsState.h"

static bool scan_ready;
static unsigned prepare_calls;
static bool prepare_wifi() { ++prepare_calls; return scan_ready; }
void setUp() { scan_ready = true; prepare_calls = 0; }
void tearDown() {}

void test_wifi_grace_starts_at_completion_not_request() {
    WebDeferredActionsState state;
    state.scheduleWifiStartSta(200);
    state.scheduleMqttSync(100, 300);
    scan_ready = false;
    TEST_ASSERT_FALSE(state.pollDue(100, prepare_wifi).wifi_start_sta);
    auto due = state.pollDue(600, prepare_wifi);
    TEST_ASSERT_FALSE(due.wifi_start_sta);
    TEST_ASSERT_TRUE(due.mqtt_sync); // MQTT is not held behind Wi-Fi.
    scan_ready = true;
    TEST_ASSERT_FALSE(state.pollDue(1000, prepare_wifi).wifi_start_sta);
    TEST_ASSERT_FALSE(state.pollDue(1199, prepare_wifi).wifi_start_sta);
    TEST_ASSERT_TRUE(state.pollDue(1200, prepare_wifi).wifi_start_sta);
    const auto calls = prepare_calls;
    TEST_ASSERT_FALSE(state.pollDue(9000, prepare_wifi).wifi_start_sta);
    TEST_ASSERT_EQUAL_UINT(calls, prepare_calls);
}
void test_no_scan_still_gets_full_grace() {
    WebDeferredActionsState state;
    state.scheduleWifiStartSta(200);
    TEST_ASSERT_FALSE(state.pollDue(100, prepare_wifi).wifi_start_sta);
    TEST_ASSERT_FALSE(state.pollDue(299, prepare_wifi).wifi_start_sta);
    TEST_ASSERT_TRUE(state.pollDue(300, prepare_wifi).wifi_start_sta);
}
void test_later_scan_invalidates_elapsed_grace() {
    WebDeferredActionsState state;
    state.scheduleWifiStartSta(200);
    state.pollDue(100, prepare_wifi);
    scan_ready = false;
    TEST_ASSERT_FALSE(state.pollDue(299, prepare_wifi).wifi_start_sta);
    TEST_ASSERT_FALSE(state.pollDue(800, prepare_wifi).wifi_start_sta);
    scan_ready = true;
    TEST_ASSERT_FALSE(state.pollDue(900, prepare_wifi).wifi_start_sta);
    TEST_ASSERT_FALSE(state.pollDue(1099, prepare_wifi).wifi_start_sta);
    TEST_ASSERT_TRUE(state.pollDue(1100, prepare_wifi).wifi_start_sta);
}
void test_missing_completion_hook_does_not_switch_radio() {
    WebDeferredActionsState state;
    state.scheduleWifiStartSta(200);
    TEST_ASSERT_FALSE(state.pollDue(10000).wifi_start_sta);
    TEST_ASSERT_FALSE(state.pollDue(20000, prepare_wifi).wifi_start_sta);
    TEST_ASSERT_TRUE(state.pollDue(20200, prepare_wifi).wifi_start_sta);
}
void test_reschedule_requires_new_full_grace() {
    WebDeferredActionsState state;
    state.scheduleWifiStartSta(200);
    state.pollDue(100, prepare_wifi);
    state.scheduleWifiStartSta(200);
    TEST_ASSERT_FALSE(state.pollDue(290, prepare_wifi).wifi_start_sta);
    TEST_ASSERT_FALSE(state.pollDue(489, prepare_wifi).wifi_start_sta);
    TEST_ASSERT_TRUE(state.pollDue(490, prepare_wifi).wifi_start_sta);
}
void test_reset_cancels_pending_work() {
    WebDeferredActionsState state;
    state.scheduleWifiStartSta(200);
    state.scheduleMqttSync(0, 100);
    state.pollDue(0, prepare_wifi);
    state.reset();
    const auto calls = prepare_calls;
    const auto due = state.pollDue(1000, prepare_wifi);
    TEST_ASSERT_FALSE(due.wifi_start_sta);
    TEST_ASSERT_FALSE(due.mqtt_sync);
    TEST_ASSERT_EQUAL_UINT(calls, prepare_calls);
}
void test_grace_handles_clock_wrap() {
    WebDeferredActionsState state;
    state.scheduleWifiStartSta(200);
    TEST_ASSERT_FALSE(state.pollDue(0xffffff9cU, prepare_wifi).wifi_start_sta);
    TEST_ASSERT_FALSE(state.pollDue(99, prepare_wifi).wifi_start_sta);
    TEST_ASSERT_TRUE(state.pollDue(100, prepare_wifi).wifi_start_sta);
}
void test_identical_retry_preserves_confirmed_transition() {
    WebDeferredActionsState state;
    bool reuse = false;
    TEST_ASSERT_TRUE(state.beginWifiSave(1, 100, reuse));
    TEST_ASSERT_FALSE(reuse);
    TEST_ASSERT_FALSE(state.confirmWifiSave(1, 100, 200));
    TEST_ASSERT_EQUAL_UINT64(1, state.finishWifiSave(1, true, true, 110));
    TEST_ASSERT_FALSE(state.pollDue(115, prepare_wifi).wifi_start_sta);
    TEST_ASSERT_TRUE(state.confirmWifiSave(1, 120, 200));
    TEST_ASSERT_FALSE(state.pollDue(120, prepare_wifi).wifi_start_sta);
    TEST_ASSERT_TRUE(state.beginWifiSave(2, 121, reuse));
    TEST_ASSERT_TRUE(reuse);
    TEST_ASSERT_FALSE(state.beginWifiSave(3, 122, reuse));
    state.scheduleMqttSync(122, 2);
    auto due = state.pollDue(320, prepare_wifi);
    TEST_ASSERT_FALSE(due.wifi_start_sta);
    TEST_ASSERT_TRUE(due.mqtt_sync);
    TEST_ASSERT_EQUAL_UINT64(1, state.finishWifiSave(2, true, false, 321));
    TEST_ASSERT_TRUE(state.pollDue(321, prepare_wifi).wifi_start_sta);
    TEST_ASSERT_TRUE(state.confirmWifiSave(1, 322, 200));
    TEST_ASSERT_FALSE(state.pollDue(600, prepare_wifi).wifi_start_sta);
    TEST_ASSERT_FALSE(state.beginWifiSave(4, 600, reuse));
}

void test_failed_changed_and_cancelled_saves_handle_earlier_receipt() {
    WebDeferredActionsState state;
    bool reuse = false;
    TEST_ASSERT_TRUE(state.beginWifiSave(1, 100, reuse));
    TEST_ASSERT_EQUAL_UINT64(1, state.finishWifiSave(1, true, true, 110));
    TEST_ASSERT_TRUE(state.beginWifiSave(2, 120, reuse));
    TEST_ASSERT_EQUAL_UINT64(0, state.finishWifiSave(2, false, false, 130));
    TEST_ASSERT_TRUE(state.confirmWifiSave(1, 140, 200));
    TEST_ASSERT_TRUE(state.beginWifiSave(3, 150, reuse));
    TEST_ASSERT_EQUAL_UINT64(3, state.finishWifiSave(3, true, true, 160));
    TEST_ASSERT_FALSE(state.confirmWifiSave(1, 170, 200));
    TEST_ASSERT_FALSE(state.pollDue(1000, prepare_wifi).wifi_start_sta);
    TEST_ASSERT_TRUE(state.beginWifiSave(4, 1001, reuse));
    TEST_ASSERT_EQUAL_UINT64(0, state.finishWifiSave(4, false, true, 1002));
    TEST_ASSERT_FALSE(state.confirmWifiSave(3, 1003, 200));
    TEST_ASSERT_TRUE(state.beginWifiSave(5, 1004, reuse));
    TEST_ASSERT_FALSE(reuse);
    state.cancelWifiSave();
    TEST_ASSERT_EQUAL_UINT64(0, state.finishWifiSave(5, true, true, 1005));
    TEST_ASSERT_FALSE(state.confirmWifiSave(5, 1006, 200));
}

void test_retry_after_receipt_expires_across_wrap() {
    WebDeferredActionsState state;
    const uint32_t start = 0xffffff00U;
    bool reuse = false;
    TEST_ASSERT_TRUE(state.beginWifiSave(1, start, reuse));
    TEST_ASSERT_EQUAL_UINT64(1, state.finishWifiSave(1, true, true, start));
    TEST_ASSERT_TRUE(state.beginWifiSave(2, start + 599999U, reuse));
    TEST_ASSERT_TRUE(reuse);
    TEST_ASSERT_FALSE(state.confirmWifiSave(1, start + 600000U, 200));
    TEST_ASSERT_EQUAL_UINT64(2, state.finishWifiSave(2, true, false, start + 600001U));
    TEST_ASSERT_TRUE(state.confirmWifiSave(2, start + 600002U, 200));
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_identical_retry_preserves_confirmed_transition);
    RUN_TEST(test_failed_changed_and_cancelled_saves_handle_earlier_receipt);
    RUN_TEST(test_retry_after_receipt_expires_across_wrap);
    RUN_TEST(test_wifi_grace_starts_at_completion_not_request);
    RUN_TEST(test_no_scan_still_gets_full_grace);
    RUN_TEST(test_later_scan_invalidates_elapsed_grace);
    RUN_TEST(test_missing_completion_hook_does_not_switch_radio);
    RUN_TEST(test_reschedule_requires_new_full_grace);
    RUN_TEST(test_reset_cancels_pending_work);
    RUN_TEST(test_grace_handles_clock_wrap);
    return UNITY_END();
}
