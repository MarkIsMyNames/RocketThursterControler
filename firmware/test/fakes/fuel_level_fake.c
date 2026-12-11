#include <stdbool.h>
#include <stdint.h>

#include "fakes.h"
#include "fuel_level.h"
#include "safe_assert.h"

static bool level_low;
static uint32_t read_count;

void fake_fuel_level_reset(void) {
  level_low = false;
  read_count = 0U;
  CHECK(!level_low);
  CHECK(read_count == 0U);
}

void fake_fuel_level_set_low(bool low) {
  CHECK(read_count < UINT32_MAX);
  level_low = low;
  CHECK(level_low == low);
}

bool fuel_level_init(void) {
  read_count = 0U;
  CHECK(read_count == 0U);
  CHECK(!level_low);
  return true;
}

bool fuel_level_is_low(void) {
  CHECK(read_count < UINT32_MAX);
  read_count++;
  CHECK(read_count > 0U);
  return level_low;
}
