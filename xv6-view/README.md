# 基于 QEMU RISC-V 的 XV6 + FreeRTOS AMP 实验

本项目在 QEMU 模拟的两个 RISC-V hart 上分别运行 XV6 和
FreeRTOS，通过共享内存交换请求与响应，通过核间软件中断通知对方。

XV6 提供用户程序、系统调用和进程管理；FreeRTOS 运行计算服务任务。
当前以加法服务验证跨系统通信、并发调用的串行化及进程/任务唤醒机制。

## 1. 开发环境

已验证环境：

- Ubuntu，x86_64
- QEMU 8.2.2
- riscv64-linux-gnu-gcc 13.3.0
- FreeRTOS-Kernel V11.1.0
- QEMU virt，2 个 hart，256 MiB RAM

XV6 基于个人完成的 MIT 6.S081 实验代码继续开发。

## 2. 系统分工

| 对象 | 职责 |
|---|---|
| hart 0 | 运行 XV6，接收用户请求、等待响应、返回结果 |
| hart 1 | 运行 FreeRTOS，执行计算服务 |
| XV6 用户程序 amp | 发起一次加法调用 |
| XV6 用户程序 amptest | 验证连续请求和多进程并发调用 |
| 共享内存 | 保存请求参数、序列号、响应结果及状态 |
| CLINT MSIP | 向另一个 hart 发送软件中断通知 |

XV6 内核主要运行在 S 模式，M 模式入口处理机器级中断并转发事件。
FreeRTOS 运行在 M 模式。

集成运行时，串口输出由 XV6 使用。
FreeRTOS 通过内存中的调试变量提供运行状态。

## 3. 内存规划

下列区间均采用左闭右开表示法。

| 地址或区间 | 用途 |
|---|---|
| [0x80000000, 0x88000000) | XV6 内核及其管理的物理内存 |
| [0x88000000, 0x89000000) | FreeRTOS 链接区域，16 MiB |
| 0x89000000 起 | 共享通信区域，当前消息占 24 字节 |
| 0x02000000 | hart 0 的 MSIP 寄存器 |
| 0x02000004 | hart 1 的 MSIP 寄存器 |

共享区位于 XV6 物理页分配范围之外，并映射到 XV6 内核地址空间。

上述内存划分属于软件约定，当前项目没有建立两个操作系统之间的
完整硬件访问隔离。

## 4. 通信协议

共享消息定义在 xv6/amp_shared.h：

```c
struct amp_message {
    unsigned int state;
    unsigned int sequence;
    unsigned int a;
    unsigned int b;
    unsigned int result;
    unsigned int worker_hart;
};
```

状态含义：

| 状态 | 含义 |
|---|---|
| IDLE | 槽位空闲 |
| REQUEST | 请求已发布，等待 FreeRTOS 完成 |
| RESPONSE | 响应已发布，等待 XV6 消费 |

正常状态变化：

IDLE → REQUEST → RESPONSE → IDLE

当前只有一个共享槽位，同一时刻最多存在一个未完成请求。
XV6 通过睡眠锁串行化多个进程的调用。

生产方先写入数据，再以 release 语义发布状态；
消费方以 acquire 语义读取状态，再读取数据。
写入 MSIP 前使用内存屏障，保证数据发布与设备通知的顺序。

## 5. 一次调用的执行过程

1. XV6 用户程序调用 amp_add(a, b)。
2. XV6 内核取得通信睡眠锁，检查共享槽位。
3. 内核填写 sequence、a、b，发布 REQUEST。
4. XV6 写 hart 1 的 MSIP，通知 FreeRTOS。
5. FreeRTOS 中断处理函数清除 MSIP，发送任务通知。
6. 服务任务被唤醒，读取请求并计算结果。
7. FreeRTOS 写入 result 和 worker_hart，发布 RESPONSE，
   再写 hart 0 的 MSIP。
8. XV6 的 M 模式中断入口清除 MSIP、记录响应事件，
   通过 SSIP 通知 S 模式。
9. XV6 的 S 模式处理逻辑唤醒等待响应的进程。
10. 调用进程检查响应状态、序列号、执行 hart 和结果，
    消费响应、释放槽位，并向用户态返回。

