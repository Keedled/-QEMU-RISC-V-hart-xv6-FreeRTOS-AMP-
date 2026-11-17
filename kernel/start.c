#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "riscv.h"
#include "defs.h"

void main();
void timerinit();

// entry.S needs one stack per CPU.
//__attribute__ ((aligned (16)))这是GCC的语法，要求后面被修饰的变量的起始地址必须是 16 的倍数
__attribute__ ((aligned (16))) char stack0[4096 * NCPU];

// a scratch area per CPU for machine-mode timer interrupts.
uint64 timer_scratch[NCPU][7];

/*
 * 每个 hart 的 M 模式中断统计：
 * [0]：定时器中断次数
 * [1]：机器软件中断次数
 *
 * 本阶段只用于调试，由 M 模式入口更新。
 */
volatile uint64 m_irq_count[NCPU][2];

// assembly code in kernelvec.S for machine-mode timer interrupt.
extern void timervec();

// entry.S jumps here in machine mode on stack0.
void
start()
{
  // set M Previous Privilege mode to Supervisor, for mret.
  //它将寄存器`mstatus`中的先前特权模式设置为监管者模式
  unsigned long x = r_mstatus();
  x &= ~MSTATUS_MPP_MASK;
  x |= MSTATUS_MPP_S;
  
  w_mstatus(x);

  // set M Exception Program Counter to main, for mret.
  // requires gcc -mcmodel=medany
  w_mepc((uint64)main);

  // disable paging for now.
  w_satp(0);

  // delegate(授权、把……委托给) all interrupts and exceptions to supervisor mode.
  w_medeleg(0xffff);
  
  /* 机器定时器、机器软件中断留在 M 模式处理。 */
  w_mideleg(0xffffUL & ~(MIE_MTIE | MIE_MSIE));
  
  // 打开 Supervisor mode 下的外部中断、定时器中断和软件中断。
  w_sie(r_sie() | SIE_SEIE | SIE_STIE | SIE_SSIE);

  // configure Physical Memory Protection to give supervisor mode
  // access to all of physical memory.
  w_pmpaddr0(0x3fffffffffffffull);
  w_pmpcfg0(0xf);

  // ask for clock interrupts.为当前 CPU 配置时钟中断，使系统之后能够周期性收到 timer interrupt。
  timerinit();

  // keep each CPU's hartid in its tp register, for cpuid().
  int id = r_mhartid();
  w_tp(id);

  // switch to supervisor mode and jump to main().
  asm volatile("mret");
}

// set up to receive timer interrupts in machine mode,
// which arrive at timervec in kernelvec.S,
// which turns them into software interrupts for
// devintr() in trap.c.
void
timerinit()
{
  // each CPU has a separate source of timer interrupts.
  int id = r_mhartid();

  // ask the CLINT for a timer interrupt.
  int interval = 1000000; // cycles; about 1/10th second in qemu.
  *(uint64*)CLINT_MTIMECMP(id) = *(uint64*)CLINT_MTIME + interval;

  m_irq_count[id][0] = 0;
  m_irq_count[id][1] = 0;

  // prepare information in scratch[] for timervec.
  // scratch[0..2] : space for timervec to save registers.
  // scratch[3] : address of CLINT MTIMECMP register.
  // scratch[4] : desired interval (in cycles) between timer interrupts.
  uint64 *scratch = &timer_scratch[id][0];
  scratch[3] = CLINT_MTIMECMP(id);
  scratch[4] = interval;

  scratch[5] = (uint64)&m_irq_count[id][0];
  scratch[6] = CLINT + 4UL * id;

  w_mscratch((uint64)scratch);

  // set the machine-mode trap handler.
  w_mtvec((uint64)timervec);


  // enable machine-mode timer interrupts.
  w_mie(r_mie() | MIE_MTIE | MIE_MSIE);
  
  // enable machine-mode interrupts.
  w_mstatus(r_mstatus() | MSTATUS_MIE);
  
}
