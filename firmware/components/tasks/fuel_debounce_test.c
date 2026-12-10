#include "fuel_debounce.h"

#include <stdbool.h>
#include <stdint.h>

#include "unity.h"

enum { CONFIRM = 10 };

void setUp(void) {}
void tearDown(void) {}

static fuel_action_t feed(fuel_debounce_t* d, bool low, uint32_t times) {
  fuel_action_t last = FUEL_ACTION_NONE;
  for (uint32_t i = 0U; i < times; i++) {
    last = fuel_debounce_step(d, low);
  }
  return last;
}

static void test_nine_lows_then_high_rearms(void) {
  fuel_debounce_t d;
  fuel_debounce_init(&d, CONFIRM);
  TEST_ASSERT_EQUAL(FUEL_ACTION_NONE, feed(&d, true, CONFIRM - 1U));
  TEST_ASSERT_EQUAL(FUEL_ACTION_REARM, fuel_debounce_step(&d, false));
}

static void test_first_high_rearms(void) {
  fuel_debounce_t d;
  fuel_debounce_init(&d, CONFIRM);
  TEST_ASSERT_EQUAL(FUEL_ACTION_REARM, fuel_debounce_step(&d, false));
}

static void test_ten_lows_confirm(void) {
  fuel_debounce_t d;
  fuel_debounce_init(&d, CONFIRM);
  TEST_ASSERT_EQUAL(FUEL_ACTION_LOW_CONFIRMED, feed(&d, true, CONFIRM));
}

static void test_lows_after_confirm_report_nothing(void) {
  fuel_debounce_t d;
  fuel_debounce_init(&d, CONFIRM);
  (void)feed(&d, true, CONFIRM);
  TEST_ASSERT_EQUAL(FUEL_ACTION_NONE, feed(&d, true, CONFIRM * 3U));
}

static void test_ten_highs_after_confirm_clear(void) {
  fuel_debounce_t d;
  fuel_debounce_init(&d, CONFIRM);
  (void)feed(&d, true, CONFIRM);
  TEST_ASSERT_EQUAL(FUEL_ACTION_NONE, feed(&d, false, CONFIRM - 1U));
  TEST_ASSERT_EQUAL(FUEL_ACTION_CLEARED, fuel_debounce_step(&d, false));
}

static void test_nine_highs_then_low_stays_confirmed(void) {
  fuel_debounce_t d;
  fuel_debounce_init(&d, CONFIRM);
  (void)feed(&d, true, CONFIRM);
  (void)feed(&d, false, CONFIRM - 1U);
  TEST_ASSERT_EQUAL(FUEL_ACTION_NONE, fuel_debounce_step(&d, true));
  TEST_ASSERT_EQUAL(FUEL_ACTION_NONE, feed(&d, false, CONFIRM - 1U));
  TEST_ASSERT_EQUAL(FUEL_ACTION_CLEARED, fuel_debounce_step(&d, false));
}

static void test_init_after_clear_needs_ten_lows_again(void) {
  fuel_debounce_t d;
  fuel_debounce_init(&d, CONFIRM);
  (void)feed(&d, true, CONFIRM);
  (void)feed(&d, false, CONFIRM);
  fuel_debounce_init(&d, CONFIRM);
  TEST_ASSERT_EQUAL(FUEL_ACTION_NONE, feed(&d, true, CONFIRM - 1U));
  TEST_ASSERT_EQUAL(FUEL_ACTION_LOW_CONFIRMED, fuel_debounce_step(&d, true));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_nine_lows_then_high_rearms);
  RUN_TEST(test_first_high_rearms);
  RUN_TEST(test_ten_lows_confirm);
  RUN_TEST(test_lows_after_confirm_report_nothing);
  RUN_TEST(test_ten_highs_after_confirm_clear);
  RUN_TEST(test_nine_highs_then_low_stays_confirmed);
  RUN_TEST(test_init_after_clear_needs_ten_lows_again);
  return UNITY_END();
}
