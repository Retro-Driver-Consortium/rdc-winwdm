# 0045 - The processor affinity a hosted msi4nt image needs on NT 3.1 to 4.0, and the host's word for it

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed. Questions 530 to 535 (`docs/roadmap.md`, "Open questions").

**Roadmap:** task 4.8 (release 1), new. The maintainers decided that msi4nt's WDM build is to serve MSI and MSI-X on NT 3.1, 3.5, 3.51 and 4.0 when it runs under `WDMHOST.SYS`, instead of refusing there (maintainers: "Do option 1"). msi4nt's own side of that decision is its design record 12; this record is the host's side.

## 1. What this record is

rdc-usb-windows's `rdcuxhci.sys` compiles msi4nt (`msi4nt.h`, a single-header library of another project, MPL-2.0) in its hosted build for its interrupt mode 4. Under the host on NT 3.1 to 4.0 the library refuses every connect today: it asks the kernel's version through its resolver and, on a major version below 5, treats the system as it treats Windows 98 (msi4nt design record 03, section 4, item 2). It refuses because its fake-IRQ path needs `KeSetSystemAffinityThread` and `KeQueryActiveProcessors`, which no kernel before Windows 2000 exports, and because nothing in it was built or read for those kernels under a WDM layer.

This record makes the host supply what that path needs on NT 3.1 to 4.0, correctly with one processor and with several, and gives a hosted image a way to learn that it runs under this host and that the host vouches for those routines. It changes nothing for an image that does not ask.

## 2. What it rests on

- **What the host answers today.** `src/host/hkernel2.c` answers `KeQueryActiveProcessors` with the low *n* bits for *n* = `*KeNumberProcessors` (every bit at 32 or more) and `KeSetSystemAffinityThread` with a routine that does nothing. Both are in the host's fallback table, which `WhResolveImport` (`src/host/hexport.c`) reaches only after the running kernel's and HAL's own exports, so a kernel that exports the name keeps its own. `MmGetSystemRoutineAddress`, as the host answers it (`src/host/hkernel.c`), is `WhResolveImport("ntoskrnl.exe", name)`: a hosted image that resolves a name at run time gets the same answer as an import of it. With one processor the routine that does nothing is right. With two or more it is wrong: a caller that asked for one processor goes on running wherever it was.
- **How the hosted msi4nt image resolves.** rdc-usb-windows's `src/wdm/rdcu_hcd_msgnt.c` hands the library a resolver that, on x86, calls the `MmGetSystemRoutineAddress` its helper driver returns (`src/wdm/rdcu_hcd_msi86.c`); under the host that is the host's routine above. Before it starts the library, that file also refuses a kernel whose major version is below 5 (`RdcuM4KernelFits`, `src/wdm/rdcu_m4gate.c`). Both repositories' rules must change for the decision to reach a system; rdc-usb-windows's side is a later batch of its own.
- **What the library asks for** (msi4nt design record 03, section 2, and record 01, section 11.8): `PsGetVersion`; on the fake-IRQ path `KeSetSystemAffinityThread`, `KeQueryActiveProcessors`, `PsCreateSystemThread`, `PsTerminateSystemThread`, `ObfReferenceObject`, `ObfDereferenceObject`, `ZwClose` and on x86 `KeGetCurrentThread`; optionally `ZwCreateKey`, `ZwSetValueKey`, `KeQuerySystemTime` and `KeQueryInterruptTime`. Its static imports are the hosted set of record 03, section 2 (`IoConnectInterrupt`, `IoDisconnectInterrupt`, `MmMapIoSpace`, `MmUnmapIoSpace`, the event and wait routines, `IoIsWdmVersionAvailable`, `KeSynchronizeExecution`, `KfRaiseIrql`, `KfLowerIrql`, `KeGetCurrentIrql`). It calls `KeSetSystemAffinityThread` only on a thread of its own, at `PASSIVE_LEVEL`, with one bit set, and reads the processor's local APIC ID, its IDT gate and a drain there (record 01, sections 2 and 11).
- **The binding that works on NT 4.0**, read by msi4nt on QEMU (msi4nt design record 01, sections 7.4 to 7.7): `ZwSetInformationThread(NtCurrentThread(), ThreadAffinityMask, &mask, sizeof(KAFFINITY))` from a kernel thread at `PASSIVE_LEVEL` succeeds for each processor's bit and fails with `STATUS_INVALID_PARAMETER` for a bit past the count, on NT 4.0 SP1 with `halapic.dll` (one processor) and a switched `halmps.dll` system (two), and on 2000 SP4 and XP SP3; the thread was on the processor at `DISPATCH_LEVEL` at once in every run. msi4nt's legacy build binds this way, checks its arrival with `KeGetCurrentProcessorNumber()` (inline in the kits) and waits at most 16 clock ticks for it, and passes `msgping /own` on both NT 4.0 systems. `*KeNumberProcessors`, read through its import slot as one byte, was 1 on `halapic.dll` and 2 on `halmps.dll`.
- **What NT 3.x exports.** NT 3.1 exports no `ZwSetInformationThread` (msi4nt's header, the `MSI4NT_NT31` case of its binding) and ships no APIC-mode HAL; NT 3.5 ships `halmps.dll` alone and NT 3.51 `halapic.dll` and `halmps.dll`, and none of the three started a system on QEMU in msi4nt's readings (its roadmap, question Q8). NT 3.5 and 3.51 lack `ObfReferenceObject` and `PsGetVersion` (its Q9, NT 3.5x part); the host already answers both (`src/host/hkernel.c`, `src/host/hkernel2.c`).
- **The kits' import libraries** (read for this record from each kit's checked `NTOSKRNL.LIB`, by name): `ZwSetInformationThread` is in the NT 4.0 and NT 3.51 DDKs' libraries and not in the NT 3.1 DDK's; `KeSetAffinityThread` is in the NT 4.0 DDK's alone; `KeSetSystemAffinityThread`, `KeRevertToUserAffinityThread`, `KeQueryActiveProcessors` and `ZwQueryInformationThread` are in none of the three; `PsInitialSystemProcess` is in all three.
- **`OBJ_KERNEL_HANDLE`** does not exist before Windows 2000 (`src/host/hio120.c`, the comment of `securityInSystem`); the hosted library passes it to `PsCreateSystemThread` and, for its published state, to `ZwCreateKey`. Whether NT 3.1 to 4.0 refuse the bit or ignore it is not read.
- **The rule "detect, do not assume"** (`AGENTS.md`): the host's word must be computed on the running system, not from its version.

