#ifndef ENGINE_H
#define ENGINE_H

#include <stdbool.h>
#include <stdint.h>

#include "thrust.h"

/* 1 s rise window at the 10 ms control cycle */
enum { ENGINE_RISE_WINDOW = 100 };

typedef enum { ENGINE_NOMINAL, ENGINE_OFF, ENGINE_CRITICAL_SHUTDOWN } engine_state_t;

/* fields private to engine.c; public only so callers can allocate it statically */
typedef struct engine {
  bool off;
  slew_t slew;
  float window[ENGINE_RISE_WINDOW];
  uint32_t head;
  uint32_t count;
} engine_t;

typedef struct {
  float celsius;
  bool sensor_fault;
  bool valve_locked;
  bool overtemp_line_clear;
  uint8_t profile_target;
  bool has_profile_point;
  bool abort_cmd;
  bool reset_cmd;
  uint32_t dt_ms;
} engine_in_t;

typedef struct {
  engine_state_t state;
  uint8_t thrust_pct;
  bool reset_accepted;
} engine_out_t;

void engine_init(engine_t* e); /* boots ENGINE_OFF, thrust 0 */
engine_out_t engine_step(engine_t* e, const engine_in_t* in);

#endif
