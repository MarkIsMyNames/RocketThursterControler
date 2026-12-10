#ifndef THRUST_H
#define THRUST_H

#include <stdint.h>

enum { THRUST_PCT_MAX = 100 };

typedef struct {
  uint8_t actual;
  uint32_t carry; /* slew progress below 1 %, in %-milliseconds / 1000 */
} slew_t;

uint8_t thrust_max_from_temp(float celsius);
uint8_t thrust_target(uint8_t profile_target, float celsius);
void slew_init(slew_t* s, uint8_t actual);
/* moves s->actual toward wanted at the configured rates; returns the new actual */
uint8_t thrust_slew(slew_t* s, uint8_t wanted, uint32_t dt_ms);

#endif
