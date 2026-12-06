#include <unity.h>
#include "ui/UiPmCardPresentation.h"

using UiPmCardPresentation::State;
using UiPmCardPresentation::resolve;

void setUp() {}
void tearDown() {}

void test_particle_card_shows_warmup_even_if_its_value_arrived_first() {
    TEST_ASSERT_TRUE(resolve(false, true) == State::Warmup);
    TEST_ASSERT_TRUE(resolve(true, true) == State::Warmup);
}

void test_particle_card_shows_value_or_missing_after_warmup() {
    TEST_ASSERT_TRUE(resolve(true, false) == State::Value);
    TEST_ASSERT_TRUE(resolve(false, false) == State::Missing);
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_particle_card_shows_warmup_even_if_its_value_arrived_first);
    RUN_TEST(test_particle_card_shows_value_or_missing_after_warmup);
    return UNITY_END();
}
