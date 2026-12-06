#include <unity.h>
#include <initializer_list>

#include "web/WebStreamState.h"

void setUp() {}
void tearDown() {}

void test_stream_state_tracks_transfer_pause_window() {
    WebStreamState state;

    state.beginTransfer(100);
    TEST_ASSERT_TRUE(state.shouldPauseMqtt(100));

    state.endTransfer(120);
    TEST_ASSERT_TRUE(state.shouldPauseMqtt(150));
    TEST_ASSERT_EQUAL_UINT32(1970, state.pauseRemainingMs(150));
    TEST_ASSERT_FALSE(state.shouldPauseMqtt(2121));
}

void test_stream_state_shell_priority_uses_recent_sta_window_and_does_not_shorten() {
    WebStreamState state;

    state.noteShellPriority(1000, 1000);
    TEST_ASSERT_TRUE(state.shouldPauseMqtt(20000));

    state.noteShellPriority(10000, 30000);
    TEST_ASSERT_TRUE(state.shouldPauseMqtt(30000));
    TEST_ASSERT_FALSE(state.shouldPauseMqtt(45001));
}

void test_stream_state_snapshot_includes_stats_and_deferred_counts() {
    WebStreamState state;

    state.noteMqttConnectDeferred();
    state.noteMqttPublishDeferred();
    state.recordStreamResult("/diag", 1000, 400, false, StreamAbortReason::SocketWriteError, 250, 11, 200);

    const WebTransferSnapshot snapshot = state.snapshot(0);
    TEST_ASSERT_EQUAL_UINT32(0, snapshot.stats.ok_count);
    TEST_ASSERT_EQUAL_UINT32(1, snapshot.stats.abort_count);
    TEST_ASSERT_EQUAL_UINT32(1, snapshot.stats.slow_count);
    TEST_ASSERT_EQUAL_UINT32(1, snapshot.stats.mqtt_connect_deferred_count);
    TEST_ASSERT_EQUAL_UINT32(1, snapshot.stats.mqtt_publish_deferred_count);
    TEST_ASSERT_EQUAL(StreamAbortReason::SocketWriteError, snapshot.stats.last_abort_reason);
    TEST_ASSERT_EQUAL_INT(11, snapshot.stats.last_errno);
    TEST_ASSERT_EQUAL_UINT32(400, static_cast<uint32_t>(snapshot.stats.last_sent));
    TEST_ASSERT_EQUAL_UINT32(1000, static_cast<uint32_t>(snapshot.stats.last_total));
    TEST_ASSERT_EQUAL_UINT32(250, snapshot.stats.last_max_write_ms);
    TEST_ASSERT_EQUAL_STRING("/diag", snapshot.stats.last_uri.c_str());
}

void test_stream_state_reset_clears_counters_and_priority() {
    WebStreamState state;

    state.beginTransfer(10);
    state.noteMqttConnectDeferred();
    state.recordStreamResult("/x", 10, 10, true, StreamAbortReason::None, 0, 0, 200);
    state.reset();

    const WebTransferSnapshot snapshot = state.snapshot(11);
    TEST_ASSERT_EQUAL_UINT32(0, snapshot.stats.ok_count);
    TEST_ASSERT_EQUAL_UINT32(0, snapshot.stats.mqtt_connect_deferred_count);
    TEST_ASSERT_EQUAL_UINT32(0, snapshot.active_transfers);
    TEST_ASSERT_EQUAL_UINT32(0, snapshot.mqtt_pause_remaining_ms);
    TEST_ASSERT_EQUAL_STRING("", snapshot.stats.last_uri.c_str());
}

WebStreamFailure failure_at(uint32_t now) {
    WebStreamFailure failure;
    failure.first_ms = failure.last_ms = now;
    failure.reason = StreamAbortReason::ConnectionReset;
    failure.sent = 512;
    failure.total = 6365;
    failure.environment.internal_free = 70000;
    failure.environment.memory_valid = true;
    failure.environment.rssi = -60;
    web_stream_copy_text(failure.request.path, sizeof(failure.request.path), "/");
    return failure;
}

void test_failure_ring_retains_order_capacity_and_counts_across_success() {
    WebStreamState state;
    for (uint32_t i = 0; i < 7; ++i) {
        auto failure = failure_at(i * 10);
        failure.sent += i;
        TEST_ASSERT_TRUE(state.recordFailure(failure));
    }
    state.recordStreamResult("/ok", 10, 10, true, StreamAbortReason::None, 1, 0, 200);
    auto snapshot = state.snapshot(80);
    TEST_ASSERT_EQUAL_UINT32(4, snapshot.failure_count);
    TEST_ASSERT_EQUAL_UINT32(518, snapshot.failures[0].sent);
    TEST_ASSERT_EQUAL_UINT32(515, snapshot.failures[3].sent);
    auto recurrence = failure_at(90); recurrence.sent = 518;
    TEST_ASSERT_TRUE(state.recordFailure(recurrence));
    TEST_ASSERT_EQUAL_UINT32(1, recurrence.count);
    state.reset();
    TEST_ASSERT_EQUAL_UINT32(0, state.snapshot(100).failure_count);
}

