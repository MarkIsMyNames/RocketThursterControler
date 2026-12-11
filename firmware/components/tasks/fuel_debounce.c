#include "fuel_debounce.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "safe_assert.h"

void fuel_debounce_init(fuel_debounce_t* d, uint8_t confirm_count) {
  CHECK(d != NULL);
  CHECK(confirm_count > 0U);
  d->confirm_count = confirm_count;
  d->run = 0U;
  d->state = FUEL_STATE_UNCONFIRMED;
}

fuel_action_t fuel_debounce_step(fuel_debounce_t* d, bool reading_low) {
  CHECK(d != NULL);
  CHECK(d->run < d->confirm_count);
  fuel_state_t reading = FUEL_STATE_UNCONFIRMED;
  if (reading_low) {
    reading = FUEL_STATE_LOW;
  }
  fuel_action_t action = FUEL_ACTION_NONE;
  if (reading == d->state) {
    d->run = 0U;
    action = (d->state == FUEL_STATE_LOW) ? FUEL_ACTION_NONE : FUEL_ACTION_REARM;
  } else {
    d->run++;
    if (d->run >= d->confirm_count) {
      d->run = 0U;
      d->state = reading;
      action = (reading == FUEL_STATE_LOW) ? FUEL_ACTION_LOW_CONFIRMED : FUEL_ACTION_CLEARED;
    }
  }
  return action;
}
