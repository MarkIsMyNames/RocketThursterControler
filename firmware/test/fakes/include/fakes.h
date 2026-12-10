#ifndef FAKES_H
#define FAKES_H

#include <signal.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "store.h"

enum { FAKE_LINK_HISTORY = 80, FAKE_LINK_HISTORY_BYTES = 32 };

/* back to boot state: link up and empty, valve closed and unlocked, store empty, timer 0 */
void fakes_reset(void);

void fake_link_reset(void);
void fake_link_set_up(bool up);
void fake_link_inject(const uint8_t* buf, size_t len);
size_t fake_link_last_sent(uint8_t* buf, size_t cap);
uint32_t fake_link_sent_count(void);
/* n-th send since reset (0 = first), first FAKE_LINK_HISTORY sends only */
size_t fake_link_sent_nth(uint32_t n, uint8_t* buf, size_t cap);

void fake_temp_reset(void);
void fake_temp_set(int16_t celsius, bool ok);

void fake_valve_reset(void);
uint8_t fake_valve_last(void);
uint32_t fake_valve_fail_safe_count(void);
/* the same count, readable from a signal handler */
extern volatile sig_atomic_t fake_valve_fail_safe_calls;

void fake_fuel_level_reset(void);
void fake_fuel_level_set_low(bool low);

void fake_store_reset(void);
/* as if saved before this boot */
void fake_store_preload(const store_data_t* in);
uint32_t fake_store_save_count(void);

void fake_timing_reset(void);
uint32_t fake_timing_report_count(void);

void fake_esp_timer_set_us(int64_t us);

#endif
