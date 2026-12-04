# The second stage's names beyond WDM 1.0: test record

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was read for design record 0025: the names of Windows 98 Second Edition's set that `WINWDM.386` lacked, those the record adds, their host tests and altered copies, the images and the import check. The checks in sections 1 to 4 ran on the host. Section 5 points to the Windows 95 OSR2 PortCls library reading.

## 1. The names counted

**Run:** rdc-usb-windows' `python -I scripts/gap/winwdm.py --winwdm <this branch> --class <rdc-usb-class-drivers dev> --out <scratch>` (rdc-usb-windows `dev` at `4c30a306`), at this branch's base `953e5e8`; then its rows needed by "98 SE" and missing on Windows 95 set against `src/qa/wdm_level_surface.py`'s `vmm_names` (every export table of `src/kernel/vxd_*.c` and the shared tables), first at the base, then at this record's commit.

**Observed:** the script's summary gave 86 names of the 439 missing on Windows 95, as rdc-usb-windows' study has it. Five of them (`IoCreateFile`, `ZwCreateFile`, `ZwReadFile`, `ZwWriteFile`, `ZwQueryInformationFile`) are in `WkFileExports`, which the script does not read: 81 missing at the base. At this record's commit 55 are missing; the 26 added are those of the record's sections 3.1 to 3.5. The 55, as the record's section 4 groups them:

- Declared in neither kit read (33): `ZwClearEvent`, `ZwResetEvent`, `ZwPulseEvent`, `ZwQueryEvent`, `KeInitializeApc`, `KeInsertQueueApc`, `KeRemoveQueueApc`, `KfRaiseIrqlToDpcLevel`, `KdComPortInUse`, `HalFlushCommonBuffer`, `IoCreateDriver`, `IoCreateDriverObject`, `IoDriverObjectType`, `IoRegisterDeviceInterfaceByDevnode`, `IoReportDeviceStatus`, `IoSetDeviceProperty`, `IoUnregisterDeviceInterface`, `NtGetDevnodeFromFileHandle`, `NtInitiatePowerAction`, `NtLoadDriver`, `NtPowerInformation`, `NtRequestWakeupLatency`, `NtSetSystemPowerState`, `NtSetThreadExecutionState`, `ObReferenceObjectByName`, `PoQueryPowerSequence`, `RtlRaiseException`, `RtlUnwind`, `_abnormal_termination`, `_except_handler2`, `_except_handler3`, `_global_unwind2`, `_local_unwind2`.
- Structured exceptions declared in a kit (6): `ExRaiseStatus`, `ExRaiseAccessViolation`, `ExRaiseDatatypeMisalignment`, `ProbeForRead`, `ProbeForWrite`, `RtlRaiseStatus`.
- Documented, outside task 3.2's groups (14): `RtlInitializeBitMap`, `RtlSetAllBits`, `RtlSetBits`, `RtlInt64ToUnicodeString`, `RtlUnicodeStringToAnsiSize`, `RtlUnicodeToMultiByteN`, `SeAssignSecurity`, `SeDeassignSecurity`, `IoGetCurrentIrpStackLocation`, `NtCreateFile`, `ZwAllocateVirtualMemory`, `ZwFreeVirtualMemory`, `ZwDeviceIoControlFile`, `ZwLoadDriver`.
- Documented, in the groups, left out (2): `HalAllocateAdapterChannel`, `HalAssignSlotResources`.

