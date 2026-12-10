#include "engine.h"

#include <stdbool.h>
#include <stdint.h>

#include "unity.h"

enum {
  STEP_MS = 10,
  ONE_SECOND_STEPS = 100,
  FULL = 100,
  RAMP_STEPS = 400,
  HALF_RAMP_STEPS = 200,
  HALF = 50,
  LOCK_STEPS = 50
};

static const float COOL_C = 20.0F;
static const float JUST_BELOW_DERATE_C = 599.0F;
static const float DERATE_START_C = 600.0F;
static const float HOT_START_C = 500.0F;
static const float WARM_START_C = 380.0F;  /* ramp ends at 440, below the 450 C floor */
static const float RISE_PER_STEP_C = 0.6F; /* 60 C over 100 steps */
static const float NOISE_C = 5.0F;

void setUp(void) {}
void tearDown(void) {}

static engine_in_t calm_input(float celsius) {
  const engine_in_t in = {.celsius = celsius,
                          .sensor_fault = false,
                          .valve_locked = false,
                          .overtemp_line_clear = true,
                          .profile_target = FULL,
                          .has_profile_point = true,
                          .abort_cmd = false,
                          .reset_cmd = false,
                          .dt_ms = STEP_MS};
  return in;
}

static engine_out_t step_reset(engine_t* e, float celsius) {
  engine_in_t in = calm_input(celsius);
  in.reset_cmd = true;
  return engine_step(e, &in);
}

static engine_out_t run_calm(engine_t* e, float celsius, int steps) {
  const engine_in_t in = calm_input(celsius);
  engine_out_t out = engine_step(e, &in);
  for (int i = 1; i < steps; i++) {
    out = engine_step(e, &in);
  }
  return out;
}

static void started_engine(engine_t* e, float celsius) {
  engine_init(e);
  (void)step_reset(e, celsius);
}

static engine_out_t run_ramp(engine_t* e, float start_c) {
  engine_in_t in = calm_input(start_c);
  engine_out_t out = engine_step(e, &in);
  for (int i = 0; i < ONE_SECOND_STEPS; i++) {
    in.celsius += RISE_PER_STEP_C;
    out = engine_step(e, &in);
  }
  return out;
}

static void test_boots_off_at_zero(void) {
  engine_t e;
  engine_init(&e);
  const engine_out_t out = run_calm(&e, COOL_C, 1);
  TEST_ASSERT_EQUAL_INT(ENGINE_OFF, out.state);
  TEST_ASSERT_EQUAL_UINT8(0U, out.thrust_pct);
}

static void test_reset_below_600_accepted(void) {
  engine_t e;
  engine_init(&e);
  const engine_out_t out = step_reset(&e, JUST_BELOW_DERATE_C);
  TEST_ASSERT_TRUE(out.reset_accepted);
  TEST_ASSERT_EQUAL_INT(ENGINE_NOMINAL, out.state);
}

static void test_reset_at_600_rejected(void) {
  engine_t e;
  engine_init(&e);
  const engine_out_t out = step_reset(&e, DERATE_START_C);
  TEST_ASSERT_FALSE(out.reset_accepted);
  TEST_ASSERT_EQUAL_INT(ENGINE_OFF, out.state);
}

static void test_reset_with_line_tripped_rejected(void) {
  engine_t e;
  engine_init(&e);
  engine_in_t in = calm_input(COOL_C);
  in.reset_cmd = true;
  in.overtemp_line_clear = false;
  const engine_out_t out = engine_step(&e, &in);
  TEST_ASSERT_FALSE(out.reset_accepted);
  TEST_ASSERT_EQUAL_INT(ENGINE_OFF, out.state);
}

static void test_valve_locked_is_critical_shutdown(void) {
  engine_t e;
  started_engine(&e, COOL_C);
  engine_in_t in = calm_input(COOL_C);
  in.valve_locked = true;
  in.overtemp_line_clear = false;
  TEST_ASSERT_EQUAL_INT(ENGINE_CRITICAL_SHUTDOWN, engine_step(&e, &in).state);
}

