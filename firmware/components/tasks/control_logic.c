#include "control_logic.h"

#include <stddef.h>
#include <string.h>

#include "mission_clock.h"
#include "safe_assert.h"
#include "temp_source.h"
#include "thrust.h"
#include "valve.h"

enum { MS_PER_S = 1000, PROFILE_ID_BITS = 16, CYCLES_PER_SUMMARY = MS_PER_S / ROCKET_TIMING_CONTROL_PERIOD_MS };

_Static_assert((CYCLES_PER_SUMMARY * ROCKET_TIMING_CONTROL_PERIOD_MS) == MS_PER_S, "summary must come every 1 s");

static const float TANK_G = (float)ROCKET_FUEL_TANK_G;

/* the points accepted before a reboot aren't kept, so a repeat of the last ID reports accepted with 0 points */
void control_init(control_t* c, profile_t* live, const store_data_t* saved, const command_ids_t* ids) {
  CHECK((c != NULL) && (live != NULL) && (saved != NULL) && (ids != NULL));
  CHECK(profile_layout_valid(live));
  (void)memset(c, 0, sizeof(*c));
  engine_init(&c->engine);
  fuel_init(&c->fuel, TANK_G);
  profile_init_empty(&c->spare);
  c->live = live;
  c->flight = saved->flight;
  c->last_profile_id = ids->last_profile_id;
  c->has_profile_id = ids->has_profile_id;
  c->last_result = (profile_result_t){.id = ids->last_profile_id, .accepted = true, .points = 0U};
}

static profile_result_t control_set_profile(control_t* c, const set_profile_t* sp) {
  CHECK((c != NULL) && (sp != NULL));
  CHECK(sp->count <= PROTO_MAX_POINTS);
  profile_result_t result;
  if (c->has_profile_id && (sp->id == c->last_profile_id)) {
    result = c->last_result;
  } else if (c->has_profile_id && !id_is_newer(sp->id, c->last_profile_id, PROFILE_ID_BITS)) {
    result = (profile_result_t){.id = sp->id, .accepted = false, .points = 0U};
  } else {
    const merge_result_t merged = profile_merge(c->live, &c->spare, sp);
    if (merged.accepted && profile_is_abort(sp)) {
      c->abort_pending = true;
    }
    c->last_profile_id = sp->id;
    c->has_profile_id = true;
    c->last_result = (profile_result_t){.id = sp->id, .accepted = merged.accepted, .points = merged.accepted_points};
    result = c->last_result;
  }
  return result;
}

bool control_on_command(control_t* c, const frame_t* cmd, profile_result_t* result) {
  CHECK((c != NULL) && (cmd != NULL));
  CHECK(result != NULL);
  bool has_result = false;
  switch (cmd->type) {
    case FRAME_SET_PROFILE:
      *result = control_set_profile(c, &cmd->body.set_profile);
      has_result = true;
      break;
    case FRAME_RESET:
      c->reset_pending = true;
      break;
    case FRAME_STATS:
    case FRAME_PROFILE_ACK:
    case FRAME_RESET_ACK:
    case FRAME_DIAG:
    default:
      has_result = false;
      break;
  }
  return has_result;
}

void control_liftoff(control_t* c) {
  CHECK(c != NULL);
  CHECK(c->live != NULL);
  c->flight = true;
}

static void control_summarise(control_t* c, bool sensor_fault, uint8_t thrust, status_summary_t* summary) {
  CHECK((c != NULL) && (summary != NULL));
  CHECK(thrust <= THRUST_PCT_MAX);
  /* either reading is valid */
  (void)sensor_fault;
  *summary = (status_summary_t){.thrust = thrust,
                                .max_temp_c = c->max_temp_c,
                                .fuel_pct7 = fuel_to_pct7(&c->fuel, TANK_G),
                                .sensor_fault = sensor_fault,
                                .no_profile = (c->live->count == 0U),
                                .flight = c->flight};
  c->max_temp_c = 0.0F;
}

bool control_step(control_t* c, bool overtemp_line_clear, status_summary_t* summary) {
  static const float FLOW_G_PER_S = (float)ROCKET_FUEL_FLOW_G_PER_S_FULL;
  CHECK((c != NULL) && (summary != NULL));
  /* either line state is valid */
  (void)overtemp_line_clear;
  CHECK(c->cycles < (uint32_t)CYCLES_PER_SUMMARY);
  int16_t celsius = 0;
  bool sensor_fault = true;
  if (temp_read(&celsius)) {
    sensor_fault = false;
    c->max_temp_c = ((float)celsius > c->max_temp_c) ? (float)celsius : c->max_temp_c;
  }
  engine_in_t in = {.celsius = (float)celsius,
                    .sensor_fault = sensor_fault,
                    .valve_locked = valve_is_locked(),
                    .overtemp_line_clear = overtemp_line_clear,
                    .abort_cmd = c->abort_pending,
                    .reset_cmd = c->reset_pending,
                    .dt_ms = ROCKET_TIMING_CONTROL_PERIOD_MS};
  in.profile_target = profile_target_at(c->live, mission_clock_now_ds(), &in.has_profile_point);
  c->abort_pending = false;
  c->reset_pending = false;
  const engine_out_t out = engine_step(&c->engine, &in);
  valve_set(out.thrust_pct);
  fuel_step(&c->fuel, out.thrust_pct, FLOW_G_PER_S, ROCKET_TIMING_CONTROL_PERIOD_MS);
  c->cycles = (c->cycles + 1U) % (uint32_t)CYCLES_PER_SUMMARY;
  const bool summarised = c->cycles == 0U;
  if (summarised) {
    control_summarise(c, sensor_fault, out.thrust_pct, summary);
  }
  return summarised;
}