## 3. The design

### 3.1 `KeSetSystemAffinityThread` on more than one processor

| | How | For | Against |
|---|---|---|---|
| (a) the system service, then the arrival | at `PASSIVE_LEVEL`, `ZwSetInformationThread(NtCurrentThread(), ThreadAffinityMask, ...)` with the mask cut to the processors that run, then the look and the bounded wait of section 3.2 | the method msi4nt read on NT 4.0 with two processors; documented system service, resolved by name | the system service sets the thread's own affinity too, not a system affinity that a revert undoes (section 3.5); nothing above `PASSIVE_LEVEL` |
| (b) the thread's fields | write the affinity into the kernel's thread object and ask for a reschedule | any IRQL | an undocumented layout per release; `AGENTS.md` forbids it where another way exists |
| (c) leave it doing nothing | msi4nt binds itself on these systems as its legacy build does | no host change | a hosted image would carry two binding methods, and any other hosted driver that asks for a processor keeps being misled |
| (d) `KeSetAffinityThread` | the kernel routine that sets a thread's affinity, where exported | no system service, any IRQL the kernel allows | in the NT 4.0 DDK's library alone, not NT 3.51's; not in the DDK's documentation, so its contract would be taken from other implementations; NT 3.5x would need (a) anyway |

**Recommended: (a)** (question 530). The routine becomes:

1. One processor (`*KeNumberProcessors` 1 or absent): nothing, as now; the thread is on the only processor.
2. Above `PASSIVE_LEVEL`: nothing, and one log line per boot naming the caller's IRQL. The system service cannot be called there; the host's word (section 3.3) covers `PASSIVE_LEVEL` alone.
3. *m* = the caller's mask and the active mask of section 3.4. *m* empty: nothing, logged (Windows 2000's routine is not documented for an empty mask).
4. `ZwSetInformationThread`, resolved by `WhSystemRoutine` at the call (no import: NT 3.1's kernel lacks it). Not exported, or a failed status: nothing more, logged with the status.
5. The arrival of section 3.2.

The routine stays a `VOID NTAPI` routine of one `KAFFINITY`, at the name the kernel's own would have, and is reached only where the kernel exports none (NT 3.1 to 4.0), as now.

### 3.2 The arrival

After the service returns, the routine looks: raise to `DISPATCH_LEVEL`, read `KeGetCurrentProcessorNumber()`, lower; the processor's bit in *m* is arrival. Not arrived: one wait of the shortest relative interval (-1, in 100-nanosecond units) by `KeDelayExecutionThread`, and a new look; at most 16 waits. Still not arrived: the routine returns, with one log line naming the mask and the processor (question 531). The loop is a pure routine (`src/host/hpure.h`'s kind), given the look and the wait as routines, so that `src/qa` drives it: arrival at once, after *k* waits, never.

