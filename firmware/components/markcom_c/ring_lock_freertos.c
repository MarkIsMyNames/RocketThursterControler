#include <stdint.h>

#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "ring_lock.h"
#include "safe_assert.h"

/* spinlock: tasks on both cores share rings; held only for one memcpy */
static DRAM_ATTR portMUX_TYPE ring_mux = portMUX_INITIALIZER_UNLOCKED;
static DRAM_ATTR uint32_t ring_lock_depth;

void ring_lock(void) {
  taskENTER_CRITICAL(&ring_mux);
  CHECK(ring_lock_depth == 0U);
  ring_lock_depth++;
  CHECK(ring_lock_depth == 1U);
}

void ring_unlock(void) {
  CHECK(ring_lock_depth == 1U);
  ring_lock_depth--;
  CHECK(ring_lock_depth == 0U);
  taskEXIT_CRITICAL(&ring_mux);
}
