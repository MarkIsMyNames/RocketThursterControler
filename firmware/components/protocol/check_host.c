#include <stdio.h>
#include <stdlib.h>

#include "check.h"
#include "valve.h"

/* host build: tests link the fake valve, the bridge's library a valve that does nothing */
_Noreturn void check_failed(const char* file, int line) {
  valve_fail_safe();
  (void)fprintf(stderr, "CHECK failed at %s:%d\n", file, line);
  abort();
}
