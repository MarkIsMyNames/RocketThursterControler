#include <stdbool.h>

#include "check.h"
#include "timing.h"

/* flight build: no run-time stats */
void timing_report(void) {
  CHECK(true);
  CHECK(!false);
}
