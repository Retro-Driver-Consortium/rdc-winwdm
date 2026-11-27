# 0045 - The processor affinity a hosted msi4nt image needs on NT 3.1 to 4.0, and the host's word for it

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed. Questions 530 to 535 (`docs/roadmap.md`, "Open questions").

**Roadmap:** task 4.8 (release 1), new. The maintainers decided that msi4nt's WDM build is to serve MSI and MSI-X on NT 3.1, 3.5, 3.51 and 4.0 when it runs under `WDMHOST.SYS`, instead of refusing there (maintainers: "Do option 1"). msi4nt's own side of that decision is its design record 12; this record is the host's side.

## 1. What this record is

rdc-usb-windows's `rdcuxhci.sys` compiles msi4nt (`msi4nt.h`, a single-header library of another project, MPL-2.0) in its hosted build for its interrupt mode 4. Under the host on NT 3.1 to 4.0 the library refuses every connect today: it asks the kernel's version through its resolver and, on a major version below 5, treats the system as it treats Windows 98 (msi4nt design record 03, section 4, item 2). It refuses because its fake-IRQ path needs `KeSetSystemAffinityThread` and `KeQueryActiveProcessors`, which no kernel before Windows 2000 exports, and because nothing in it was built or read for those kernels under a WDM layer.

This record makes the host supply what that path needs on NT 3.1 to 4.0, correctly with one processor and with several, and gives a hosted image a way to learn that it runs under this host and that the host vouches for those routines, within limits it states. It changes nothing for an image that does not ask.

## 2. What it rests on

