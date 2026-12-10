#ifndef PROFILE_H
#define PROFILE_H

#include <stdbool.h>
#include <stdint.h>

#include "protocol.h"

enum { PROFILE_MAX = PROTO_MAX_POINTS };

/* lives in RTC_NOINIT memory; version and point checks tell garbage from a valid buffer */
typedef struct profile {
  uint32_t layout_version;
  uint8_t count;
  uint32_t time[PROFILE_MAX];
  uint8_t thrust[PROFILE_MAX];
} profile_t;

typedef struct {
  bool accepted;
  uint8_t accepted_points;
} merge_result_t;

void profile_init_empty(profile_t* p);
/* version matches and points hold thrust <= 100 at strictly rising times */
bool profile_layout_valid(const profile_t* p);
/* builds the merged buffer in spare, then copies it into live; live unchanged on rejection */
merge_result_t profile_merge(profile_t* live, profile_t* spare, const set_profile_t* sp);
bool profile_is_abort(const set_profile_t* sp);
/* drops passed points except the active one */
uint8_t profile_target_at(profile_t* p, uint32_t mission_ds, bool* has_point);
/* (new - last) mod 2^bits in 1 .. 2^(bits-1) - 1 */
bool id_is_newer(uint32_t new_id, uint32_t last_id, unsigned bits);

#endif
