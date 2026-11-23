#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "riscv.h"
#include "spinlock.h"
#include "proc.h"
#include "defs.h"

struct spinlock tickslock;
uint ticks;

/* 
 * start.c 中定义，由 M 模式入口递增。 
 * m_irq_count[id][0]:hart id 累计发生的定时器事件数
 * m_irq_count[id][1]:hart id 累计收到的 AMP 门铃数
*/
extern volatile uint64 m_irq_count[NCPU][2];

/*
 * S 模式已经处理到的计数，仅由本 hart 的 S 模式更新。 
 * timer_seen[id] : 已处理到的定时器水位
 * response_seen[id] : 已处理到的 AMP 水位
 * 上面的count - seen 就是尚未处理的事件数（pending）。
 */
static uint64 timer_seen[NCPU];
static uint64 response_seen[NCPU];

extern char trampoline[], uservec[], userret[];

// in kernelvec.S, calls kerneltrap().
void kernelvec();

extern int devintr();

void
trapinit(void)
{
  initlock(&tickslock, "time");
}

// set up to take exceptions and traps while in the kernel.
void
trapinithart(void)
{
  w_stvec((uint64)kernelvec);
}

//
// handle an interrupt, exception, or system call from user space.
// called from trampoline.S
//
void
usertrap(void)
{
  int which_dev = 0;

  if((r_sstatus() & SSTATUS_SPP) != 0)
    panic("usertrap: not from user mode");

  // send interrupts and exceptions to kerneltrap(),
  // since we're now in the kernel.
  w_stvec((uint64)kernelvec);

  struct proc *p = myproc();
  
  // save user program counter.
  p->trapframe->epc = r_sepc();
  
  if(r_scause() == 8){            // syscall call 
    // system call

    if(p->killed)
      exit(-1);

    // sepc points to the ecall instruction,
    // but we want to return to the next instruction.
    p->trapframe->epc += 4;

    // an interrupt will change sstatus &c registers,
    // so don't enable until done with those registers.
    intr_on();

    syscall();
  } else if(r_scause() == 12 || r_scause() == 13 || r_scause() == 15){
    // 缺页异常。stval 是引发缺页的虚拟地址。
    //   scause 12: 取指缺页   13: 读缺页   15: 写缺页
    // 写缺页先尝试 COW（PTE 存在但只读、带 PTE_COW），
    // 不是 COW 再走懒分配（mmap 区或 sbrk 懒分配的堆区）。
    uint64 va = r_stval();
    int ok = 0;
    if(r_scause() == 15)
      ok = (cowbreak(p->pagetable, va) != 0);
    if(!ok)
      ok = (vmfaultin(p, va) == 0);
    if(!ok){
      printf("usertrap(): page fault scause=%d pid=%d va=%p\n",
             (int)r_scause(), p->pid, va);
      printf("            sepc=%p\n", r_sepc());
      p->killed = 1;
    }
  } else if((which_dev = devintr()) != 0){  // 设备中断 2:时钟中断 1:其他设备中断 0:不是中断，继续往下走
    // ok
  } else {
    printf("usertrap(): unexpected scause %p pid=%d\n", r_scause(), p->pid);
    printf("            sepc=%p stval=%p\n", r_sepc(), r_stval());
    p->killed = 1;
  }

  if(p->killed)
    exit(-1);

  // give up the CPU if this is a timer interrupt.
  if(which_dev == 2)
    yield();

  usertrapret();
}

