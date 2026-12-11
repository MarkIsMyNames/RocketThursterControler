#include "profile.h"

#include <stddef.h>

#include "safe_assert.h"
#include "thrust.h"

/* size in the version, so a changed profile_t reads as a new layout */
enum {
  PROFILE_LAYOUT_TAG = 2,
  LAYOUT_SIZE_BITS = 16,
  PROFILE_LAYOUT_VERSION = (PROFILE_LAYOUT_TAG << LAYOUT_SIZE_BITS) | sizeof(profile_t),
  ID_BITS_MIN = 2,
  ID_BITS_MAX = 31
};

_Static_assert(sizeof(profile_t) < (1U << LAYOUT_SIZE_BITS), "profile size must fit the version's low 16 bits");

void profile_init_empty(profile_t* p) {
  CHECK(p != NULL);
  p->layout_version = PROFILE_LAYOUT_VERSION;
  p->count = 0U;
  CHECK(profile_layout_valid(p));
}

static bool profile_points_valid(const profile_t* p) {
  CHECK(p != NULL);
  CHECK(p->count <= PROFILE_MAX);
  for (size_t i = 0U; i < p->count && i < PROFILE_MAX; i++) {
    if (p->thrust[i] > THRUST_PCT_MAX || (i != 0U && p->time[i] <= p->time[i - 1U])) {
      return false;
    }
  }
  return true;
}

bool profile_layout_valid(const profile_t* p) {
  CHECK(p != NULL);
  if (p->layout_version != (uint32_t)PROFILE_LAYOUT_VERSION || p->count > PROFILE_MAX) {
    return false;
  }
  const bool valid = profile_points_valid(p);
  CHECK(!valid || p->count == 0U || p->thrust[0] <= THRUST_PCT_MAX);
  return valid;
}

bool profile_is_abort(const set_profile_t* sp) {
  CHECK(sp != NULL);
  CHECK(sp->count <= PROTO_MAX_POINTS);
  return sp->count == 0U;
}

static size_t profile_keep_before(const profile_t* live, profile_t* spare, uint32_t start) {
  CHECK(live != NULL && spare != NULL);
  CHECK(live->count <= PROFILE_MAX);
  size_t kept = 0U;
  for (size_t i = 0U; i < live->count && i < PROFILE_MAX && live->time[i] < start; i++) {
    spare->time[kept] = live->time[i];
    spare->thrust[kept] = live->thrust[i];
    kept++;
  }
  return kept;
}

merge_result_t profile_merge(profile_t* live, profile_t* spare, const set_profile_t* sp) {
  CHECK(live != NULL && spare != NULL && sp != NULL);
  CHECK(live != spare && sp->count <= PROTO_MAX_POINTS);
  if (profile_is_abort(sp)) {
    profile_init_empty(live);
    return (merge_result_t){.accepted = true, .accepted_points = 0U};
  }
  const size_t kept = profile_keep_before(live, spare, sp->time[0]);
  const size_t room = (size_t)PROFILE_MAX - kept;
  if (room == 0U) {
    return (merge_result_t){.accepted = false, .accepted_points = 0U};
  }
  const size_t taken = sp->count < room ? sp->count : room;
  for (size_t i = 0U; i < taken && i < PROFILE_MAX; i++) {
    spare->time[kept + i] = sp->time[i];
    spare->thrust[kept + i] = sp->thrust[i];
  }
  spare->layout_version = PROFILE_LAYOUT_VERSION;
  spare->count = (uint8_t)(kept + taken);
  *live = *spare;
  return (merge_result_t){.accepted = true, .accepted_points = (uint8_t)taken};
}

static void profile_drop_front(profile_t* p, size_t n) {
  CHECK(p != NULL);
  CHECK(n <= p->count);
  for (size_t i = n; i < p->count && i < PROFILE_MAX; i++) {
    p->time[i - n] = p->time[i];
    p->thrust[i - n] = p->thrust[i];
  }
  p->count = (uint8_t)(p->count - n);
}

uint8_t profile_target_at(profile_t* p, uint32_t mission_ds, bool* has_point) {
  CHECK(p != NULL && has_point != NULL);
  CHECK(p->count <= PROFILE_MAX);
  size_t started = 0U;
  for (size_t i = 0U; i < p->count && i < PROFILE_MAX && p->time[i] <= mission_ds; i++) {
    started = i + 1U;
  }
  *has_point = started > 0U;
  if (started == 0U) {
    return 0U;
  }
  profile_drop_front(p, started - 1U);
  CHECK(p->thrust[0] <= THRUST_PCT_MAX);
  return p->thrust[0];
}

bool id_is_newer(uint32_t new_id, uint32_t last_id, unsigned bits) {
  CHECK(bits >= ID_BITS_MIN);
  CHECK(bits <= ID_BITS_MAX);
  const uint32_t mask = (1UL << bits) - 1U;
  const uint32_t diff = (new_id - last_id) & mask;
  if (diff == 0U) {
    return false;
  }
  return diff < (1UL << (bits - 1U));
}
