#ifndef CONTROL_LOGIC_H
#define CONTROL_LOGIC_H

#include <stdbool.h>
#include <stdint.h>

#include "engine.h"
#include "fuel.h"
#include "link_logic.h"
#include "profile.h"
#include "protocol.h"
#include "status.h"
#include "store.h"

/* fields private to control_logic.c; public only so the control task can allocate it statically */
typedef struct control {
  engine_t engine;
  fuel_t fuel;
  profile_t* live;
  profile_t spare;
  uint16_t last_profile_id;
  bool has_profile_id;
  profile_result_t last_result;
  bool reset_pending;
  bool abort_pending;
  bool flight;
  float max_temp_c;
  uint32_t cycles;
} control_t;

/* live is the RTC profile buffer; saved gives FLIGHT; ids gives the last accepted SET_PROFILE ID */
void control_init(control_t* c, profile_t* live, const store_data_t* saved, const command_ids_t* ids);
/* SET_PROFILE: true with *result to post; RESET: false, applied on the next step */
bool control_on_command(control_t* c, const frame_t* cmd, profile_result_t* result);
void control_liftoff(control_t* c);
/* one control cycle; true once per second with *summary to post */
bool control_step(control_t* c, bool overtemp_line_clear, status_summary_t* summary);

#endif