void test_repeated_failures_count_and_log_periodically_across_clock_wrap() {
    WebStreamState state;
    auto first = failure_at(UINT32_MAX - 1000);
    TEST_ASSERT_TRUE(state.recordFailure(first));
    auto second = failure_at(1000);
    TEST_ASSERT_FALSE(state.recordFailure(second));
    TEST_ASSERT_EQUAL_UINT32(2, second.count);
    TEST_ASSERT_EQUAL_UINT32(first.first_ms, second.first_ms);
    auto third = failure_at(60000);
    TEST_ASSERT_TRUE(state.recordFailure(third));
    TEST_ASSERT_EQUAL_UINT32(3, third.count);
    const auto snapshot = state.snapshot(60000);
    TEST_ASSERT_EQUAL_UINT32(1, snapshot.failure_count);
    TEST_ASSERT_EQUAL_UINT32(1, snapshot.suppressed_failure_logs);
}

void test_network_memory_progress_and_client_changes_are_not_suppressed() {
    WebStreamState state;
    auto first = failure_at(0); state.recordFailure(first);
    auto network = failure_at(1); network.environment.mqtt_connected = true;
    TEST_ASSERT_TRUE(state.recordFailure(network));
    auto progress = network; progress.sent = 0;
    TEST_ASSERT_TRUE(state.recordFailure(progress));
    auto client = progress; web_stream_copy_text(client.request.peer, sizeof(client.request.peer), "127.0.0.1");
    TEST_ASSERT_TRUE(state.recordFailure(client));
    auto memory = client; memory.environment.internal_free -= 9000;
    TEST_ASSERT_TRUE(state.recordFailure(memory));
    auto low_memory = memory; low_memory.environment.internal_free = 32000;
    TEST_ASSERT_TRUE(state.recordFailure(low_memory));
}

void test_gradual_memory_drop_is_compared_to_first_event_in_group() {
    WebStreamState state;
    auto first = failure_at(0); state.recordFailure(first);
    auto second = failure_at(1); second.environment.internal_free -= 5000;
    TEST_ASSERT_FALSE(state.recordFailure(second));
    auto third = failure_at(2); third.environment.internal_free -= 10000;
    TEST_ASSERT_TRUE(state.recordFailure(third));
    TEST_ASSERT_EQUAL_UINT32(2, state.snapshot(2).failure_count);
}

namespace {

constexpr uint32_t kHourMs = 60 * 60 * 1000;
constexpr uint32_t kDayMs = 24 * kHourMs;
constexpr uint64_t kClockPeriodMs = uint64_t{1} << 32;
constexpr uint32_t kStartMs = kHourMs;
constexpr uint32_t kLongGapsMs[] = {24 * kDayMs + 21 * kHourMs, 25 * kDayMs,
                                    30 * kDayMs, 40 * kDayMs, 49 * kDayMs};

void assertPause(WebStreamState &state, uint32_t now, bool paused, uint32_t remaining) {
    TEST_ASSERT_EQUAL_UINT32(remaining, state.pauseRemainingMs(now));
    TEST_ASSERT_EQUAL_UINT32(remaining, state.snapshot(now).mqtt_pause_remaining_ms);
    TEST_ASSERT_EQUAL(paused, state.shouldPauseMqtt(now));
}

void startWindow(WebStreamState &state, bool shell) {
    if (shell) {
        state.noteShellPriority(kStartMs, 0);
    } else {
        state.beginTransfer(kStartMs - 10);
        state.endTransfer(kStartMs);
    }
}

void checkWindowWithPolling(bool shell) {
    WebStreamState state;
    startWindow(state, shell);
    assertPause(state, kStartMs + (shell ? 15000 : 2000), false, 0);
    for (uint64_t elapsed = kHourMs; elapsed <= uint64_t{120} * kDayMs; elapsed += kHourMs) {
        // The hourly grid misses the short interval where the old start repeats.
        if (elapsed / kClockPeriodMs > (elapsed - kHourMs) / kClockPeriodMs) {
            assertPause(state, kStartMs, false, 0);
        }
        assertPause(state, static_cast<uint32_t>(kStartMs + elapsed), false, 0);
    }
}

void checkWindowWithoutPolling(bool shell) {
    for (const uint32_t elapsed : kLongGapsMs) {
        const uint32_t now = kStartMs + elapsed;
        WebStreamState mqtt_first;
        startWindow(mqtt_first, shell);
        WebStreamState remaining_first;
        startWindow(remaining_first, shell);
        WebStreamState snapshot_first;
        startWindow(snapshot_first, shell);
        TEST_ASSERT_FALSE(mqtt_first.shouldPauseMqtt(now));
        TEST_ASSERT_EQUAL_UINT32(0, remaining_first.pauseRemainingMs(now));
        TEST_ASSERT_EQUAL_UINT32(0, snapshot_first.snapshot(now).mqtt_pause_remaining_ms);
    }
}

}  // namespace

