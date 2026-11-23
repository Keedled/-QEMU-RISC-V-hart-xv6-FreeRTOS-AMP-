    /*
    .section .text.init：后面的代码放到哪个节
    意思是：从这里开始，把后续内容放进名为 .text.init 的节，直到再次切换节。
    */
    .section .text.init 
    .globl _start   # 把 _start 声明为全局符号
    .balign 4   # 让接下来的位置按 4 字节对齐,让接下来的内容从 4 的整数倍位置开始

_start:
    # 初始化阶段关闭中断。
    csrw mie, zero  # csrw mie, zero 是 csrrw x0, mie, x0 的别名：把 mie（0x304，机器模式中断使能）整个写成 0，所有中断源（定时器/软件/外部）都不再能把中断挂起来。
    csrci mstatus, 8   # csrci mstatus, 8 是 csrrci x0, mstatus, 8 的别名：清除 mstatus 里第 3 位（1<<3 = 8），即全局中断使能位 MIE。csrci 只能操作 5 位立即数，正好够用。

    # # 只让 hart 1 进入 FreeRTOS，其他 hart 停在 park。
    csrr t0, mhartid  #  csrr t0, mhartid = csrrs t0, mhartid, x0，读取 0xF14 号  CSR：当前 hart 的编号。
    li t1,1           #  
    bne t0, t1, park  # 不是 hart 1 就进入 park

    # 初始化全局指针，禁止把这条初始化指令松弛掉。
    .option push    
    .option norelax
    la gp, __global_pointer$
    .option pop

    la sp, __stack_top

    # 暂时安装一个兜底异常入口。
    la t0, park
    csrw mtvec, t0 # mtvec（0x305）保存所有陷阱（异常 + 中断）的入口地址。低 2 位是模式：00 = Direct（所有陷阱跳同一地址），01 = Vectored（中断按编号偏移）。

    # 清零未初始化的全局变量。
    la t0, __bss_start
    la t1, __bss_end

clear_bss:
    bgeu t0, t1, enter_main
    sb zero, 0(t0)
    addi t0, t0, 1
    j clear_bss

enter_main:
    call main

    # main 不应返回。
    .balign 4
park:
    wfi
    j park

/*
    注意：这里为后续 FreeRTOS 保持 M 模式运行，没有照搬 XV6 中切到 S 模式的流程。
    所选官方 FreeRTOS 移植层使用机器模式的中断和上下文恢复。
*/