#ifndef FREERTOS_CONFIG_H
#define FREERTOS_CONFIG_H

#define configUSE_TASK_NOTIFICATIONS  1

#define configUSE_PREEMPTION                    1
#define configUSE_TIME_SLICING                   1
#define configNUMBER_OF_CORES                   1

#define configCPU_CLOCK_HZ                      10000000UL
#define configTICK_RATE_HZ                      1000
#define configUSE_16_BIT_TICKS                   0

#define configMAX_PRIORITIES                    5
#define configMINIMAL_STACK_SIZE                256
#define configMAX_TASK_NAME_LEN                 16

#define configSUPPORT_DYNAMIC_ALLOCATION        1
#define configSUPPORT_STATIC_ALLOCATION         0
#define configTOTAL_HEAP_SIZE                   (64 * 1024)

#define configUSE_IDLE_HOOK                     0
#define configUSE_TICK_HOOK                     0
#define configUSE_MALLOC_FAILED_HOOK            0
#define configCHECK_FOR_STACK_OVERFLOW          0

#define configUSE_MUTEXES                       0
#define configUSE_RECURSIVE_MUTEXES             0
#define configUSE_COUNTING_SEMAPHORES           0
#define configUSE_TIMERS                        0
#define configUSE_CO_ROUTINES                   0
#define configUSE_TRACE_FACILITY                0
#define configUSE_STATS_FORMATTING_FUNCTIONS    0

#define configMTIME_BASE_ADDRESS                0x0200BFF8UL
#define configMTIMECMP_BASE_ADDRESS              0x02004000UL
#define configISR_STACK_SIZE_WORDS              512

#define INCLUDE_vTaskDelay                      1
#define INCLUDE_vTaskSuspend                    1
#define INCLUDE_vTaskDelete                     0
#define INCLUDE_vTaskPrioritySet                0
#define INCLUDE_uxTaskPriorityGet               0

#ifndef __ASSEMBLER__
void app_assert_failed(const char *file, int line);

#define configASSERT(condition)                  \
    do {                                         \
        if (!(condition))                        \
            app_assert_failed(__FILE__, __LINE__);\
    } while (0)
#endif

#endif