#ifndef STATS_EVENTS_H
#define STATS_EVENTS_H

/* xTaskNotify eSetBits values sent to the stats task */
typedef enum {
  STATS_EVENT_SHUTDOWN = 1U << 0U,
  STATS_EVENT_RECOVERED = 1U << 1U,
  STATS_EVENT_FUEL_LOW = 1U << 2U,
  STATS_EVENT_FUEL_CLEARED = 1U << 3U,
  STATS_EVENT_SAMPLE = 1U << 4U,
} stats_event_t;

#endif
