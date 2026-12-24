# 0204 - Kernel stack for the host's registry writes

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"), an independent review of the record with its code agreeing.

Extends record [0035](0035-host-at-the-system-start.md), section 5.1, from the reading of an image to the writing of the registry.

## 1. The fault

A thread's kernel stack is 8 KB on NT 3.1 to 3.51. On NT 3.51 with an NTFS system disk, the start with a USB sound device could stop with 0x0000007F, first parameter 8 (double fault), while `rdcuaud.sys` registered its interfaces. The guest's memory, kept at the stop, shows the stack from the host's start to the disk driver, its pointer 32 bytes past the limit:

- the host's start, the device's start and the driver: 1,604 bytes at the call of `IoRegisterDeviceInterface`;
- the host's registration: about 2,700 bytes, nearly all of it two identities and two targets held on the stack;
- `ZwSetValueKey`: the value does not fit in the `SYSTEM` hive's free cells, so the hive grows, the kernel sets the file's new length (`NtSetInformationFile`) and NTFS allocates it.

It was seen with the sound driver only, but it can hit any hosted driver that registers a device interface: the registration is the host's. Whether NTFS goes that deep depends on the disk and not on the driver. The hive's run list on the disk that stopped filled its file record (1,016 of 1,024 bytes), so that the next piece had to move part of it into a new record; the disks that started had been through that step already. The files and the hive's free cells were the same on both. The stop comes before the new length is written, so the same disk stops at each start with the device connected. The driver host of release 1.7 has the fault.

Measured in a start from that disk, the deepest registry write used 4,428 bytes below its caller.

## 2. What changes

- **The registration's records are in pool,** and so is the target that the enabling of an interface reads.
- **A registration and an enable run on a new System thread** where less than 8 KB of stack is left (`WhRunWithStack`, `WH_INTERFACE_STACK`): always on NT 3.x, on NT 4.0 (12 KB) only for a deep caller. The caller waits and keeps the interface lock; the action takes only spin locks (the audio outputs', the device tree's, the notifications'), each for one look-up. An exception on a driver's own pointers leaves no lock held.
- **Each other write that can make a hive grow** asks for 6 KB (`WH_STACK_MARGIN`, record 0035's margin, about 1,700 bytes over the measured need) and else runs on a new System thread: `WhSetValueKey`, `WhCreateKey` and `WhFlushKey`, which the host's own keys, a hosted driver's `ZwSetValueKey` and `ZwCreateKey`, and PortCls registry keys go through.
- **Where no thread can be made** the write is refused with `STATUS_INSUFFICIENT_RESOURCES`. A disable asks for no thread and adds no allocation to those of its registry reads: it stays on the caller's stack, because the `Enabled` value is there and is written over in place, which makes no hive grow.

What stays:

- The state that the KMDF route publishes at the host's start is in volatile keys, which have no file, and is written near the top of the stack.
- A caller in another process than System keeps its call: its handles mean nothing in the System process.
- A driver's `ZwCreateKey` stays on a thread that impersonates, because the new key takes its owner from the thread. The host's own keys may be the System process's.
- An exception on the new thread is raised again on the caller's, with the same status code, so that a driver's handler runs as before; the exception record's address and parameters are not carried over.
- A caller at `APC_LEVEL` is served as before. Only a hosted driver can be one: it calls `IoRegisterDeviceInterface`, `IoSetDeviceInterfaceState` or a registry routine while it holds a fast mutex or has raised its IRQL itself. These routines are documented for `PASSIVE_LEVEL`; the host's interface lock has admitted such a caller since it was written, and refusing it now would break a driver that works. With little stack left the call goes to the host's System thread, which makes the new thread at `PASSIVE_LEVEL`.

**Known limit:** the file writes and the `ZwFlushKey` that a hosted driver makes itself go to the kernel on the driver's own stack, as before.

## 3. How it is tested

`hstack_test` runs the routines on both sides of each margin, in and out of the System process, and with no thread to be had, with altered copies each failing. `hpnp_interface_test` checks that a registration and an enable go through the stack check, that a refused or failed registration leaves no entry and no lock, and that a disable writes with no thread and no buffer of its own. The guest readings are in [nt3-registry-write-stack.md](../testing/nt3-registry-write-stack.md).
