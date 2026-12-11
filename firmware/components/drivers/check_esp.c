#include <stdlib.h>

#include "esp_rom_sys.h"
#include "safe_assert.h"

/* valve first, then ROM printf: no locks or heap, so it is safe inside a critical section and on a small stack;
 * abort reboots, and boot closes the valve again */
void check_failed(const char* file, int line) {
  check_fail_safe();
  (void)esp_rom_printf("CHECK failed at %s:%d\n", file, line);
  abort();
}