msi4nt's readings saw no wait in any run; the loop is kept because a `VOID` routine has no other way to keep its promise, and because the library, given the host's word, looks once more itself (msi4nt design record 12).

### 3.3 The host's word: how a hosted image learns it is under this host and what it vouches for

| | How | For | Against |
|---|---|---|---|
| (a) a routine of the host's, by name | `WkHostVouch`, answered by the host's table under `ntoskrnl.exe` as any other name, and called with the service the caller asks about | a resolver the image already has finds it, with no new import; no system exports it, so a found name means this host; the answer is computed on the running system | one name more in the host's table; the contract is this repository's, so another WDM layer would have to answer it to be accepted |
| (b) a flag in the library's host table | the client sets a bit in `MSGIRQ_HOST` | no host change | the client cannot know it without asking the host anyway; puts the trust in the client |
| (c) a registry value | the installer writes one | none at run time | says what was installed, not what runs; against "detect, do not assume" |
| (d) inference | WDM 1.10 with a kernel below 5 is taken to mean this host | nothing to add | vouches for nothing: a host that does not bind, an older `WDMHOST.SYS` among them, would be taken as one that does |

**Recommended: (a)** (question 532).

```c
/* src/include/wkvouch.h */
#define WK_VOUCH_AFFINITY 1UL
typedef ULONG (NTAPI *WK_HOST_VOUCH)(ULONG Service);
/* ULONG NTAPI WkHostVouch(ULONG Service); returns the version of the
 * host's word for Service, 0 when it gives none. */
```

`WkHostVouch(WK_VOUCH_AFFINITY)` returns 1 when, on this running system, all of these hold, and 0 otherwise:

