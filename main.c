#include "FreeRTOS.h"
#include "task.h"
#include "../xv6/amp_shared.h"

extern void freertos_risc_v_trap_handler(void);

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