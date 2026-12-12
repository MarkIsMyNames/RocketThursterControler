#include "engine.h"

#include <stddef.h>
#include <string.h>

#include "safe_assert.h"

enum { MS_PER_S = 1000 };

_Static_assert((ENGINE_RISE_WINDOW * ROCKET_TIMING_CONTROL_PERIOD_MS) == MS_PER_S, "rise window must span 1 s");

static void window_clear(engine_t* e) {
  CHECK(e != NULL);
  CHECK(e->head < (uint32_t)ENGINE_RISE_WINDOW);
  e->head = 0U;
  e->count = 0U;
}

/* true when the last 1 s rose at or above the shutdown rate; first 1 s after clear is exempt */
static bool window_push_rising(engine_t* e, float celsius, uint32_t dt_ms) {
  CHECK(e != NULL);
  CHECK((e->head < (uint32_t)ENGINE_RISE_WINDOW) && (dt_ms > 0U));
  CHECK(dt_ms <= (UINT32_MAX / (uint32_t)ENGINE_RISE_WINDOW));
  bool rising = false;
  if (e->count == (uint32_t)ENGINE_RISE_WINDOW) {
    const float elapsed_s = (float)(ENGINE_RISE_WINDOW * dt_ms) / (float)MS_PER_S;
    const float rate = (celsius - e->window[e->head]) / elapsed_s;
    if (celsius >= (float)ROCKET_TEMPERATURE_RISE_MIN_C) {
      rising = rate >= (float)ROCKET_TEMPERATURE_RISE_SHUTDOWN_C_PER_S;
    }
  } else {
    e->count++;
  }
  e->window[e->head] = celsius;
  e->head = (e->head + 1U) % (uint32_t)ENGINE_RISE_WINDOW;
  return rising;
}

void engine_init(engine_t* e) {
  CHECK(e != NULL);
  (void)memset(e, 0, sizeof(*e));
  e->off = true;
  slew_init(&e->slew, 0U);
  window_clear(e);
  CHECK(e->slew.actual == 0U);
}

static bool reset_allowed(const engine_t* e, const engine_in_t* in, bool rising) {
  CHECK(e != NULL);
  CHECK(in != NULL);
  bool allowed = false;
  if (e->off && in->reset_cmd && !in->sensor_fault && !in->valve_locked && in->overtemp_line_clear && !rising &&
      (in->celsius < (float)ROCKET_TEMPERATURE_DERATE_START_C)) {
    allowed = true;
  }
  return allowed;
}

/* CRITICAL_SHUTDOWN is safety's lock on the valve */
static engine_state_t state_of(const engine_t* e, const engine_in_t* in) {
  CHECK(e != NULL);
  CHECK(in != NULL);
  engine_state_t state = ENGINE_NOMINAL;
  if (in->valve_locked) {
    state = ENGINE_CRITICAL_SHUTDOWN;
  } else if (e->off) {
    state = ENGINE_OFF;
  } else {
    state = ENGINE_NOMINAL;
  }
  return state;
}

/* off: thrust 0 at once; on: slew toward the derated profile target */
static void engine_drive(engine_t* e, const engine_in_t* in) {
  CHECK(e != NULL);
  CHECK(in != NULL);
  if (e->off) {
    slew_init(&e->slew, 0U);
  } else {
    uint8_t profile = 0U;
    if (in->has_profile_point) {
      profile = in->profile_target;
    }
    (void)thrust_slew(&e->slew, thrust_target(profile, in->celsius), in->dt_ms);
  }
}

engine_out_t engine_step(engine_t* e, const engine_in_t* in) {
  CHECK(e != NULL);
  CHECK(in != NULL);
  bool rising = false;
  if (!in->sensor_fault) {
    rising = window_push_rising(e, in->celsius, in->dt_ms);
  }
  engine_out_t out = {.reset_accepted = reset_allowed(e, in, rising)};
  if (out.reset_accepted) {
    e->off = false;
    slew_init(&e->slew, 0U);
    window_clear(e);
  }
  if (rising || in->abort_cmd || in->sensor_fault || in->valve_locked || !in->overtemp_line_clear) {
    e->off = true;
  }
  engine_drive(e, in);
  out.state = state_of(e, in);
  out.thrust_pct = e->slew.actual;
  CHECK(!e->off || (out.thrust_pct == 0U));
  return out;
}