- **What the host answers today.** `src/host/hkernel2.c` answers `KeQueryActiveProcessors` with the low *n* bits for *n* = `*KeNumberProcessors` (every bit at 32 or more), its `processors()` taking 1 when the count is absent or not positive, and `KeSetSystemAffinityThread` with a routine that does nothing. Both are in the host's fallback tables, which `WhResolveImport` (`src/host/hexport.c`) reaches only after the running kernel's and HAL's own exports; the override tables (`WhIo120Override`, `WhRegistryOverride`, `WhKernelOverride`, `WhMdlOverride`) come before the kernel's. `MmGetSystemRoutineAddress`, as the host answers it (`src/host/hkernel.c`), is `WhResolveImport("ntoskrnl.exe", name)`: a hosted image that resolves a name at run time gets the same answer as an import of it. With one processor the routine that does nothing is right. With two or more it is wrong: a caller that asked for one processor goes on running wherever it was.
- **How the hosted msi4nt image resolves.** rdc-usb-windows's `src/wdm/rdcu_hcd_msgnt.c` hands the library a resolver that, on x86, calls the `MmGetSystemRoutineAddress` its helper driver returns (`src/wdm/rdcu_hcd_msi86.c`); under the host that is the host's routine above. Before it starts the library, that file also refuses a kernel whose major version is below 5 (`RdcuM4KernelFits`, `src/wdm/rdcu_m4gate.c`). Both repositories' rules must change for the decision to reach a system; rdc-usb-windows's side is a later batch of its own.
- **What the library asks for** (msi4nt design record 03, section 2, and record 01, section 11.8): `PsGetVersion`; on the fake-IRQ path `KeSetSystemAffinityThread`, `KeQueryActiveProcessors`, `PsCreateSystemThread`, `PsTerminateSystemThread`, `ObfReferenceObject`, `ObfDereferenceObject`, `ZwClose` and on x86 `KeGetCurrentThread`; optionally `ZwCreateKey`, `ZwSetValueKey`, `KeQuerySystemTime` and `KeQueryInterruptTime`; in a build with its ISA claim (rdc-usb-windows's is one) the claim's routines, without which only the claim is unavailable (its record 05, section 2.6). Its static imports are the hosted set of record 03, section 2. It calls `KeSetSystemAffinityThread` only on a thread of its own, at `PASSIVE_LEVEL`, with one bit set, never reverts it, and reads the processor's local APIC ID, its IDT gate and a drain there (record 01, sections 2 and 11). It creates that thread in `MsgIrqInitialize` and closes the thread's handle in the same call, before it returns (`MsgIrqpThreadStart`).
- **The binding that works on NT 4.0**, read by msi4nt on QEMU (msi4nt design record 01, sections 7.4 to 7.7): `ZwSetInformationThread(NtCurrentThread(), ThreadAffinityMask, &mask, sizeof(KAFFINITY))` from a kernel thread at `PASSIVE_LEVEL` succeeds for each processor's bit and fails with `STATUS_INVALID_PARAMETER` for a bit past the count, on NT 4.0 SP1 with `halapic.dll` (one processor) and a switched `halmps.dll` system (two), and on 2000 SP4 and XP SP3; the thread was on the processor at `DISPATCH_LEVEL` at once in every run. msi4nt's legacy build binds this way, checks its arrival with the processor's number read at `DISPATCH_LEVEL` and waits at most 16 times, and passes `msgping /own` on both NT 4.0 systems. `*KeNumberProcessors`, read through its import slot as one byte, was 1 on `halapic.dll` and 2 on `halmps.dll`. Nothing of this was run on NT 3.5 or 3.51: how `ZwSetInformationThread` behaves there is not known.
- **The kits' import libraries**, read for this record by name, not run: each kit's checked `NTOSKRNL.LIB` (the NT 4.0 DDK's `lib/i386/checked/NTOSKRNL.LIB`, SHA-256 `b20c9c35e9a637804c76187538bf61a50aa759bcdb20055723724ccfa76fd488`; the NT 3.51 DDK's `LIB/I386/CHECKED/NTOSKRNL.LIB`, `9be6d3bf651667c2fa842d515a10196cba4743e6f9e06097321cf34b4067f2f8`; the NT 3.1 DDK's `LIB/I386/CHECKED/NTOSKRNL.LIB`, `929f4067e6057fa40cc67b9c7f6a9a0f18f479e9f418dd57fe1f020db4cd03c6`), searched for the decorated name, `grep -c -a "_<name>@" <library>`: `ZwSetInformationThread` is in the NT 4.0 and NT 3.51 libraries and not in the NT 3.1 one; `KeSetAffinityThread` is in the NT 4.0 library alone; `KeSetSystemAffinityThread`, `KeRevertToUserAffinityThread`, `KeQueryActiveProcessors` and `ZwQueryInformationThread` are in none of the three; `PsInitialSystemProcess` is in all three. A library's name is what the kit links against, not proof of what a kernel of that release exports.
- **What NT 3.x ships.** NT 3.1 ships no APIC-mode HAL; NT 3.5 ships `halmps.dll` alone and NT 3.51 `halapic.dll` and `halmps.dll`, and none of the three started a system on QEMU in msi4nt's readings (its roadmap, question Q8). NT 3.5 and 3.51 lack `ObfReferenceObject` and `PsGetVersion` (its Q9, NT 3.5x part); the host already answers both (`src/host/hkernel.c`, `src/host/hkernel2.c`).
- **Where the host calls a hosted image.** `DriverEntry` from the thread that asked for the drivers to be hosted, at `PASSIVE_LEVEL` and never on a system worker (`src/host/hmain.c`, `hostNew`; design record 0035), and `AddDevice` and the start from the host's walk (`src/host/hbus.c`); not always the System process.
- **`OBJ_KERNEL_HANDLE`** does not exist before Windows 2000 (`src/host/hio120.c`, the comment of `securityInSystem`, which for that reason runs its own open, query and close in the System process); the hosted library passes it to `PsCreateSystemThread` and, for its published state, to `ZwCreateKey`. Whether NT 3.1 to 4.0 refuse the bit or ignore it is not read.
- **The processor's number.** msi4nt's look needs the current processor's number at `DISPATCH_LEVEL`. The kits give it as an inline routine of `ntddk.h`, not of `wdm.h`, which is all a hosted msi4nt image may include; no kernel of NT 3.1 to 4.0 exports a routine of that name in the libraries above.
- **The rule "detect, do not assume"** (`AGENTS.md`): the host's word must be computed on the running system, not from its version.

## 3. The design

### 3.1 `KeSetSystemAffinityThread` on more than one processor

| | How | For | Against |
|---|---|---|---|
| (a) the system service, then the arrival | at `PASSIVE_LEVEL`, `ZwSetInformationThread(NtCurrentThread(), ThreadAffinityMask, ...)` with the mask cut to the processors that run, then the look and the bounded wait of section 3.2 | the method msi4nt read on NT 4.0 with two processors; documented system service, resolved by name; every hosted driver that binds at `PASSIVE_LEVEL` is bound | binds at `PASSIVE_LEVEL` only, where Windows 2000's routine also serves `APC_LEVEL` and `DISPATCH_LEVEL`; overwrites the thread's own affinity, so it suits a thread that is bound and never reverted (section 3.5); a `VOID` routine cannot report a failure |
| (b) the thread's fields | write the affinity into the kernel's thread object and ask for a reschedule | any IRQL | an undocumented layout per release; `AGENTS.md` forbids it where another way exists |
| (c) leave it doing nothing | msi4nt binds itself on these systems as its legacy build does | no host change | a hosted image would carry two binding methods, and any other hosted driver that asks for a processor keeps being misled |
| (d) `KeSetAffinityThread` | the kernel routine that sets a thread's affinity, where exported | no system service | in the NT 4.0 DDK's library alone, not NT 3.51's; not in the DDK's documentation, so its contract would be taken from other implementations; NT 3.5x would need (a) anyway |
| (e) a private service with a status | a routine of the host's, `WkHostBindThread(KAFFINITY)` returning an `NTSTATUS`, for a dedicated thread, beside (a) | the caller learns a failure | the library would call a second host name for what the routine of (a) and its own look (msi4nt design record 12) already give; other hosted drivers gain nothing from it |

**Recommended: (a)** (question 530). It is not Windows 2000's routine; it is what the host can give with documented services, and the host's word (section 3.3) says exactly which part of the contract it covers. The routine becomes:

1. One processor, the count read and equal to 1: nothing, as now; the thread is on the only processor.
2. Above `PASSIVE_LEVEL`: nothing, as now, and one log line per boot naming the caller's IRQL. The system service cannot be called there.
3. *m* = the caller's mask and the active mask of section 3.4. *m* empty: nothing, logged (Windows 2000's routine is not documented for an empty mask).
4. `ZwSetInformationThread`, resolved once at the host's start by `WhSystemRoutine` (no import: NT 3.1's kernel lacks it). Not exported, or a failed status: nothing more, logged with the status.
5. The arrival of section 3.2.

