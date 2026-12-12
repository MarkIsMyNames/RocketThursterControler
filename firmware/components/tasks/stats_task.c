#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "alive_bits.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/timers.h"
#include "link_logic.h"
#include "mission_clock.h"
#include "ring.h"
#include "rocket_tasks.h"
#include "safe_assert.h"
#include "sdkconfig.h"
#include "stats_builder.h"
#include "stats_events.h"
#include "status.h"
#include "store.h"
#include "timing.h"

enum { STATS_PRIO = 8, STATS_CORE = 0, STATS_STACK = 3072, MS_PER_S = 1000 };
enum { SAMPLE_PERIOD_MS = CONFIG_ROCKET_STATS_SAMPLE_PERIOD_S * MS_PER_S };

_Static_assert(CONFIG_ROCKET_STATS_SAMPLE_PERIOD_S == 1, "STATS samples sit 1 s apart in the frame layout");
_Static_assert(CONFIG_ROCKET_STATS_SAMPLES_PER_FRAME == PROTO_STATS_SAMPLES,
               "samples per frame are fixed by the protocol");

typedef struct {
  ring_t* status_q;
  ring_t* frame_q;
  stats_builder_t builder;
  status_summary_t latest;
  bool low_fuel;
  bool flight_saved;
} stats_state_t;

_Static_assert((uint32_t)ESP_RST_UNKNOWN == (uint32_t)PROTO_RESET_UNKNOWN,
               "DIAG reset reason UNKNOWN must match ESP-IDF");
_Static_assert((uint32_t)ESP_RST_POWERON == (uint32_t)PROTO_RESET_POWERON,
               "DIAG reset reason POWERON must match ESP-IDF");
_Static_assert((uint32_t)ESP_RST_EXT == (uint32_t)PROTO_RESET_EXT, "DIAG reset reason EXT must match ESP-IDF");
_Static_assert((uint32_t)ESP_RST_SW == (uint32_t)PROTO_RESET_SW, "DIAG reset reason SW must match ESP-IDF");
_Static_assert((uint32_t)ESP_RST_PANIC == (uint32_t)PROTO_RESET_PANIC, "DIAG reset reason PANIC must match ESP-IDF");
_Static_assert((uint32_t)ESP_RST_INT_WDT == (uint32_t)PROTO_RESET_INT_WDT,
               "DIAG reset reason INT_WDT must match ESP-IDF");
_Static_assert((uint32_t)ESP_RST_TASK_WDT == (uint32_t)PROTO_RESET_TASK_WDT,
               "DIAG reset reason TASK_WDT must match ESP-IDF");
_Static_assert((uint32_t)ESP_RST_WDT == (uint32_t)PROTO_RESET_WDT, "DIAG reset reason WDT must match ESP-IDF");
_Static_assert((uint32_t)ESP_RST_DEEPSLEEP == (uint32_t)PROTO_RESET_DEEPSLEEP,
               "DIAG reset reason DEEPSLEEP must match ESP-IDF");
_Static_assert((uint32_t)ESP_RST_BROWNOUT == (uint32_t)PROTO_RESET_BROWNOUT,
               "DIAG reset reason BROWNOUT must match ESP-IDF");
_Static_assert((uint32_t)ESP_RST_SDIO == (uint32_t)PROTO_RESET_SDIO, "DIAG reset reason SDIO must match ESP-IDF");
_Static_assert((uint32_t)ESP_RST_USB == (uint32_t)PROTO_RESET_USB, "DIAG reset reason USB must match ESP-IDF");
_Static_assert((uint32_t)ESP_RST_JTAG == (uint32_t)PROTO_RESET_JTAG, "DIAG reset reason JTAG must match ESP-IDF");
_Static_assert((uint32_t)ESP_RST_EFUSE == (uint32_t)PROTO_RESET_EFUSE, "DIAG reset reason EFUSE must match ESP-IDF");
_Static_assert((uint32_t)ESP_RST_PWR_GLITCH == (uint32_t)PROTO_RESET_PWR_GLITCH,
               "DIAG reset reason PWR_GLITCH must match ESP-IDF");
