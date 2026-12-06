#include <unity.h>
#include "ui/UiTempCardPresentation.h"

using UiTempCardPresentation::State;
using UiTempCardPresentation::resolve;

void setUp() {}
void tearDown() {}

void test_temperature_shows_warmup_while_startup_hold_is_active() {
    TEST_ASSERT_TRUE(resolve(false, true) == State::Warmup);
}

void test_temperature_shows_missing_on_fault_or_until_first_settled_value() {
    TEST_ASSERT_TRUE(resolve(false, false) == State::Missing);
}

void test_temperature_shows_a_valid_value() {
    TEST_ASSERT_TRUE(resolve(true, false) == State::Value);
    TEST_ASSERT_TRUE(resolve(true, true) == State::Value);
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_temperature_shows_warmup_while_startup_hold_is_active);
    RUN_TEST(test_temperature_shows_missing_on_fault_or_until_first_settled_value);
    RUN_TEST(test_temperature_shows_a_valid_value);
    return UNITY_END();
}
