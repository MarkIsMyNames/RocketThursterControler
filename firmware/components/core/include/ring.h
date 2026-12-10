#ifndef RING_H
#define RING_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* fixed-capacity ring over caller storage; capacity a power of two */
typedef struct ring {
  uint8_t* storage;
  size_t elem;
  size_t mask;
  size_t head;
  size_t count;
} ring_t;

void ring_init(ring_t* r, void* storage, size_t elem, size_t cap_pow2);
/* true if it dropped the oldest */
bool ring_push_drop_oldest(ring_t* r, const void* e);
/* false if full */
bool ring_push_reject(ring_t* r, const void* e);
bool ring_pop(ring_t* r, void* out);

#endif
