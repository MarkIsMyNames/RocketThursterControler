#ifndef RTC_STATE_H
#define RTC_STATE_H

#include "link_logic.h"
#include "profile.h"

/* starts the mission clock from RTC memory; clears clock, profile and command IDs after power-on, brown-out or a layout
 * change */
void rtc_state_boot(void);
/* every control cycle: copies the mission clock and RTC time into RTC memory */
void rtc_state_save(void);
/* live profile buffer in RTC memory */
profile_t* rtc_state_profile(void);
/* last accepted command IDs in RTC memory */
command_ids_t* rtc_state_command_ids(void);

#endif
