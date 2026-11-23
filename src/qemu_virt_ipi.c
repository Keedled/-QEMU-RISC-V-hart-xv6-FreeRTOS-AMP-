#include "amp_protocol.h"

#define AMP_CLINT_MSIP_BASE 0x02000000u
#define AMP_CLINT_MSIP_STRIDE 4u

static volatile uint32_t *amp_msip(uint32_t hart)
{
    return (volatile uint32_t *)(uintptr_t)
        (AMP_CLINT_MSIP_BASE + hart * AMP_CLINT_MSIP_STRIDE);
}

void amp_qemu_send_ipi(uint32_t hart)
{
    *amp_msip(hart) = 1;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
}

void amp_qemu_clear_ipi(uint32_t hart)
{
    *amp_msip(hart) = 0;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
}
