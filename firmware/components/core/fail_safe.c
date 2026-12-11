#include "safe_assert.h"
#include "valve.h"

/* a failed CHECK closes the valve before anything else */
void check_fail_safe(void) { valve_fail_safe(); }
