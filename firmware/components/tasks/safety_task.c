#include <stdbool.h>
#include <stdint.h>

#include "alive_bits.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "rocket_tasks.h"
#include "safe_assert.h"
#include "safety_recheck.h"
#include "sdkconfig.h"
#include "stats_events.h"
#include "valve.h"

enum { SAFETY_PRIO = 24, SAFETY_CORE = 1, SAFETY_STACK = 2048, ALIVE_PERIOD_MS = 1000 };

static void safety_lock(TaskHandle_t stats) {
  CHECK(stats != NULL);
  (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
  valve_lock();
  CHECK(valve_is_locked());
  alive_watch(ALIVE_SAFETY);
  (void)xTaskNotify(stats, STATS_EVENT_SHUTDOWN, eSetBits);
}

/* true once unlocked */
static bool safety_hold(TaskHandle_t stats, uint32_t locked_s) {
  CHECK((stats != NULL) && (locked_s > 0U));
  CHECK(valve_is_locked());
  vTaskDelay(pdMS_TO_TICKS(ALIVE_PERIOD_MS));
  alive_set(ALIVE_SAFETY);
  bool unlocked =
      safety_recheck_due(locked_s, CONFIG_ROCKET_TEMPERATURE_CRITICAL_RECHECK_S) && !overtemp_line_tripped();
  if (unlocked) {
    valve_unlock();
    /* edges from the locked period are stale; the line is read again after the drain, so none is missed */
    (void)ulTaskNotifyTake(pdTRUE, 0);
    unlocked = !overtemp_line_tripped();
    if (!unlocked) {
      valve_lock();
    }
  }
  if (unlocked) {
    alive_unwatch(ALIVE_SAFETY);
    (void)xTaskNotify(stats, STATS_EVENT_RECOVERED, eSetBits);
  }
  return unlocked;
}

static void safety_run(void* arg) {
  CHECK(arg != NULL);
  TaskHandle_t stats = (TaskHandle_t)arg;
  bool locked = false;
  uint32_t locked_s = 0U;
  for (;;) {
    if (!locked) {
      safety_lock(stats);
      locked = true;
      locked_s = 0U;
    } else {
      locked_s++;
      CHECK(locked_s > 0U);
      locked = !safety_hold(stats, locked_s);
    }
  }
}

TaskHandle_t safety_task_create(TaskHandle_t stats) {
  static StackType_t safety_stack[SAFETY_STACK];
  static StaticTask_t safety_tcb;
  CHECK(stats != NULL);
  TaskHandle_t task = xTaskCreateStaticPinnedToCore(safety_run, "safety", SAFETY_STACK, stats, SAFETY_PRIO,
                                                    safety_stack, &safety_tcb, SAFETY_CORE);
  CHECK(task != NULL);
  return task;
}
