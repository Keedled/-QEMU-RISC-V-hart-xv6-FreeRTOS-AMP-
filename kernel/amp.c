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
     */
    sleep(&amp_wait_channel, &tickslock);
  }

  amp_waiting = 0;

out:
  release(&tickslock);
  releasesleep(&amp_lock);
  return result;
}