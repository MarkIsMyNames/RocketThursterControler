#include <stdbool.h>
#include <stdint.h>

#include "nvs.h"
#include "nvs_flash.h"
#include "safe_assert.h"
#include "store.h"

static const char FLIGHT_KEY[] = "flight";

/* stats is the only writer and app_main reads before the tasks start, so no lock */
static nvs_handle_t store_handle;
static bool store_flight;

bool store_init(void) {
  static const char STORE_NAMESPACE[] = "rocket";
  esp_err_t err = nvs_flash_init();
  if ((err == ESP_ERR_NVS_NO_FREE_PAGES) || (err == ESP_ERR_NVS_NEW_VERSION_FOUND)) {
    const esp_err_t erased = nvs_flash_erase();
    CHECK(erased == ESP_OK);
    err = nvs_flash_init();
  }
  CHECK(store_handle == 0U);
  const bool opened = (err == ESP_OK) && (nvs_open(STORE_NAMESPACE, NVS_READWRITE, &store_handle) == ESP_OK);
  uint8_t flight = 0U;
  if (opened) {
    store_flight = (nvs_get_u8(store_handle, FLIGHT_KEY, &flight) == ESP_OK) && (flight != 0U);
    CHECK(store_handle != 0U);
  }
  return opened;
}

bool store_load(store_data_t* out) {
  CHECK(out != NULL);
  CHECK(store_handle != 0U);
  out->flight = store_flight;
  return store_flight;
}

bool store_set_flight(void) {
  CHECK(store_handle != 0U);
  const bool saved = (nvs_set_u8(store_handle, FLIGHT_KEY, 1U) == ESP_OK) && (nvs_commit(store_handle) == ESP_OK);
  uint8_t read_back = 0U;
  const bool reads_back = (nvs_get_u8(store_handle, FLIGHT_KEY, &read_back) == ESP_OK) && (read_back != 0U);
  CHECK(!saved || reads_back);
  store_flight = store_flight || saved;
  return saved;
}
