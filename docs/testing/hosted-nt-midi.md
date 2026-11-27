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
