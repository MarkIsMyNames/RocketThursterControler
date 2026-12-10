#ifndef ROCKET_TASKS_H
#define ROCKET_TASKS_H

#include <stdbool.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ring.h"
#include "store.h"

/* first: creates the alive event group and takes over the 2 s task watchdog as its only subscriber */
void supervisor_task_create(void);
/* status_q holds status_summary_t, frame_q down_frame_t; flight = FLIGHT already saved */
TaskHandle_t stats_task_create(ring_t* status_q, ring_t* frame_q, bool flight);
/* cmd_q holds frame_t, result_q profile_result_t; liftoff arrives as a task notification */
TaskHandle_t control_task_create(ring_t* cmd_q, ring_t* result_q, ring_t* status_q, const store_data_t* saved);
void link_task_create(ring_t* cmd_q, ring_t* result_q, ring_t* frame_q);
/* stats gets stats_events.h bits */
TaskHandle_t safety_task_create(TaskHandle_t stats);
TaskHandle_t fuel_task_create(TaskHandle_t stats);
/* control NULL leaves liftoff unarmed (FLIGHT already saved); liftoff ISR fires once then stays disabled */
void isr_install(TaskHandle_t control, TaskHandle_t safety, TaskHandle_t fuel);
void isr_fuel_rearm(void);
void isr_fuel_disarm(void);
bool overtemp_line_tripped(void);

#endif
