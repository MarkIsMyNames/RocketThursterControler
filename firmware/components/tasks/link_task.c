#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "alive_bits.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "link.h"
#include "link_logic.h"
#include "protocol.h"
#include "ring.h"
#include "rocket_tasks.h"
#include "rtc_state.h"
#include "safe_assert.h"
#include "sdkconfig.h"

/* recv timeout well under 1 s, so the alive bit is set every loop */
enum { LINK_PRIO = 12, LINK_CORE = 0, LINK_STACK = 6144, RECV_TIMEOUT_MS = 100 };

typedef struct {
  ring_t* cmd_q;
  ring_t* result_q;
  ring_t* frame_q;
  link_logic_t logic;
  uint8_t rx[PROTO_MAX_RX];
  frame_t out;
} link_state_t;

/* n is 0 or 1: link_logic writes at most one reply */
static void link_queue_out(link_state_t* s, size_t n) {
  CHECK((s != NULL) && (s->frame_q != NULL));
  CHECK(n <= 1U);
  if (n == 1U) {
    down_frame_t down;
    const bool encoded = down_frame_encode(&s->out, &down);
    CHECK(encoded);
    (void)ring_push(s->frame_q, &down);
  }
}

static void link_take_results(link_state_t* s) {
  CHECK(s != NULL);
  CHECK(s->result_q != NULL);
  profile_result_t result;
  for (uint32_t i = 0U; (i < (uint32_t)CONFIG_ROCKET_QUEUE_RESULT) && ring_pop(s->result_q, &result); i++) {
    link_queue_out(s, link_logic_on_result(&s->logic, &result, &s->out, 1U));
  }
}

static void link_run(void* arg) {
  CHECK(arg != NULL);
  link_state_t* s = (link_state_t*)arg;
  CHECK((s->cmd_q != NULL) && (s->frame_q != NULL));
  for (;;) {
    const size_t len = link_recv(s->rx, sizeof(s->rx), RECV_TIMEOUT_MS);
    alive_set(ALIVE_LINK);
    if (len > 0U) {
      link_queue_out(s, link_logic_on_rx(&s->logic, s->rx, len, s->cmd_q, &s->out, 1U));
    }
    link_take_results(s);
    link_logic_pump_tx(&s->logic, s->frame_q);
  }
}

void link_task_create(ring_t* cmd_q, ring_t* result_q, ring_t* frame_q) {
  static link_state_t link_state;
  static StackType_t link_stack[LINK_STACK];
  static StaticTask_t link_tcb;
  CHECK((cmd_q != NULL) && (result_q != NULL) && (frame_q != NULL));
  CHECK((cmd_q->elem == sizeof(frame_t)) && (frame_q->elem == sizeof(down_frame_t)));
  link_logic_init(&link_state.logic, rtc_state_command_ids());
  link_state.cmd_q = cmd_q;
  link_state.result_q = result_q;
  link_state.frame_q = frame_q;
  TaskHandle_t task = xTaskCreateStaticPinnedToCore(link_run, "link", LINK_STACK, &link_state, LINK_PRIO, link_stack,
                                                    &link_tcb, LINK_CORE);
  CHECK(task != NULL);
}
