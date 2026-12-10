#include "control_logic.h"

#include <stdint.h>

#include "fakes.h"
#include "mission_clock.h"
#include "profile.h"
#include "unity.h"
#include "valve.h"

enum {
  CYCLES_PER_S = 100,
  HALF_THRUST = 50,
  SLEW_UP_PER_S = 25,
  SAVED_ID = 100,
  NEWER_ID = 101,
  OLDER_ID = 99,
  HOT_C = 300,
  WARM_C = 200,
  POINTS = 3,
  FULL_FUEL_PCT = 100,
};

static control_t control;
static profile_t live;
static status_summary_t summary;

static void boot_with_ids(bool flight, const command_ids_t* ids) {
  fakes_reset();
  mission_clock_boot(0U, 0U);
  profile_init_empty(&live);
  const store_data_t saved = {.flight = flight};
  control_init(&control, &live, &saved, ids);
}

static void boot(bool flight) {
  const command_ids_t ids = {
      .last_profile_id = SAVED_ID, .has_profile_id = true, .last_reset_id = 0U, .has_reset_id = true};
  boot_with_ids(flight, &ids);
}

void setUp(void) { boot(false); }
void tearDown(void) {}

/* true if a summary came on the last of n cycles only */
static bool run(uint32_t n) {
  bool early = false;
  for (uint32_t i = 0U; i + 1U < n; i++) {
    if (control_step(&control, true, &summary)) {
      early = true;
    }
  }
  TEST_ASSERT_FALSE(early);
  return control_step(&control, true, &summary);
}

static profile_result_t send_profile(uint16_t id, uint8_t count) {
  frame_t f = {.type = FRAME_SET_PROFILE};
  f.body.set_profile.id = id;
  f.body.set_profile.count = count;
  for (uint8_t i = 0U; i < count; i++) {
    f.body.set_profile.time[i] = i;
    f.body.set_profile.thrust[i] = HALF_THRUST;
  }
  profile_result_t r = {.id = 0U, .accepted = false, .points = 0U};
  TEST_ASSERT_TRUE(control_on_command(&control, &f, &r));
  return r;
}

static void send_reset(void) {
  const frame_t f = {.type = FRAME_RESET, .body.reset.id = 1U};
  profile_result_t r;
  TEST_ASSERT_FALSE(control_on_command(&control, &f, &r));
}

static void test_boot_is_pad_mode_until_liftoff(void) {
  TEST_ASSERT_TRUE(run(CYCLES_PER_S));
  TEST_ASSERT_FALSE(summary.flight);
  control_liftoff(&control);
  TEST_ASSERT_TRUE(run(CYCLES_PER_S));
  TEST_ASSERT_TRUE(summary.flight);
}

static void test_saved_flight_boots_in_flight(void) {
  boot(true);
  TEST_ASSERT_TRUE(run(CYCLES_PER_S));
  TEST_ASSERT_TRUE(summary.flight);
}

static void test_profile_target_slews_valve(void) {
  (void)send_profile(NEWER_ID, 1U);
  send_reset();
  TEST_ASSERT_TRUE(run(CYCLES_PER_S));
  TEST_ASSERT_EQUAL_UINT8(SLEW_UP_PER_S, fake_valve_last());
  TEST_ASSERT_EQUAL_UINT8(SLEW_UP_PER_S, summary.thrust);
}

static void test_no_reset_keeps_valve_closed(void) {
  (void)send_profile(NEWER_ID, 1U);
  TEST_ASSERT_TRUE(run(CYCLES_PER_S));
  TEST_ASSERT_EQUAL_UINT8(0U, fake_valve_last());
}

static void test_locked_valve_never_opens(void) {
  (void)send_profile(NEWER_ID, 1U);
  valve_lock();
  send_reset();
  TEST_ASSERT_TRUE(run(CYCLES_PER_S));
  valve_unlock();
  TEST_ASSERT_TRUE(run(CYCLES_PER_S));
  TEST_ASSERT_EQUAL_UINT8(0U, fake_valve_last());
  TEST_ASSERT_EQUAL_UINT8(0U, summary.thrust);
}

static void test_max_temp_over_the_second_reported_once(void) {
  fake_temp_set(HOT_C, true);
  TEST_ASSERT_FALSE(control_step(&control, true, &summary));
  fake_temp_set(WARM_C, true);
  TEST_ASSERT_TRUE(run(CYCLES_PER_S - 1U));
  TEST_ASSERT_EQUAL_FLOAT((float)HOT_C, summary.max_temp_c);
  TEST_ASSERT_TRUE(run(CYCLES_PER_S));
  TEST_ASSERT_EQUAL_FLOAT((float)WARM_C, summary.max_temp_c);
}

static void test_sensor_fault_in_summary(void) {
  fake_temp_set(WARM_C, false);
  TEST_ASSERT_TRUE(run(CYCLES_PER_S));
  TEST_ASSERT_TRUE(summary.sensor_fault);
}

