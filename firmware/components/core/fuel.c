#include "fuel.h"

#include <math.h>
#include <stddef.h>

#include "safe_assert.h"
#include "thrust.h"

void fuel_init(fuel_t* f, float tank_g) {
  CHECK(f != NULL);
  CHECK(tank_g > 0.0F);
  f->left_g = tank_g;
}

void fuel_step(fuel_t* f, uint8_t valve_pct, float flow_g_per_s, uint32_t dt_ms) {
  static const float MS_PER_S_F = 1000.0F;
  CHECK((f != NULL) && (valve_pct <= THRUST_PCT_MAX));
  CHECK((isnan(flow_g_per_s) == 0) && (flow_g_per_s >= 0.0F));
  /* every step length is valid: a long one just empties the tank */
  (void)dt_ms;
  const float used = ((float)valve_pct / (float)THRUST_PCT_MAX) * flow_g_per_s * ((float)dt_ms / MS_PER_S_F);
  f->left_g = (used >= f->left_g) ? 0.0F : (f->left_g - used);
}

uint8_t fuel_to_pct7(const fuel_t* f, float tank_g) {
  CHECK(f != NULL);
  CHECK(tank_g > 0.0F);
  uint8_t pct = 0U;
  if (f->left_g >= tank_g) {
    pct = THRUST_PCT_MAX;
  } else if (f->left_g > 0.0F) {
    pct = (uint8_t)((f->left_g / tank_g) * (float)THRUST_PCT_MAX);
  } else {
    pct = 0U;
  }
  return pct;
}

_Static_assert(TEMP_Q8_STEP_C > 0, "temperature step must be positive");
_Static_assert(TEMP_Q8_MAX > 0, "temperature range must be positive");

uint8_t temp_to_q8(float celsius) {
  CHECK(isnan(celsius) == 0);
  const float steps = (celsius > 0.0F) ? (celsius / (float)TEMP_Q8_STEP_C) : 0.0F;
  const uint8_t q8 = (steps >= (float)TEMP_Q8_MAX) ? (uint8_t)TEMP_Q8_MAX : (uint8_t)steps;
  CHECK((float)q8 <= steps);
  return q8;
}
