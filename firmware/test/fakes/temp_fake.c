#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "fakes.h"
#include "safe_assert.h"
#include "temp_source.h"

enum { FAKE_TEMP_BOOT_C = 20, FAKE_TEMP_MIN_C = -273, FAKE_TEMP_MAX_C = 2000 };

static int16_t temp_c;
static bool temp_ok;

void fake_temp_reset(void) {
  temp_c = FAKE_TEMP_BOOT_C;
  temp_ok = true;
  CHECK(temp_ok);
  CHECK(temp_c == FAKE_TEMP_BOOT_C);
}

void fake_temp_set(int16_t celsius, bool ok) {
  CHECK(celsius >= FAKE_TEMP_MIN_C && celsius <= FAKE_TEMP_MAX_C);
  temp_c = celsius;
  temp_ok = ok;
  CHECK(temp_c == celsius);
  CHECK(temp_ok == ok);
}

bool temp_init(void) {
  CHECK(temp_c >= FAKE_TEMP_MIN_C);
  CHECK(temp_c <= FAKE_TEMP_MAX_C);
  return true;
}

bool temp_read(int16_t* celsius) {
  CHECK(celsius != NULL);
  CHECK(temp_c >= FAKE_TEMP_MIN_C && temp_c <= FAKE_TEMP_MAX_C);
  *celsius = temp_c;
  return temp_ok;
}
