#ifndef STATS_BUILDER_H
#define STATS_BUILDER_H

#include <stdbool.h>
#include <stdint.h>

#include "protocol.h"
#include "status.h"

/* STATS flag bits, LSB first */
typedef enum {
  STATS_FLAG_LOW_FUEL = 1U << 0U,
  STATS_FLAG_NO_PROFILE = 1U << 1U,
  STATS_FLAG_SENSOR_FAULT = 1U << 2U,
} stats_flag_t;

/* fields private to stats_builder.c; public only so callers can allocate it statically */
typedef struct stats_builder {
  stats_t frame;
  uint32_t samples;
} stats_builder_t;

void stats_builder_init(stats_builder_t* b);
uint8_t stats_flags(bool low_fuel, const status_summary_t* s);
/* counts samples, 4 per frame; frame time from the first sample; true when the fourth completes the frame in out */
bool stats_builder_add(stats_builder_t* b, uint32_t mission_ds, const status_summary_t* s, uint8_t flags, bool flight,
                       frame_t* out);

#endif
