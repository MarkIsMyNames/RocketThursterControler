#ifndef THERMISTOR_H
#define THERMISTOR_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
  float mv_min; /* valid divider range, outside = sensor fault */
  float mv_max;
  float supply_mv; /* divider supply voltage */
  float fixed_ohm; /* resistor between supply and junction */
  float ntc_ohm;   /* NTC resistance at 25 C */
  float beta;      /* NTC beta constant */
} thermistor_config_t;

/* Junction between fixed resistor (to supply) and NTC (to ground). false = sensor fault. */
bool thermistor_mv_to_celsius(const thermistor_config_t* config, uint32_t mv, float* celsius);

#endif
