#include "safety_recheck.h"

#include <stdbool.h>
#include <stdint.h>

#include "safe_assert.h"

bool safety_recheck_due(uint32_t locked_s, uint32_t recheck_s) {
  CHECK(recheck_s > 0U);
  CHECK(recheck_s <= (UINT32_MAX / 2U));
  bool due = false;
  if (locked_s != 0U) {
    due = (locked_s % recheck_s) == 0U;
  }
  return due;
}
