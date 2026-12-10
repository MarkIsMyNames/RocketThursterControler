#ifndef TEMP_SOURCE_H
#define TEMP_SOURCE_H

#include <stdbool.h>
#include <stdint.h>

bool temp_init(void);
/* false = sensor fault */
bool temp_read(int16_t* celsius);

#endif
