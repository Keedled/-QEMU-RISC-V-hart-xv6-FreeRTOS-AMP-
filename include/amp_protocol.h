#ifndef AMP_PROTOCOL_H
#define AMP_PROTOCOL_H

#include <stdint.h>

/*
 * The region is deliberately a plain volatile structure.  It can be placed at
 * the same physical address in both images without requiring a shared heap or
 * an ABI-specific atomic type.
 */
#define AMP_SHARED_MAGIC       0x41504d31u /* "APM1" */
#define AMP_SHARED_VERSION     1u
#define AMP_SHARED_ADDRESS     0x88000000u
#define AMP_SHARED_SIZE        0x1000u
#define AMP_DEFAULT_TIMEOUT    1000000u

enum amp_slot_state {
    AMP_SLOT_IDLE = 0,
    AMP_SLOT_REQUEST_READY = 1,
    AMP_SLOT_RESPONSE_READY = 2,
    AMP_SLOT_ERROR = 3
};

enum amp_opcode {
    AMP_OP_PING = 1,
    AMP_OP_PRINT = 2,
    AMP_OP_USER = 0x100
};

struct amp_shared {
    uint32_t magic;
    uint32_t version;
    volatile uint32_t state;
    volatile uint32_t sequence;
    volatile uint32_t opcode;
    volatile uint32_t arg0;
    volatile uint32_t arg1;
    volatile int32_t result;
    volatile uint32_t response0;
    volatile uint32_t response1;
};

typedef void (*amp_notify_fn)(void *arg);
typedef void (*amp_wait_fn)(void *arg);
typedef int (*amp_service_fn)(uint32_t opcode, uint32_t arg0, uint32_t arg1,
                             uint32_t *response0, uint32_t *response1,
                             void *arg);

struct amp_client {
    struct amp_shared *shared;
    amp_notify_fn notify_service;
    amp_wait_fn wait;
    void *arg;
    uint32_t next_sequence;
};

struct amp_service {
    struct amp_shared *shared;
    amp_notify_fn notify_client;
    amp_service_fn handler;
    void *arg;
};

void amp_shared_init(struct amp_shared *shared);
int amp_client_call(struct amp_client *client, uint32_t opcode, uint32_t arg0,
                    uint32_t arg1, uint32_t *response0, uint32_t *response1,
                    uint32_t timeout);
int amp_service_poll(struct amp_service *service);
void amp_qemu_send_ipi(uint32_t hart);
void amp_qemu_clear_ipi(uint32_t hart);

#endif