static void test_unlocked_with_line_tripped_is_engine_off(void) {
  engine_t e;
  started_engine(&e, COOL_C);
  engine_in_t in = calm_input(COOL_C);
  in.overtemp_line_clear = false;
  TEST_ASSERT_EQUAL_INT(ENGINE_OFF, engine_step(&e, &in).state);
}

static void test_abort_then_reset_accepted(void) {
  engine_t e;
  started_engine(&e, COOL_C);
  engine_in_t in = calm_input(COOL_C);
  in.abort_cmd = true;
  const engine_out_t off = engine_step(&e, &in);
  TEST_ASSERT_EQUAL_INT(ENGINE_OFF, off.state);
  TEST_ASSERT_TRUE(step_reset(&e, COOL_C).reset_accepted);
}

static void test_sensor_fault_needs_reset_after_clearing(void) {
  engine_t e;
  started_engine(&e, COOL_C);
  engine_in_t in = calm_input(COOL_C);
  in.sensor_fault = true;
  TEST_ASSERT_EQUAL_INT(ENGINE_OFF, engine_step(&e, &in).state);
  in.reset_cmd = true;
  TEST_ASSERT_FALSE(engine_step(&e, &in).reset_accepted);
  TEST_ASSERT_EQUAL_INT(ENGINE_OFF, run_calm(&e, COOL_C, 1).state);
  TEST_ASSERT_TRUE(step_reset(&e, COOL_C).reset_accepted);
}

static void test_fast_rise_at_500_shuts_off(void) {
  engine_t e;
  started_engine(&e, HOT_START_C);
  (void)run_calm(&e, HOT_START_C, ONE_SECOND_STEPS);
  TEST_ASSERT_EQUAL_INT(ENGINE_OFF, run_ramp(&e, HOT_START_C).state);
}

static void test_fast_rise_below_450_stays_nominal(void) {
  engine_t e;
  started_engine(&e, WARM_START_C);
  (void)run_calm(&e, WARM_START_C, ONE_SECOND_STEPS);
  TEST_ASSERT_EQUAL_INT(ENGINE_NOMINAL, run_ramp(&e, WARM_START_C).state);
}

static void test_rise_exempt_first_second_after_reset(void) {
  engine_t e;
  started_engine(&e, HOT_START_C);
  engine_in_t in = calm_input(HOT_START_C);
  engine_out_t out = engine_step(&e, &in);
  for (int i = 0; i < ONE_SECOND_STEPS - 2; i++) {
    in.celsius += RISE_PER_STEP_C;
    out = engine_step(&e, &in);
  }
  TEST_ASSERT_EQUAL_INT(ENGINE_NOMINAL, out.state);
}

static void test_noisy_steps_do_not_trip(void) {
  engine_t e;
  started_engine(&e, HOT_START_C);
  engine_in_t in = calm_input(HOT_START_C);
  engine_out_t out = engine_step(&e, &in);
  for (int i = 0; i < 3 * ONE_SECOND_STEPS; i++) {
    in.celsius = HOT_START_C + (((i % 2) == 0) ? NOISE_C : -NOISE_C);
    out = engine_step(&e, &in);
  }
  TEST_ASSERT_EQUAL_INT(ENGINE_NOMINAL, out.state);
}

static void test_valve_lock_keeps_thrust_zero_until_reset(void) {
  engine_t e;
  started_engine(&e, COOL_C);
  (void)run_calm(&e, COOL_C, HALF_RAMP_STEPS);
  engine_in_t in = calm_input(COOL_C);
  in.valve_locked = true;
  for (int i = 0; i < LOCK_STEPS; i++) {
    (void)engine_step(&e, &in);
  }
  const engine_out_t unlocked = run_calm(&e, COOL_C, HALF_RAMP_STEPS);
  TEST_ASSERT_EQUAL_INT(ENGINE_OFF, unlocked.state);
  TEST_ASSERT_EQUAL_UINT8(0U, unlocked.thrust_pct);
}

