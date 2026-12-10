#ifndef MISSION_CLOCK_H
#define MISSION_CLOCK_H

#include <stdint.h>

/* 0.1 s ticks; continues from the value saved before a reset plus the reboot gap */
void mission_clock_boot(uint32_t saved_ds, uint32_t gap_ds);
uint32_t mission_clock_now_ds(void);

#endif
