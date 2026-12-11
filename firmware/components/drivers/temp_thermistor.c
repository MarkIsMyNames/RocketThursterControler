#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "pins.h"
#include "safe_assert.h"
#include "sdkconfig.h"
#include "temp_source.h"
#include "thermistor.h"

enum { TEMP_SAMPLES = 8, SUPPLY_MV = BOARD_SUPPLY_MV };

static adc_oneshot_unit_handle_t adc_unit;
static adc_cali_handle_t adc_cali;

_Static_assert(CONFIG_ROCKET_SENSOR_ADC_MV_MAX < SUPPLY_MV, "valid divider range must sit below the supply");
_Static_assert(CONFIG_ROCKET_SENSOR_ADC_MV_MIN < CONFIG_ROCKET_SENSOR_ADC_MV_MAX,
               "valid divider range must not be empty");

/* GPIO36 = ADC1 channel 0; 12 dB attenuation covers the full divider swing */
bool temp_init(void) {
  const adc_oneshot_unit_init_cfg_t unit_config = {
      .unit_id = ADC_UNIT_1, .clk_src = ADC_RTC_CLK_SRC_DEFAULT, .ulp_mode = ADC_ULP_MODE_DISABLE};
  const adc_oneshot_chan_cfg_t chan_config = {.atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_12};
  const adc_cali_line_fitting_config_t cali_config = {
      .unit_id = ADC_UNIT_1, .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_12, .default_vref = 0U};
  CHECK(adc_unit == NULL);
  CHECK(adc_cali == NULL);
  return (adc_oneshot_new_unit(&unit_config, &adc_unit) == ESP_OK) &&
         (adc_oneshot_config_channel(adc_unit, ADC_CHANNEL_0, &chan_config) == ESP_OK) &&
         (adc_cali_create_scheme_line_fitting(&cali_config, &adc_cali) == ESP_OK);
}

static bool read_mean_mv(uint32_t* mv) {
  CHECK(mv != NULL);
  CHECK((adc_unit != NULL) && (adc_cali != NULL));
  uint32_t sum = 0U;
  bool read = true;
  for (uint32_t i = 0U; read && (i < (uint32_t)TEMP_SAMPLES); i++) {
    int sample_mv = 0;
    read = (adc_oneshot_get_calibrated_result(adc_unit, adc_cali, ADC_CHANNEL_0, &sample_mv) == ESP_OK) &&
           (sample_mv >= 0);
    if (read) {
      sum += (uint32_t)sample_mv;
    }
  }
  if (read) {
    *mv = sum / (uint32_t)TEMP_SAMPLES;
  }
  return read;
}

bool temp_read(int16_t* celsius) {
  static const thermistor_config_t THERMISTOR_CONFIG = {.mv_min = (float)CONFIG_ROCKET_SENSOR_ADC_MV_MIN,
                                                        .mv_max = (float)CONFIG_ROCKET_SENSOR_ADC_MV_MAX,
                                                        .supply_mv = (float)SUPPLY_MV,
                                                        .fixed_ohm = (float)CONFIG_ROCKET_SENSOR_FIXED_OHM,
                                                        .ntc_ohm = (float)CONFIG_ROCKET_SENSOR_NTC_OHM,
                                                        .beta = (float)CONFIG_ROCKET_SENSOR_NTC_BETA};
  CHECK(celsius != NULL);
  CHECK(adc_unit != NULL);
  uint32_t mv = 0U;
  float c = 0.0F;
  const bool read = read_mean_mv(&mv) && thermistor_mv_to_celsius(&THERMISTOR_CONFIG, mv, &c);
  if (read) {
    CHECK((c > (float)INT16_MIN) && (c < (float)INT16_MAX));
    *celsius = (int16_t)c;
  }
  return read;
}