static void test_no_profile_flag_until_profile(void) {
  TEST_ASSERT_TRUE(run(CYCLES_PER_S));
  TEST_ASSERT_TRUE(summary.no_profile);
  (void)send_profile(NEWER_ID, 1U);
  TEST_ASSERT_TRUE(run(CYCLES_PER_S));
  TEST_ASSERT_FALSE(summary.no_profile);
}

static void test_new_profile_accepted_with_points(void) {
  const profile_result_t r = send_profile(NEWER_ID, POINTS);
  TEST_ASSERT_TRUE(r.accepted);
  TEST_ASSERT_EQUAL_UINT16(NEWER_ID, r.id);
  TEST_ASSERT_EQUAL_UINT8(POINTS, r.points);
}

static void test_profile_older_than_newest_rejected(void) {
  (void)send_profile(NEWER_ID + 1U, 1U);
  TEST_ASSERT_FALSE(send_profile(NEWER_ID, 1U).accepted);
}

static void test_older_profile_rejected(void) {
  const profile_result_t r = send_profile(OLDER_ID, POINTS);
  TEST_ASSERT_FALSE(r.accepted);
  TEST_ASSERT_EQUAL_UINT8(0U, live.count);
}

static void test_repeated_profile_same_result_without_acting(void) {
  (void)send_profile(NEWER_ID, POINTS);
  const profile_result_t r = send_profile(NEWER_ID, 1U);
  TEST_ASSERT_TRUE(r.accepted);
  TEST_ASSERT_EQUAL_UINT8(POINTS, r.points);
  TEST_ASSERT_EQUAL_UINT8(POINTS, live.count);
}

static void test_repeat_of_saved_id_reports_accepted(void) {
  const profile_result_t r = send_profile(SAVED_ID, POINTS);
  TEST_ASSERT_TRUE(r.accepted);
  TEST_ASSERT_EQUAL_UINT8(0U, live.count);
}

static void test_no_last_id_accepts_any_profile(void) {
  const command_ids_t ids = {
      .last_profile_id = 0U, .has_profile_id = false, .last_reset_id = 0U, .has_reset_id = false};
  boot_with_ids(false, &ids);
  const profile_result_t r = send_profile(OLDER_ID, POINTS);
  TEST_ASSERT_TRUE(r.accepted);
  TEST_ASSERT_EQUAL_UINT8(POINTS, live.count);
}

static void test_abort_stops_engine_and_clears_profile(void) {
  (void)send_profile(NEWER_ID, 1U);
  send_reset();
  TEST_ASSERT_TRUE(run(CYCLES_PER_S));
  const profile_result_t r = send_profile(NEWER_ID + 1U, 0U);
  TEST_ASSERT_TRUE(r.accepted);
  TEST_ASSERT_FALSE(control_step(&control, true, &summary));
  TEST_ASSERT_EQUAL_UINT8(0U, fake_valve_last());
  TEST_ASSERT_EQUAL_UINT8(0U, live.count);
}

static void test_overtemp_line_keeps_valve_closed(void) {
  (void)send_profile(NEWER_ID, 1U);
  send_reset();
  TEST_ASSERT_FALSE(control_step(&control, false, &summary));
  TEST_ASSERT_EQUAL_UINT8(0U, fake_valve_last());
}

static void test_fuel_falls_while_valve_open(void) {
  TEST_ASSERT_TRUE(run(CYCLES_PER_S));
  TEST_ASSERT_EQUAL_UINT8(FULL_FUEL_PCT, summary.fuel_pct7);
  (void)send_profile(NEWER_ID, 1U);
  send_reset();
  TEST_ASSERT_TRUE(run(CYCLES_PER_S));
  TEST_ASSERT_LESS_THAN_UINT8(FULL_FUEL_PCT, summary.fuel_pct7);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_boot_is_pad_mode_until_liftoff);
  RUN_TEST(test_saved_flight_boots_in_flight);
  RUN_TEST(test_profile_target_slews_valve);
  RUN_TEST(test_no_reset_keeps_valve_closed);
  RUN_TEST(test_locked_valve_never_opens);
  RUN_TEST(test_max_temp_over_the_second_reported_once);
  RUN_TEST(test_sensor_fault_in_summary);
  RUN_TEST(test_no_profile_flag_until_profile);
  RUN_TEST(test_new_profile_accepted_with_points);
  RUN_TEST(test_older_profile_rejected);
  RUN_TEST(test_profile_older_than_newest_rejected);
  RUN_TEST(test_repeated_profile_same_result_without_acting);
  RUN_TEST(test_repeat_of_saved_id_reports_accepted);
  RUN_TEST(test_no_last_id_accepts_any_profile);
  RUN_TEST(test_abort_stops_engine_and_clears_profile);
  RUN_TEST(test_overtemp_line_keeps_valve_closed);
  RUN_TEST(test_fuel_falls_while_valve_open);
  return UNITY_END();
}
