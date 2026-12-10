#ifndef SUPERVISOR_MASK_H
#define SUPERVISOR_MASK_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
  ALIVE_CONTROL = 1U << 0U,
  ALIVE_LINK = 1U << 1U,
  ALIVE_STATS = 1U << 2U,
  ALIVE_SAFETY = 1U << 3U,
  ALIVE_FUEL = 1U << 4U,
} alive_bit_t;

/* control, link and stats always; safety and fuel only while in watched */
uint32_t supervisor_required_bits(uint32_t watched);
bool supervisor_all_alive(uint32_t got, uint32_t required);

#endif
