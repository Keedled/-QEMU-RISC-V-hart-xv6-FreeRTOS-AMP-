#!/usr/bin/env bash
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

exec qemu-system-riscv64 \
    -machine virt \
    -accel tcg \
    -bios none \
    -smp 1 \
    -m 128M \
    -nographic \
    -kernel "$ELF"