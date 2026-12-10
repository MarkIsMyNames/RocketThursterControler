#include "thrust.h"

#include <stdint.h>

#include "unity.h"

enum {
  STEP_MS = 10,
  LONG_RUN_STEPS = 10000,
  FULL = 100,
  UP_STEPS = 400,
  DOWN_STEPS = 200,
  SMALL_TARGET = 3,
  SMALL_TARGET_TIME_MS = 5000,
  TARGET_BELOW_MAX = 40,
  TARGET_ABOVE_MAX = 80,
  MAX_AT_610 = 90,
  MAX_AT_650 = 50,
  CARRY_STEPS = 100,
  CARRY_RESULT = 2
};

static const float DERATE_START_C = 600.0F;
static const float COLD_C = -40.0F;
static const float HOT_C = 900.0F;
static const float C_610 = 610.0F;
static const float C_650 = 650.0F;
static const float DERATE_ZERO_C = 700.0F;

void setUp(void) {}
void tearDown(void) {}

static void test_max_full_at_or_below_600(void) {
  TEST_ASSERT_EQUAL_UINT8(FULL, thrust_max_from_temp(DERATE_START_C));
  TEST_ASSERT_EQUAL_UINT8(FULL, thrust_max_from_temp(COLD_C));
}

static void test_max_derates_linearly(void) {
  TEST_ASSERT_EQUAL_UINT8(MAX_AT_610, thrust_max_from_temp(C_610));
  TEST_ASSERT_EQUAL_UINT8(MAX_AT_650, thrust_max_from_temp(C_650));
}

static void test_max_zero_at_or_above_700(void) {
  TEST_ASSERT_EQUAL_UINT8(0U, thrust_max_from_temp(DERATE_ZERO_C));
  TEST_ASSERT_EQUAL_UINT8(0U, thrust_max_from_temp(HOT_C));
}

static void test_target_below_max_unchanged(void) {
  TEST_ASSERT_EQUAL_UINT8(TARGET_BELOW_MAX, thrust_target(TARGET_BELOW_MAX, C_650));
}

static void test_target_above_max_limited(void) {
  TEST_ASSERT_EQUAL_UINT8(MAX_AT_650, thrust_target(TARGET_ABOVE_MAX, C_650));
}

static void test_slew_up_takes_four_seconds(void) {
  slew_t s;
  slew_init(&s, 0U);
  int steps = 0;
  while (s.actual < FULL) {
    (void)thrust_slew(&s, FULL, STEP_MS);
    steps++;
  }
  TEST_ASSERT_EQUAL_INT(UP_STEPS, steps);
}

static void test_slew_down_takes_two_seconds(void) {
  slew_t s;
  slew_init(&s, FULL);
  int steps = 0;
  while (s.actual > 0U) {
    (void)thrust_slew(&s, 0U, STEP_MS);
    steps++;
  }
  TEST_ASSERT_EQUAL_INT(DOWN_STEPS, steps);
}

static void test_slew_does_not_overshoot(void) {
  slew_t s;
  slew_init(&s, 0U);
  TEST_ASSERT_EQUAL_UINT8(SMALL_TARGET, thrust_slew(&s, SMALL_TARGET, SMALL_TARGET_TIME_MS));
}

static void test_slew_no_drift_over_many_cycles(void) {
  slew_t s;
  slew_init(&s, 0U);
  for (int i = 0; i < LONG_RUN_STEPS; i++) {
    (void)thrust_slew(&s, FULL, STEP_MS);
  }
  TEST_ASSERT_EQUAL_UINT8(FULL, s.actual);
  for (int i = 0; i < LONG_RUN_STEPS; i++) {
    (void)thrust_slew(&s, 0U, STEP_MS);
  }
  TEST_ASSERT_EQUAL_UINT8(0U, s.actual);
}

static void test_slew_carries_small_steps(void) {
  slew_t s;
  slew_init(&s, 0U);
  for (int i = 0; i < CARRY_STEPS; i++) {
    (void)thrust_slew(&s, FULL, 1U);
  }
  TEST_ASSERT_EQUAL_UINT8(CARRY_RESULT, s.actual); /* 100 ms at 25 %/s = 2.5 %, remainder carried */
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_max_full_at_or_below_600);
  RUN_TEST(test_max_derates_linearly);
  RUN_TEST(test_max_zero_at_or_above_700);
  RUN_TEST(test_target_below_max_unchanged);
  RUN_TEST(test_target_above_max_limited);
  RUN_TEST(test_slew_up_takes_four_seconds);
  RUN_TEST(test_slew_down_takes_two_seconds);
  RUN_TEST(test_slew_does_not_overshoot);
  RUN_TEST(test_slew_no_drift_over_many_cycles);
  RUN_TEST(test_slew_carries_small_steps);
  return UNITY_END();
}
