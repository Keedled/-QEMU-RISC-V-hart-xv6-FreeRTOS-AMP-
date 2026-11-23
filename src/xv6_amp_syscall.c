#include "amp_protocol.h"

/*
 * The xv6 trap handler can call this function after copying syscall arguments
 * from a process.  wait() should execute wfi (or return after the supervisor
 * software interrupt wakes the hart).
 */
int xv6_amp_syscall(struct amp_client *client, uint32_t service,
                    uint32_t arg0, uint32_t arg1, uint32_t *value,
                    uint32_t timeout)
{
    uint32_t unused;

    return amp_client_call(client, service, arg0, arg1, value, &unused,
                           timeout);
}