1. The kernel is NT 3.1 to 4.0 (the host's own `WhNtVersion`); on a kernel that exports `KeSetSystemAffinityThread` the host gives no word, the kernel's routine being the kernel's.
2. One processor, or `ZwSetInformationThread` is exported by the kernel. So NT 3.1 with more than one processor gets no word (no such system has been seen; the rule needs no special case).
3. Every name of section 2's list resolves through `WhResolveImport`, the optional ones aside.
4. A thread the hosted image creates in its `DriverEntry`, its `AddDevice`, a start or a stop or at its unload is created in the System process, and `OBJ_KERNEL_HANDLE` is handled as section 3.6 says.

What version 1 promises the caller: for a caller at `PASSIVE_LEVEL`, `KeSetSystemAffinityThread` with a non-empty mask of running processors returns with the thread on a processor of that mask, or, when the system service failed or the thread did not arrive within the wait, returns having logged it, the thread's affinity then unspecified; `KeQueryActiveProcessors` answers the processors that run; the names of point 3 resolve to routines that behave as the kernel's for a hosted image. It promises nothing about the HAL: whether the HAL is in APIC mode is the library's rule (msi4nt design record 12).

`WkHostVouch` with any other service returns 0. The routine is at any IRQL up to `DISPATCH_LEVEL`, takes no lock, and computes its answer once, at the host's start, after the kernel's version and the processor count are known. `WINWDM.386` does not answer the name (Windows 95's WDM level keeps the library off its fake-IRQ path in any case).

### 3.4 `KeQueryActiveProcessors`

Kept as it is: the low *n* bits for *n* processors. NT 3.1 to 4.0 number their processors from 0 without gaps as the HAL starts them; msi4nt read count 2 equal to mask `3h` on 2000 and XP, not on NT 4.0, so this stays an inference, held by the guest reading of section 5. `KeSetSystemAffinityThread` cuts its mask with the same answer, so the two cannot disagree.

### 3.5 `KeRevertToUserAffinityThread`

The host answers no such name today, so an image that imports it does not load on NT 3.1 to 4.0, and msi4nt's hosted build does not ask for it (only its `MSI4NT_CALLER_AFFINITY` option does, which rdc-usb-windows does not build). With section 3.1's method a revert would have to restore an affinity the system service has overwritten. (a) Not supplied, as now; (b) supplied, restoring every running processor, which is the System process's affinity and so right for a system thread and wrong for a thread of a user process bound narrower. **Recommended: (a)** (question 533): no hosted driver of the RDC repositories asks for it, and an approximate revert would be a new way to mislead.

### 3.6 `OBJ_KERNEL_HANDLE`

(a) The host answers `PsCreateSystemThread` for a hosted image on NT 3.1 to 4.0 with a routine that clears `OBJ_KERNEL_HANDLE` (0x200) in the object attributes before it calls the kernel, and `ZwCreateKey` and `ZwOpenKey`, which it already answers (`src/host/hreg.c`), clear it the same way; a handle so made is in the current process's table, which point 4 of section 3.3 makes the System process for the calls the library makes; (b) leave the bit and read first whether the kernels refuse it, changing only if they do; (c) ask msi4nt to leave the bit off under the host's word. **Recommended: (a)** (question 534): the bit has no meaning before 2000, clearing it is exact there, it serves every hosted driver and not only the library, and it does not wait on a reading. The guest reading of section 5 still records whether NT 4.0 would have refused it, with a test build that does not clear it.

### 3.7 PIC-mode HALs and NT 3.1

The word of section 3.3 is about routines and is given whatever the HAL. On a PIC-mode HAL (Standard PC, the only HAL of NT 3.1) the library's own probe refuses with `MSGIRQ_STATUS_HAL_UNSUPPORTED`, as on 2000 and XP; msi4nt design record 12 holds that rule and the question whether its PIC-mode path is ever offered to a hosted image. (a) Give the word on any HAL; (b) give it on an APIC-mode HAL only, the host probing the HAL itself. **Recommended: (a)** (question 535): the HAL's mode is the library's rule and its probe the one that was read on NT 4.0's three HALs; a second probe in the host could disagree with it.

## 4. What changes, what stays

Changes: `KeSetSystemAffinityThread` binds on more than one processor (section 3.1); the new name `WkHostVouch` and its header `src/include/wkvouch.h`; the host's answer for `PsCreateSystemThread`, and the clearing of `OBJ_KERNEL_HANDLE` in the registry routines it answers, on NT 3.1 to 4.0; the pure arrival loop and the word's rule, with host tests; `docs/using/source-interface.md` names `WkHostVouch` and what version 1 promises.

Stays: every name a kernel exports keeps the kernel's routine; one processor sees no change; `KeQueryActiveProcessors`; no new import in `WDMHOST.SYS` (`ZwSetInformationThread` and `KeDelayExecutionThread` resolved by `WhSystemRoutine`), so `scripts/imports` keeps its list; Windows 95; every image that never asks for the new name.

Every other hosted driver that calls `KeSetSystemAffinityThread` at `PASSIVE_LEVEL` on a multiprocessor NT 3.5x or 4.0 is now really bound, which is what it asked for and what it gets on 2000.

## 5. How it will be tested

- **Host tests** (`src/qa`, `make check`): the arrival loop (arrival at once, after one and after 16 waits, never); the word's rule from its inputs (kernel version, processor count, the system service found, the names found), 1 only when all hold; the mask cut (empty, partial, beyond the count); the attribute clearing (0x200 cleared, every other bit kept, a NULL attributes pointer passed through, nothing done on a kernel of 5 or later).
- **Builds and checks:** `src/installer/build_msvc.py` for `WDMHOST.SYS` with no warning; `make imports` unchanged; `scripts/check-text.py`, `scripts/check-lists.py`.
- **Guest readings** (task 4.8-R; emulator readings): rdc-usb-windows's `rdcuxhci.sys` with `XhciInterruptMode` 4, built with the new msi4nt (msi4nt design record 12) and its own gate changed, under the host on NT 4.0 SP1 `halapic.dll` with one processor and on the `halmps.dll` system with two: the word given, the library's connect made, messages delivered, the message's processor recorded, a disconnect and the controller's removal; on `halmps.dll` with two processors, a hosted test caller bound to each processor in turn and its arrival logged. On NT 4.0's `hal.dll` the library's refusal and the controller running on its line. NT 3.51 on `halapic.dll` or `halmps.dll` and NT 3.5 on `halmps.dll` are read only if such a system starts on QEMU (msi4nt's Q8 found none that does); otherwise they stay unread and are said to be.

## 6. Questions

Questions 530 to 535 in `docs/roadmap.md`, "Open questions" (from this lane's fragment): 530 the binding (section 3.1), 531 a thread that does not arrive (section 3.2), 532 the host's word (section 3.3), 533 the revert (section 3.5), 534 `OBJ_KERNEL_HANDLE` (section 3.6), 535 the word on a PIC-mode HAL (section 3.7).
