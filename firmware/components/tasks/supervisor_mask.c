#include "supervisor_mask.h"

#include <stdbool.h>
#include <stdint.h>

#include "safe_assert.h"

enum {
  ALIVE_ALWAYS = ALIVE_CONTROL | ALIVE_LINK | ALIVE_STATS,
  ALIVE_OPTIONAL = ALIVE_SAFETY | ALIVE_FUEL,
};

uint32_t supervisor_required_bits(uint32_t watched) {
  CHECK((watched & ~(uint32_t)ALIVE_OPTIONAL) == 0U);
  const uint32_t required = (uint32_t)ALIVE_ALWAYS | (watched & (uint32_t)ALIVE_OPTIONAL);
  CHECK((required & (uint32_t)ALIVE_ALWAYS) == (uint32_t)ALIVE_ALWAYS);
  CHECK((required & ~((uint32_t)ALIVE_ALWAYS | (uint32_t)ALIVE_OPTIONAL)) == 0U);
  return required;
}

bool supervisor_all_alive(uint32_t got, uint32_t required) {
  CHECK((required & (uint32_t)ALIVE_ALWAYS) == (uint32_t)ALIVE_ALWAYS);
  CHECK((got & ~((uint32_t)ALIVE_ALWAYS | (uint32_t)ALIVE_OPTIONAL)) == 0U);
  return (got & required) == required;
}