如果响应在调用进程进入睡眠前已经到达，
进程可以直接检查并消费响应，无需实际睡眠。

XV6 的时钟事件与响应事件使用独立计数进行区分，
避免将响应中断误计为系统时钟。

## 6. 超时语义

请求发布后，XV6 最多等待 30 个 XV6 tick。
按照本项目的时钟配置，约为 3 秒。

该等待时间不包含取得通信睡眠锁之前的排队时间。

超时表示调用方停止等待，不代表 FreeRTOS 已取消计算。

超时后：

- 如果共享状态仍为 REQUEST，保留该状态，后续调用报告失败。
- 当 FreeRTOS 发布迟到的 RESPONSE 后，后续调用可以复用槽位。
- 不支持强制取消远端任务或单独重启一侧操作系统。

当前用户程序将忙、超时及无效响应统一显示为请求失败，
尚未提供细分错误码。

## 7. 构建与启动

项目目录必须包含：

- xv6/
- freertos-qemu/
- freertos-qemu/FreeRTOS-Kernel/

FreeRTOS 源码通过 ../xv6/amp_shared.h 引用共享协议。

在 Ubuntu 主机执行：

```bash
cd /XV6_RTOS
chmod +x build.sh run-amp.sh
./build.sh
./run-amp.sh
```

build.sh 强制重新构建两侧程序及 XV6 文件系统，
并生成 images.sha256，记录构建产物的校验值。

构建前需要退出 QEMU。
重新构建会重置 fs.img 中运行时创建的文件。

运行后的 fs.img 可能发生变化，因此 images.sha256 中记录的是
刚完成构建时的镜像，而非运行后的镜像。

## 8. 验证方法与已有结果

在 XV6 shell 中执行：

```text
amp 10 20
amp 100 200
amp 1 2 &; amp 3 4
sleep 10
echo clock-ok
amptest
```

已观察到：

- 基础请求返回 30、300。
- 两个并发命令分别返回 3、7。
- sleep 返回后，echo 输出 clock-ok。
- amptest 连续请求 100 次，通过。
- amptest 的 4 个子进程各请求 100 次，通过。
- 共验证 500 次请求，结果全部正确。

amptest 的预期输出：

```text
amptest: sequential, 100 requests
sequential: PASS
amptest: 4 workers, 100 requests each
concurrent: PASS
amptest: PASS, 500 requests verified
```

历史异常测试：

曾通过人为延迟一次 FreeRTOS 请求，观察到 XV6 等待超时、
槽位占用期间后续请求失败，以及迟到响应到达后通信恢复。
当前源码已删除该延迟注入逻辑，因此上述异常测试不属于
当前默认测试流程。

这些结果验证了本次运行中的通信功能正确性，
不构成最坏响应时间或长期可靠性证明。

## 9. 调试注意事项

- $ 提示符属于 XV6 shell。
- (qemu) 提示符属于 QEMU monitor。
- xp 等内存查看命令只能在 monitor 中执行。
- 按 Ctrl+A，松开后按 C，切换串口与 monitor。
- 按 Ctrl+A，松开后按 X，退出 QEMU。
- XV6 shell 不支持方向键历史命令；方向键转义序列可能进入路径，
  导致 exec 失败。使用手动输入，必要时 Ctrl+U 清空当前行。
- 每次重新链接后，通过 nm 查询调试变量的新地址，
  不沿用上一次构建的地址。
- 同一个 fs.img 不同时供多个 QEMU 实例写入。

## 10. 当前范围

已经实现：

- 两个 hart 分别运行 XV6 和 FreeRTOS。
- 共享内存单槽请求/响应协议。
- 双向软件中断通知。
- FreeRTOS 中断到任务的通知。
- XV6 等待进程的睡眠与唤醒。
- 并发调用串行化。
- 超时后的槽位保护与迟到响应处理。
- 自动化连续请求及多进程功能测试。

当前限制：

- 同时最多一个未完成请求。
- 只提供加法服务。
- 没有实现请求队列、取消协议及单侧重启恢复。
- 没有在真实硬件上验证缓存维护与中断控制器适配。
- 没有测量或保证最坏响应时间。

本项目定位为 QEMU 环境下的双操作系统 AMP 通信实验。