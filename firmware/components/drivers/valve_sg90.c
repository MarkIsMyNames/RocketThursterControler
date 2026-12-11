#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

#include "driver/gpio.h"
#include "driver/ledc.h"
#include "freertos/FreeRTOS.h"
#include "pins.h"
#include "safe_assert.h"
#include "valve.h"

enum {
  VALVE_GPIO = PIN_VALVE,
  VALVE_PWM_HZ = 50,
  VALVE_PERIOD_US = 20000,
  VALVE_CLOSED_US = 1000,
  VALVE_OPEN_US = 2000,
  VALVE_MAX_PCT = 100,
  VALVE_DUTY_FULL = 16384,
};
_Static_assert(VALVE_DUTY_FULL == (1U << LEDC_TIMER_14_BIT), "duty scale must match the 14-bit timer");

_Static_assert(GPIO_IS_VALID_OUTPUT_GPIO(VALVE_GPIO), "valve pin must be an output");

static portMUX_TYPE valve_mux = portMUX_INITIALIZER_UNLOCKED;
static atomic_bool locked;

static uint32_t duty_for_pct(uint8_t pct) {
  CHECK(pct <= VALVE_MAX_PCT);
  const uint32_t pulse_us = VALVE_CLOSED_US + ((uint32_t)pct * (VALVE_OPEN_US - VALVE_CLOSED_US) / VALVE_MAX_PCT);
  const uint32_t duty = pulse_us * VALVE_DUTY_FULL / VALVE_PERIOD_US;
  CHECK(duty < VALVE_DUTY_FULL);
  return duty;
}

/* caller holds valve_mux so a lock can't slip between check and write */
static void write_duty(uint32_t duty) {
  CHECK(duty < VALVE_DUTY_FULL);
  const esp_err_t set = ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, duty);
  CHECK(set == ESP_OK);
  const esp_err_t updated = ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
  CHECK(updated == ESP_OK);
}

bool valve_init(void) {
  const ledc_timer_config_t timer = {.speed_mode = LEDC_LOW_SPEED_MODE,
                                     .duty_resolution = LEDC_TIMER_14_BIT,
                                     .timer_num = LEDC_TIMER_0,
                                     .freq_hz = VALVE_PWM_HZ,
                                     .clk_cfg = LEDC_AUTO_CLK};
  const ledc_channel_config_t channel = {.gpio_num = VALVE_GPIO,
                                         .speed_mode = LEDC_LOW_SPEED_MODE,
                                         .channel = LEDC_CHANNEL_0,
                                         .timer_sel = LEDC_TIMER_0,
                                         .duty = duty_for_pct(0U),
                                         .hpoint = 0};
  CHECK(!atomic_load(&locked));
  CHECK(channel.duty < VALVE_DUTY_FULL);
  if (ledc_timer_config(&timer) != ESP_OK) {
    return false;
  }
  return ledc_channel_config(&channel) == ESP_OK;
}

void valve_set(uint8_t pct) {
  CHECK(pct <= VALVE_MAX_PCT);
  const uint32_t duty = duty_for_pct(pct);
  CHECK(duty < VALVE_DUTY_FULL);
  taskENTER_CRITICAL(&valve_mux);
  if (!atomic_load(&locked)) {
    write_duty(duty);
  }
  taskEXIT_CRITICAL(&valve_mux);
}

void valve_lock(void) {
  const uint32_t duty = duty_for_pct(0U);
  CHECK(duty < VALVE_DUTY_FULL);
  CHECK(duty > 0U);
  taskENTER_CRITICAL(&valve_mux);
  atomic_store(&locked, true);
  write_duty(duty);
  taskEXIT_CRITICAL(&valve_mux);
}

/* only safety locks and unlocks, so the valve is locked here */
void valve_unlock(void) {
  const uint32_t held_duty = ledc_get_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
  CHECK(held_duty == duty_for_pct(0U));
  const bool was_locked = atomic_exchange(&locked, false);
  CHECK(was_locked);
}

void valve_fail_safe(void) {
  const uint32_t closed = (uint32_t)VALVE_CLOSED_US * VALVE_DUTY_FULL / VALVE_PERIOD_US;
  (void)ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, closed);
  (void)ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

bool valve_is_locked(void) { return atomic_load(&locked); }
