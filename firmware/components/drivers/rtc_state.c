#include "rtc_state.h"

#include <stdbool.h>
#include <stdint.h>

#include "esp_rtc_time.h"
#include "esp_system.h"
#include "link_logic.h"
#include "mission_clock.h"
#include "profile.h"
#include "safe_assert.h"
#include "sdkconfig.h"

/* sizes in the version, so a changed profile_t or command_ids_t reads as a new layout */
enum {
  RTC_LAYOUT_TAG = 3,
  /* the command ID size takes the low 8 bits, the profile size the next 16, the tag the top 8 */
  IDS_SIZE_SCALE = 256,
  PROFILE_SIZE_SCALE = 65536,
  RTC_TAG_PART = RTC_LAYOUT_TAG * IDS_SIZE_SCALE * PROFILE_SIZE_SCALE,
  RTC_PROFILE_PART = (int)sizeof(profile_t) * IDS_SIZE_SCALE,
  RTC_CLOCK_LAYOUT_VERSION = RTC_TAG_PART + RTC_PROFILE_PART + (int)sizeof(command_ids_t),
  US_PER_DS = 100000,
  RESET_REASON_MAX = 15
};

_Static_assert(sizeof(profile_t) < (size_t)PROFILE_SIZE_SCALE, "profile size must fit the version's middle 16 bits");
_Static_assert(sizeof(command_ids_t) < (size_t)IDS_SIZE_SCALE, "command ID size must fit the version's low 8 bits");
_Static_assert(CONFIG_ROCKET_THRUST_PROFILE_POINTS == PROFILE_MAX, "profile_points must match the profile buffer");

typedef struct {
  uint32_t layout_version;
  uint32_t mission_ds;
  uint64_t rtc_us;
} rtc_clock_t;

/* RTC_NOINIT_ATTR's section, spelt out because SafeLint can't parse the macro: never cleared by the startup
 * code, so all three survive every reset except power loss */
static __attribute__((section(".rtc_noinit"))) rtc_clock_t rtc_clock;
static __attribute__((section(".rtc_noinit"))) profile_t rtc_profile;
static __attribute__((section(".rtc_noinit"))) command_ids_t rtc_command_ids;

static bool rtc_memory_valid(void) {
  const esp_reset_reason_t reason = esp_reset_reason();
  CHECK((uint32_t)reason <= (uint32_t)RESET_REASON_MAX);
  const bool valid = (reason != ESP_RST_POWERON) && (reason != ESP_RST_BROWNOUT) &&
                     (rtc_clock.layout_version == (uint32_t)RTC_CLOCK_LAYOUT_VERSION) &&
                     profile_layout_valid(&rtc_profile);
  CHECK(!valid || (rtc_profile.count <= PROFILE_MAX));
  return valid;
}

void rtc_state_boot(void) {
  const uint64_t now_rtc_us = esp_rtc_get_time_us();
  if (!rtc_memory_valid()) {
    rtc_clock = (rtc_clock_t){.layout_version = RTC_CLOCK_LAYOUT_VERSION, .mission_ds = 0U, .rtc_us = now_rtc_us};
    profile_init_empty(&rtc_profile);
    rtc_command_ids =
        (command_ids_t){.last_profile_id = 0U, .has_profile_id = false, .last_reset_id = 0U, .has_reset_id = false};
  }
  CHECK(rtc_clock.layout_version == RTC_CLOCK_LAYOUT_VERSION);
  const uint64_t gap_us = (now_rtc_us >= rtc_clock.rtc_us) ? (now_rtc_us - rtc_clock.rtc_us) : 0U;
  const uint64_t gap_ds = gap_us / US_PER_DS;
  CHECK(gap_ds <= (UINT32_MAX - rtc_clock.mission_ds));
  mission_clock_boot(rtc_clock.mission_ds, (uint32_t)gap_ds);
}

void rtc_state_save(void) {
  CHECK(rtc_clock.layout_version == RTC_CLOCK_LAYOUT_VERSION);
  const uint32_t now_ds = mission_clock_now_ds();
  CHECK(now_ds >= rtc_clock.mission_ds);
  rtc_clock.mission_ds = now_ds;
  rtc_clock.rtc_us = esp_rtc_get_time_us();
}

profile_t* rtc_state_profile(void) {
  CHECK(rtc_clock.layout_version == RTC_CLOCK_LAYOUT_VERSION);
  CHECK(profile_layout_valid(&rtc_profile));
  return &rtc_profile;
}

command_ids_t* rtc_state_command_ids(void) {
  CHECK(rtc_clock.layout_version == RTC_CLOCK_LAYOUT_VERSION);
  CHECK(rtc_command_ids.has_profile_id || (rtc_command_ids.last_profile_id == 0U));
  return &rtc_command_ids;
}
