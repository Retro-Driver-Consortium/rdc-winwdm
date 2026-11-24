# 0007 - Structured exceptions in hosted drivers on the VMM backend

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed. Agreed under the maintainers' blanket decision once an independent review agrees it (`AGENTS.md`, "How work is done"; roadmap question 11). Section 3, the load check, is built; section 4 is the plan of what follows, of which the first step is read in part and nothing is built. Its choices were taken by the recommended option and are recorded as delegated (section 7).

## 1. What this record is

Record 0005, section 3.6, left five names of the WDM surface unsupplied on the VMM backend, `ExRaiseStatus`, `RtlRaiseException`, `RtlUnwind`, `ProbeForRead` and `ProbeForWrite`, because a compiler keeps its chain of handlers at FS:[0] and Windows 95's FS in ring 0 is the flat segment: FS:[0] is linear address 0, the interrupt vectors of the current virtual machine. (maintainers: "Load check now, then full fix (Recommended)"), put as: try to detect and refuse drivers that use `__try` at load; then build the private FS segment and supply the five functions; file functions later.

The host on NT is not touched: the NT releases have the chain.

## 2. What it rests on

- **FS in a hosted thread on Windows 95 OSR2:** 30h, base 0, limit FFFFFFFFh, access 93h (`docs/testing/wdm-110-surface.md`, section 4.6).
- **What compilers write.** The routine's entry saves the old head (`mov eax, fs:[0]`, `push`) and stores the new one at the absolute address 0 of FS; the leaving stores the old one back. Read in the native i386 driver files at hand (about 730 in three collections of files of the NT 3.1 to 4.0, Windows 2000 and Windows 9x systems and kits): every file with such a store in an executable section also imports a C run-time handler of the kernel's (`_except_handler3`, `_local_unwind2`) or `RtlUnwind`; 136 of 553, 5 of 79 and 14 of 96. No file had the store and no such import. A few (4 and 1) had the import and no store found, and a few (9 and 1) read FS elsewhere (`fs:[124h]`, the current thread on NT).
- **What they import.** On NT the kernel exports `_except_handler3`. This backend does not supply it, so an image that imports it has a missing name, which has it refused today, so most drivers compiled with `__try` never reach the check. The check is for those that link a handler of their own statically, and for after section 4, step 6.

## 3. The load check

**What it looks for** (`kernel/vxd_seh.c`, plain C over the file's bytes, used by stage 2 and by stage 1's `WkVxdLoad`):

1. in every section marked code or executable, a store to FS:[0] by its absolute address: `mov fs:[0],reg`, `mov fs:[0],eax`, `pop fs:[0]`, `mov dword fs:[0],imm32`, each with a 32-bit address and, with the address-size prefix before or behind FS's, a 16-bit one. The bytes of the address being zeros is what keeps ordinary bytes from being taken for one: six or seven bytes, five or more of them fixed;
2. a load configuration directory with a SafeSEH table that is not empty: the linker was given handlers, whatever way the code reaches FS.

What it does not look for, and why: the imports, which the loader already refuses by name when they are missing; reads of FS, which do no harm here and are in drivers with no handler (`fs:[124h]`); a store through a register (`mov fs:[eax],esp`), three bytes and no zeros, which ordinary code matches by chance. That form stays undetected, as does code generated at run time or unpacked. The check refuses nothing it cannot show a store for, with one exception: an image whose headers it cannot walk is refused, since nothing can be said of it.

**What is done.** An image that has it is mapped, reported in the log with the place, and not run: `DriverEntry` is not called and its devnode gets no driver (`STATUS_NOT_SUPPORTED`). Stage 1's loader counts it as a missing name (`fs!structured exceptions`), so that only a client that asks for the image to run regardless runs it.

**What a false refusal costs.** A driver whose `__try` is on no path it takes loads today and works, and would be refused: its device then has no driver. What a miss costs is the first interrupt vector of a virtual machine overwritten and restored around each `__try`, with interrupts on between, and an exception delivered through it. The second is worse and silent, so the check refuses, and there is a way round it for a driver that is known not to reach it.

**The override:** the string `AllowExceptions` with the value `1` in the devnode's software key (the key that has `NTMPDriver`), read when the image is loaded, which is once for a file: a change takes a restart. It is per driver and off by default; the log says that it was used. It stays a way to run a driver that is refused falsely, and is not an answer for one that takes exceptions.

**Limits of it:** it is a check of code as it stands in the file. It says that an image does not store at FS:[0] in the forms above; it does not say that an image takes no exceptions.

## 4. The segment, in steps

Each step is built, tested on the build host and read on Windows 95 before the next; after each the five names stay unsupplied until step 6. All of it is in the VMM backend's own assembler and scheduler; no hosted image changes.

