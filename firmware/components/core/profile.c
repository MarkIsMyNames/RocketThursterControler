#include "profile.h"

#include <stddef.h>

#include "safe_assert.h"
#include "thrust.h"

/* size in the version, so a changed profile_t reads as a new layout */
enum {
  PROFILE_LAYOUT_TAG = 2,
  /* the size takes the low 16 bits */
  LAYOUT_SIZE_SCALE = 65536,
  PROFILE_LAYOUT_VERSION = (PROFILE_LAYOUT_TAG * LAYOUT_SIZE_SCALE) + (int)sizeof(profile_t),
  ID_BITS_MIN = 2,
  ID_BITS_MAX = 31
};

_Static_assert(sizeof(profile_t) < (size_t)LAYOUT_SIZE_SCALE, "profile size must fit the version's low 16 bits");

void profile_init_empty(profile_t* p) {
  CHECK(p != NULL);
  p->layout_version = PROFILE_LAYOUT_VERSION;
  p->count = 0U;
  CHECK(profile_layout_valid(p));
}

static bool live_point_valid(const profile_t* p, size_t i) {
  CHECK(p != NULL);
  CHECK(i < (size_t)PROFILE_MAX);
  bool valid = false;
  if ((p->thrust[i] <= THRUST_PCT_MAX) && ((i == 0U) || (p->time[i] > p->time[i - 1U]))) {
    valid = true;
  }
  return valid;
}

static bool profile_points_valid(const profile_t* p) {
  CHECK(p != NULL);
  CHECK(p->count <= PROFILE_MAX);
  bool valid = true;
  for (size_t i = 0U; valid && (i < p->count) && (i < PROFILE_MAX); i++) {
    valid = live_point_valid(p, i);
  }
  return valid;
}

bool profile_layout_valid(const profile_t* p) {
  CHECK(p != NULL);
  bool valid = false;
  if ((p->layout_version == (uint32_t)PROFILE_LAYOUT_VERSION) && (p->count <= PROFILE_MAX) && profile_points_valid(p)) {
    valid = true;
  }
  CHECK(!valid || (p->count == 0U) || (p->thrust[0] <= THRUST_PCT_MAX));
  return valid;
}

bool profile_is_abort(const set_profile_t* sp) {
  CHECK(sp != NULL);
  CHECK(sp->count <= PROTO_MAX_POINTS);
  return sp->count == 0U;
}

/* copies the live points before start into spare; every start time is valid */
static size_t profile_keep_before(const profile_t* live, profile_t* spare, uint32_t start) {
  CHECK((live != NULL) && (spare != NULL));
  CHECK(live->count <= PROFILE_MAX);
  (void)start;
  size_t kept = 0U;
  for (size_t i = 0U; (i < live->count) && (i < PROFILE_MAX) && (live->time[i] < start); i++) {
    spare->time[kept] = live->time[i];
    spare->thrust[kept] = live->thrust[i];
    kept++;
  }
  return kept;
}

/* the live points before the new profile's start, then as many new points as fit */
static merge_result_t profile_splice(profile_t* live, profile_t* spare, const set_profile_t* sp) {
  CHECK((live != NULL) && (spare != NULL) && (sp != NULL));
  CHECK((live != spare) && (sp->count > 0U) && (sp->count <= PROTO_MAX_POINTS));
  const size_t kept = profile_keep_before(live, spare, sp->time[0]);
  const size_t room = (size_t)PROFILE_MAX - kept;
  const size_t taken = (sp->count < room) ? sp->count : room;
  for (size_t i = 0U; (i < taken) && (i < PROFILE_MAX); i++) {
    spare->time[kept + i] = sp->time[i];
    spare->thrust[kept + i] = sp->thrust[i];
  }
  if (room != 0U) {
    spare->layout_version = PROFILE_LAYOUT_VERSION;
    spare->count = (uint8_t)(kept + taken);
    *live = *spare;
  }
  return (merge_result_t){.accepted = room != 0U, .accepted_points = (uint8_t)taken};
}

merge_result_t profile_merge(profile_t* live, profile_t* spare, const set_profile_t* sp) {
  CHECK((live != NULL) && (spare != NULL) && (sp != NULL));
  CHECK((live != spare) && (sp->count <= PROTO_MAX_POINTS));
  merge_result_t result = {.accepted = true, .accepted_points = 0U};
  if (profile_is_abort(sp)) {
    profile_init_empty(live);
  } else {
    result = profile_splice(live, spare, sp);
  }
  return result;
}

static void profile_drop_front(profile_t* p, size_t n) {
  CHECK(p != NULL);
  CHECK(n <= p->count);
  for (size_t i = n; (i < p->count) && (i < PROFILE_MAX); i++) {
    p->time[i - n] = p->time[i];
    p->thrust[i - n] = p->thrust[i];
  }
  p->count = (uint8_t)(p->count - n);
}

/* every mission time is valid */
uint8_t profile_target_at(profile_t* p, uint32_t mission_ds, bool* has_point) {
  CHECK((p != NULL) && (has_point != NULL));
  CHECK(p->count <= PROFILE_MAX);
  (void)mission_ds;
  size_t started = 0U;
  for (size_t i = 0U; (i < p->count) && (i < PROFILE_MAX) && (p->time[i] <= mission_ds); i++) {
    started = i + 1U;
  }
  *has_point = started > 0U;
  uint8_t target = 0U;
  if (*has_point) {
    profile_drop_front(p, started - 1U);
    CHECK(p->thrust[0] <= THRUST_PCT_MAX);
    target = p->thrust[0];
  }
  return target;
}

bool id_is_newer(uint32_t new_id, uint32_t last_id, unsigned bits) {
  CHECK((bits >= (unsigned)ID_BITS_MIN) && (bits <= (unsigned)ID_BITS_MAX));
  CHECK(((new_id >> bits) == 0U) && ((last_id >> bits) == 0U));
  const uint32_t mask = ((uint32_t)1U << bits) - 1U;
  const uint32_t diff = (new_id - last_id) & mask;
  bool newer = false;
  if ((diff != 0U) && (diff < ((uint32_t)1U << (bits - 1U)))) {
    newer = true;
  }
  return newer;
}
