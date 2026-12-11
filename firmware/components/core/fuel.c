#include "fuel.h"

#include <math.h>
#include <stddef.h>

#include "safe_assert.h"
#include "thrust.h"

static const float MS_PER_S_F = 1000.0F;

void fuel_init(fuel_t* f, float tank_g) {
  CHECK(f != NULL);
  CHECK(tank_g > 0.0F);
  f->left_g = tank_g;
}

void fuel_step(fuel_t* f, uint8_t valve_pct, float flow_g_per_s, uint32_t dt_ms) {
  CHECK(f != NULL);
  CHECK(valve_pct <= THRUST_PCT_MAX);
  const float used = ((float)valve_pct / (float)THRUST_PCT_MAX) * flow_g_per_s * ((float)dt_ms / MS_PER_S_F);
  f->left_g = (used >= f->left_g) ? 0.0F : f->left_g - used;
}

uint8_t fuel_to_pct7(const fuel_t* f, float tank_g) {
  CHECK(f != NULL);
  CHECK(tank_g > 0.0F);
  if (!(f->left_g > 0.0F)) {
    return 0U;
  }
  if (f->left_g >= tank_g) {
    return THRUST_PCT_MAX;
  }
  return (uint8_t)((f->left_g / tank_g) * (float)THRUST_PCT_MAX);
}

_Static_assert(TEMP_Q8_STEP_C > 0, "temperature step must be positive");
_Static_assert(TEMP_Q8_MAX > 0, "temperature range must be positive");

uint8_t temp_to_q8(float celsius) {
  CHECK(isnan(celsius) == 0);
  if (!(celsius > 0.0F)) {
    return 0U;
  }
  const float steps = celsius / (float)TEMP_Q8_STEP_C;
  const uint8_t q8 = steps >= (float)TEMP_Q8_MAX ? (uint8_t)TEMP_Q8_MAX : (uint8_t)steps;
  CHECK((float)q8 <= steps);
  return q8;
}
