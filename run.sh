#!/usr/bin/env bash
# 管道里任意一段失败，整条管道就算失败。这个脚本没用到管道，属于好习惯的模板。
set -euo pipefail

# 默认镜像路径相对于脚本所在目录。
SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
ELF="${1:-${SCRIPT_DIR}/build/freertos.elf}"

if ! command -v qemu-system-riscv64 >/dev/null 2>&1; then
    echo "错误：找不到 qemu-system-riscv64" >&2
    exit 1
fi

if [[ ! -f "$ELF" ]]; then
    echo "错误：找不到镜像：$ELF" >&2
    echo "请先编译，或使用：$0 /path/to/program.elf" >&2
    exit 1
fi

# -accel tcg 用 TCG（纯软件二进制翻译）来模拟 CPU。
# -nographic 不弹图形窗口，把 串口 0 和 QEMU monitor 都接到标准输入输出上。
#   你在终端看到的 FreeRTOS: entered main 就是 UART0 的输出。
#   副作用是 QEMU 会接管终端按键：
#       Ctrl-A X：直接退出 QEMU（这个最常用）
#       Ctrl-A C：在串口和 monitor 之间切换
#       Ctrl-A H：查看全部转义键


exec qemu-system-riscv64 \
    -machine virt \ 
    -accel tcg \
    -bios none \
    -smp 1 \
    -m 128M \
    -nographic \
    -kernel "$ELF"
