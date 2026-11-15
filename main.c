#include "FreeRTOS.h"
#include "task.h"
#include "uart.h"

extern void freertos_risc_v_trap_handler(void);

struct task_args {
    const char *name;
    unsigned int period_ms;
};

static const struct task_args args_a = {"A", 500};
static const struct task_args args_b = {"B", 1000};

void app_assert_failed(const char *file, int line)
{
    __asm__ volatile ("csrci mstatus, 8");

    uart_puts("ASSERT: ");
    uart_puts(file);
    uart_puts(":");
    uart_put_uint((unsigned long)line);
    uart_puts("\n");

    for (;;)
        __asm__ volatile ("wfi");
}

static void print_task(void *parameter)
{
    const struct task_args *args = parameter;
    unsigned long count = 0;

    for (;;) {
        /*
         * 为这个简单演示保护一整行输出。
         * 临界区内只做短输出，不调用延时函数。
         */
        taskENTER_CRITICAL();

        uart_puts("Task ");
        uart_puts(args->name);
        uart_puts(" count=");
        uart_put_uint(++count);
        uart_puts(" tick=");
        uart_put_uint((unsigned long)xTaskGetTickCount());
        uart_puts("\n");

        taskEXIT_CRITICAL();

        vTaskDelay(pdMS_TO_TICKS(args->period_ms));
    }
}

int main(void)
{
    uart_init();

    unsigned long hart_id;
    __asm__ volatile (
        "csrr %0, mhartid"
        : "=r"(hart_id)
    );

    uart_puts("FreeRTOS: entered main on hart ");
    uart_put_uint(hart_id);
    uart_puts("\n");

    /*
        将 M 模式异常入口交给 FreeRTOS 官方移植层。 
        之前是Start.S中的park
    */
    __asm__ volatile (
        "csrw mtvec, %0"
        :
        : "r"(freertos_risc_v_trap_handler)
        : "memory"
    );

    BaseType_t result;

    result = xTaskCreate(
        print_task, "taskA", 512,
        (void *)&args_a, 1, NULL
    );
    configASSERT(result == pdPASS);

    result = xTaskCreate(
        print_task, "taskB", 512,
        (void *)&args_b, 1, NULL
    );
    configASSERT(result == pdPASS);

    uart_puts("FreeRTOS: starting scheduler\n");
    vTaskStartScheduler();

    /* 调度器正常启动后不会回到这里。 */
    app_assert_failed(__FILE__, __LINE__);
    return 0;
}