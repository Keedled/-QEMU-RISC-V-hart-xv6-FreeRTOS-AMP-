# QEMU RISC-V xv6/FreeRTOS AMP

This repository contains the small, OS-independent part of an AMP system in
which QEMU `virt` hart 0 runs xv6 and hart 1 runs FreeRTOS.  xv6 can turn a
user syscall into a synchronous request to a FreeRTOS service task.  The
response travels through the same shared slot in the opposite direction.

## Design

* `include/amp_protocol.h` defines one request/response slot at physical
  address `0x88000000` (reserve the 4 KiB region in both linker scripts).
* `src/amp_protocol.c` publishes payload fields before changing `state`, and
  acquires the response before reading it.  The fences are required even when
  both harts use uncached RAM.
* `src/qemu_virt_ipi.c` accesses the QEMU virt CLINT MSIP registers
  (`0x02000000 + 4 * hart`).  xv6 calls `amp_qemu_send_ipi(1)` and FreeRTOS
  calls `amp_qemu_send_ipi(0)`.
* `src/xv6_amp_syscall.c` is the syscall-facing wrapper.  Its client `wait`
  callback should execute `wfi` and return after the xv6 MSIP handler clears
  hart 0's MSIP.
* `src/freertos_amp_service.c` runs the service loop in task context.  The
  FreeRTOS MSIP handler should clear hart 1's MSIP and notify that task; it
  must not invoke a service handler from interrupt context.

Only one request is outstanding.  A timeout returns `-2` and leaves the slot
owned by that request; the caller must reset or recreate the channel before
issuing another request.  A service error is returned as the handler's
negative result and is represented by `AMP_SLOT_ERROR`.

## Integrating the two OS images

1. Link both images with `AMP_SHARED_ADDRESS` reserved and map it to the same
   RAM page.  Initialize the slot once, before either hart accepts syscalls.
2. Set `struct amp_client` on the xv6 side.  Its `notify_service` callback
   sends an MSIP to hart 1 and its `wait` callback waits for the hart-0 MSIP.
3. Set `struct amp_service` on the FreeRTOS side.  Its `notify_client`
   callback sends an MSIP to hart 0.  Register service operations in its
   `amp_service_fn`, then run `freertos_amp_service_task` from a FreeRTOS
   task.
4. In the xv6 syscall dispatch path, copy user arguments into kernel memory,
   call `xv6_amp_syscall`, and copy only the returned value back to user
   memory.  Validate pointers and syscall-specific lengths before publishing
   a request.

The MSIP handlers must clear their own bit before waking the opposite-side
waiter.  A handler should not trust an interrupt alone as a request: always
inspect the slot state and sequence number.

## Host test

The protocol has a host test that exercises a successful request, a service
error, and a timeout:

```sh
make test
```

The repository intentionally does not vendor xv6, FreeRTOS, or a RISC-V
toolchain; the OS-specific boot, linker, and QEMU image targets belong to the
parent images that include these adapter files.