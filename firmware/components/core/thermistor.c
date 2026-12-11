#include "thermistor.h"

#include <math.h>
#include <stddef.h>

#include "safe_assert.h"

bool thermistor_mv_to_celsius(const thermistor_cfg_t* cfg, uint32_t mv, float* celsius) {
  static const float KELVIN_OFFSET = 273.15F;
  static const float REF_KELVIN = 298.15F; /* 25 C, where ntc_ohm is specified */
  CHECK((cfg != NULL) && (celsius != NULL));
  CHECK((cfg->mv_max < cfg->supply_mv) && (mv <= (uint32_t)UINT16_MAX));
  const float v = (float)mv;
  bool in_range = false;
  if ((v >= cfg->mv_min) && (v <= cfg->mv_max)) {
    in_range = true;
    const float ntc = (cfg->fixed_ohm * v) / (cfg->supply_mv - v);
    const float inv_kelvin = (1.0F / REF_KELVIN) + (logf(ntc / cfg->ntc_ohm) / cfg->beta);
    *celsius = (1.0F / inv_kelvin) - KELVIN_OFFSET;
  }
  return in_range;
}
