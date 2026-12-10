#ifndef FUEL_DEBOUNCE_H
#define FUEL_DEBOUNCE_H

#include <stdbool.h>
#include <stdint.h>

typedef enum { FUEL_ACTION_NONE, FUEL_ACTION_LOW_CONFIRMED, FUEL_ACTION_CLEARED, FUEL_ACTION_REARM } fuel_action_t;

/* counts readings in a row against the opposite of the confirmed state */
typedef enum { FUEL_STATE_UNCONFIRMED, FUEL_STATE_LOW } fuel_state_t;

typedef struct fuel_debounce {
  uint8_t confirm_count;
  uint8_t run;
  fuel_state_t state;
} fuel_debounce_t;

void fuel_debounce_init(fuel_debounce_t* d, uint8_t confirm_count);
fuel_action_t fuel_debounce_step(fuel_debounce_t* d, bool reading_low);

#endif
