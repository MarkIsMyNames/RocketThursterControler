#ifndef FUEL_H
#define FUEL_H

#include <stdint.h>

#include "protocol.h"

typedef struct {
  float left_g;
} fuel_t;

enum { TEMP_Q8_STEP_C = PROTO_TEMP_STEP_C, TEMP_Q8_MAX = 255 };

void fuel_init(fuel_t* f, float tank_g);
void fuel_step(fuel_t* f, uint8_t valve_pct, float flow_g_per_s, uint32_t dt_ms); /* clamps at 0 */
uint8_t fuel_to_pct7(const fuel_t* f, float tank_g);
uint8_t temp_to_q8(float celsius); /* 4 C steps, 0..255 clamp */

#endif
