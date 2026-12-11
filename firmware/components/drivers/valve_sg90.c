#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

#include "driver/gpio.h"
#include "driver/ledc.h"
#include "freertos/FreeRTOS.h"
#include "iot_servo.h"
#include "pins.h"
#include "safe_assert.h"
#include "valve.h"

/* the servo's angle range is the valve's percent range, so a percent is written as its angle */
enum {
  VALVE_GPIO = PIN_VALVE,
  VALVE_PWM_HZ = 50,
  VALVE_CLOSED_US = 1000,
  VALVE_OPEN_US = 2000,
  VALVE_MAX_PCT = 100,
};

_Static_assert(GPIO_IS_VALID_OUTPUT_GPIO(VALVE_GPIO), "valve pin must be an output");

static portMUX_TYPE valve_mux = portMUX_INITIALIZER_UNLOCKED;
static atomic_bool locked;
/* the servo and the percent last written to it; written only under valve_mux */
static struct {
  servo_handle_t servo;
  uint8_t pct;
} valve;

/* caller holds valve_mux so a lock can't slip between check and write */
static void write_pct(uint8_t pct) {
  CHECK(pct <= VALVE_MAX_PCT);
  CHECK(valve.servo != NULL);
  const esp_err_t written = iot_servo_write_angle(valve.servo, (float)pct);
  CHECK(written == ESP_OK);
  valve.pct = pct;
}

bool valve_init(void) {
  const servo_config_t config = {.max_angle = VALVE_MAX_PCT,
                                 .min_width_us = VALVE_CLOSED_US,
                                 .max_width_us = VALVE_OPEN_US,
                                 .freq = VALVE_PWM_HZ,
                                 .speed_mode = LEDC_LOW_SPEED_MODE,
                                 .timer_number = LEDC_TIMER_0,
                                 .channel = LEDC_CHANNEL_0,
                                 .gpio_num = VALVE_GPIO};
  CHECK(!atomic_load(&locked));
  CHECK(valve.servo == NULL);
  const bool ready = iot_servo_new(&config, &valve.servo) == ESP_OK;
  if (ready) {
    taskENTER_CRITICAL(&valve_mux);
    write_pct(0U);
    taskEXIT_CRITICAL(&valve_mux);
  }
  return ready;
}

void valve_set(uint8_t pct) {
  CHECK(pct <= VALVE_MAX_PCT);
  CHECK(valve.servo != NULL);
  taskENTER_CRITICAL(&valve_mux);
  if (!atomic_load(&locked)) {
    write_pct(pct);
  }
  taskEXIT_CRITICAL(&valve_mux);
}

void valve_lock(void) {
  CHECK(valve.servo != NULL);
  CHECK(valve.pct <= VALVE_MAX_PCT);
  taskENTER_CRITICAL(&valve_mux);
  atomic_store(&locked, true);
  write_pct(0U);
  taskEXIT_CRITICAL(&valve_mux);
}

/* only safety locks and unlocks, so the valve is locked here */
void valve_unlock(void) {
  CHECK(valve.pct == 0U);
  const bool was_locked = atomic_exchange(&locked, false);
  CHECK(was_locked);
}

/* runs from check_failed, so it takes no lock and checks nothing; before valve_init there's no servo to move */
void valve_fail_safe(void) {
  if (valve.servo != NULL) {
    (void)iot_servo_write_angle(valve.servo, 0.0F);
  }
}

bool valve_is_locked(void) { return atomic_load(&locked); }
