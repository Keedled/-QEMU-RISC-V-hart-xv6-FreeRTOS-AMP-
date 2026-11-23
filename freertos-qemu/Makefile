.RECIPEPREFIX := >
.DEFAULT_GOAL := hello

CROSS_COMPILE ?= riscv64-linux-gnu-
CC := $(CROSS_COMPILE)gcc

KERNEL := FreeRTOS-Kernel
PORT := $(KERNEL)/portable/GCC/RISC-V
EXT := $(PORT)/chip_specific_extensions/RV32I_CLINT_no_extensions

ARCH := -march=rv64gc -mabi=lp64d -mcmodel=medany

CFLAGS := $(ARCH) -O2 -g -Wall -Wextra
CFLAGS += -ffreestanding -fno-builtin -fno-stack-protector
CFLAGS += -fno-pie -fno-pic -mno-relax -msmall-data-limit=0
CFLAGS += -fno-tree-loop-distribute-patterns
CFLAGS += -ffunction-sections -fdata-sections

LDFLAGS := -nostdlib -static -no-pie
LDFLAGS += -Wl,-T,linker.ld
LDFLAGS += -Wl,--gc-sections,--build-id=none
LDFLAGS += -lgcc

INCLUDES := -I. -I$(KERNEL)/include -I$(PORT) -I$(EXT)

COMMON := start.S uart.c

RTOS_SRC := main.c memory.c
RTOS_SRC += $(KERNEL)/tasks.c
RTOS_SRC += $(KERNEL)/list.c
RTOS_SRC += $(PORT)/port.c
RTOS_SRC += $(PORT)/portASM.S
RTOS_SRC += $(KERNEL)/portable/MemMang/heap_4.c

.PHONY: hello freertos

hello: build/hello.elf

freertos: build/freertos.elf

build:
>mkdir -p build

build/hello.elf: $(COMMON) hello.c uart.h linker.ld Makefile | build
>$(CC) $(CFLAGS) $(COMMON) hello.c $(LDFLAGS) \
>    -Wl,-Map,build/hello.map -o $@

build/freertos.elf: $(COMMON) $(RTOS_SRC) uart.h \
                   FreeRTOSConfig.h linker.ld Makefile | build
>$(CC) $(CFLAGS) $(INCLUDES) $(COMMON) $(RTOS_SRC) \
>    $(LDFLAGS) -Wl,-Map,build/freertos.map -o $@