The routine stays a `VOID NTAPI` routine of one `KAFFINITY`, at the name the kernel's own would have, and is reached only where the kernel exports none (NT 3.1 to 4.0), as now. A count that is absent or not positive is "not known": the routine then does nothing, as now, and the host gives no word (section 3.3).

### 3.2 The arrival

After the service returns, the routine looks: raise to `DISPATCH_LEVEL`, read the processor's number (section 3.7), lower; the processor's bit in *m* is arrival. Not arrived: one non-alertable wait in kernel mode, at `PASSIVE_LEVEL`, by `KeDelayExecutionThread` with the shortest relative interval (-1, in 100-nanosecond units), and a new look; at most 16 such wait attempts, so at most 17 looks. The bound is the number of attempts, not a time: a short relative wait may end before the next clock tick. Still not arrived: the routine returns, with one log line naming the mask and the processor (question 531). Each call keeps its own count; nothing is shared between callers. The loop is a pure routine (`src/host/hpure.h`'s kind), given the look and the wait as routines, so that `src/qa` drives it: arrival at once, after *k* waits, never.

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

The answer is computed once, at the host's start, before any hosted image's entry is called, after the kernel's version and the processor count are known, and kept. `WkHostVouch(WK_VOUCH_AFFINITY)` returns 1 when all of these hold on the running system, and 0 otherwise:

1. The kernel is NT 3.1 to 4.0 (the host's own `WhNtVersion`); on a kernel that exports `KeSetSystemAffinityThread` the host gives no word, the kernel's routine being the kernel's.
2. `*KeNumberProcessors` is read and positive (a count not known gives no word), and it is 1 or the kernel exports `ZwSetInformationThread`. So NT 3.1 with more than one processor gets no word.
3. Every routine the host's own answers here call resolves: `ZwSetInformationThread` and `KeDelayExecutionThread` when the count is above 1, and `PsCreateSystemThread` for section 3.6.
4. Every name the library's fake-IRQ path asks for resolves through `WhResolveImport` (section 2's list, the optional ones and the ISA claim's aside), and so does `KeGetCurrentProcessorNumber` (section 3.7).

What version 1 promises, and no more: for a caller at `PASSIVE_LEVEL` on a thread that is bound and never reverted, `KeSetSystemAffinityThread` with a non-empty mask of running processors returns with the thread on a processor of that mask, or, when the system service failed or the thread did not arrive within the attempts, returns having logged it, the thread's affinity then unspecified; `KeQueryActiveProcessors` answers the processors that run, numbered from 0; `KeGetCurrentProcessorNumber` answers the current processor's number at any IRQL; `OBJ_KERNEL_HANDLE` is handled as section 3.6 says, for a caller that closes the handle in the same context before it returns; the names of point 4 resolve. It promises nothing about the HAL (whether the HAL is in APIC mode is the library's rule, msi4nt design record 12), nothing about the ISA claim (the host answers none of the claim's routines that the systems lack, so the library finds the claim unavailable and serves the device's own line), and nothing about the process a hosted entry is called in.

`WkHostVouch` with any other service returns 0. It may be called at any IRQL up to `DISPATCH_LEVEL` and takes no lock. `WINWDM.386` does not answer the name (Windows 95's WDM level keeps the library off its fake-IRQ path in any case).

### 3.4 `KeQueryActiveProcessors`

Kept as it is: the low *n* bits for *n* processors. NT 3.1 to 4.0 number their processors from 0 without gaps as the HAL starts them; msi4nt read count 2 equal to mask `3h` on 2000 and XP, not on NT 4.0, so this stays an inference, held by the guest reading of section 5. `KeSetSystemAffinityThread` cuts its mask with the same answer, so the two cannot disagree.

### 3.5 `KeRevertToUserAffinityThread`

The host answers no such name today, so an image that imports it does not load on NT 3.1 to 4.0, and msi4nt's hosted build does not ask for it (only its `MSI4NT_CALLER_AFFINITY` option does, which rdc-usb-windows does not build and which msi4nt design record 12 keeps off these systems). With section 3.1's method a revert would have to restore an affinity the system service has overwritten. (a) Not supplied, as now; (b) supplied, restoring every running processor, which is the System process's affinity and so right for a system thread and wrong for a thread of a user process bound narrower. **Recommended: (a)** (question 533): no hosted driver of the RDC repositories asks for it, and an approximate revert would be a new way to mislead.

### 3.6 `OBJ_KERNEL_HANDLE`

(a) The host answers `PsCreateSystemThread` for a hosted image on NT 3.1 to 4.0 with a routine of an override table (consulted before the kernel's exports, an exception to "the kernel's routine first" stated as such in `src/host/hexport.c`), which copies the caller's `OBJECT_ATTRIBUTES` into a local block, clears `OBJ_KERNEL_HANDLE` (0x200) in the copy, and calls the kernel's routine, found by `WhSystemRoutine`, with the copy; the caller's block is never written; a NULL attributes pointer is passed through; on a kernel of 5 or later the override answers nothing and the kernel's routine is found as now. `ZwCreateKey` and `ZwOpenKey`, which the host already answers (`src/host/hreg.c`), clear the bit the same way. The handle is then in the current process's table, not the kernel's: for a caller that is not in the System process it is visible to that process until it is closed. Version 1 of the word covers a caller that closes it in the same context before it returns, as the library does with its thread's handle; any other caller is given the kernel's behaviour of those releases, which has no kernel handles. (b) Leave the bit and read first whether the kernels refuse it, changing only if they do. (c) Ask msi4nt to leave the bit off under the host's word. (d) Run the creation in the System process, on a system worker or attached to it, and hand back a handle valid there. **Recommended: (a)** (question 534): the bit has no meaning before 2000, clearing it on a copy is exact there and serves every hosted driver; (d) would hand back a handle that is not valid in the caller's process, and an attach is a kernel service the host avoids (`hio120.c` runs its security work on a worker instead, with no handle returned). The guest reading of section 5 still records whether NT 4.0 would have refused the bit, with a test build that does not clear it.

### 3.7 `KeGetCurrentProcessorNumber`

The host answers the name on NT 3.1 to 4.0 with a routine that reads the number from the processor's control region as the NT 4.0 DDK's `ntddk.h` declares it (the byte at `fs:[51h]` on x86, the same offset in the NT 3.51 and Windows 2000 kits' headers), callable at any IRQL, so that a hosted image that may include only `wdm.h` gets the number with no import and no layout of its own. On NT 3.1, whose kit's layout is not read here and which has one processor whenever the word is given, it answers 0. Only the name's absence from the kernel brings the host's routine, as for every fallback.

### 3.8 PIC-mode HALs and NT 3.1

The word of section 3.3 is about routines and is given whatever the HAL. On a PIC-mode HAL (Standard PC, the only HAL of NT 3.1) the library's own probe refuses with `MSGIRQ_STATUS_HAL_UNSUPPORTED`, as on 2000 and XP; msi4nt design record 12 holds that rule and the question whether its PIC-mode path is ever offered to a hosted image. (a) Give the word on any HAL; (b) give it on an APIC-mode HAL only, the host probing the HAL itself. **Recommended: (a)** (question 535): the HAL's mode is the library's rule and its probe the one that was read on NT 4.0's three HALs; a second probe in the host could disagree with it.

## 4. What changes, what stays

Changes: `KeSetSystemAffinityThread` binds at `PASSIVE_LEVEL` on more than one processor (section 3.1); `KeGetCurrentProcessorNumber` answered where the kernel lacks it (section 3.7); the new name `WkHostVouch` and its header `src/include/wkvouch.h`; an override answering `PsCreateSystemThread` on NT 3.1 to 4.0, and the clearing of `OBJ_KERNEL_HANDLE` on a copy in the registry routines the host answers (section 3.6); the pure arrival loop and the word's rule, with host tests; `docs/using/source-interface.md` names `WkHostVouch` and what version 1 promises.

Stays: every name a kernel exports keeps the kernel's routine, but `PsCreateSystemThread` on NT 3.1 to 4.0, the stated exception; one processor sees no change; `KeQueryActiveProcessors`; no new import in `WDMHOST.SYS` (`ZwSetInformationThread`, `KeDelayExecutionThread` and `PsCreateSystemThread` resolved by `WhSystemRoutine`), so `scripts/imports` keeps its list; Windows 95; every image that never asks for the new name; calls of `KeSetSystemAffinityThread` above `PASSIVE_LEVEL`, which do nothing as before.

Every other hosted driver that calls `KeSetSystemAffinityThread` at `PASSIVE_LEVEL` on a multiprocessor NT 3.5x or 4.0 is now really bound, with its thread's own affinity overwritten and no revert, which is not Windows 2000's behaviour and is said in `docs/using/source-interface.md`.

## 5. How it will be tested

- **Host tests** (`src/qa`, `make check`): the arrival loop (arrival at once, after one and after 16 wait attempts, never; each call's count its own); the word's rule from its inputs (kernel version, a count absent, 0, 1 and 2, the system service and the delay found or not, the names found or not), 1 only when all hold; the mask cut (empty, partial, beyond the count); the attribute copy (0x200 cleared in the copy, every other field and bit kept, the caller's block unchanged, a NULL pointer passed through, nothing done on a kernel of 5 or later), through a static import and through `MmGetSystemRoutineAddress`.
- **Builds and checks:** `src/installer/build_msvc.py` for `WDMHOST.SYS` with no warning; `make imports` unchanged; `scripts/check-text.py`, `scripts/check-lists.py`.
- **Guest readings** (task 4.8-R; emulator readings): rdc-usb-windows's `rdcuxhci.sys` with `XhciInterruptMode` 4, built with the new msi4nt (msi4nt design record 12) and its own gate changed, under the host on NT 4.0 SP1 `halapic.dll` with one processor and on the `halmps.dll` system with two: the word given, the claim found unavailable, the library's connect on the device's own line, messages delivered on processor 1 with the client's calls on processor 0 where the client lets the target be chosen, a disconnect and the controller's removal; on `halmps.dll`, a hosted test caller bound to each processor in turn, its arrival logged, once from a thread of the System process and once from a thread that is not; whether NT 4.0 refuses `OBJ_KERNEL_HANDLE`, by a test build that does not clear it. On NT 4.0's `hal.dll` the library's refusal and the controller on its line. NT 3.51 on `halapic.dll` or `halmps.dll` and NT 3.5 on `halmps.dll` are read only if such a system starts on QEMU (msi4nt's Q8 found none that does); otherwise they stay unread and are said to be.

## 6. Questions

Questions 530 to 535 in `docs/roadmap.md`, "Open questions" (from this lane's fragment): 530 the binding (section 3.1), 531 a thread that does not arrive (section 3.2), 532 the host's word (section 3.3), 533 the revert (section 3.5), 534 `OBJ_KERNEL_HANDLE` (section 3.6), 535 the word on a PIC-mode HAL (section 3.8).
