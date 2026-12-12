#include <stdbool.h>

#include "driver/gpio.h"
#include "fuel_level.h"
#include "pins.h"
#include "safe_assert.h"

enum { FUEL_LEVEL_GPIO = PIN_FUEL_LEVEL, LEVEL_LOW = 0, LEVEL_HIGH = 1 };

_Static_assert(GPIO_IS_VALID_GPIO(FUEL_LEVEL_GPIO), "fuel level pin must be a GPIO");

bool fuel_level_init(void) {
  const gpio_config_t config = {.pin_bit_mask = 1ULL << (uint32_t)FUEL_LEVEL_GPIO,
                                .mode = GPIO_MODE_INPUT,
                                .pull_up_en = GPIO_PULLUP_ENABLE,
                                .pull_down_en = GPIO_PULLDOWN_DISABLE,
                                .intr_type = GPIO_INTR_DISABLE};
  const esp_err_t configured = gpio_config(&config);
  CHECK((configured == ESP_OK) || (configured == ESP_ERR_INVALID_ARG));
  const bool ok = configured == ESP_OK;
  CHECK(!ok || (gpio_get_level(FUEL_LEVEL_GPIO) <= LEVEL_HIGH));
  return ok;
}

/* switch is active low with pull-up */
bool fuel_level_is_low(void) {
  const int level = gpio_get_level(FUEL_LEVEL_GPIO);
  CHECK(level >= LEVEL_LOW);
  CHECK(level <= LEVEL_HIGH);
  return level == LEVEL_LOW;
}
