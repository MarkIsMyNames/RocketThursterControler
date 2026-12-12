#include "thrust.h"

#include <math.h>
#include <stddef.h>

#include "safe_assert.h"

enum { MS_PER_S = 1000 };

_Static_assert(ROCKET_TEMPERATURE_DERATE_START_C < ROCKET_TEMPERATURE_DERATE_ZERO_C,
               "derate must start below where it reaches 0 %");

uint8_t thrust_max_from_temp(float celsius) {
  CHECK(isnan(celsius) == 0);
  uint8_t max = THRUST_PCT_MAX;
  if (celsius >= (float)ROCKET_TEMPERATURE_DERATE_ZERO_C) {
    max = 0U;
  } else if (celsius > (float)ROCKET_TEMPERATURE_DERATE_START_C) {
    const float span = (float)ROCKET_TEMPERATURE_DERATE_ZERO_C - (float)ROCKET_TEMPERATURE_DERATE_START_C;
    max = (uint8_t)(((float)THRUST_PCT_MAX * ((float)ROCKET_TEMPERATURE_DERATE_ZERO_C - celsius)) / span);
  } else {
    max = THRUST_PCT_MAX;
  }
  CHECK(max <= THRUST_PCT_MAX);
  return max;
}

uint8_t thrust_target(uint8_t profile_target, float celsius) {
  CHECK((profile_target <= THRUST_PCT_MAX) && (isnan(celsius) == 0));
  const uint8_t max = thrust_max_from_temp(celsius);
  CHECK(max <= THRUST_PCT_MAX);
  return (profile_target < max) ? profile_target : max;
}

void slew_init(slew_t* s, uint8_t actual) {
  CHECK(s != NULL);
  CHECK(actual <= THRUST_PCT_MAX);
  s->actual = actual;
  s->carry = 0U;
}

static uint32_t slew_advance(slew_t* s, uint32_t rate_pct_per_s, uint32_t gap, uint32_t dt_ms) {
  CHECK((s != NULL) && (gap > 0U));
  CHECK((rate_pct_per_s > 0U) && (s->carry < (uint32_t)MS_PER_S));
  CHECK(dt_ms <= ((UINT32_MAX - s->carry) / rate_pct_per_s));
  s->carry += rate_pct_per_s * dt_ms;
  uint32_t step = s->carry / MS_PER_S;
  s->carry %= MS_PER_S;
  if (step >= gap) {
    step = gap;
    s->carry = 0U;
  }
  return step;
}

uint8_t thrust_slew(slew_t* s, uint8_t wanted, uint32_t dt_ms) {
  CHECK(s != NULL);
  CHECK(wanted <= THRUST_PCT_MAX);
  /* slew_advance checks the step against its rate */
  (void)dt_ms;
  if (s->actual == wanted) {
    s->carry = 0U;
  } else if (wanted > s->actual) {
    s->actual =
        (uint8_t)(s->actual + slew_advance(s, ROCKET_THRUST_SLEW_UP_PCT_PER_S, (uint32_t)(wanted - s->actual), dt_ms));
  } else {
    s->actual = (uint8_t)(s->actual -
                          slew_advance(s, ROCKET_THRUST_SLEW_DOWN_PCT_PER_S, (uint32_t)(s->actual - wanted), dt_ms));
  }
  return s->actual;
}
