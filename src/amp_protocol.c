#include "amp_protocol.h"

static void amp_release(void)
{
    __atomic_thread_fence(__ATOMIC_RELEASE);
}

static void amp_acquire(void)
{
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
}

void amp_shared_init(struct amp_shared *shared)
{
    shared->magic = AMP_SHARED_MAGIC;
    shared->version = AMP_SHARED_VERSION;
    shared->sequence = 0;
    shared->opcode = 0;
    shared->arg0 = 0;
    shared->arg1 = 0;
    shared->result = 0;
    shared->response0 = 0;
    shared->response1 = 0;
    amp_release();
    shared->state = AMP_SLOT_IDLE;
}

int amp_client_call(struct amp_client *client, uint32_t opcode, uint32_t arg0,
                    uint32_t arg1, uint32_t *response0, uint32_t *response1,
                    uint32_t timeout)
{
    struct amp_shared *shared;
    uint32_t sequence;

    if (!client || !response0 || !response1 || !client->shared ||
        client->shared->magic != AMP_SHARED_MAGIC ||
        client->shared->version != AMP_SHARED_VERSION ||
        client->shared->state != AMP_SLOT_IDLE || timeout == 0)
        return -1;
    shared = client->shared;
    if (!shared ||
        shared->magic != AMP_SHARED_MAGIC ||
        shared->version != AMP_SHARED_VERSION ||
        shared->state != AMP_SLOT_IDLE || timeout == 0)
        return -1;

    sequence = ++client->next_sequence;
    shared->sequence = sequence;
    shared->opcode = opcode;
    shared->arg0 = arg0;
    shared->arg1 = arg1;
    amp_release();
    shared->state = AMP_SLOT_REQUEST_READY;
    amp_release();
    if (client->notify_service)
        client->notify_service(client->arg);

    while (timeout--) {
        uint32_t state;

        amp_acquire();
        state = shared->state;
        if (state == AMP_SLOT_RESPONSE_READY || state == AMP_SLOT_ERROR) {
            int result = shared->result;
            *response0 = shared->response0;
            *response1 = shared->response1;
            amp_release();
            shared->state = AMP_SLOT_IDLE;
            return result;
        }
        if (client->wait)
            client->wait(client->arg);
    }
    return -2;
}

int amp_service_poll(struct amp_service *service)
{
    struct amp_shared *shared;
    uint32_t response0 = 0;
    uint32_t response1 = 0;
    int result;

    if (!service || !service->shared || !service->handler)
        return -1;
    shared = service->shared;
    amp_acquire();
    if (shared->magic != AMP_SHARED_MAGIC ||
        shared->version != AMP_SHARED_VERSION ||
        shared->state != AMP_SLOT_REQUEST_READY)
        return 0;

    result = service->handler(shared->opcode, shared->arg0, shared->arg1,
                              &response0, &response1, service->arg);
    shared->result = result;
    shared->response0 = response0;
    shared->response1 = response1;
    amp_release();
    shared->state = result < 0 ? AMP_SLOT_ERROR : AMP_SLOT_RESPONSE_READY;
    amp_release();
    if (service->notify_client)
        service->notify_client(service->arg);
    return 1;
}
