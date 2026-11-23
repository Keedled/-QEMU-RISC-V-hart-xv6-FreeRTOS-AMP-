#ifndef AMP_SHARED_H
#define AMP_SHARED_H

#define AMP_MSIP_BASE  0x02000000UL
#define AMP_MSIP_HART0 (AMP_MSIP_BASE + 0UL)
#define AMP_MSIP_HART1 (AMP_MSIP_BASE + 4UL)

#define AMP_SHARED_BASE 0x89000000UL

#define AMP_IDLE        0U      // 槽里没有待处理的请求,RTOS侧从不写 IDLE，把它改回 IDLE（消费/确认）始终由 XV6 做。
#define AMP_REQUEST     1U      // XV6 已填好参数并发布请求，正在等 FreeRTOS 处理
#define AMP_RESPONSE    2U      // FreeRTOS 已算完并写好 result/worker_hart，响应有效

struct amp_message {
    unsigned int state;
    unsigned int sequence;
    unsigned int a;
    unsigned int b;
    unsigned int result;
    unsigned int worker_hart;
};

_Static_assert(sizeof(unsigned int) == 4,
               "unsigned int must be 32-bit");
_Static_assert(sizeof(struct amp_message) == 24,
               "unexpected message layout");

#define AMP_MESSAGE \
    ((struct amp_message *)AMP_SHARED_BASE)

#endif