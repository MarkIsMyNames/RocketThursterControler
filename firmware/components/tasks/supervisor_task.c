#include <stdatomic.h>
#include <stdint.h>

#include "alive_bits.h"
#include "esp_task_wdt.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "rocket_tasks.h"
#include "safe_assert.h"
#include "sdkconfig.h"
#include "supervisor_mask.h"

enum { SUPERVISOR_PRIO = 1, SUPERVISOR_CORE = 0, SUPERVISOR_STACK = 2048 };

static EventGroupHandle_t alive_group;
static atomic_uint_least32_t watched;

void alive_set(alive_bit_t bit) {
  CHECK(alive_group != NULL);
  CHECK((uint32_t)bit != 0U);
  (void)xEventGroupSetBits(alive_group, (EventBits_t)bit);
}

void alive_watch(alive_bit_t bit) {
  CHECK((bit == ALIVE_SAFETY) || (bit == ALIVE_FUEL));
  CHECK(alive_group != NULL);
  (void)atomic_fetch_or(&watched, (uint_least32_t)bit);
  alive_set(bit);
}

void alive_unwatch(alive_bit_t bit) {
  CHECK((bit == ALIVE_SAFETY) || (bit == ALIVE_FUEL));
  CHECK(alive_group != NULL);
  (void)atomic_fetch_and(&watched, ~(uint_least32_t)bit);
  alive_set(bit);
}

static void supervisor_run(void* arg) {
  CHECK(arg == NULL);
  const esp_err_t subscribed = esp_task_wdt_add(NULL);
  CHECK(subscribed == ESP_OK);
  for (;;) {
    const uint32_t required = supervisor_required_bits((uint32_t)atomic_load(&watched));
    const EventBits_t got = xEventGroupWaitBits(alive_group, required, pdTRUE, pdTRUE,
                                                pdMS_TO_TICKS(CONFIG_ROCKET_TIMING_SUPERVISOR_WAIT_MS));
    if (supervisor_all_alive((uint32_t)got, required)) {
      const esp_err_t fed = esp_task_wdt_reset();
      CHECK(fed == ESP_OK);
    }
  }
}

void supervisor_task_create(void) {
  static StackType_t supervisor_stack[SUPERVISOR_STACK];
  static StaticTask_t supervisor_tcb;
  static StaticEventGroup_t alive_storage;
  CHECK(alive_group == NULL);
  const esp_task_wdt_config_t wdt = {
      .timeout_ms = CONFIG_ROCKET_TIMING_WATCHDOG_TIMEOUT_MS, .idle_core_mask = 0U, .trigger_panic = true};
  const esp_err_t reconfigured = esp_task_wdt_reconfigure(&wdt);
  CHECK(reconfigured == ESP_OK);
  alive_group = xEventGroupCreateStatic(&alive_storage);
  CHECK(alive_group != NULL);
  TaskHandle_t task =
      xTaskCreateStaticPinnedToCore(supervisor_run, "supervisor", SUPERVISOR_STACK, NULL, SUPERVISOR_PRIO,
                                    supervisor_stack, &supervisor_tcb, SUPERVISOR_CORE);
  CHECK(task != NULL);
}
