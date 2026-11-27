# Windows 95 hosted WinMM readings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Design record 0049 covers the Win16 driver, PM API and registration. The
shared converter is in src/mmdrv/wavepcm.c and wavepcm.h. It is linked by
both WinMM drivers. The NT driver keeps its own KS position calculation.

## Windows 95 DDK source readings

The Windows 95 DDK 4.00 disc archive is identified in
[Legal and provenance](../legal-provenance.md), under NDIS. These are
SHA-256 hashes of files from that archive.

| DDK member | SHA-256 |
|---|---|
| INC16/MMDDK.H | a0b3f93b48ec3da44de6c1a1d639f7a9f3e4e40ad7aa6940e9520f5d6d70ef66 |
| INC32/VMM.H | 64a129ac1d08cd22a4ecd258404016a8891f8edb56827294dcbf347f5e597639 |
| INC32/VMM.INC | ea693fa43c663dc4b3b8d02e162e15e6484402991bc6dbcdec49573fb586c3f1 |
| MMEDIA/SAMPLES/INF/MIDI.INF | 4f1177800ab047ca331d0dcf1ea7cbcc1322de466b5060dcc6ba774b657726b7 |
| MMEDIA/SAMPLES/INF/WAVE.INF | 3cc9fae34d8c02e0df00237653e40ea6beb8d1309e83fb083121b17a88861a8f |
| MMEDIA/SAMPLES/MSSNDSYS/DRV/WAVE.C | 73f2ad20c066a84f7f0fc54b432f0b5805fa445adf2e7ef5fd97209fa95a4a4b |
| MMEDIA/SAMPLES/MSSNDSYS/DRV/MSSNDSYS.DEF | 9efe1ab3d41af90656f56309c115b50cea818ad5f4adc3aab83e01f79e44cf7b |
| MMEDIA/SAMPLES/MSSNDSYS/DRV/INIT.C | de313073c6a841ee1f1afd395e1396a591ab9b5ff633ebc0ece555cf8f4dabcf |

MMDDK.H and MSSNDSYS WAVE.C agree on the notification numbers, the
dwParam2 devnode in initialization and enable/disable/exit, dwParam1 in
GETNUMDEVS, MDEVICECAPSEX and dwParam2 in GETDEVCAPS, and the open
descriptor DevNode. MSSNDSYS.DEF specifies one preloaded data segment
and a WEP. WAVE.INF contains a MEDIA example with mmdevldr.vxd, and
MIDI.INF gives the Drivers subclass layout. Neither establishes a
MMDEVLDR binding with an already static client VxD and no miniport. The
draft INF places DevLoader in the hardware key and the two subclass
values in the MEDIA software key. The legacy path is explicit for
guest readings while the binding and owner lifetime are outstanding.

The VMM service table gives 0003h (Get_Sys_VM_Handle), 0067h
(_PageCheckLinRange), 006eh (_SelectorMapFlat) and 007bh
(_GetDescriptor). PageCheckLinRange checks the whole page count, and
the existing caller page lock checks present/user/write mapping bits
on the locked pages. See the [DDK Virtual Device Adaptation Guide](https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/),
sections 19.3 and 19.8, for the selector and page-call conventions.

## Host checks

The build used build_msvc.py vmm with MSVC 6.0, the Windows 2000 and NT 4.0
DDKs, NASM and JWlink, and build_msvc.py w32 with Open Watcom 2 and NASM.
The NE exports matched the definition file and the runtime map took code
only from this project. The Win16, VMM and package import allowlists
passed. The plain and NDIS desktop installers compiled and their
packed files matched the build. All desktop variants compiled with the
installer's fixture inputs. The optional WPA library was absent from
the build used for the Win16 reading.

src/qa/winmm95_test.c covers the portable PM size, extent and segment
checks, 16.16 PCM step equivalence, conversion across buffers, position
carry and wrap, KS MIDI event extents and running-status timestamps.
check_release.py exercises staging and missing-file rejection for the
driver and INF. The import check reads the NE ordinals and the VMM
service calls. The runtime map is checked for Open Watcom library
dependencies. The VMM entry and release/media fixture self-tests passed.
The native Windows host harness had 51 passing tests, including the new
WinMM test. The base tree had 50 passes. Both runs had the same 35 build
failures, three tests requiring the absent 32-bit host C runtime, and one
timeout. This was a native harness run of the host C rules.

## Guest legs owed

| Guest | State |
|---|---|
| Windows 95 RTM, Win16 and Win32 clients | Not runnable until hosted filters run in this guest |
| Windows 95 OSR2, Win16 and Win32 clients | Not runnable until hosted filters run in this guest |
| Windows 95 OSR2.5, Win16 and Win32 clients | Not runnable until hosted filters run in this guest |

Read the legacy and MEDIA registrations independently. Record capabilities
and pin numbering across removal/replug, wave playback and capture,
MIDI short messages and long SysEx in both directions, MIDI burst
timestamps, reset with work in flight, callback latency and context
with only Win32 clients, and removal across restart. Check explicit,
ordinary-exit and forced-exit cleanup with another client streaming.
Task 5.1-R and the Windows 95 legs of rdc-usb-function-drivers task
7.12-R supply the live-filter prerequisites. No guest result is claimed.
