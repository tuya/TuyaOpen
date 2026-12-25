#ifndef DESK_BUDDY_MOTION_H
#define DESK_BUDDY_MOTION_H

#include <stdint.h>
#include "tal_semaphore.h"

/* Called by the peripheral task. Its next process call reopens the sensor. */
void desk_buddy_motion_suspend(void);
void desk_buddy_motion_process(uint32_t now_ms, bool data_ready, SEM_HANDLE ready_event);
const char *desk_buddy_motion_label(void);

#endif
