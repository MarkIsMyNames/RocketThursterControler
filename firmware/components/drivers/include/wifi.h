#ifndef WIFI_H
#define WIFI_H

#include <stdbool.h>

/* joins the Kconfig network as a station and rejoins after every drop; needs store_init (NVS) first */
bool wifi_start(void);

#endif