void test_shell_priority_stays_expired_for_120_days_with_polling() {
    checkWindowWithPolling(true);
}

void test_transfer_pause_stays_expired_for_120_days_with_polling() {
    checkWindowWithPolling(false);
}

void test_shell_priority_expires_after_long_gaps_without_polling() {
    checkWindowWithoutPolling(true);
}

void test_transfer_pause_expires_after_long_gaps_without_polling() {
    checkWindowWithoutPolling(false);
}

void test_shell_reopen_after_30_days_starts_a_normal_window() {
    WebStreamState state;
    state.noteShellPriority(kStartMs, 0);
    const uint32_t now = kStartMs + 30 * kDayMs;
    state.noteShellPriority(now, 0);
    assertPause(state, now, true, 15000);
    assertPause(state, now + 15000, false, 0);
}

void test_pause_remaining_is_bounded_even_after_a_full_clock_period() {
    for (const uint64_t elapsed : {uint64_t{25} * kDayMs, uint64_t{40} * kDayMs,
                                  kClockPeriodMs, kClockPeriodMs + 44999}) {
        WebStreamState state;
        state.noteShellPriority(kStartMs, 1);
        state.beginTransfer(kStartMs);
        state.endTransfer(kStartMs);
        const uint32_t now = static_cast<uint32_t>(kStartMs + elapsed);
        TEST_ASSERT_LESS_OR_EQUAL_UINT32(45000, state.pauseRemainingMs(now));
        TEST_ASSERT_LESS_OR_EQUAL_UINT32(45000, state.snapshot(now).mqtt_pause_remaining_ms);
        if (elapsed >= kClockPeriodMs) {
            assertPause(state, kStartMs + 45000, false, 0);
        }
    }
}

void test_pause_windows_keep_their_lengths_across_rollover() {
    WebStreamState state;
    constexpr uint32_t start = UINT32_MAX - 500;
    state.noteShellPriority(start, 1);
    assertPause(state, start, true, 44999);
    state.noteShellPriority(start + 2000, 0);
    assertPause(state, start + 2000, true, 42999);
    assertPause(state, start + 44998, true, 1);
    assertPause(state, start + 44999, false, 0);

    state.noteShellPriority(start + 45000, 0);
    assertPause(state, start + 45000, true, 15000);
    assertPause(state, start + 60000, false, 0);

    state.reset();
    state.beginTransfer(start);
    assertPause(state, start + 1999, true, 1);
    assertPause(state, start + 2000, true, 0);
    state.endTransfer(start + 2001);
    assertPause(state, start + 2001, true, 2000);
    assertPause(state, start + 4000, true, 1);
    assertPause(state, start + 4001, false, 0);
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_failure_ring_retains_order_capacity_and_counts_across_success);
    RUN_TEST(test_repeated_failures_count_and_log_periodically_across_clock_wrap);
    RUN_TEST(test_network_memory_progress_and_client_changes_are_not_suppressed);
    RUN_TEST(test_gradual_memory_drop_is_compared_to_first_event_in_group);
    RUN_TEST(test_stream_state_tracks_transfer_pause_window);
    RUN_TEST(test_stream_state_shell_priority_uses_recent_sta_window_and_does_not_shorten);
    RUN_TEST(test_stream_state_snapshot_includes_stats_and_deferred_counts);
    RUN_TEST(test_stream_state_reset_clears_counters_and_priority);
    RUN_TEST(test_shell_priority_stays_expired_for_120_days_with_polling);
    RUN_TEST(test_transfer_pause_stays_expired_for_120_days_with_polling);
    RUN_TEST(test_shell_priority_expires_after_long_gaps_without_polling);
    RUN_TEST(test_transfer_pause_expires_after_long_gaps_without_polling);
    RUN_TEST(test_shell_reopen_after_30_days_starts_a_normal_window);
    RUN_TEST(test_pause_remaining_is_bounded_even_after_a_full_clock_period);
    RUN_TEST(test_pause_windows_keep_their_lengths_across_rollover);
    return UNITY_END();
}
