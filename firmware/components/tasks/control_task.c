#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "alive_bits.h"
#include "control_logic.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "link_logic.h"
#include "ring.h"
#include "rocket_tasks.h"
#include "rtc_state.h"
#include "safe_assert.h"
#include "sdkconfig.h"
#include "status.h"

enum { CONTROL_PRIO = 20, CONTROL_CORE = 1, CONTROL_STACK = 4096 };

typedef struct {
  ring_t* cmd_q;
  ring_t* result_q;
  ring_t* status_q;
  control_t control;
} control_state_t;

/* one command per cycle, so a new profile is swapped in at the start of a cycle */
static void control_take_command(control_state_t* q) {
  /* static: a SET_PROFILE frame is too big for the stack */
  static frame_t control_cmd;
  CHECK(q != NULL);
  CHECK((q->cmd_q != NULL) && (q->result_q != NULL));
  profile_result_t result = {.id = 0U, .accepted = false, .points = 0U};
  if (ring_pop(q->cmd_q, &control_cmd) && control_on_command(&q->control, &control_cmd, &result)) {
    (void)ring_push(q->result_q, &result);
  }
}

static void control_cycle(control_state_t* q) {
  CHECK(q != NULL);
  CHECK(q->status_q != NULL);
  if (ulTaskNotifyTake(pdTRUE, 0) > 0U) {
    control_liftoff(&q->control);
  }
  control_take_command(q);
  bool line_clear = true;
  if (overtemp_line_tripped()) {
    line_clear = false;
  }
  status_summary_t summary;
  if (control_step(&q->control, line_clear, &summary)) {
    (void)ring_push(q->status_q, &summary);
    alive_set(ALIVE_CONTROL);
  }
  rtc_state_save();
}

static void control_run(void* arg) {
  CHECK(arg != NULL);
  control_state_t* q = (control_state_t*)arg;
  CHECK(q->cmd_q != NULL);
  TickType_t wake = xTaskGetTickCount();
  for (;;) {
    vTaskDelayUntil(&wake, pdMS_TO_TICKS(CONFIG_ROCKET_TIMING_CONTROL_PERIOD_MS));
    control_cycle(q);
  }
}

TaskHandle_t control_task_create(ring_t* cmd_q, ring_t* result_q, ring_t* status_q, const store_data_t* saved) {
  static control_state_t control_state;
  static StackType_t control_stack[CONTROL_STACK];
  static StaticTask_t control_tcb;
  CHECK((cmd_q != NULL) && (result_q != NULL) && (status_q != NULL));
  CHECK(saved != NULL);
  control_init(&control_state.control, rtc_state_profile(), saved, rtc_state_command_ids());
  control_state.cmd_q = cmd_q;
  control_state.result_q = result_q;
  control_state.status_q = status_q;
  TaskHandle_t task = xTaskCreateStaticPinnedToCore(control_run, "control", CONTROL_STACK, &control_state, CONTROL_PRIO,
                                                    control_stack, &control_tcb, CONTROL_CORE);
  CHECK(task != NULL);
  return task;
}