static void test_reset_rejected_while_valve_locked(void) {
  engine_t e;
  engine_init(&e);
  engine_in_t in = calm_input(COOL_C);
  in.valve_locked = true;
  in.reset_cmd = true;
  TEST_ASSERT_FALSE(engine_step(&e, &in).reset_accepted);
}

static void test_thrust_ramps_25_pct_per_s_after_reset(void) {
  engine_t e;
  started_engine(&e, COOL_C);
  TEST_ASSERT_EQUAL_UINT8(HALF, run_calm(&e, COOL_C, HALF_RAMP_STEPS).thrust_pct);
  TEST_ASSERT_EQUAL_UINT8(FULL, run_calm(&e, COOL_C, HALF_RAMP_STEPS).thrust_pct);
}

static void test_no_profile_point_targets_zero(void) {
  engine_t e;
  started_engine(&e, COOL_C);
  (void)run_calm(&e, COOL_C, RAMP_STEPS);
  engine_in_t in = calm_input(COOL_C);
  in.has_profile_point = false;
  engine_out_t out = engine_step(&e, &in);
  for (int i = 0; i < RAMP_STEPS; i++) {
    out = engine_step(&e, &in);
  }
  TEST_ASSERT_EQUAL_INT(ENGINE_NOMINAL, out.state);
  TEST_ASSERT_EQUAL_UINT8(0U, out.thrust_pct);
}

static void test_engine_off_closes_valve_at_once(void) {
  engine_t e;
  started_engine(&e, COOL_C);
  (void)run_calm(&e, COOL_C, RAMP_STEPS);
  engine_in_t in = calm_input(COOL_C);
  in.abort_cmd = true;
  const engine_out_t out = engine_step(&e, &in);
  TEST_ASSERT_EQUAL_INT(ENGINE_OFF, out.state);
  TEST_ASSERT_EQUAL_UINT8(0U, out.thrust_pct);
}

static void test_restart_after_off_starts_at_zero(void) {
  engine_t e;
  started_engine(&e, COOL_C);
  (void)run_calm(&e, COOL_C, RAMP_STEPS);
  engine_in_t in = calm_input(COOL_C);
  in.abort_cmd = true;
  (void)engine_step(&e, &in);
  TEST_ASSERT_EQUAL_UINT8(0U, step_reset(&e, COOL_C).thrust_pct);
}

static void test_reset_while_nominal_not_accepted(void) {
  engine_t e;
  started_engine(&e, COOL_C);
  TEST_ASSERT_FALSE(step_reset(&e, COOL_C).reset_accepted);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_boots_off_at_zero);
  RUN_TEST(test_reset_below_600_accepted);
  RUN_TEST(test_reset_at_600_rejected);
  RUN_TEST(test_reset_with_line_tripped_rejected);
  RUN_TEST(test_valve_locked_is_critical_shutdown);
  RUN_TEST(test_unlocked_with_line_tripped_is_engine_off);
  RUN_TEST(test_abort_then_reset_accepted);
  RUN_TEST(test_sensor_fault_needs_reset_after_clearing);
  RUN_TEST(test_fast_rise_at_500_shuts_off);
  RUN_TEST(test_fast_rise_below_450_stays_nominal);
  RUN_TEST(test_rise_exempt_first_second_after_reset);
  RUN_TEST(test_noisy_steps_do_not_trip);
  RUN_TEST(test_valve_lock_keeps_thrust_zero_until_reset);
  RUN_TEST(test_reset_rejected_while_valve_locked);
  RUN_TEST(test_thrust_ramps_25_pct_per_s_after_reset);
  RUN_TEST(test_no_profile_point_targets_zero);
  RUN_TEST(test_engine_off_closes_valve_at_once);
  RUN_TEST(test_restart_after_off_starts_at_zero);
  RUN_TEST(test_reset_while_nominal_not_accepted);
  return UNITY_END();
}
