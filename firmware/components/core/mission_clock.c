#include "mission_clock.h"

#include <stdint.h>

#include "esp_timer.h"
#include "safe_assert.h"

enum { US_PER_DS = 100000 };

static uint32_t base_ds;
static int64_t boot_us;

void mission_clock_boot(uint32_t saved_ds, uint32_t gap_ds) {
  CHECK(gap_ds <= (UINT32_MAX - saved_ds));
  base_ds = saved_ds + gap_ds;
  boot_us = esp_timer_get_time();
  CHECK(boot_us >= 0);
}

uint32_t mission_clock_now_ds(void) {
  const int64_t now_us = esp_timer_get_time();
  CHECK(now_us >= boot_us);
  const uint32_t elapsed_ds = (uint32_t)((now_us - boot_us) / US_PER_DS);
  CHECK(elapsed_ds <= (UINT32_MAX - base_ds));
  return base_ds + elapsed_ds;
}