_Static_assert((uint32_t)ESP_RST_CPU_LOCKUP == (uint32_t)PROTO_RESET_CPU_LOCKUP,
               "DIAG reset reason CPU_LOCKUP must match ESP-IDF");

/* FreeRTOS timer callback (allowlisted function pointer) */
static void stats_timer_fired(TimerHandle_t timer) {
  TaskHandle_t task = (TaskHandle_t)pvTimerGetTimerID(timer);
  CHECK(task != NULL);
  CHECK(timer != NULL);
  (void)xTaskNotify(task, STATS_EVENT_SAMPLE, eSetBits);
}

static void stats_send(stats_state_t* s, const frame_t* f) {
  CHECK((s != NULL) && (f != NULL));
  CHECK(s->frame_q != NULL);
  down_frame_t down;
  const bool encoded = down_frame_encode(f, &down);
  CHECK(encoded);
  (void)ring_push(s->frame_q, &down);
}

/* keeps the newest summary; an empty queue repeats the last one */
static void stats_sample(stats_state_t* s) {
  CHECK(s != NULL);
  CHECK(s->status_q != NULL);
  for (uint32_t i = 0U; i < (uint32_t)CONFIG_ROCKET_QUEUE_STATUS; i++) {
    if (!ring_pop(s->status_q, &s->latest)) {
      break;
    }
  }
  frame_t frame;
  const uint8_t flags = stats_flags(s->low_fuel, &s->latest);
  if (stats_builder_add(&s->builder, mission_clock_now_ds(), &s->latest, flags, s->latest.flight, &frame)) {
    stats_send(s, &frame);
    timing_print();
  }
  if (s->latest.flight && !s->flight_saved) {
    s->flight_saved = store_set_flight();
  }
}

static void stats_run(void* arg) {
  CHECK(arg != NULL);
  stats_state_t* s = (stats_state_t*)arg;
  CHECK(s->frame_q != NULL);
  const frame_t diag = {.type = FRAME_DIAG, .body.diag.reason = (uint8_t)esp_reset_reason()};
  stats_send(s, &diag);
  for (;;) {
    uint32_t events = 0U;
    (void)xTaskNotifyWait(0U, UINT32_MAX, &events, portMAX_DELAY);
    if ((events & (uint32_t)STATS_EVENT_FUEL_LOW) != 0U) {
      s->low_fuel = true;
    }
    if ((events & (uint32_t)STATS_EVENT_FUEL_CLEARED) != 0U) {
      s->low_fuel = false;
    }
    if ((events & (uint32_t)STATS_EVENT_SAMPLE) != 0U) {
      alive_set(ALIVE_STATS);
      stats_sample(s);
    }
  }
}

TaskHandle_t stats_task_create(ring_t* status_q, ring_t* frame_q, bool flight) {
  static stats_state_t stats;
  static StaticTimer_t stats_timer_storage;
  static StackType_t stats_stack[STATS_STACK];
  static StaticTask_t stats_tcb;
  CHECK((status_q != NULL) && (frame_q != NULL));
  CHECK(frame_q->elem == sizeof(down_frame_t));
  /* either phase is valid */
  (void)flight;
  stats_builder_init(&stats.builder);
  stats.status_q = status_q;
  stats.frame_q = frame_q;
  stats.latest = (status_summary_t){.no_profile = true, .flight = flight, .fuel_pct7 = 0U};
  stats.flight_saved = flight;
  TaskHandle_t task = xTaskCreateStaticPinnedToCore(stats_run, "stats", STATS_STACK, &stats, STATS_PRIO, stats_stack,
                                                    &stats_tcb, STATS_CORE);
  CHECK(task != NULL);
  TimerHandle_t timer = xTimerCreateStatic("stats", pdMS_TO_TICKS(SAMPLE_PERIOD_MS), pdTRUE, task, stats_timer_fired,
                                           &stats_timer_storage);
  CHECK(timer != NULL);
  const BaseType_t started = xTimerStart(timer, 0);
  CHECK(started == pdPASS);
  return task;
}