1. **What survives.** Read whether another selector put in FS in a hosted thread is still there after interrupts, after waits and after each VMM service, and what FS an interrupt handler of the VMM's sees. The first part is read (`docs/testing/vmm-seh-load-check.md`, section 2): on Windows 95 OSR2 a selector put in FS was kept through two seconds of interrupts, and was gone after every wait, where FS was 30h. So a segment lasts between waits and is loaded at each entry. Not yet read: what an interrupt handler of another VxD's sees while it runs, and each VMM service. The first decides whether step 3 stands.
2. **The segment.** One data selector allocated with the VMM's `_Allocate_GDT_Selector` at initialisation, freed at exit: base a 4 KB block of WINWDM's own, limit 4 KB less 1, the first doubleword the chain's head (FFFFFFFFh, its end), the next two the stack's bounds (the form of NT's TIB, whose first three words some compilers' run time reads). Loaded nowhere yet. A selector's own block is enough: the backend runs on one processor.
3. **The switch at the entries.** FS is WINWDM's while hosted code runs and the VMM's otherwise. The entries, from record 0005, section 3.6, and the thunks of `vxd.asm` and `vxd_plat.asm`: `event_thunk`, `timeout_thunk` and `tick_thunk`; `_WkVpicdHardwareThunk`; the control procedure's stage-2 calls (`WkStage2Init`, `WkStage2InitComplete`, `WkStage2NewDevnode`, `WkStage2Exit`), `WkRunEvent`, the semaphore's and the device control's calls; CONFIGMG's handler calls; the stage-1 loader's `WkVxdLoad`. Each saves FS as it found it and loads WINWDM's, and puts the saved one back on leaving; nested entries nest by it. The leavings: every thunk that calls a VMM service from hosted code (`WkVmm*`, `WkVpicd*`, `WkFile*`, VMM event posting). If step 1 finds that FS survives the services and that the VMM's own handlers reload it or never read it, the thunks are left as they are; if not, each puts the VMM's FS back for the call, in one macro. An interrupt taken in hosted code that runs another VxD's handler with WINWDM's FS is the case step 1 must answer first; where it does not, the hardware entry of the VMM's is not WINWDM's to wrap and this design stops here, with the check of section 3 as the answer.
4. **A chain per thread.** `WkPlatSwitchStacks` saves and restores the head and the bounds with the stack it changes, so that a thread's frames are its own; a thread starts with the end of the chain. Nested entries (an interrupt, a deferred call) start a chain of their own and put the interrupted one back: an exception in an interrupt handler must not unwind the frames of what it interrupted.
5. **The dispatcher and the unwinding,** plain C over frames, tested on the build host with frames and handlers of its own: walk the chain with the bounds checked, call each handler with the arguments and the frame it documents, `ExceptionContinueSearch`, `ExceptionContinueExecution`, nested and collided exceptions, an exception with no handler (`KeBugCheckEx` 1Eh, as the documented behaviour of the kernel), and `RtlUnwind` to a frame. The order is the documented one of the 98 Second Edition kit and of the NT kernel's readings of `WKW110.SYS` in record 0005, which is the oracle: the same driver must print the same lines on both.
6. **The five names,** with `_except_handler3` and `_local_unwind2`, which the images of section 2 import. Only with them may the load check of section 3 be narrowed, by question 57: a store at FS:[0] then reaches WINWDM's segment.
7. **The VMM's own faults** (`Install_Exception_Handler`, by address range): a fault in hosted code becomes an exception in its chain. Separate, and last, since a fault that has no handler is the VMM's as it is now.

The file functions (`IoCreateFile`, `ZwCreateFile`, `ZwReadFile`, `ZwWriteFile`, `ZwQueryInformationFile`) are left for later, as the maintainers said: they wait for a thread of the VMM's own (record 0005, section 3.6).

## 5. How it is tested

- **Host tests:** `vmm_seh_test` over images made in the test, every form of section 3 and what is none, images cut at each length, a bent header; `vmm_pnplife_test`, over the real Plug and Play manager: an image that stores at FS:[0] is mapped and not run, also with the value `0`, and one with `1` is run.
- **Guest readings on Windows 95 OSR2** (`docs/testing/vmm-seh-load-check.md`): `WKSEHT.SYS`, whose own code stores at FS:[0] with interrupts off and reads it back. Without the value: refused, `DriverEntry` not called. With it: what its store reached, and the survival of another selector.

## 6. Status of what is built

The load check, its override and the tests of section 5. Readings: section 5's document. Of section 4, step 1 is read in part; steps 2 to 7 are not built.

## 7. Questions

Each is also a numbered question of `docs/roadmap.md`; taken as recommended, delegated.

- **55:** what the load check refuses.
- **56:** the override.
- **57:** when the check is narrowed, and by what the segment's switch may be refused.
