#include <stdint.h>

#include "esp_timer.h"
#include "fakes.h"
#include "safe_assert.h"

static int64_t now_us;

void fake_esp_timer_set_us(int64_t us) {
  CHECK(us >= 0);
  now_us = us;
  CHECK(now_us == us);
}

int64_t esp_timer_get_time(void) {
  CHECK(now_us >= 0);
  CHECK(now_us < INT64_MAX);
  return now_us;
}
