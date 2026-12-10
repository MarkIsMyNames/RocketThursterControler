#include "supervisor_mask.h"

#include <stdint.h>

#include "unity.h"

enum { ALWAYS = ALIVE_CONTROL | ALIVE_LINK | ALIVE_STATS };

void setUp(void) {}
void tearDown(void) {}

static void test_nothing_watched_needs_control_link_stats(void) {
  TEST_ASSERT_EQUAL_HEX32(ALWAYS, supervisor_required_bits(0U));
}

static void test_safety_bit_only_when_locked(void) {
  TEST_ASSERT_EQUAL_HEX32(ALWAYS | ALIVE_SAFETY, supervisor_required_bits(ALIVE_SAFETY));
}

static void test_fuel_bit_only_while_reading(void) {
  TEST_ASSERT_EQUAL_HEX32(ALWAYS | ALIVE_FUEL, supervisor_required_bits(ALIVE_FUEL));
}

static void test_both_watched(void) {
  TEST_ASSERT_EQUAL_HEX32(ALWAYS | ALIVE_SAFETY | ALIVE_FUEL, supervisor_required_bits(ALIVE_SAFETY | ALIVE_FUEL));
}

static void test_unknown_watched_bits_ignored(void) {
  TEST_ASSERT_EQUAL_HEX32(ALWAYS, supervisor_required_bits(1U << 20U));
}

static void test_all_alive_when_every_required_bit_set(void) {
  TEST_ASSERT_TRUE(supervisor_all_alive(ALWAYS | ALIVE_FUEL, ALWAYS));
}

static void test_not_alive_when_one_missing(void) {
  TEST_ASSERT_FALSE(supervisor_all_alive(ALIVE_CONTROL | ALIVE_LINK, ALWAYS));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_nothing_watched_needs_control_link_stats);
  RUN_TEST(test_safety_bit_only_when_locked);
  RUN_TEST(test_fuel_bit_only_while_reading);
  RUN_TEST(test_both_watched);
  RUN_TEST(test_unknown_watched_bits_ignored);
  RUN_TEST(test_all_alive_when_every_required_bit_set);
  RUN_TEST(test_not_alive_when_one_missing);
  return UNITY_END();
}
