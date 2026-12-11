#include "thermistor.h"

#include <math.h>
#include <stddef.h>

#include "safe_assert.h"

bool thermistor_mv_to_celsius(const thermistor_config_t* config, uint32_t mv, float* celsius) {
  static const float KELVIN_OFFSET = 273.15F;
  static const float REF_KELVIN = 298.15F; /* 25 C, where ntc_ohm is specified */
  CHECK((config != NULL) && (celsius != NULL));
  CHECK((config->mv_max < config->supply_mv) && (mv <= (uint32_t)UINT16_MAX));
  const float v = (float)mv;
  bool in_range = false;
  if ((v >= config->mv_min) && (v <= config->mv_max)) {
    in_range = true;
    const float ntc = (config->fixed_ohm * v) / (config->supply_mv - v);
    const float inv_kelvin = (1.0F / REF_KELVIN) + (logf(ntc / config->ntc_ohm) / config->beta);
    *celsius = (1.0F / inv_kelvin) - KELVIN_OFFSET;
  }
  return in_range;
}
