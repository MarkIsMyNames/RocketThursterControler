#ifndef ALIVE_BITS_H
#define ALIVE_BITS_H

#include "supervisor_mask.h"

/* needs supervisor_task_create first */
void alive_set(alive_bit_t bit);
/* safety and fuel: start being watched, then report in */
void alive_watch(alive_bit_t bit);
/* stop being watched, then report in once more so a wait in progress still completes */
void alive_unwatch(alive_bit_t bit);

#endif
