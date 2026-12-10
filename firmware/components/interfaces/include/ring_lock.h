#ifndef RING_LOCK_H
#define RING_LOCK_H

/* one short lock around every ring push and pop, so rings can be shared between tasks; never nested */
void ring_lock(void);
void ring_unlock(void);

#endif
