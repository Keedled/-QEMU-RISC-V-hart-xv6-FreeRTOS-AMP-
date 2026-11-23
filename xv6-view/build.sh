#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
CROSS_COMPILE="${CROSS_COMPILE:-riscv64-linux-gnu-}"

for tool in make gcc perl \
    "${CROSS_COMPILE}gcc" \
    "${CROSS_COMPILE}ld" \
    "${CROSS_COMPILE}objdump" \
    "${CROSS_COMPILE}objcopy"; do
    command -v "$tool" >/dev/null 2>&1 || {
        echo "缺少工具：$tool" >&2
        exit 1
    }
done

[[ -f "$ROOT/xv6/amp_shared.h" ]] || {
    echo "缺少 xv6/amp_shared.h" >&2
    exit 1
}

[[ -f "$ROOT/freertos-qemu/FreeRTOS-Kernel/tasks.c" ]] || {
    echo "缺少 FreeRTOS-Kernel 源码" >&2
    exit 1
}

make -B -C "$ROOT/xv6" \
    TOOLPREFIX="$CROSS_COMPILE" \
    kernel/kernel fs.img

make -B -C "$ROOT/freertos-qemu" \
    CROSS_COMPILE="$CROSS_COMPILE" \
    freertos

cd "$ROOT"

sha256sum \
    xv6/kernel/kernel \
    xv6/fs.img \
    freertos-qemu/build/freertos.elf \
    > images.sha256

echo "构建完成，镜像校验值已保存到 $ROOT/images.sha256"