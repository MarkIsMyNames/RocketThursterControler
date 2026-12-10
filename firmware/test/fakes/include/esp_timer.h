#ifndef ESP_TIMER_H
#define ESP_TIMER_H

#include <stdint.h>

/* host stand-in for ESP-IDF's esp_timer: microseconds since boot */
int64_t esp_timer_get_time(void);

#endif
