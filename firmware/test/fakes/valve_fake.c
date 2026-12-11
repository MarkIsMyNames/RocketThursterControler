#include <signal.h>
#include <stdbool.h>
#include <stdint.h>

#include "fakes.h"
#include "safe_assert.h"
#include "valve.h"

enum { VALVE_CLOSED = 0, VALVE_MAX_PCT = 100 };

static uint8_t position_pct;
static bool locked;
volatile sig_atomic_t fake_valve_fail_safe_calls;

void fake_valve_reset(void) {
  position_pct = VALVE_CLOSED;
  locked = false;
  fake_valve_fail_safe_calls = 0;
  CHECK(position_pct == VALVE_CLOSED);
  CHECK(!locked);
}

uint32_t fake_valve_fail_safe_count(void) { return (uint32_t)fake_valve_fail_safe_calls; }

/* records the call only; no CHECK, since it runs inside check_failed */
void valve_fail_safe(void) { fake_valve_fail_safe_calls = fake_valve_fail_safe_calls + 1; }

uint8_t fake_valve_last(void) {
  CHECK(position_pct <= VALVE_MAX_PCT);
  CHECK(!locked || position_pct == VALVE_CLOSED);
  return position_pct;
}

bool valve_init(void) {
  fake_valve_reset();
  CHECK(position_pct == VALVE_CLOSED);
  CHECK(!locked);
  return true;
}

void valve_set(uint8_t pct) {
  CHECK(pct <= VALVE_MAX_PCT);
  if (!locked) {
    position_pct = pct;
  }
  CHECK(!locked || position_pct == VALVE_CLOSED);
}

void valve_lock(void) {
  locked = true;
  position_pct = VALVE_CLOSED;
  CHECK(locked);
  CHECK(position_pct == VALVE_CLOSED);
}

void valve_unlock(void) {
  locked = false;
  CHECK(!locked);
  CHECK(position_pct <= VALVE_MAX_PCT);
}

bool valve_is_locked(void) {
  CHECK(position_pct <= VALVE_MAX_PCT);
  CHECK(!locked || position_pct == VALVE_CLOSED);
  return locked;
}
