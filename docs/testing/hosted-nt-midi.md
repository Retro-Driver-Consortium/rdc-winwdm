# Hosted NT WinMM MIDI host checks

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

These checks cover the NT implementation in [design record 0049](../design/0049-hosted-winmm-wave-and-midi.md), section 4 step 1.

- On a Windows build host, `build_msvc.py nt class host tests selftest` passed with MSVC 6.0 and the Windows 2000 and NT 4.0 DDKs. The `w32` group built HOSTCTL.EXE and WDMWAVE.DLL with Open Watcom 2. The WDMWAVE.DLL export table contained DriverProc, wodMessage, widMessage, modMessage and midMessage.
- `scripts/check-imports.py` held the built WDMHOST.SYS, HOSTCTL.EXE and WDMWAVE.DLL to their import lists. The files had 107, 56 and 41 imports respectively. All three passed.
- In `src`, compiled `qa/hostctl_test.c` and `qa/wavemidi_test.c` with the Windows host GCC and the Makefile's `-std=c11 -Wall -Wextra -Werror -O2` flags. HOSTCTL passed 86,886 checks, including the fake Drivers32 profile and desktop rollback and uninstall order checks. The MIDI test passed 222 checks per run, including ten consecutive runs with the fake hosted registry and KS transport, host threads and events, and simulated WinMM callbacks.
- `src/installer/check_nsis.py --dummy` compiled the desktop installers with NSIS 3.11 and verified their packed stand-in inputs. This was a compile and package check with dummy inputs.
- `scripts/check-text.py` and `scripts/check-lists.py` passed, including the gathered roadmap in memory.

After the NT fixes, the MSVC 6.0 and Open Watcom 2 builds passed again.
WDMWAVE.DLL exported the same five names. The import check passed on the
three NT images listed above and both PORTCLS.SYS images, with 13 imports
for NT and 72 for Windows 95.

- The Windows GCC MIDI test passed 337 checks in each of ten consecutive
  runs. The fake transport covered a completed read when STOP won the
  worker wake, malformed-event timestamps, allocation and busy results,
  callback routing, input reset with a pending read, and reset of a
  partially written output header. It exercised SysEx discard without a
  buffer and used the Windows 2000 DDK dispatch numbers for position and
  header preparation. With a stalled STOP or a read that never completed
  after cancellation, the command returned MIDIERR_NOTREADY and kept the
  stream alive for retry.
- HOSTCTL passed 86,926 checks. The real adapter code used fake Win32
  profile calls to exercise the common Drivers32 mapping, malformed
  ownership markers and read failures. The PortCls MIDI test exercised
  the pin instance-limit result and verified that retiring a canceled
  render head clears its partial-event cursor. The PortCls dispatcher
  test also passed.
- The NSIS dummy package, text and gathered list checks passed again.

The NT 3.1 to 4.0 guest readings in section 4 step 2 remain owed. These
include the native MIDI coexistence and slot tests that gate primary-slot
takeover on NT 3.1, and wave playback and capture regressions.

## PortCls service notification reentry

A single NT 3.51 QEMU xHCI duplex run passed PCM playback and capture.
The WinMM MIDI loopback failed in both directions and the run timed out
waiting for removal. The WDMHOST fault was in the render update at its
post-Write access to the current packet. The inferred sequence is
that Write notified inline and the nested update retired the packet.
The saved QEMU command used one CPU. The outer update held the pin
spin lock at DISPATCH_LEVEL, where the uniprocessor HAL's IRQL-based
acquire allows a synchronous call on the same CPU to reenter. See
[the pin-lock explanation in record 0049](../design/0049-hosted-winmm-wave-and-midi.md#hosted-portcls-service-notifications).
The NT 4.0 run also timed out without per-stream verdicts.

The NT 3.51 base image used by the rig has SHA-256
`ece7cfbda07969ab9fedfd5c00811a7350cd85123aba67aef100b7fae38414be`.
Read `WINNT35/SYSTEM32/HAL.DLL` from its FAT16 partition with the rig's
`ntboot.Fat16.read_file`. The extracted HAL has SHA-256
`29b9283b47a1a451e3143ee9d2aab2409215cdf81aa86b8b87b4c59e7a4e351c`.
WDMHOST imports the stdcall `hal.dll!KeAcquireSpinLock`
(`src/kernel/nt_legacy.h`, `scripts/imports/wdmhost.sys.allow`).
`objdump -p HAL.DLL` locates that export at RVA `0x0c96`.
`objdump -d --start-address=0x80400c96 --stop-address=0x80400ca8 HAL.DLL`
shows it passing the lock pointer to the HAL's `KfAcquireSpinLock` at RVA
`0x44a0` and storing the returned IRQL through the caller's output pointer.
`objdump -d --start-address=0x804044a0 --stop-address=0x804044ad HAL.DLL`
shows that the helper returns the old IRQL and sets IRQL to
DISPATCH_LEVEL. Neither routine accesses the caller's lock word.

The regression in `portcls_midi_test` passed nine cases with Windows
host GCC and the Makefile flags. A simulated miniport Write requests
service twice before the update uses its packet again. The test models a
direct update and a DPC-driven update. It observes one packet retirement
in each case, one coalesced follow-up for the active DPC, and the queued
reference surviving the caller's release. The PortCls dispatch test
passed five cases and the resource test passed 43 checks with
`-D_TCHAR_DEFINED` for the MinGW host shim. The WinMM MIDI test passed
337 checks, HOSTCTL passed 86,926 checks, and both WinMM95 host tests
passed. Of the 94 Makefile C host test executables, 56 passed on the
Windows host, including the resource test with the shim option. Another
34 failed to build with the native kit, three required a 32-bit C
runtime, and `hrundown_test` timed out twice.

`build_msvc.py host class` passed with MSVC 6.0, the Windows 2000 DDK
headers and NT 4.0 DDK import libraries. `scripts/check-imports.py`
passed for WDMHOST.SYS (107 imports), Windows 95 PORTCLS.SYS (71 after
dropping KeGetCurrentIrql from the 72 above) and NT PORTCLS.SYS (13),
with 88 import checker self-tests passing. The
Windows 95 stand-in name check, `check-text.py` and `check-lists.py`
also passed.

The WDMHOST.SYS SHA-256 is
`456d464417d4d5fb7b7bfbec1afd1053a094ceab9f3d7b67a84555e2b14c8ed0`.
The local and remote rigs verified the 28-file manifest and passed
offline preflight for NT 3.51 and NT 4.0. The guest loopback and
removal reruns with this image are owed.


### Timer-paced follow-up

The PortCls MIDI host test passed 11 cases with Windows GCC and the
Makefile flags. The busy Write notified on each pass without retiring
its packet. Each pass left the DPC queue empty until a new timer expiry.
Once Write made progress, the packet retired once and the final pass
dropped the group's last reference. The test also covered a caller-facing
timer expiry submitting an ordinary service request. The dispatch and
resource tests and the 337 WinMM MIDI checks passed.

The MSVC 6.0 host and class build passed. The import check passed for
WDMHOST.SYS (107), NT PORTCLS.SYS (13) and Windows 95 PORTCLS.SYS (72).
The Windows 95 library gained KeQueryTimeIncrement for the retry timer.
The import check's 88 self-tests passed.

The refreshed rig package's WDMHOST.SYS has SHA-256
`34ec9dc998ac1345456fd8419ef5033e89e7af6c1a2c278fb63cec57e1f19db6`.
All 28 local manifest entries verified. Local offline preflight passed
for the NT 3.51 and NT 4.0 QEMU xHCI duplex setups. Guest loopback and
removal with this image remain owed.
