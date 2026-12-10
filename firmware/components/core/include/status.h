#ifndef STATUS_H
#define STATUS_H

#include <stdbool.h>
#include <stdint.h>

/* control -> stats once per second; thrust 0 while the engine is off */
typedef struct {
  uint8_t thrust;
  float max_temp_c;
  uint8_t fuel_pct7;
  bool sensor_fault;
  bool no_profile;
  bool flight;
} status_summary_t;

#endif
