#include "FreeRTOS.h"
#include "task.h"
#include "../xv6/amp_shared.h"

extern void freertos_risc_v_trap_handler(void);

/*
 * 调试状态：
 * [0]：收到的软件中断次数
 * [1]：最近一次中断的 mcause
 */
volatile unsigned long ipi_debug[2];

void freertos_risc_v_application_interrupt_handler(
    unsigned long cause,
    unsigned long epc)
{
    (void)epc;

    ipi_debug[1] = cause;

    /* RV64：最高位为 1 表示中断，原因编号 3 为机器软件中断。 */
    if (cause == ((1UL << 63) | 3UL)) {
        /* 先确认并清除中断源，避免反复进入。 */
        *(volatile unsigned int *)AMP_MSIP_HART1 = 0U;

        __asm__ volatile ("fence iorw, iorw" ::: "memory");

        ipi_debug[0]++;
        return;
    }

    /* 暂不支持的中断：记录原因并停住，便于调试。 */
    for (;;)
        __asm__ volatile ("wfi");
}

/*
 * 调试状态：
 * [0]：运行 FreeRTOS 的 hart ID
 * [1]：任务 A 的计数
 * [2]：任务 B 的计数
 * [3]：断言失败的代码行号，正常情况下为 0
 */
volatile unsigned long rtos_status[4];

void app_assert_failed(const char *file, int line)
{
    (void)file;

    __asm__ volatile ("csrci mstatus, 8" ::: "memory");
    rtos_status[3] = (unsigned long)line;

    for (;;)
        __asm__ volatile ("wfi");
}

static void amp_poll(void)
{
    struct amp_message *msg = AMP_MESSAGE;

    unsigned int state =
        __atomic_load_n(&msg->state, __ATOMIC_ACQUIRE);

    if (state != AMP_REQUEST)
        return;

    unsigned int a = msg->a;
    unsigned int b = msg->b;

    /* 临时测试：每次启动仅对第一个 123 + 456 请求延迟处理。 */
    static int delay_injected = 0;

    if (!delay_injected && a == 123U && b == 456U) {
        delay_injected = 1;
        vTaskDelay(pdMS_TO_TICKS(10000));
    }

    unsigned long hart_id;
    __asm__ volatile (
        "csrr %0, mhartid"
        : "=r"(hart_id)
    );

    msg->result = a + b;
    msg->worker_hart = (unsigned int)hart_id;

    /* 所有响应数据写完后，才发布 RESPONSE 状态。 */
    __atomic_store_n(&msg->state, AMP_RESPONSE, __ATOMIC_RELEASE);
}

static void task_a(void *parameter)
{
    (void)parameter;

    /*
     * 此时调度器已经运行。
     * 设置 mie 的 MSIE 位，允许机器软件中断。
     */
    __asm__ volatile ("csrsi mie, 8" ::: "memory");

    for (;;) {
        rtos_status[1]++;

        amp_poll();

        vTaskDelay(pdMS_TO_TICKS(500));
    }
}
static void task_b(void *parameter)
{
    (void)parameter;

    for (;;) {
        rtos_status[2]++;
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

int main(void)
{
    unsigned long hart_id;

    __asm__ volatile (
        "csrr %0, mhartid"
        : "=r"(hart_id)
    );
    rtos_status[0] = hart_id;

    __asm__ volatile (
        "csrw mtvec, %0"
        :
        : "r"(freertos_risc_v_trap_handler)
        : "memory"
    );

    BaseType_t result;

    result = xTaskCreate(task_a, "taskA", 512, NULL, 1, NULL);
    configASSERT(result == pdPASS);

    result = xTaskCreate(task_b, "taskB", 512, NULL, 1, NULL);
    configASSERT(result == pdPASS);

    vTaskStartScheduler();

    app_assert_failed(__FILE__, __LINE__);
    return 0;
}