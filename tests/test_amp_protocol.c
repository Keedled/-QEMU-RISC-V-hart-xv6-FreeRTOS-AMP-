#include "amp_protocol.h"
#include <assert.h>
#include <stdio.h>

static struct amp_service service;
static int calls;

static int handler(uint32_t opcode, uint32_t arg0, uint32_t arg1,
                   uint32_t *response0, uint32_t *response1, void *arg)
{
    (void)arg;
    calls++;
    if (opcode == 99)
        return -7;
    *response0 = arg0 + arg1;
    *response1 = opcode;
    return 0;
}

static void run_service(void *arg)
{
    (void)arg;
    amp_service_poll(&service);
}

static void no_service(void *arg)
{
    (void)arg;
}

int main(void)
{
    struct amp_shared shared;
    struct amp_client client = {0};
    uint32_t value, response1;

    amp_shared_init(&shared);
    service.shared = &shared;
    service.handler = handler;
    client.shared = &shared;
    client.notify_service = run_service;

    assert(amp_client_call(&client, AMP_OP_USER, 4, 5, &value, &response1,
                           10) == 0);
    assert(value == 9 && response1 == AMP_OP_USER && calls == 1);
    assert(amp_client_call(&client, 99, 0, 0, &value, &response1, 10) == -7);
    client.notify_service = no_service;
    assert(amp_client_call(&client, AMP_OP_PING, 0, 0, &value, &response1, 2)
           == -2);
    puts("AMP protocol tests passed");
    return 0;
}
