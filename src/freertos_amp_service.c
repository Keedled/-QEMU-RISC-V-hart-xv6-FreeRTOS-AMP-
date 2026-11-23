#include "amp_protocol.h"

/*
 * Run this from a FreeRTOS service task.  The hart-0 MSIP handler only needs
 * to wake this task; all shared-memory processing remains in task context.
 */
void freertos_amp_service_task(struct amp_service *service,
                               amp_wait_fn wait, void *wait_arg)
{
    for (;;) {
        if (amp_service_poll(service) <= 0 && wait)
            wait(wait_arg);
    }
}
