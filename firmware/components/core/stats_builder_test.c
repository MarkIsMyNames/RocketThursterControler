#include "stats_builder.h"

#include <stdint.h>

#include "unity.h"

enum {
  DS_PER_S = 10,
  JITTER_DS = 5,
  FRAME_DS = 40,
  WRAP_DS = 81920,
  LAST_FRAME_TIME = 2047,
  HALF_THRUST = 50,
  TEMP_C = 400,
  TEMP_Q = 100,
  FUEL_PCT = 80,
  SAMPLES = 4,
};

static stats_builder_t builder;
static frame_t out;

void setUp(void) {
  stats_builder_init(&builder);
  out = (frame_t){.type = FRAME_DIAG};
}
void tearDown(void) {}

static status_summary_t summary(uint8_t thrust) {
  return (status_summary_t){.thrust = thrust,
                            .max_temp_c = (float)TEMP_C,
                            .fuel_pct7 = FUEL_PCT,
                            .sensor_fault = false,
                            .no_profile = false,
                            .flight = false};
}

static bool add_at(uint32_t ds, uint8_t thrust, uint8_t flags, bool flight) {
  const status_summary_t s = summary(thrust);
  return stats_builder_add(&builder, ds, &s, flags, flight, &out);
}

/* 4 samples from start_ds; true if only the last completed the frame */
static bool add_frame(uint32_t start_ds) {
  bool early = false;
  for (uint32_t i = 0U; i + 1U < SAMPLES; i++) {
    if (add_at(start_ds + (i * DS_PER_S), HALF_THRUST, 0U, false)) {
      early = true;
    }
  }
  TEST_ASSERT_FALSE(early);
  return add_at(start_ds + ((SAMPLES - 1U) * DS_PER_S), HALF_THRUST, 0U, false);
}

static void test_frame_completes_on_fourth_sample(void) {
  TEST_ASSERT_TRUE(add_frame(0U));
  TEST_ASSERT_EQUAL(FRAME_STATS, out.type);
}

static void test_time_field_in_4s_steps(void) {
  TEST_ASSERT_TRUE(add_frame(FRAME_DS * 3U));
  TEST_ASSERT_EQUAL_UINT16(3U, out.body.stats.time_4s);
}

static void test_time_field_wraps_at_8192_s(void) {
  TEST_ASSERT_TRUE(add_frame(WRAP_DS - FRAME_DS));
  TEST_ASSERT_EQUAL_UINT16(LAST_FRAME_TIME, out.body.stats.time_4s);
  TEST_ASSERT_TRUE(add_frame(WRAP_DS));
  TEST_ASSERT_EQUAL_UINT16(0U, out.body.stats.time_4s);
}

static void test_samples_keep_their_own_flags(void) {
  for (uint32_t i = 0U; i < SAMPLES; i++) {
    (void)add_at(i * DS_PER_S, HALF_THRUST, (uint8_t)i, false);
  }
  for (uint32_t i = 0U; i < SAMPLES; i++) {
    TEST_ASSERT_EQUAL_UINT8(i, out.body.stats.s[i].flags);
  }
}

static void test_engine_off_shows_thrust_0(void) {
  for (uint32_t i = 0U; i < SAMPLES; i++) {
    (void)add_at(i * DS_PER_S, 0U, 0U, false);
  }
  TEST_ASSERT_EQUAL_UINT8(0U, out.body.stats.s[SAMPLES - 1U].thrust);
}

static void test_sample_fields_from_summary(void) {
  TEST_ASSERT_TRUE(add_frame(0U));
  TEST_ASSERT_EQUAL_UINT8(HALF_THRUST, out.body.stats.s[0].thrust);
  TEST_ASSERT_EQUAL_UINT8(TEMP_Q, out.body.stats.s[0].temp_q);
  TEST_ASSERT_EQUAL_UINT8(FUEL_PCT, out.body.stats.s[0].fuel);
}

static void check_flight_bit(bool flight) {
  for (uint32_t i = 0U; i < SAMPLES; i++) {
    (void)add_at(i * DS_PER_S, HALF_THRUST, 0U, flight);
  }
  TEST_ASSERT_EQUAL(flight, out.body.stats.flight);
}

static void test_flight_bit_set(void) { check_flight_bit(true); }
static void test_flight_bit_clear(void) { check_flight_bit(false); }

static void test_frame_completes_on_fourth_sample_whatever_the_clock(void) {
  TEST_ASSERT_FALSE(add_at(JITTER_DS, HALF_THRUST, 0U, false));
  TEST_ASSERT_FALSE(add_at(JITTER_DS, HALF_THRUST, 0U, false));
  TEST_ASSERT_FALSE(add_at(FRAME_DS - 1U, HALF_THRUST, 0U, false));
  TEST_ASSERT_TRUE(add_at(FRAME_DS + JITTER_DS, HALF_THRUST, 0U, false));
}

static void test_frame_time_from_first_sample(void) {
  TEST_ASSERT_TRUE(add_frame(FRAME_DS + (2U * DS_PER_S)));
  TEST_ASSERT_EQUAL_UINT16(1U, out.body.stats.time_4s);
}

static void test_next_frame_takes_its_own_first_sample_time(void) {
  TEST_ASSERT_TRUE(add_frame(FRAME_DS - DS_PER_S));
  TEST_ASSERT_EQUAL_UINT16(0U, out.body.stats.time_4s);
  TEST_ASSERT_TRUE(add_frame((2U * FRAME_DS) - DS_PER_S));
  TEST_ASSERT_EQUAL_UINT16(1U, out.body.stats.time_4s);
}

static void check_flags(bool low_fuel, bool no_profile, bool sensor_fault, uint8_t want) {
  status_summary_t s = summary(0U);
  s.no_profile = no_profile;
  s.sensor_fault = sensor_fault;
  TEST_ASSERT_EQUAL_UINT8(want, stats_flags(low_fuel, &s));
}

static void test_flags_none(void) { check_flags(false, false, false, 0U); }
static void test_flag_low_fuel(void) { check_flags(true, false, false, STATS_FLAG_LOW_FUEL); }
static void test_flag_no_profile(void) { check_flags(false, true, false, STATS_FLAG_NO_PROFILE); }
static void test_flag_sensor_fault(void) { check_flags(false, false, true, STATS_FLAG_SENSOR_FAULT); }

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_frame_completes_on_fourth_sample);
  RUN_TEST(test_time_field_in_4s_steps);
  RUN_TEST(test_time_field_wraps_at_8192_s);
  RUN_TEST(test_samples_keep_their_own_flags);
  RUN_TEST(test_engine_off_shows_thrust_0);
  RUN_TEST(test_sample_fields_from_summary);
  RUN_TEST(test_flight_bit_set);
  RUN_TEST(test_flight_bit_clear);
  RUN_TEST(test_frame_completes_on_fourth_sample_whatever_the_clock);
  RUN_TEST(test_frame_time_from_first_sample);
  RUN_TEST(test_next_frame_takes_its_own_first_sample_time);
  RUN_TEST(test_flags_none);
  RUN_TEST(test_flag_low_fuel);
  RUN_TEST(test_flag_no_profile);
  RUN_TEST(test_flag_sensor_fault);
  return UNITY_END();
}
