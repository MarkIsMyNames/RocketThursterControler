#include "fakes.h"

#include "safe_assert.h"

void fakes_reset(void) {
  fake_link_reset();
  fake_temp_reset();
  fake_valve_reset();
  fake_fuel_level_reset();
  fake_store_reset();
  fake_timing_reset();
  fake_esp_timer_set_us(0);
  CHECK(fake_valve_last() == 0U);
  CHECK(fake_timing_report_count() == 0U);
}