"Declared" was read as an identifier of the Windows 2000 DDK's `inc/ddk/ntddk.h` or `inc/wdm.h`, or of WDK 7.1's `inc/ddk/ntddk.h`, `wdm.h` or `ntifs.h` (each file's comments taken out first; `docs/references/README.md` gives their SHA-256).

`PORTCLS.SYS`'s 13 imports (`scripts/imports/portcls.sys.allow`) set against the same tables: 3 missing at the base (`hal.dll!KeLowerIrql`, `hal.dll!KeRaiseIrql`, `ntoskrnl.exe!ExInterlockedAddUlong`), none at this record's commit. A reading of names, not of behaviour.

## 2. Host tests

**Run:** `make -k check kernel imports` in a copy of `src` of branch `wt/wwnext7` at the commit this record is committed with (the build host's GCC under WSL, the i686 MinGW-w64 cross compiler 13.2.0, NASM and JWlink of `docs/testing/vmm-stage-2.md`, section 1).

**Observed:** `make` ended with status 0; every host test printed its pass line and none a failure. The ones this record changes, against `dev` at `953e5e8` run the same way:

- `vmm_sync_test` (new): "PASS: 131 checks of the names beyond WDM 1.0 (design record 0025)": `KeRaiseIrql` above DISPATCH_LEVEL masking and `KeLowerIrql` unmasking; `ExInterlockedAddUlong`'s value before; `ExInterlockedFlushSList` on a two-entry chain linked by hand and on none; events by handle unnamed, named, relative to a directory handle, with `OBJ_OPENIF`, colliding, under a missing directory, against a name of another kind, opened and not found, set with their previous state, waited on through `ZwWaitForSingleObject` (a synchronization event waking one thread and resetting), `ObReferenceObjectByHandle`'s pointer read and cleared as a `KEVENT`, the name kept while a handle holds the event and gone with the last though a referenced pointer keeps the event (the same name then making a new one), a name that cannot be kept taking its object with it; executive resources: recursion of both kinds, a shared owner granted again while an exclusive waiter waits, the exclusive waiter woken at the release with the clock not moved, the shared waiter after it, the waiter counts, a refusal in a DPC and in a thread at DISPATCH_LEVEL, six shared owners (the table grown past four), a fifth owner the table cannot take waiting and granted at a release, a caller outside the threads waiting through passes, a release by a caller that holds nothing, reinitialize, delete and an initialize with no pool; no pool block left.
- `vmm_irq_test`: "PASS: 74 interrupt checks" (42 at the base): `HalGetInterruptVector` for each of the four bus types at levels 0, 10 and 15, a level of 16, two other bus types and no IRQL pointer, its vector and IRQL passed to `IoConnectInterrupt`; `HalTranslateBusAddress` for memory and ports on each bus type, the port FFFFh, a port above it, an address above 4 GB, address space 2, another bus type and missing pointers.
- `vmm_hio_test`: "PASS: 83 I/O manager checks" (81 at the base): `IoGetConfigurationInformation`, one block, its counts zero, a driver's count kept.
- `vmm_dma_test` (it prints no count): `HalGetAdapter` refusing slave DMA and giving a 24-bit adapter of three map registers; `HalAllocateCommonBuffer` and `HalFreeCommonBuffer` below 16 MB; `HalReadDmaCounter`; a page above 16 MB bounced through `IoMapTransfer` and `IoFlushAdapterBuffers` both ways; `IoFreeMapRegisters` giving the bounce page back; a channel kept and `IoFreeAdapterChannel` granting the next; a 32-bit adapter mapping the page as its own address; an object of another kind and none refused or ignored by each.
- `scripts/check-imports.py --self-test`: "53 cases, 0 wrong" (43 at the base); section 3.

## 3. Altered copies

Each altered copy changes one place of a source in a copy, builds its test with the build host's compiler (or runs the copy of the check's self-test) and runs it; a copy that hung was stopped after 60 seconds. Script and log: `alter.py` and `alter3.log` of the branch's work, not tracked.

All 27 failed their test (a hang stopped after 60 seconds, or a crash, counted as a failure). An earlier run's copy that made only `mayWait`'s last line answer TRUE did not fail, since a DPC runs at DISPATCH_LEVEL and the IRQL test before it refuses it alone; it was replaced by the two `mayWait` copies below, and the case of a thread at DISPATCH_LEVEL added:

| Copy | Test | Result |
|---|---|---|
| a release sets no event | `vmm_sync_test` | hung (the exclusive waiter never woken with the clock still) |
| a new shared owner granted past an exclusive waiter | `vmm_sync_test` | 11 failures |
| a shared owner not found again | `vmm_sync_test` | hung (the owner waits behind the waiter that waits for it) |
| any caller may wait | `vmm_sync_test` | hung (a DPC waiting) |
| the IRQL not looked at | `vmm_sync_test` | hung (a thread at DISPATCH_LEVEL waiting) |
| the owner table never grown | `vmm_sync_test` | 3 failures |
| `ExInterlockedFlushSList` keeping the depth | `vmm_sync_test` | 2 failures |
| `ExInterlockedAddUlong` returning the new value | `vmm_sync_test` | 3 failures |
| `KeLowerIrql` not unmasking | `vmm_sync_test` | 5 failures |
| an event's name kept after its last handle | `vmm_sync_test` | crashed (signal 11) |
| an event's name never dropped | `vmm_sync_test` | crashed (signal 11) |
| `OBJ_OPENIF` ignored | `vmm_sync_test` | 4 failures |
| `ZwSetEvent` on any object | `vmm_sync_test` | crashed (signal 11) |
| a release by a caller that holds nothing taken as exclusive | `vmm_sync_test` | hung |
| `WkNameForObject` without the parent check | `vmm_sync_test` | 4 failures |
| `HalGetInterruptVector`'s IRQL the level | `vmm_irq_test` | 13 failures |
| a port above FFFFh translated | `vmm_irq_test` | 3 failures |
| any bus type up to `PCIBus` taken | `vmm_irq_test` | 4 failures |
| the configuration block reset at each call | `vmm_hio_test` | 2 failures |
| `IoFlushAdapterBuffers` answering TRUE for a foreign adapter | `vmm_dma_test` | 2 failures |
| `IoFreeAdapterChannel` doing nothing | `vmm_dma_test` | 2 failures |
| `HalAllocateCommonBuffer` leaving a foreign adapter's address | `vmm_dma_test` | 2 failures |
| the check not consulting the fixups | `check-imports.py --self-test` | 2 of 53 wrong |
| the check reading the first offset of a source list only | `check-imports.py --self-test` | 1 of 53 wrong |
| the check discarding a source list's offsets | `check-imports.py --self-test` | 1 of 53 wrong |
| the check taking fixups to imported modules | `check-imports.py --self-test` | 1 of 53 wrong |
| the check taking the chaining flag | `check-imports.py --self-test` | 1 of 53 wrong |

## 4. The images and the import check

**Run:** the same `make`: `kernel` (the NT and VMM images) and `imports` (`scripts/check-imports.py` over the twenty images the Makefile names).

**Observed:** the images linked; at the record's first commit (`a086145`) `WINWDM.386` and each `W1xx.386` were 212,317 bytes, `WINWDM.386` SHA-256 `b3a73fe4e91eb3bc5f3e65adca5be3605030ce785bbb84e2ae1d0580d9d8690a`, and with the check as it stood at the base the six VMM images failed: "imports vxd-8b00!02bc, which its list does not hold". The bytes at file offset 103AAh of that `WINWDM.386` are `88 14 CD 20 BC 02 00`, `mov [ecx*8+0002BC20h], dl`, whose SIB byte and the low byte of its relocated address read as `int 20h`. At the commit this record is committed with, built with WSL's binutils-mingw-w64 2.45.90: each VMM image 212,605 bytes, `WINWDM.386` SHA-256 `8a1579793bffd25e187936e37c90c14842c5a8b45a3d56c6a74055da01d68451` as built (the build is not yet reproducible, task 0.7); the same bytes came from a build with the binutils 2.41.90 of `docs/testing/build-reproduction.md`, section 1, bound in place of the system's (single build each); that image no longer holds those seven bytes. With the check of record 0025, section 5: "check-imports: 20 images, 0 failed", each VMM image "66 imports" against its list, so every listed service is still read. `scripts/check-text.py`: OK.

## 5. Guest readings

A single Windows 95 OSR2 QEMU emulator reading started `rdcuxhci.sys`,
mapped `PORTCLS.SYS` as a library and started the USB audio interface
(task 5.1-R, [PortCls library reading](portcls-library-reading.md)).
The individual names' behaviour is read by host tests. A repeat of the
full reading in [vmm-stage-2.md](vmm-stage-2.md), section 4.6, remains
unrecorded here.
