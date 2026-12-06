#include <unity.h>
#include <stddef.h>
#include <stdint.h>

#include "core/BacklightScheduleGrace.h"

namespace {

using BacklightScheduleGrace::Window;

constexpr int64_t START_MS = 12'345;
constexpr uint32_t GRACE_MS = 30'000;
constexpr int64_t HOUR_MS = 60 * 60 * 1000;
constexpr int64_t DAY_MS = 24 * HOUR_MS;
constexpr int64_t MILLIS_WRAP_MS = int64_t{1} << 32;

template <size_t Count>
void assertExpiredOnFirstQueryAfter(const int64_t (&gaps_ms)[Count]) {
    unsigned active_windows = 0;
    for (const int64_t gap_ms : gaps_ms) {
        Window window;
        window.arm(START_MS, GRACE_MS);
        if (window.active(START_MS + gap_ms)) {
            ++active_windows;
        }
    }
    TEST_ASSERT_EQUAL_UINT(0, active_windows);
}

} // namespace

void setUp() {}
void tearDown() {}

void test_unarmed_window_is_inactive() {
    const Window window;
    TEST_ASSERT_FALSE(window.active(0));
    TEST_ASSERT_FALSE(window.active(START_MS));
    TEST_ASSERT_FALSE(window.active(400 * DAY_MS));
}

void test_window_lasts_exactly_30_seconds() {
    Window window;
    window.arm(START_MS, GRACE_MS);

    TEST_ASSERT_TRUE(window.active(START_MS));
    TEST_ASSERT_TRUE(window.active(START_MS + GRACE_MS - 1));
    TEST_ASSERT_FALSE(window.active(START_MS + GRACE_MS));
    TEST_ASSERT_FALSE(window.active(START_MS + GRACE_MS + 1));
}

void test_rearm_replaces_active_and_expired_windows() {
    Window window;
    window.arm(START_MS, GRACE_MS);

    const int64_t during_ms = START_MS + 15'000;
    window.arm(during_ms, GRACE_MS);
    TEST_ASSERT_TRUE(window.active(START_MS + GRACE_MS));
    TEST_ASSERT_TRUE(window.active(during_ms + GRACE_MS - 1));
    TEST_ASSERT_FALSE(window.active(during_ms + GRACE_MS));

    const int64_t after_ms = during_ms + GRACE_MS + 5000;
    window.arm(after_ms, GRACE_MS);
    TEST_ASSERT_TRUE(window.active(after_ms));
    TEST_ASSERT_TRUE(window.active(after_ms + GRACE_MS - 1));
    TEST_ASSERT_FALSE(window.active(after_ms + GRACE_MS));
}

void test_hourly_queries_never_reactivate_window_for_120_days() {
    Window window;
    window.arm(START_MS, GRACE_MS);

    for (int64_t elapsed_ms = HOUR_MS; elapsed_ms <= 120 * DAY_MS; elapsed_ms += HOUR_MS) {
        TEST_ASSERT_FALSE(window.active(START_MS + elapsed_ms));
    }
}

void test_first_query_after_half_range_finds_window_expired() {
    const int64_t gaps_ms[] = {
        24 * DAY_MS + 21 * HOUR_MS, 25 * DAY_MS, 30 * DAY_MS, 40 * DAY_MS, 49 * DAY_MS,
    };
    assertExpiredOnFirstQueryAfter(gaps_ms);
}

void test_first_query_at_repeated_low_bits_finds_window_expired() {
    const int64_t gaps_ms[] = {MILLIS_WRAP_MS, MILLIS_WRAP_MS + 5000};
    assertExpiredOnFirstQueryAfter(gaps_ms);
}

void test_first_query_after_one_or_more_wraps_finds_window_expired() {
    const int64_t gaps_ms[] = {75 * DAY_MS, 90 * DAY_MS, 130 * DAY_MS, 400 * DAY_MS};
    assertExpiredOnFirstQueryAfter(gaps_ms);
}

void test_window_spans_the_32_bit_millis_boundary() {
    Window window;
    const int64_t start_ms = MILLIS_WRAP_MS - 10'000;
    window.arm(start_ms, GRACE_MS);

    TEST_ASSERT_TRUE(window.active(MILLIS_WRAP_MS - 1));
    TEST_ASSERT_TRUE(window.active(MILLIS_WRAP_MS));
    TEST_ASSERT_TRUE(window.active(start_ms + GRACE_MS - 1));
    TEST_ASSERT_FALSE(window.active(start_ms + GRACE_MS));
}

void test_clock_samples_just_before_arming_are_in_the_window() {
    Window window;
    window.arm(START_MS, GRACE_MS);

    TEST_ASSERT_TRUE(window.active(START_MS - 2));
    TEST_ASSERT_TRUE(window.active(START_MS - 1));
    TEST_ASSERT_TRUE(window.active(START_MS));
    TEST_ASSERT_TRUE(window.active(START_MS + GRACE_MS - 1));
    TEST_ASSERT_FALSE(window.active(START_MS + GRACE_MS));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_unarmed_window_is_inactive);
    RUN_TEST(test_window_lasts_exactly_30_seconds);
    RUN_TEST(test_rearm_replaces_active_and_expired_windows);
    RUN_TEST(test_hourly_queries_never_reactivate_window_for_120_days);
    RUN_TEST(test_first_query_after_half_range_finds_window_expired);
    RUN_TEST(test_first_query_at_repeated_low_bits_finds_window_expired);
    RUN_TEST(test_first_query_after_one_or_more_wraps_finds_window_expired);
    RUN_TEST(test_window_spans_the_32_bit_millis_boundary);
    RUN_TEST(test_clock_samples_just_before_arming_are_in_the_window);
    return UNITY_END();
}
