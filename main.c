#include "FreeRTOS.h"
#include "task.h"
#include "../xv6/amp_shared.h"

static TaskHandle_t amp_task_handle = NULL;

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

    if (cause == ((1UL << 63) | 3UL)) {
        /* 先清除硬件中断源。 */
        *(volatile unsigned int *)AMP_MSIP_HART1 = 0U;
        __asm__ volatile ("fence iorw, iorw" ::: "memory");

        ipi_debug[0]++;

        configASSERT(amp_task_handle != NULL);

        BaseType_t higher_priority_task_woken = pdFALSE;

        /* 中断上下文必须使用 FromISR 版本。 */
        vTaskNotifyGiveFromISR(
            amp_task_handle,
            &higher_priority_task_woken
        );

        /*
         * 如果唤醒了更高优先级任务，
         * 请求在退出中断时运行它。
         */
        portYIELD_FROM_ISR(higher_priority_task_woken);
        return;
    }

    /* 未支持的中断：保留原因，停住以便调试。 */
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

    configASSERT(amp_task_handle != NULL);

    /*
     * 任务和句柄均已就绪，再开启机器软件中断。
     * 不要在这里清除 MSIP，以免丢掉启动期间到达的请求。
     */
    __asm__ volatile ("csrsi mie, 8" ::: "memory");

    for (;;) {
        uint32_t notifications =
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

        if (notifications != 0) {
            /*
             * 这个计数现在表示消费通知后执行处理的次数，
             * 不再是每 500 ms 增长的心跳。
             */
            rtos_status[1]++;

            amp_poll();
        }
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

    result = xTaskCreate(
        task_a,
        "amp",
        512,
        NULL,
        2,
        &amp_task_handle
    );
    configASSERT(result == pdPASS);

    configASSERT(result == pdPASS);

    result = xTaskCreate(task_b, "taskB", 512, NULL, 1, NULL);
    configASSERT(result == pdPASS);

    vTaskStartScheduler();

    app_assert_failed(__FILE__, __LINE__);
    return 0;
}