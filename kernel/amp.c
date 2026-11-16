#include "types.h"
#include "riscv.h"
#include "param.h" 
#include "spinlock.h"
#include "sleeplock.h"
#include "proc.h"
#include "defs.h"
#include "../amp_shared.h"

#define AMP_TIMEOUT_TICKS 30

static struct sleeplock amp_lock;
static unsigned int next_sequence;

/* 只在整个双系统冷启动时，由 XV6 调用一次。 */
void
ampinit(void)
{
    initsleeplock(&amp_lock, "amp");
    next_sequence = 0;

    __atomic_store_n(&AMP_MESSAGE->state,
                     AMP_IDLE, __ATOMIC_RELEASE);
}

int
amp_add(int a, int b)
{
    struct amp_message *msg = AMP_MESSAGE;
    unsigned int sequence;
    unsigned int state;
    uint started;
    int result = -1;

    /* 限制范围，保证和能用正数 int 返回。 */
    if(a < 0 || a > 1000000000 ||
       b < 0 || b > 1000000000)
        return -1;

    /*
     * 整个请求期间持有睡眠锁：
     * 其他 XV6 进程不能同时覆盖这个消息槽。
     */
    acquiresleep(&amp_lock);
    /*
        __atomic_load_n : GCC/Clang 内置函数（builtin），并非标准库函数。
            后缀 _n 表示“返回读到的值”，适用于标量类型：state = __atomic_load_n(ptr, order)。
        __ATOMIC_ACQUIRE : 阻止后面的指令重排到它前面

    */
    state = __atomic_load_n(&msg->state, __ATOMIC_ACQUIRE);

    /*
     * 上次请求可能超时，但 FreeRTOS 仍在处理。
     * 此时不能覆盖它，直接报告失败。
     */
    if(state == AMP_REQUEST)
        goto out;

    if(state != AMP_IDLE && state != AMP_RESPONSE)
        goto out;

    /*
     * 如果是上次超时后迟到的 RESPONSE，
     * 说明 FreeRTOS 已经完成访问，可以复用消息槽。
     */
    sequence = ++next_sequence;

    msg->sequence = sequence;
    msg->a = (unsigned int)a;
    msg->b = (unsigned int)b;
    msg->result = 0;
    msg->worker_hart = 0;

    acquire(&tickslock);
    started = ticks;
    release(&tickslock);

    /* 最后发布请求，保证参数先于状态对另一端可见。 */
    __atomic_store_n(&msg->state,
                     AMP_REQUEST, __ATOMIC_RELEASE);
    
    /*
    * 确保共享内存请求先发布，
    * 然后再向设备寄存器写入通知。
    */
    __asm__ volatile ("fence iorw, iorw" ::: "memory");

    *(volatile unsigned int *)AMP_MSIP_HART1 = 1U;

    for(;;){
        state = __atomic_load_n(&msg->state, __ATOMIC_ACQUIRE);

        if(state == AMP_RESPONSE){
            if(msg->sequence == sequence &&
               msg->worker_hart == 1 &&
               msg->result <= 2000000000U){
                result = (int)msg->result;
            }

            __atomic_store_n(&msg->state,
                             AMP_IDLE, __ATOMIC_RELEASE);
            break;
        }

        acquire(&tickslock);

        if(ticks - started >= AMP_TIMEOUT_TICKS ||
           myproc()->killed){
            release(&tickslock);

            /*
             * 不清除 REQUEST。
             * 超时只代表调用者停止等待，
             * 不代表 FreeRTOS 已停止访问共享内存。
             */
            break;
        }

        /* 
            等待下一次 tick，再检查响应，避免忙等。 
            注意，这里不是“睡 ticks 这么长时间”。 &ticks 是等待通道的标识。
            进程睡眠时释放 tickslock，被唤醒并重新获得运行机会后，`sleep()` 会重新获取这把锁再返回，所以后面仍需 release()。
            这套锁与睡眠的配合用于避免检查条件和进入睡眠之间丢失唤醒。
        */
        sleep(&ticks, &tickslock);
        release(&tickslock);
    }

out:
    releasesleep(&amp_lock);
    return result;
}
