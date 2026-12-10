#ifndef SAFETY_RECHECK_H
#define SAFETY_RECHECK_H

#include <stdbool.h>
#include <stdint.h>

/* true on each whole recheck period since the lock */
bool safety_recheck_due(uint32_t locked_s, uint32_t recheck_s);

#endif
