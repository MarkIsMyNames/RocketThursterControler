#ifndef VALVE_H
#define VALVE_H

#include <stdbool.h>
#include <stdint.h>

/* boots closed */
bool valve_init(void);
/* ignored while locked */
void valve_set(uint8_t pct);
/* closes at once and holds closed until unlocked */
void valve_lock(void);
void valve_unlock(void);
bool valve_is_locked(void);
/* CHECK failure only: closes at once with no lock, check or log, so it can run inside a critical section */
void valve_fail_safe(void);

#endif
