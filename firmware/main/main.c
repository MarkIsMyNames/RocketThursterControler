#include <stdbool.h>
#include <stddef.h>

#include "fuel_level.h"
#include "link.h"
#include "link_logic.h"
#include "protocol.h"
#include "ring.h"
#include "rocket_tasks.h"
#include "rtc_state.h"
#include "safe_assert.h"
#include "sdkconfig.h"
#include "status.h"
#include "store.h"
#include "temp_source.h"
#include "valve.h"

enum {
  STATUS_DEPTH = CONFIG_ROCKET_QUEUE_STATUS,
  FRAME_DEPTH = CONFIG_ROCKET_QUEUE_FRAME,
  COMMAND_DEPTH = CONFIG_ROCKET_QUEUE_COMMAND,
  RESULT_DEPTH = CONFIG_ROCKET_QUEUE_RESULT
};

_Static_assert((STATUS_DEPTH & (STATUS_DEPTH - 1)) == 0, "status queue depth must be a power of two");
_Static_assert((FRAME_DEPTH & (FRAME_DEPTH - 1)) == 0, "frame queue depth must be a power of two");
_Static_assert((COMMAND_DEPTH & (COMMAND_DEPTH - 1)) == 0, "command queue depth must be a power of two");
_Static_assert((RESULT_DEPTH & (RESULT_DEPTH - 1)) == 0, "result queue depth must be a power of two");

static void start_drivers(void) {
  rtc_state_boot();
  const bool valve_ready = valve_init();
  CHECK(valve_ready);
  const bool temp_ready = temp_init();
  CHECK(temp_ready);
  const bool fuel_level_ready = fuel_level_init();
  CHECK(fuel_level_ready);
}

static void start_queues(ring_t* status_q, ring_t* frame_q, ring_t* cmd_q, ring_t* result_q) {
  static uint8_t result_storage[RESULT_DEPTH * sizeof(profile_result_t)];
  static uint8_t cmd_storage[COMMAND_DEPTH * sizeof(frame_t)];
  static uint8_t frame_storage[FRAME_DEPTH * sizeof(down_frame_t)];
  static uint8_t status_storage[STATUS_DEPTH * sizeof(status_summary_t)];
  CHECK((status_q != NULL) && (frame_q != NULL));
  CHECK((cmd_q != NULL) && (result_q != NULL));
  ring_init(status_q, status_storage, sizeof(status_summary_t), STATUS_DEPTH, RING_FULL_DROP_OLDEST);
  ring_init(frame_q, frame_storage, sizeof(down_frame_t), FRAME_DEPTH, RING_FULL_DROP_OLDEST);
  ring_init(cmd_q, cmd_storage, sizeof(frame_t), COMMAND_DEPTH, RING_FULL_REJECT);
  ring_init(result_q, result_storage, sizeof(profile_result_t), RESULT_DEPTH, RING_FULL_DROP_OLDEST);
}

/* ESP-IDF calls app_main and declares it nowhere a project can include */
void app_main(void);

/* drivers, queues, then the link (Wi-Fi needs NVS from store_init), then tasks; ISRs last */
void app_main(void) {
  /* queues live for the whole run; tasks get pointers */
  static ring_t status_q;
  static ring_t frame_q;
  static ring_t cmd_q;
  static ring_t result_q;
  start_drivers();
  const bool store_ready = store_init();
  CHECK(store_ready);
  store_data_t saved = {.flight = false};
  (void)store_load(&saved);
  start_queues(&status_q, &frame_q, &cmd_q, &result_q);
  const bool link_ready = link_init();
  CHECK(link_ready);
  supervisor_task_create();
  TaskHandle_t stats = stats_task_create(&status_q, &frame_q, saved.flight);
  TaskHandle_t control = control_task_create(&cmd_q, &result_q, &status_q, &saved);
  link_task_create(&cmd_q, &result_q, &frame_q);
  TaskHandle_t safety = safety_task_create(stats);
  TaskHandle_t fuel = fuel_task_create(stats);
  /* FLIGHT already saved: liftoff stays unarmed */
  isr_install(saved.flight ? NULL : control, safety, fuel);
}
