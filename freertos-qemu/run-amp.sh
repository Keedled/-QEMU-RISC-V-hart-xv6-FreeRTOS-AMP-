#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

command -v qemu-system-riscv64 >/dev/null 2>&1 || {
    echo "缺少 qemu-system-riscv64" >&2
    exit 1
}

for file in \
    xv6/kernel/kernel \
    freertos-qemu/build/freertos.elf \
    xv6/fs.img; do
    [[ -f "$file" ]] || {
        echo "缺少 $file，请先运行 ./build.sh" >&2
        exit 1
    }
done

exec qemu-system-riscv64 \
    -machine virt \
    -accel tcg \
    -bios none \
    -smp 2 \
    -m 256M \
    -nographic \
    -device loader,file=xv6/kernel/kernel,cpu-num=0 \
    -device loader,file=freertos-qemu/build/freertos.elf,cpu-num=1 \
    -drive file=xv6/fs.img,if=none,format=raw,id=x0 \
    -device virtio-blk-device,drive=x0,bus=virtio-mmio-bus.0