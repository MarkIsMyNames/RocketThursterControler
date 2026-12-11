#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "link.h"
#include "safe_assert.h"

/* real-deployment radio link: placeholder only, never built (Kconfig ROCKET_LINK_RADIO has no CMake source) */
bool link_send(const uint8_t* buf, size_t len) {
  CHECK(buf != NULL);
  CHECK(len > 0U);
  return false;
}

size_t link_recv(uint8_t* buf, size_t cap, uint32_t timeout_ms) {
  CHECK(buf != NULL);
  buf[0] = 0U;
  CHECK(cap > 0U);
  (void)timeout_ms;
  return 0U;
}
