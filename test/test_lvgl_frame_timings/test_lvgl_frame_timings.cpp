#include <unity.h>
#include "core/LvglFrameTimings.h"
using namespace LvglFrameTimings;
void setUp() {}
void tearDown() {}
void test_exclusive_nested_frame_accounts_every_microsecond_once() {
    Recorder r; r.begin(100);
    r.enter(Stage::Prepare,110); r.enter(Stage::Sync,120);
    r.leave(Stage::Sync,150); r.enter(Stage::Draw,170);
    r.enter(Stage::Flush,370); r.enter(Stage::Switch,380);
    r.leave(Stage::Switch,400); r.enter(Stage::Vsync,410);
    r.leave(Stage::Vsync,470); r.leave(Stage::Flush,480);
    r.leave(Stage::Draw,500); r.leave(Stage::Prepare,510);
    r.enter(Stage::Touch,520); r.leave(Stage::Touch,540);
    auto a=r.finish(550);
    TEST_ASSERT_TRUE(a.valid); TEST_ASSERT_EQUAL_UINT64(450,a.total_us);
    TEST_ASSERT_EQUAL_UINT64(220,a.time(Stage::Draw));
    TEST_ASSERT_EQUAL_UINT64(30,a.time(Stage::Flush));
    TEST_ASSERT_EQUAL_UINT64(20,a.time(Stage::Switch));
    TEST_ASSERT_EQUAL_UINT64(60,a.time(Stage::Vsync));
    TEST_ASSERT_EQUAL_UINT64(30,a.time(Stage::Sync));
    TEST_ASSERT_EQUAL_UINT64(40,a.time(Stage::Prepare));
    TEST_ASSERT_EQUAL_UINT64(20,a.time(Stage::Touch));
    uint64_t sum=0;for(auto v:a.us)sum+=v;TEST_ASSERT_EQUAL_UINT64(a.total_us,sum);
    TEST_ASSERT_EQUAL_UINT16(1,a.renders);TEST_ASSERT_EQUAL_UINT16(1,a.flushes);
}
void test_multiple_flushes_remain_in_one_handler_record() {
    Recorder r;r.begin(0);r.enter(Stage::Draw,10);
    r.enter(Stage::Flush,20);r.leave(Stage::Flush,30);
    r.enter(Stage::Flush,40);r.leave(Stage::Flush,50);
    r.leave(Stage::Draw,60);auto a=r.finish(70);
    TEST_ASSERT_TRUE(a.valid);TEST_ASSERT_EQUAL_UINT16(2,a.flushes);
    TEST_ASSERT_EQUAL_UINT64(30,a.time(Stage::Draw));
    TEST_ASSERT_EQUAL_UINT64(20,a.time(Stage::Flush));
}
void test_startup_callbacks_outside_handler_are_ignored() {
    Recorder r;r.enter(Stage::Draw,100);r.leave(Stage::Draw,200);
    TEST_ASSERT_FALSE(r.finish(300).valid);
    r.begin(400);auto a=r.finish(410);
    TEST_ASSERT_TRUE(a.valid);TEST_ASSERT_EQUAL_UINT64(10,a.total_us);
    TEST_ASSERT_EQUAL_UINT16(0,a.renders);
}
void test_unbalanced_events_are_invalid_and_next_handler_recovers() {
    Recorder r;r.begin(0);r.enter(Stage::Draw,10);
    TEST_ASSERT_FALSE(r.finish(30).valid);
    r.begin(40);r.leave(Stage::Draw,50);
    TEST_ASSERT_FALSE(r.finish(60).valid);
    r.begin(70);TEST_ASSERT_TRUE(r.finish(80).valid);
}
void test_64_bit_clock_and_preemption_sized_intervals_are_retained() {
    Recorder r;uint64_t t=UINT64_C(0x100000000)+99;r.begin(t);
    r.enter(Stage::Draw,t+10);r.leave(Stage::Draw,t+600010);
    auto a=r.finish(t+600020);TEST_ASSERT_TRUE(a.valid);
    TEST_ASSERT_EQUAL_UINT64(600000,a.time(Stage::Draw));
    TEST_ASSERT_EQUAL_UINT64(600020,a.total_us);
}
void test_backwards_clock_or_stack_overflow_does_not_publish_valid_data() {
    Recorder r;r.begin(100);TEST_ASSERT_FALSE(r.finish(90).valid);
    r.begin(100);for(int i=0;i<9;++i)r.enter(Stage::Sync,101+i);
    TEST_ASSERT_FALSE(r.finish(120).valid);
}
void test_normal_frames_do_not_evict_recent_logs() {
    ReportPolicy policy; Record r{}; r.valid=true;
    for(uint64_t i=0;i<1000;++i) {
        r.start_us=i*400000; r.total_us=499999;
        TEST_ASSERT_FALSE(policy.shouldReport(r));
    }
    r.total_us=500000; TEST_ASSERT_TRUE(policy.shouldReport(r));
}
void test_slow_frames_are_bounded_without_sliding_deadline() {
    ReportPolicy policy; Record r{};r.valid=true;r.total_us=600000;
    TEST_ASSERT_TRUE(policy.shouldReport(r));
    for(uint64_t i=1;i<60;++i) {
        r.start_us=i*1000000;TEST_ASSERT_FALSE(policy.shouldReport(r));
    }
    r.start_us=60000000;TEST_ASSERT_TRUE(policy.shouldReport(r));
    r.start_us=60000001;TEST_ASSERT_FALSE(policy.shouldReport(r));
}
void test_invalid_accounting_is_reported_and_64_bit_uptime_is_supported() {
    ReportPolicy policy; Record r{};r.start_us=UINT64_C(0x100000000)*1000;
    TEST_ASSERT_TRUE(policy.shouldReport(r));
    r.start_us+=59999999;TEST_ASSERT_FALSE(policy.shouldReport(r));
    ++r.start_us;TEST_ASSERT_TRUE(policy.shouldReport(r));
}
int main(int,char**) {UNITY_BEGIN();
 RUN_TEST(test_exclusive_nested_frame_accounts_every_microsecond_once);
 RUN_TEST(test_multiple_flushes_remain_in_one_handler_record);
 RUN_TEST(test_startup_callbacks_outside_handler_are_ignored);
 RUN_TEST(test_unbalanced_events_are_invalid_and_next_handler_recovers);
 RUN_TEST(test_64_bit_clock_and_preemption_sized_intervals_are_retained);
 RUN_TEST(test_backwards_clock_or_stack_overflow_does_not_publish_valid_data);
 RUN_TEST(test_normal_frames_do_not_evict_recent_logs);
 RUN_TEST(test_slow_frames_are_bounded_without_sliding_deadline);
 RUN_TEST(test_invalid_accounting_is_reported_and_64_bit_uptime_is_supported);
 return UNITY_END();}
