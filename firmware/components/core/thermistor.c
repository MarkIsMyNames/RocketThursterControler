#include "thermistor.h"

#include <math.h>
#include <stddef.h>

#include "safe_assert.h"

static const float KELVIN_OFFSET = 273.15F;
static const float REF_KELVIN = 298.15F; /* 25 C, where ntc_ohm is specified */

bool thermistor_mv_to_celsius(const thermistor_cfg_t* cfg, uint32_t mv, float* celsius) {
  CHECK(cfg != NULL);
  CHECK(celsius != NULL);
  CHECK(cfg->mv_max < cfg->supply_mv);
  const float v = (float)mv;
  if (v < cfg->mv_min || v > cfg->mv_max) {
    return false;
  }
  const float ntc = cfg->fixed_ohm * v / (cfg->supply_mv - v);
  const float inv_kelvin = (1.0F / REF_KELVIN) + (logf(ntc / cfg->ntc_ohm) / cfg->beta);
  *celsius = (1.0F / inv_kelvin) - KELVIN_OFFSET;
  return true;
}
