#include "types.h"
#include "param.h"
#include "riscv.h"
#include "spinlock.h"
#include "sleeplock.h"
#include "proc.h"
#include "defs.h"
#include "../amp_shared.h"

#define AMP_TIMEOUT_TICKS 30

static struct sleeplock amp_lock;
static unsigned int next_sequence;

/* 以下等待状态由 tickslock 保护。 */
static int amp_waiting;
static uint amp_started;

/* 只用地址作为等待通道，不使用它的数值。 */
static char amp_wait_channel;

/*
 * 调试计数：
 * [0]：进入等待的次数
 * [1]：响应处理中尝试唤醒等待者的次数
 * [2]：请求超时次数
 * [3]：成功返回结果的次数
 */
volatile uint64 amp_debug[4];

void
ampinit(void)
{
  initsleeplock(&amp_lock, "amp");
  next_sequence = 0;
  amp_waiting = 0;
  amp_started = 0;

  __atomic_store_n(&AMP_MESSAGE->state,
                   AMP_IDLE, __ATOMIC_RELEASE);
}

/* 从 S 模式中断处理路径调用。 */
void
amp_response_intr(void)
{

  /*
  * 中断上下文可以 acquire 自旋锁，依赖两个条件：
  *
  * 1) 所有 tickslock 的持有者都在关中断状态下持锁
  *    （acquire() 内部 push_off()）。因此本 hart 不可能出现
  *    "持锁时被中断、中断里再抢同一把锁" 的自死锁。
  *    这一点对 syscall 路径尤为重要 —— usertrap() 在
  *    syscall() 前调用了 intr_on()。
  *
  * 2) trap 入口硬件已清 sstatus.SIE，且 devintr() 路径
  *    全程不 intr_on()，中断不嵌套。因此本函数持锁期间
  *    不会被再次打断。
  *
  * acquire/release 在这里不会误开中断：push_off() 记录到
  * intena = 0，pop_off() 据此保持中断关闭。
  *
  * 前提：tickslock 临界区必须有界且绝不睡眠。
  */
  acquire(&tickslock);

  unsigned int state =
      __atomic_load_n(&AMP_MESSAGE->state, __ATOMIC_ACQUIRE);

  if(amp_waiting && state == AMP_RESPONSE){
    amp_debug[1]++;
    wakeup(&amp_wait_channel);
  }

  release(&tickslock);
}

/*
 * 从 clockintr() 调用，调用者已经持有 tickslock。
 * 这里不能再次 acquire(&tickslock)。
 */
void
amp_timeout_tick(void)
{
  if(amp_waiting &&
     (uint)(ticks - amp_started) >= AMP_TIMEOUT_TICKS){
    wakeup(&amp_wait_channel);
  }
}
int
amp_add(int a, int b)
{
  struct amp_message *msg = AMP_MESSAGE;
  unsigned int sequence;
  unsigned int state;
  int result = -1;

  if(a < 0 || a > 1000000000 ||
     b < 0 || b > 1000000000)
    return -1;

  /* 一个时刻只允许一个调用者占用消息槽。 */
  acquiresleep(&amp_lock);
  acquire(&tickslock);

  state = __atomic_load_n(&msg->state, __ATOMIC_ACQUIRE);

  /* 上次超时的请求还在执行，不能覆盖。 */
  if(state == AMP_REQUEST)
    goto out;

  if(state != AMP_IDLE && state != AMP_RESPONSE)
    goto out;

  if(myproc()->killed)
    goto out;

  sequence = ++next_sequence;

  msg->sequence = sequence;
  msg->a = (unsigned int)a;
  msg->b = (unsigned int)b;
  msg->result = 0;
  msg->worker_hart = 0;

  amp_started = ticks;
  amp_waiting = 1;

  __atomic_store_n(&msg->state,
                   AMP_REQUEST, __ATOMIC_RELEASE);

  asm volatile("fence iorw, iorw" ::: "memory");
  *(volatile unsigned int *)AMP_MSIP_HART1 = 1U;

  for(;;){
    state = __atomic_load_n(&msg->state, __ATOMIC_ACQUIRE);

    if(state == AMP_RESPONSE){
      if(msg->sequence == sequence &&
         msg->worker_hart == 1 &&
         msg->result == (unsigned int)a + (unsigned int)b){
        result = (int)msg->result;
        amp_debug[3]++;
      }

      __atomic_store_n(&msg->state,
                       AMP_IDLE, __ATOMIC_RELEASE);
      break;
    }

    if(myproc()->killed)
      break;

    if((uint)(ticks - amp_started) >= AMP_TIMEOUT_TICKS){
      amp_debug[2]++;

      /*
       * 不清除 REQUEST：
       * 超时并不表示 FreeRTOS 已停止访问消息槽。
       */
      break;
    }

    amp_debug[0]++;

    /*
     * 等待响应中断或超时路径唤醒。
     * sleep 返回时已经重新持有 tickslock。
     * 这里显式地主动把进程切出去了，因此不能只持有tickslock，否则缓冲区就被别的进程访问了。
     * 同时，如果最外面的锁不是一把睡眠锁，内核在此进程进入睡眠的时候，会检查到其持有两把锁(一把是内核上的锁)而不是一把锁，因此会panic.
     */

    sleep(&amp_wait_channel, &tickslock);
  }

  amp_waiting = 0;

out:
  release(&tickslock);
  releasesleep(&amp_lock);
  return result;
}