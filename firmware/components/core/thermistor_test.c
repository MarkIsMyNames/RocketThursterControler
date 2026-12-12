#include "thermistor.h"

#include <stdint.h>

#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

enum { MV_MIN = 100, MV_MAX = 3100, MV_STEP = 100, MV_MIDPOINT = 1650, MV_HOT = 500 };

static const float SUPPLY_MV = 3300.0F;
static const float DIVIDER_OHM = 10000.0F;
static const float BETA = 3950.0F;
static const float ROOM_C = 25.0F;
static const float ROOM_TOLERANCE_C = 0.01F;
static const float HOT_C = 69.57F;
static const float HOT_TOLERANCE_C = 0.05F;
static const float ABOVE_ANY_C = 1000.0F;

static const thermistor_config_t CONFIG = {(float)MV_MIN, (float)MV_MAX, SUPPLY_MV, DIVIDER_OHM, DIVIDER_OHM, BETA};

static void test_midpoint_is_25c(void) {
  float c = 0.0F;
  TEST_ASSERT_TRUE(thermistor_mv_to_celsius(&CONFIG, MV_MIDPOINT, &c));
  TEST_ASSERT_FLOAT_WITHIN(ROOM_TOLERANCE_C, ROOM_C, c);
}

static void test_known_voltage_known_temperature(void) {
  float c = 0.0F;
  TEST_ASSERT_TRUE(thermistor_mv_to_celsius(&CONFIG, MV_HOT, &c));
  TEST_ASSERT_FLOAT_WITHIN(HOT_TOLERANCE_C, HOT_C, c);
}

static void test_below_range_is_fault(void) {
  float c = 0.0F;
  TEST_ASSERT_FALSE(thermistor_mv_to_celsius(&CONFIG, MV_MIN - 1, &c));
}

static void test_above_range_is_fault(void) {
  float c = 0.0F;
  TEST_ASSERT_FALSE(thermistor_mv_to_celsius(&CONFIG, MV_MAX + 1, &c));
}

static void test_range_edges_are_valid(void) {
  float c = 0.0F;
  TEST_ASSERT_TRUE(thermistor_mv_to_celsius(&CONFIG, MV_MIN, &c));
  TEST_ASSERT_TRUE(thermistor_mv_to_celsius(&CONFIG, MV_MAX, &c));
}

static void test_hotter_means_lower_voltage(void) {
  float prev = ABOVE_ANY_C;
  for (uint32_t mv = MV_MIN; mv <= MV_MAX; mv += MV_STEP) {
    float c = 0.0F;
    TEST_ASSERT_TRUE(thermistor_mv_to_celsius(&CONFIG, mv, &c));
    TEST_ASSERT_TRUE(c < prev);
    prev = c;
  }
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_midpoint_is_25c);
  RUN_TEST(test_known_voltage_known_temperature);
  RUN_TEST(test_below_range_is_fault);
  RUN_TEST(test_above_range_is_fault);
  RUN_TEST(test_range_edges_are_valid);
  RUN_TEST(test_hotter_means_lower_voltage);
  return UNITY_END();
}