//
// return to user space
//
void
usertrapret(void)
{
  struct proc *p = myproc();

  // we're about to switch the destination of traps from
  // kerneltrap() to usertrap(), so turn off interrupts until
  // we're back in user space, where usertrap() is correct.
  intr_off();

  // send syscalls, interrupts, and exceptions to trampoline.S
  w_stvec(TRAMPOLINE + (uservec - trampoline));

  // set up trapframe values that uservec will need when
  // the process next re-enters the kernel.
  p->trapframe->kernel_satp = r_satp();         // kernel page table
  p->trapframe->kernel_sp = p->kstack + PGSIZE; // process's kernel stack
  p->trapframe->kernel_trap = (uint64)usertrap;
  p->trapframe->kernel_hartid = r_tp();         // hartid for cpuid()

  // set up the registers that trampoline.S's sret will use
  // to get to user space.
  
  // set S Previous Privilege mode to User.
  unsigned long x = r_sstatus();
  x &= ~SSTATUS_SPP; // clear SPP to 0 for user mode
  x |= SSTATUS_SPIE; // enable interrupts in user mode
  w_sstatus(x);

  // set S Exception Program Counter to the saved user pc.
  w_sepc(p->trapframe->epc);

  // tell trampoline.S the user page table to switch to.
  uint64 satp = MAKE_SATP(p->pagetable);

  // jump to trampoline.S at the top of memory, which 
  // switches to the user page table, restores user registers,
  // and switches to user mode with sret.
  uint64 fn = TRAMPOLINE + (userret - trampoline);
  ((void (*)(uint64,uint64))fn)(TRAPFRAME, satp);
}

// interrupts and exceptions from kernel code go here via kernelvec,
// on whatever the current kernel stack is.
void 
kerneltrap()
{
  int which_dev = 0;
  uint64 sepc = r_sepc();
  uint64 sstatus = r_sstatus();
  uint64 scause = r_scause();
  
  if((sstatus & SSTATUS_SPP) == 0)
    panic("kerneltrap: not from supervisor mode");
  if(intr_get() != 0)
    panic("kerneltrap: interrupts enabled");

  if((which_dev = devintr()) == 0){
    printf("scause %p\n", scause);
    printf("sepc=%p stval=%p\n", r_sepc(), r_stval());
    panic("kerneltrap");
  }

  // give up the CPU if this is a timer interrupt.
  if(which_dev == 2 && myproc() != 0 && myproc()->state == RUNNING)
    yield();

  // the yield() may have caused some traps to occur,
  // so restore trap registers for use by kernelvec.S's sepc instruction.
  w_sepc(sepc);
  w_sstatus(sstatus);
}

void
clockintr()
{
  acquire(&tickslock);
  ticks++;
  wakeup(&ticks);

  /* 只在 AMP 请求到期时唤醒，不在每个 tick 轮询响应。 */
  amp_timeout_tick();

  release(&tickslock);
}

// check if it's an external interrupt or software interrupt,
// and handle it.
// returns 2 if timer interrupt,
// 1 if other device,
// 0 if not recognized.
int
devintr()
{
  uint64 scause = r_scause();

  if((scause & 0x8000000000000000L) &&
     (scause & 0xff) == 9){
    // this is a supervisor external interrupt, via PLIC.

    // irq indicates which device interrupted.
    int irq = plic_claim();

    if(irq == UART0_IRQ){
      uartintr();
    } else if(irq == VIRTIO0_IRQ){
      virtio_disk_intr();
    } else if(irq){
      printf("unexpected interrupt irq=%d\n", irq);
    }

    // the PLIC allows each device to raise at most one
    // interrupt at a time; tell the PLIC the device is
    // now allowed to interrupt again.
    if(irq)
      plic_complete(irq);

    return 1;
  } else if(scause == 0x8000000000000001L){
    int id = cpuid();

    /*
     * 先清 SSIP，再读取计数。
     * 之后若 M 模式收到新事件，会重新设置 SSIP。
     * 不要在本分支结束时再清一次。
     */
    asm volatile("csrci sip, 2" ::: "memory");

    uint64 timer_now =
        __atomic_load_n(&m_irq_count[id][0], __ATOMIC_ACQUIRE);

    uint64 response_now =
        __atomic_load_n(&m_irq_count[id][1], __ATOMIC_ACQUIRE);

    int had_timer = timer_now != timer_seen[id];

    /* 补处理已记录、尚未被 S 模式处理的时钟事件。 */
    while(timer_seen[id] != timer_now){
      timer_seen[id]++;
      if(id == 0)
        clockintr();
    }

    if(response_seen[id] != response_now){
      response_seen[id] = response_now;

      if(id == 0)
        amp_response_intr();
    }

    /* 只有真正处理了时钟事件，才返回“定时器中断”。 */
    return had_timer ? 2 : 1;
  } else {
    return 0;
  }
}

