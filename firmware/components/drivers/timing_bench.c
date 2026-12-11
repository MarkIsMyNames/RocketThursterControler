#include <stdio.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "safe_assert.h"
#include "timing.h"

/* about 40 bytes per task line; room for every task with margin */
enum { TIMING_BUFFER_BYTES = 2048, TIMING_MAX_TASKS = 32 };

void timing_report(void) {
  static char timing_buffer[TIMING_BUFFER_BYTES];
  const UBaseType_t tasks = uxTaskGetNumberOfTasks();
  CHECK(tasks <= TIMING_MAX_TASKS);
  vTaskGetRunTimeStats(timing_buffer);
  CHECK(timing_buffer[TIMING_BUFFER_BYTES - 1] == '\0');
  (void)printf("%s", timing_buffer);
}
