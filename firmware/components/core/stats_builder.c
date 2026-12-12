#include "stats_builder.h"

#include <stddef.h>
#include <string.h>

#include "fuel.h"
#include "safe_assert.h"
#include "thrust.h"

enum {
  DS_PER_S = PROTO_DS_PER_S,
  DS_PER_FRAME = (uint32_t)DS_PER_S * (uint32_t)PROTO_STATS_SAMPLES,
  FLAG_MASK = 7,
  LAST_SLOT = PROTO_STATS_SAMPLES - 1
};

void stats_builder_init(stats_builder_t* b) {
  CHECK(b != NULL);
  (void)memset(b, 0, sizeof(*b));
  CHECK(b->samples == 0U);
}

uint8_t stats_flags(bool low_fuel, const status_summary_t* s) {
  CHECK(s != NULL);
  uint32_t flags = 0U;
  if (low_fuel) {
    flags |= (uint32_t)PROTO_FLAG_LOW_FUEL;
  }
  if (s->no_profile) {
    flags |= (uint32_t)PROTO_FLAG_NO_PROFILE;
  }
  if (s->sensor_fault) {
    flags |= (uint32_t)PROTO_FLAG_SENSOR_FAULT;
  }
  CHECK(flags <= (uint32_t)FLAG_MASK);
  return (uint8_t)flags;
}

bool stats_builder_add(stats_builder_t* b, uint32_t mission_ds, const status_summary_t* s, uint8_t flags, bool flight,
                       frame_t* out) {
  CHECK((b != NULL) && (s != NULL) && (out != NULL));
  CHECK((flags <= (uint8_t)FLAG_MASK) && (s->thrust <= THRUST_PCT_MAX) && (s->fuel_pct7 <= THRUST_PCT_MAX));
  /* every mission time and either phase is valid */
  (void)mission_ds;
  (void)flight;
  const uint32_t slot = b->samples % PROTO_STATS_SAMPLES;
  b->samples = slot + 1U;
  if (slot == 0U) {
    (void)memset(&b->frame, 0, sizeof(b->frame));
    const uint32_t frame_time_wrap = (uint32_t)1U << (uint32_t)PROTO_TIME_4S_BITS;
    b->frame.time_4s = (uint16_t)((mission_ds / DS_PER_FRAME) % frame_time_wrap);
  }
  b->frame.s[slot].thrust = s->thrust;
  b->frame.s[slot].temp_q = temp_to_q8(s->max_temp_c);
  b->frame.s[slot].fuel = s->fuel_pct7;
  b->frame.s[slot].flags = flags;
  b->frame.flight = flight;
  const bool complete = slot == (uint32_t)LAST_SLOT;
  if (complete) {
    out->type = FRAME_STATS;
    out->body.stats = b->frame;
    CHECK(b->samples == PROTO_STATS_SAMPLES);
  }
  return complete;
}
