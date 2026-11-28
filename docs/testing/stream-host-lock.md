# The driver host's locking routine for STREAM.SYS

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was read for design record 0033, section 8, step 5 (section 3.10, question 348): the driver host links the `MmProbeAndLockPages` import of this project's `STREAM.SYS` to `WhStreamProbeAndLock` (`src/host/hstrlock.asm`, with `src/host/hstrlockc.c`), which calls the kernel's routine under an exception frame on the caller's stack and returns with the MDL not locked where the kernel raised. Which image gets it is `WhStreamLockImage` in `src/host/hpure.h`, used by `link` in `src/host/hload.c`. The [stream class final-round readings](stream-class-final-round-readings.md) record the NT 4.0 QEMU follow-up tracing two client threads in the routine's failed-probe path at once (section 3).

## 1. Which image gets the routine

`hpure_test` (`src/mk/nt.mk`, `make check`), compiled by GCC under WSL 2 with the Makefile's flags: 97 checks, 0 failures. Its new part builds an export directory as the loader maps it and checks: `stream.sys` in three cases with the mark `WinWdmStreamClass` gets the routine, the mark first or last in the table; the mark with nine other names (`ks.sys`, `portcls.sys`, `mystream.sys`, `stream.sy`, `stream.sys2`, `stream`, `stream.dll`, `xstream.sys`, the empty name) does not; `stream.sys` with no export directory, with a table of names that lacks the mark, with an empty table, or with the mark beyond the table's count, does not; five names like the mark (one character short, lower case, upper case, one character more, a leading underscore) are not the mark.

Eight altered copies of `hpure.h`, each shown to fail it: the name not read (9 checks fail), the mark not read (11), the name compared in one case only (2), a prefix of the name accepted (1), a prefix of the mark accepted (1), a name past the table's count read (1), an image with no export directory read at offset 0 (1), the mark compared in any case (2).

## 2. The routine

`strlock_w32.exe`, built and run by `src/installer/build_msvc.py`'s `selftest` group on the Windows build host (MSVC 6.0, NASM): `hstrlock.asm` assembled with `WK_STRLOCK_POINTER`, the kernel's routine replaced by a probe of the test's own and the kernel's `RtlUnwind` by the Win32 one of `ntdll.dll`, over the same i386 handler chain at FS:[0] that NT keeps for each thread. A reading in user mode on the build host, not under the NT kernel. 38 checks, 0 failures: a probe that locks; a raise; a fault; a non-continuable raise; a raise under a `__finally` of the probe's own, which runs once in the unwind; a raise under an `__except` whose filter passes it on, asked once; for each, the MDL not locked, the probe's rest not run, the failure said once with its exception code, the mode and the operation passed on, FS:[0], ESP, EBX, ESI and EDI as before; a call of the routine inside the probe, the inner raise caught by the inner frame and the outer probe going on; the handler alone passing on, untouched, a record flagged unwinding, exit unwinding, both, nested and nested with non-continuable; two threads at once, 3000 calls each, locks, faults and raises after a yield mixed, every result and the chain as before.

Eight altered copies of `hstrlock.asm`, each shown to fail it: the chain not put back (4 checks fail), no unwind (1), an unwinding record not passed on and a nested record not passed on (each ended by the system, exit `C0000029h`, an invalid unwind target), EBX not restored (7), the catch not marked (8), the code not kept (8), EBP not taken back from the frame (8).

`WDMHOST.SYS` built by the `host` group links it, 97 imports, `ntoskrnl.exe!RtlUnwind` new among them; `scripts/check-imports.py` passes it against `scripts/imports/wdmhost.sys.allow`. `RtlUnwind` is the kernel's on every NT release from 3.1 to 4.0: `WKW110.SYS` imports it and unwinds a frame of its own chain at FS:[0] with it on all four (`docs/testing/wdm-110-surface.md`, section 4.5; `src/qa/wdm110_test.c`'s checks of structured exceptions).

## 3. Guest readings

In the NT 4.0 final-round QEMU emulator readings, one per minidriver,
`STREAM.SYS` linked to `WhStreamProbeAndLock`. Bad-buffer reads by both `STRMTEST.EXE` threads
returned `STATUS_INVALID_USER_BUFFER`, and a valid read succeeded
afterwards. The `avs-53r-nt40-1` follow-up traced two distinct client
threads in the failed-probe path at once, covering the "at once" clause
of `streamb-nt40-badbuf` ([stream class final-round readings](stream-class-final-round-readings.md)).
