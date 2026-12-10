#include "fuel.h"

#include <stdint.h>

#include "unity.h"

enum {
  STEP_MS = 10,
  FULL_BURN_STEPS = 10000,
  VALVE_OPEN = 100,
  VALVE_HALF = 50,
  ONE_SECOND_MS = 1000,
  HUGE_DT_MS = 1000000,
  HALF_PCT = 50,
  CELSIUS_600_Q8 = 150
};

static const float TANK_G = 5000.0F;
static const float FLOW_G_PER_S = 50.0F;
static const float HALF_VALVE_LEFT_G = 4975.0F;
static const float TOLERANCE_G = 0.01F;
static const float TWO = 2.0F;
static const float BELOW_ZERO_C = -5.0F;
static const float JUST_BELOW_STEP_C = 3.9F;
static const float ONE_STEP_C = 4.0F;
static const float C_600 = 600.0F;
static const float C_1020 = 1020.0F;
static const float C_1021 = 1021.0F;
static const float C_5000 = 5000.0F;

void setUp(void) {}
void tearDown(void) {}

static void test_full_valve_100s_empties_tank(void) {
  fuel_t f;
  fuel_init(&f, TANK_G);
  for (int i = 0; i < FULL_BURN_STEPS; i++) {
    fuel_step(&f, VALVE_OPEN, FLOW_G_PER_S, STEP_MS);
  }
  TEST_ASSERT_FLOAT_WITHIN(1.0F, 0.0F, f.left_g);
  TEST_ASSERT_EQUAL_UINT8(0U, fuel_to_pct7(&f, TANK_G));
}

static void test_never_negative(void) {
  fuel_t f;
  fuel_init(&f, TANK_G);
  fuel_step(&f, VALVE_OPEN, FLOW_G_PER_S, HUGE_DT_MS);
  TEST_ASSERT_EQUAL_FLOAT(0.0F, f.left_g);
}

static void test_closed_valve_uses_nothing(void) {
  fuel_t f;
  fuel_init(&f, TANK_G);
  fuel_step(&f, 0U, FLOW_G_PER_S, ONE_SECOND_MS);
  TEST_ASSERT_EQUAL_FLOAT(TANK_G, f.left_g);
}

static void test_half_valve_half_flow(void) {
  fuel_t f;
  fuel_init(&f, TANK_G);
  fuel_step(&f, VALVE_HALF, FLOW_G_PER_S, ONE_SECOND_MS);
  TEST_ASSERT_FLOAT_WITHIN(TOLERANCE_G, HALF_VALVE_LEFT_G, f.left_g);
}

static void test_pct7_full_and_half(void) {
  fuel_t f;
  fuel_init(&f, TANK_G);
  TEST_ASSERT_EQUAL_UINT8(VALVE_OPEN, fuel_to_pct7(&f, TANK_G));
  f.left_g = TANK_G / TWO;
  TEST_ASSERT_EQUAL_UINT8(HALF_PCT, fuel_to_pct7(&f, TANK_G));
}

static void test_q8_steps_and_clamp(void) {
  TEST_ASSERT_EQUAL_UINT8(0U, temp_to_q8(BELOW_ZERO_C));
  TEST_ASSERT_EQUAL_UINT8(0U, temp_to_q8(JUST_BELOW_STEP_C));
  TEST_ASSERT_EQUAL_UINT8(1U, temp_to_q8(ONE_STEP_C));
  TEST_ASSERT_EQUAL_UINT8(CELSIUS_600_Q8, temp_to_q8(C_600));
  TEST_ASSERT_EQUAL_UINT8(TEMP_Q8_MAX, temp_to_q8(C_1020));
  TEST_ASSERT_EQUAL_UINT8(TEMP_Q8_MAX, temp_to_q8(C_1021));
  TEST_ASSERT_EQUAL_UINT8(TEMP_Q8_MAX, temp_to_q8(C_5000));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_full_valve_100s_empties_tank);
  RUN_TEST(test_never_negative);
  RUN_TEST(test_closed_valve_uses_nothing);
  RUN_TEST(test_half_valve_half_flow);
  RUN_TEST(test_pct7_full_and_half);
  RUN_TEST(test_q8_steps_and_clamp);
  return UNITY_END();
}
