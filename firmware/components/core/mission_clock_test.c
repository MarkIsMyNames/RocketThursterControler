#include "mission_clock.h"

#include <stdint.h>

#include "fakes.h"
#include "unity.h"

enum {
  US_PER_DS = 100000,
  SAVED_DS = 1234,
  GAP_DS = 56,
  MAX_FIRST_POINT_DS = 33554431,
  SHORT_GAP_DS = 100,
  TICK_SAVED_DS = 10,
  TICK_GAP_DS = 5,
  ELAPSED_DS = 25,
  LATE_BOOT_DS = 7,
  MONOTONIC_RUN_DS = 50,
  ODD_STEP_US = 33333,
};

void setUp(void) { fakes_reset(); }
void tearDown(void) {}

static void check_continues_saved_plus_gap(uint32_t saved_ds, uint32_t gap_ds) {
  fake_esp_timer_set_us(0);
  mission_clock_boot(saved_ds, gap_ds);
  TEST_ASSERT_EQUAL_UINT32(saved_ds + gap_ds, mission_clock_now_ds());
}

static void test_continues_from_zero(void) { check_continues_saved_plus_gap(0U, 0U); }
static void test_continues_saved_plus_gap(void) { check_continues_saved_plus_gap(SAVED_DS, GAP_DS); }
static void test_continues_large_saved(void) { check_continues_saved_plus_gap(MAX_FIRST_POINT_DS, SHORT_GAP_DS); }

static void test_counts_tenth_second_ticks(void) {
  fake_esp_timer_set_us(0);
  mission_clock_boot(TICK_SAVED_DS, TICK_GAP_DS);
  fake_esp_timer_set_us(US_PER_DS - 1);
  TEST_ASSERT_EQUAL_UINT32(TICK_SAVED_DS + TICK_GAP_DS, mission_clock_now_ds());
  fake_esp_timer_set_us(US_PER_DS);
  TEST_ASSERT_EQUAL_UINT32(TICK_SAVED_DS + TICK_GAP_DS + 1, mission_clock_now_ds());
  fake_esp_timer_set_us((int64_t)ELAPSED_DS * US_PER_DS);
  TEST_ASSERT_EQUAL_UINT32(TICK_SAVED_DS + TICK_GAP_DS + ELAPSED_DS, mission_clock_now_ds());
}

static void test_boot_late_counts_from_boot_call(void) {
  fake_esp_timer_set_us((int64_t)LATE_BOOT_DS * US_PER_DS);
  mission_clock_boot(SAVED_DS, 0U);
  TEST_ASSERT_EQUAL_UINT32(SAVED_DS, mission_clock_now_ds());
}

static void test_monotonic(void) {
  fake_esp_timer_set_us(0);
  mission_clock_boot(SAVED_DS, GAP_DS);
  uint32_t last = mission_clock_now_ds();
  for (int64_t us = 0; us < (int64_t)MONOTONIC_RUN_DS * US_PER_DS; us += ODD_STEP_US) {
    fake_esp_timer_set_us(us);
    const uint32_t now = mission_clock_now_ds();
    TEST_ASSERT_TRUE(now >= last);
    last = now;
  }
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_continues_from_zero);
  RUN_TEST(test_continues_saved_plus_gap);
  RUN_TEST(test_continues_large_saved);
  RUN_TEST(test_counts_tenth_second_ticks);
  RUN_TEST(test_boot_late_counts_from_boot_call);
  RUN_TEST(test_monotonic);
  return UNITY_END();
}
