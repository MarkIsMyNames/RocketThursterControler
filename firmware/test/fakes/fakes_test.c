#include "fakes.h"

#include <stdint.h>
#include <string.h>

#include "fuel_level.h"
#include "link.h"
#include "store.h"
#include "temp_source.h"
#include "timing.h"
#include "unity.h"
#include "valve.h"

enum {
  HALF_OPEN_PCT = 40,
  MOSTLY_OPEN_PCT = 80,
  OTHER_PCT = 60,
  QUARTER_PCT = 25,
  RX_CAP = 8,
  HOT_C = 612,
};

void setUp(void) { fakes_reset(); }
void tearDown(void) {}

static void test_valve_set_moves(void) {
  TEST_ASSERT_TRUE(valve_init());
  valve_set(HALF_OPEN_PCT);
  TEST_ASSERT_EQUAL_UINT8(HALF_OPEN_PCT, fake_valve_last());
}

static void test_valve_lock_closes_and_ignores_set(void) {
  valve_set(MOSTLY_OPEN_PCT);
  valve_lock();
  TEST_ASSERT_TRUE(valve_is_locked());
  TEST_ASSERT_EQUAL_UINT8(0U, fake_valve_last());
  valve_set(OTHER_PCT);
  TEST_ASSERT_EQUAL_UINT8(0U, fake_valve_last());
}

static void test_valve_unlock_allows_set(void) {
  valve_lock();
  valve_unlock();
  TEST_ASSERT_FALSE(valve_is_locked());
  valve_set(QUARTER_PCT);
  TEST_ASSERT_EQUAL_UINT8(QUARTER_PCT, fake_valve_last());
}

static void test_store_set_flight_loads_flight(void) {
  store_data_t out = {.flight = false};
  TEST_ASSERT_TRUE(store_init());
  TEST_ASSERT_TRUE(store_set_flight());
  TEST_ASSERT_TRUE(store_load(&out));
  TEST_ASSERT_TRUE(out.flight);
}

static void test_store_empty_loads_nothing(void) {
  store_data_t out = {.flight = false};
  TEST_ASSERT_FALSE(store_load(&out));
}

static void test_link_recv_returns_injected(void) {
  const uint8_t in[] = {1U, 2U, 3U};
  uint8_t out[RX_CAP] = {0};
  fake_link_inject(in, sizeof in);
  TEST_ASSERT_EQUAL_size_t(sizeof in, link_recv(out, sizeof out, 0U));
  TEST_ASSERT_EQUAL_UINT8_ARRAY(in, out, sizeof in);
  TEST_ASSERT_EQUAL_size_t(0U, link_recv(out, sizeof out, 0U));
}

static void test_link_send_records_when_up(void) {
  const uint8_t in[] = {9U, 8U};
  uint8_t out[RX_CAP] = {0};
  TEST_ASSERT_TRUE(link_send(in, sizeof in));
  TEST_ASSERT_EQUAL_size_t(sizeof in, fake_link_last_sent(out, sizeof out));
  TEST_ASSERT_EQUAL_UINT8_ARRAY(in, out, sizeof in);
}

static void test_link_init_succeeds(void) { TEST_ASSERT_TRUE(link_init()); }

static void test_link_send_fails_when_down(void) {
  const uint8_t in[] = {9U};
  fake_link_set_up(false);
  TEST_ASSERT_FALSE(link_send(in, sizeof in));
}

static void test_temp_returns_set_value(void) {
  int16_t c = 0;
  TEST_ASSERT_TRUE(temp_init());
  fake_temp_set(HOT_C, true);
  TEST_ASSERT_TRUE(temp_read(&c));
  TEST_ASSERT_EQUAL_INT16(HOT_C, c);
}

static void test_temp_reports_fault(void) {
  int16_t c = 0;
  fake_temp_set(0, false);
  TEST_ASSERT_FALSE(temp_read(&c));
}

static void test_fuel_level_follows_set(void) {
  TEST_ASSERT_TRUE(fuel_level_init());
  TEST_ASSERT_FALSE(fuel_level_is_low());
  fake_fuel_level_set_low(true);
  TEST_ASSERT_TRUE(fuel_level_is_low());
}

static void test_timing_report_counted(void) {
  timing_report();
  timing_report();
  TEST_ASSERT_EQUAL_UINT32(2U, fake_timing_report_count());
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_valve_set_moves);
  RUN_TEST(test_valve_lock_closes_and_ignores_set);
  RUN_TEST(test_valve_unlock_allows_set);
  RUN_TEST(test_store_set_flight_loads_flight);
  RUN_TEST(test_store_empty_loads_nothing);
  RUN_TEST(test_link_recv_returns_injected);
  RUN_TEST(test_link_send_records_when_up);
  RUN_TEST(test_link_init_succeeds);
  RUN_TEST(test_link_send_fails_when_down);
  RUN_TEST(test_temp_returns_set_value);
  RUN_TEST(test_temp_reports_fault);
  RUN_TEST(test_fuel_level_follows_set);
  RUN_TEST(test_timing_report_counted);
  return UNITY_END();
}
