#include <stdbool.h>
#include <stdint.h>

#include "alive_bits.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "fuel_debounce.h"
#include "fuel_level.h"
#include "rocket_tasks.h"
#include "safe_assert.h"
#include "sdkconfig.h"
#include "stats_events.h"

enum { FUEL_PRIO = 6, FUEL_CORE = 0, FUEL_STACK = 2048 };

static void fuel_start_reading(fuel_debounce_t* d) {
  CHECK(d != NULL);
  (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
  isr_fuel_disarm();
  fuel_debounce_init(d, CONFIG_ROCKET_LOW_FUEL_CONFIRM_COUNT);
  CHECK(d->state == FUEL_STATE_UNCONFIRMED);
  alive_watch(ALIVE_FUEL);
}

/* true while still reading */
static bool fuel_read_once(fuel_debounce_t* d, TaskHandle_t stats) {
  CHECK(d != NULL);
  CHECK(stats != NULL);
  vTaskDelay(pdMS_TO_TICKS(CONFIG_ROCKET_LOW_FUEL_READ_PERIOD_MS));
  alive_set(ALIVE_FUEL);
  const fuel_action_t action = fuel_debounce_step(d, fuel_level_is_low());
  bool reading = true;
  switch (action) {
    case FUEL_ACTION_NONE:
      break;
    case FUEL_ACTION_LOW_CONFIRMED:
      (void)xTaskNotify(stats, STATS_EVENT_FUEL_LOW, eSetBits);
      break;
    case FUEL_ACTION_CLEARED:
      (void)xTaskNotify(stats, STATS_EVENT_FUEL_CLEARED, eSetBits);
      reading = false;
      break;
    case FUEL_ACTION_REARM:
      reading = false;
      break;
    default:
      CHECK(false);
      break;
  }
  if (!reading) {
    alive_unwatch(ALIVE_FUEL);
    isr_fuel_rearm();
  }
  return reading;
}

static void fuel_run(void* arg) {
  CHECK(arg != NULL);
  TaskHandle_t stats = (TaskHandle_t)arg;
  fuel_debounce_t debounce = {0};
  bool reading = false;
  for (;;) {
    if (!reading) {
      fuel_start_reading(&debounce);
      reading = true;
    } else {
      CHECK(debounce.confirm_count > 0U);
      reading = fuel_read_once(&debounce, stats);
    }
  }
}

TaskHandle_t fuel_task_create(TaskHandle_t stats) {
  static StackType_t fuel_stack[FUEL_STACK];
  static StaticTask_t fuel_tcb;
  CHECK(stats != NULL);
  TaskHandle_t task =
      xTaskCreateStaticPinnedToCore(fuel_run, "fuel", FUEL_STACK, stats, FUEL_PRIO, fuel_stack, &fuel_tcb, FUEL_CORE);
  CHECK(task != NULL);
  return task;
}
