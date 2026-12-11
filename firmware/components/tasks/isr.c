#include <stdbool.h>
#include <stdint.h>

#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "fuel_level.h"
#include "pins.h"
#include "rocket_tasks.h"
#include "safe_assert.h"

enum {
  UMBILICAL_GPIO = PIN_UMBILICAL,
  OVERTEMP_GPIO = PIN_OVERTEMP,
  FUEL_GPIO = PIN_FUEL_LEVEL,
  LINE_LOW = 0,
  LINE_HIGH = 1
};

_Static_assert(GPIO_IS_VALID_GPIO(UMBILICAL_GPIO), "umbilical line must be a GPIO");
_Static_assert(GPIO_IS_VALID_GPIO(OVERTEMP_GPIO), "over-temp line must be a GPIO");
_Static_assert(GPIO_IS_VALID_GPIO(FUEL_GPIO), "fuel level line must be a GPIO");

/* both ISRs sit in IRAM through linker.lf (isr is noflash) */
static void notify_isr(void* arg) {
  BaseType_t woken = pdFALSE;
  vTaskNotifyGiveFromISR((TaskHandle_t)arg, &woken);
  portYIELD_FROM_ISR(woken);
}

static void liftoff_isr(void* arg) {
  /* gpio_intr_disable isn't IRAM-safe, so the ISR itself only ever notifies once */
  static bool liftoff_fired;
  if (!liftoff_fired) {
    liftoff_fired = true;
    notify_isr(arg);
  }
}

static void isr_add_line(int gpio, gpio_int_type_t edge, gpio_isr_t isr, TaskHandle_t task) {
  CHECK(GPIO_IS_VALID_GPIO(gpio) && (task != NULL));
  CHECK(((edge == GPIO_INTR_NEGEDGE) || (edge == GPIO_INTR_POSEDGE)) && (isr != NULL));
  const gpio_config_t config = {.pin_bit_mask = 1ULL << (uint32_t)gpio,
                                .mode = GPIO_MODE_INPUT,
                                .pull_up_en = GPIO_PULLUP_ENABLE,
                                .pull_down_en = GPIO_PULLDOWN_DISABLE,
                                .intr_type = edge};
  const esp_err_t configured = gpio_config(&config);
  CHECK(configured == ESP_OK);
  const esp_err_t added = gpio_isr_handler_add(gpio, isr, task);
  CHECK(added == ESP_OK);
}

/* the interrupt is edge-only, so a switch already low wakes the fuel task here instead */
static void fuel_wake_if_low(TaskHandle_t fuel) {
  CHECK(fuel != NULL);
  CHECK(!xPortInIsrContext());
  if (fuel_level_is_low()) {
    (void)xTaskNotifyGive(fuel);
  }
}

void isr_install(TaskHandle_t control, TaskHandle_t safety, TaskHandle_t fuel) {
  CHECK(safety != NULL);
  CHECK(fuel != NULL);
  const esp_err_t installed = gpio_install_isr_service(ESP_INTR_FLAG_IRAM);
  CHECK(installed == ESP_OK);
  isr_add_line(OVERTEMP_GPIO, GPIO_INTR_NEGEDGE, notify_isr, safety);
  isr_add_line(FUEL_GPIO, GPIO_INTR_NEGEDGE, notify_isr, fuel);
  fuel_wake_if_low(fuel);
  if (control != NULL) {
    isr_add_line(UMBILICAL_GPIO, GPIO_INTR_POSEDGE, liftoff_isr, control);
  }
}

void isr_fuel_disarm(void) {
  const esp_err_t disabled = gpio_intr_disable(FUEL_GPIO);
  CHECK(disabled == ESP_OK);
  CHECK(!xPortInIsrContext());
}

/* called by the fuel task itself */
void isr_fuel_rearm(void) {
  const esp_err_t enabled = gpio_intr_enable(FUEL_GPIO);
  CHECK(enabled == ESP_OK);
  TaskHandle_t self = xTaskGetCurrentTaskHandle();
  CHECK(self != NULL);
  fuel_wake_if_low(self);
}

/* line is active low with pull-up */
bool overtemp_line_tripped(void) {
  const int level = gpio_get_level(OVERTEMP_GPIO);
  CHECK(level >= LINE_LOW);
  CHECK(level <= LINE_HIGH);
  return level == LINE_LOW;
}
