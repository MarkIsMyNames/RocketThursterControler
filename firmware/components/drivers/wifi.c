#include "wifi.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "safe_assert.h"
#include "sdkconfig.h"

static const char TAG[] = "wifi";
static const char WIFI_SSID[] = CONFIG_ROCKET_WIFI_SSID;
static const char WIFI_PASSWORD[] = CONFIG_ROCKET_WIFI_PASSWORD;

/* the station config fields need no NUL when full */
_Static_assert(sizeof WIFI_SSID - 1U <= sizeof(((wifi_sta_config_t*)0)->ssid), "Wi-Fi SSID too long");
_Static_assert(sizeof WIFI_PASSWORD - 1U <= sizeof(((wifi_sta_config_t*)0)->password), "Wi-Fi password too long");

/* ESP-IDF event callback (allowlisted): start and every drop -> connect again */
/* ESP_LOGW expands to nested branches, so it stays out of the event handler's complexity */
static void warn_connect_failed(esp_err_t err) {
  CHECK(err != ESP_OK);
  const char* name = esp_err_to_name(err);
  CHECK(name != NULL);
  ESP_LOGW(TAG, "connect failed: %s", name);
}

static void on_wifi_event(void* arg, esp_event_base_t base, int32_t id, void* data) {
  CHECK(base == WIFI_EVENT);
  CHECK(arg == NULL);
  (void)data;
  if (id == WIFI_EVENT_STA_START || id == WIFI_EVENT_STA_DISCONNECTED) {
    const esp_err_t err = esp_wifi_connect();
    if (err != ESP_OK) {
      warn_connect_failed(err);
    }
  }
}

static bool wifi_configure(void) {
  wifi_config_t cfg;
  (void)memset(&cfg, 0, sizeof cfg);
  (void)memcpy(cfg.sta.ssid, WIFI_SSID, sizeof WIFI_SSID - 1U);
  (void)memcpy(cfg.sta.password, WIFI_PASSWORD, sizeof WIFI_PASSWORD - 1U);
  CHECK(cfg.sta.ssid[0] != 0U);
  wifi_mode_t mode = WIFI_MODE_NULL;
  const esp_err_t initialised = esp_wifi_get_mode(&mode);
  CHECK(initialised == ESP_OK);
  return esp_wifi_set_mode(WIFI_MODE_STA) == ESP_OK && esp_wifi_set_config(WIFI_IF_STA, &cfg) == ESP_OK;
}

bool wifi_start(void) {
  const esp_err_t netif = esp_netif_init();
  CHECK(netif == ESP_OK);
  const esp_err_t loop = esp_event_loop_create_default();
  CHECK(loop == ESP_OK);
  if (esp_netif_create_default_wifi_sta() == NULL) {
    return false;
  }
  const wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
  if (esp_wifi_init(&init) != ESP_OK) {
    return false;
  }
  if (esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_wifi_event, NULL) != ESP_OK) {
    return false;
  }
  if (!wifi_configure()) {
    return false;
  }
  ESP_LOGI(TAG, "starting station");
  return esp_wifi_start() == ESP_OK;
}
