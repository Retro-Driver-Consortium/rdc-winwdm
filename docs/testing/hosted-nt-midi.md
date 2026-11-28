# Hosted NT WinMM wave and MIDI checks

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

The readings still owed include NT 3.1 and NT 3.50, native MIDI hardware
coexistence and the slot tests that gate primary-slot takeover on NT 3.1,
and the Windows 95 legs in section 4 step 4. The NT 3.51 and NT 4.0
readings below include wave playback and capture regressions.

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


## Surprise removal and HOSTCTL remove host checks

The hosted NT surprise removal fix (88e8879) passed 14 PortCls MIDI
cases (2 admission, 5 retirement, 3 removal and 4 notification), the
PortCls dispatch test and all 349 WinMM MIDI checks. The removal cases
cover queue admission after removal, draining a pending capture request
and completing a partially written MIDI packet. HOSTCTL remove
(ac8b3aa) passed 86,951 checks. The fake registry covered a missing
AddReg key, recursive deletion, an access-denied child, balanced handles
and preservation of a sibling registration.

The Windows MinGW-w64 GCC rerun with the Makefile flags passed the
PortCls MIDI, dispatch and WinMM MIDI tests with the same counts. The
PortCls resource test passed 43 checks with the host shim's
-D_TCHAR_DEFINED workaround. HOSTCTL passed 86,953 checks with the added
source checks for its driver-name guard and the order of the AddReg and
driver-key deletions. The broader native run passed 56 of 94 C host tests,
including `hrundown_test`, which had timed out in the earlier run.
The resource test and 34 other tests failed to build with the native kit,
and three required a 32-bit C runtime. The separate resource run with the
shim option brings the total to 57 passes.

A targeted Windows MinGW-w64 GCC rerun with the Makefile flags passed
15 PortCls MIDI cases and 360 WinMM checks. The added WavePci capture
case checks that removal retires the queued packets together with
STATUS_DEVICE_REMOVED and reports the completed byte count. The added
wave render case checks that an immediate device-disconnected error on
submission returns both queued headers once and rejects a later header.
The PortCls case exercises the packet helper. Host coverage still omits
mapping revocation, the adapter pin drain, interface withdrawal and
dispatch refusal after removal.

The MSVC 6.0 host and class build and Open Watcom 2 Win32 build supplied
the QEMU payload below. The three images passed `scripts/check-imports.py`
against `scripts/imports`. WDMHOST.SYS had 107 imports,
WDMWAVE.DLL with 41 and HOSTCTL.EXE with 56. The import check passed its
88 self-tests. Open Watcom 2 also rebuilt HOSTCTL after the diagnostics
were clarified. That build passed with 56 imports.

## NT 3.51 and NT 4.0 emulator readings

The QEMU xHCI duplex rig ran a single reading on each system with a
full-speed USB Audio 1.0 model offering stereo playback, stereo capture
and MIDI. Both guests ran the earlier HOSTCTL build listed below. The
diagnostic changes were covered by the host build and checks above.
wwrel4-ntaudio-nt351-8 ran locally and wwrel4-ntaudio-nt40-8 ran on the
remote runner. Both queue logs (the run ID followed by .log) record exit
0, the rig's verdict that all checks passed. The payload's SHA-256
digests are:

| Image | SHA-256 |
|---|---|
| WDMHOST.SYS | c7c4ecd758bc468c709501f70b6bf6c91862475a8698e01ced35076123ecc892 |
| WDMWAVE.DLL | be3eee3a57c6b2cc636fe8ae9d5149d26f6b8102a8a0d08167b93f81f59c93d7 |
| HOSTCTL.EXE | be0a50a7fe5efee24307b4c6eabfe14dc14e4e22131ca2d4640409c1d472c332 |

- WDMHOST started and bound rdcuaud.sys. The rig verified the hosted KS
  paths and named WinMM devices, two five-second PCM buffers played and
  captured (the capture contained the model's 1 kHz signal), and two
  byte-exact MIDI round trips of 32 short messages and a 258-byte SysEx,
  including after replug. The MIDI timestamps were monotonic and
  start-relative.
- With the MIDI output backpressured, reset returned the queued SysEx
  header and cancelled the matching held USB request. QMP then unplugged
  the function with MIDI handles open and an input request queued. The
  guest passed the removal checks, closed the handles and rejected a
  stale ID. The host completed removal before QMP replugged on the same
  port. On NT 3.51, com1.log records HOLD PASS, both closes returning 0
  and stale open returning MMSYSERR_NOTENABLED (3). Loopback and wave
  playback and capture passed after replug.
- Each hosted numbered Drivers32 registration was removed while the
  other class streamed. Teardown restored the baseline registry entries
  byte for byte, removed the audio and xHCI registrations with HOSTCTL,
  unregistered WDMHOST and shut down NT orderly. The xHCI registration
  was installed with /inf, so this also exercised HOSTCTL remove on a
  real NT registry with the imported AddReg subtree.

The unplug probe held MIDI handles. Wave playback and capture were read
before and after replug. Further readings for 5.4-R include NT 3.1,
NT 3.50, native MIDI hardware and the Windows 95 matrix. The NT profile
had ACPI disabled, so standby and resume were outside these runs.
