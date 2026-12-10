#ifndef STORE_H
#define STORE_H

#include <stdbool.h>

typedef struct {
  bool flight;
} store_data_t;

/* loads the saved record into the store's own RAM copy */
bool store_init(void);
/* copy of the RAM record; false = nothing saved yet (out zeroed) */
bool store_load(store_data_t* out);
/* saves FLIGHT once after liftoff; false = not saved */
bool store_set_flight(void);

#endif
