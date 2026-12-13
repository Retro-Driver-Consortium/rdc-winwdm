# 0009 - Windows 2000: the module list's size probe gets no size, and WKN6.SYS route B finds no NDIS.SYS

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Fixed (design record 0124); host tests, and emulator readings on Windows 2000 and Server 2003 below.

## On what

Windows 2000 SP4 in QEMU (the Native Wi-Fi rig of design record 0122, base `w2k-sp4.qcow2`), route B: `WKN6.SYS` (the `WKN6_NDIS50` build) loading the Windows 7 MT7612U image `netr28u.sys`.

## What was observed

The rig's Windows 2000 preflight `nwifirig-w2k-pre-r10` (`WKN6.SYS` SHA-256 `60b31b124fe0592304f8273a39daf86d74ee1c3d312199ba3568c76c43e1c663`) logged on its debug console `WKN6: unresolved` for every name the vendor image imports from `ntoskrnl.exe`, `HAL.dll` and `NDIS.SYS` (56 names, among them `ExAllocatePoolWithTag`, `KfAcquireSpinLock` and `NdisAllocateMemoryWithTag`), then `bind refused` and `unresolved total=00000038`. The loader finds NDIS's mapped image, and on 2000 the running kernel and HAL, in the system's module list.

## Cause

`findNdis` (`src/ndis/wkn6load.c`) sized the list with `ZwQuerySystemInformation(11, NULL, 0, &bytes)` and read it only when that call gave a size. Windows 2000 answers a query whose buffer cannot hold the count with `STATUS_INFO_LENGTH_MISMATCH` and no size; XP and later give the size. So on 2000 no list was read and nothing was found. `w120/wk600nt.c` (`kernelApcDisableOffset`, design record 0088, section 4.2) already sized the list with a buffer of one `ULONG`, which 2000 answers with the size.

## Every size probe of the list in the tree

- `src/ndis/wkn6load.c`, `findNdis`: the probe with no buffer. Fixed.
- `src/kmdf/port/rdckmdfaux.c`, `AuxKlibQueryModuleInformation` (the own KMDF's auxiliary library, design record 0101): the same probe; its loop then read the list at the size a buffer was given, so it reached the list in one more call, with no bound on the number of calls. Fixed.
- `src/w120/wk600nt.c`: the model (a buffer of one `ULONG`, the size plus 4 KB), but one read only: a list that outgrew the slack left the probe at 0. Moved onto the same routine.
- `src/gui/vendor.c`, `src/qa/hostctl.c` and the guest probe `src/qa/wkw69t/services.c`: a real buffer from the first call (8 KB, 16 KB, 16 KB), grown on `STATUS_INFO_LENGTH_MISMATCH` up to a bound. They never relied on a probe with no buffer. Unchanged.
- `src/w120/wkwdfmod.c`, `WkWdfModuleResolve` (design record 0099, the KMDF stubs' `NDIS.SYS` resolver): a real buffer from the first call (16 KB), doubled on `STATUS_INFO_LENGTH_MISMATCH`, or grown to the size the system gives when that is larger, up to 1 MB, at most eight reads; a success length is checked against the buffer and the count. It never relied on a probe with no buffer. Unchanged.
- The answering side (`src/host/hload.c`, `src/kernel/vxd_wdm.c`, `src/kernel/wkw120kmdf.c` over `src/kernel/wkmoduleinfo.h`) gives the size to any buffer, the one of one `ULONG` included. Unchanged.

The imported WINWDM tree's only reader of the list is `src/gui/vendor.c`, the same as here (a real buffer, doubled); the USBWIN 1.3 tree does not read it. xHCI98 does not read the module list: its only `ZwQuerySystemInformation` call (`src/cm/cm_oscnt.c`) asks a firmware table class with a buffer of the size it needs.

## The fix

Design record [0124](../design/0124-module-list-reading.md). `src/kernel/wkmodquery.h`, `WkModQueryList`, used by the three kernel-mode readers: the size is asked with a buffer of one `ULONG`; the list is read into that size plus 4 KB (modules loaded between the calls); a list still longer is read again at the size the system gives, or at twice the last buffer if it gives none, at most four reads and never into more than 1 MB (about 3500 modules, where a system lists a few hundred; before, the readers had no bound), the slack cut and the doubling stopped at that bound; a system that gives no size to the probe is read with 16 KB plus the slack first. A success is taken only with a length from the list's header to the buffer's size. A refused class, a failed allocation, a length the list cannot have and a list over the bound return nothing and leave nothing allocated.

## Tests

- `src/qa/wkn6load_test.c` (the four loader builds) and `src/qa/wkn6carrier_test.c`: the stand-in for `ZwQuerySystemInformation` now answers as Windows 2000 does (no size to a buffer that cannot hold the count); `moduleQueries` covers 2000, XP, modules loaded between the calls (within and past the slack), a list that keeps growing (given up after the bound), no size at all, a list over 1 MB, one just under it (the slack cut), the doubling cut to the bound, successes with no length, a short one and one past the buffer, a refused class and a failed allocation. Against the parent commit's `wkn6load.c` the first case fails (`moduleQueries`, the 2000 case).
- `src/qa/kmdf_aux_test.c` (new, x86 layout, `-m32`): the 2000 and XP reads, the slack, the bound, no size, bad success lengths, refusal and no pool through `AuxKlibQueryModuleInformation`'s two calls, basic and extended entries, a caller's buffer too small and a bad element size. Against the parent commit's `rdckmdfaux.c` the first case fails (the first query has no buffer).
- `src/qa/wk600nt_test.c`: the stand-in answers as 2000 does; the probe's size query has one `ULONG`, a list that outgrew the slack once is read again, one that keeps growing is given up after four reads. Against the parent commit's `wk600nt.c` the last two fail.

## Guest readings

Emulator readings (QEMU, the Native Wi-Fi rig of record 0122, `leg-xp.ps1 -Wifi preflight`, one run each; the vendor image `netr28u.sys` SHA-256 `ced3a6d673d4604629dfa1980a7493fda45a1d1320db183b4afbe1d427a2d4c6`). The first row is the run before the fix, described above. The four runs after it took the `WKN6.SYS` of this branch as a diagnostic pack; those images are built from v1.3 with this fix and without the `cng.sys` resolver of record 0122's Windows 2000 work, which is not in v1.3, so in each of them the eight `cng.sys` names the vendor image imports stay unresolved, the bind is refused on them and the run does not go on to the adapter. What those runs show is which of the vendor's imports the loader resolves.

| Job | System | `WKN6.SYS` (SHA-256) | Debug console |
|---|---|---|---|
| `nwifirig-w2k-pre-r10` (before) | Windows 2000 SP4, route B | `60b31b124fe0592304f8273a39daf86d74ee1c3d312199ba3568c76c43e1c663` (the old `findNdis`) | 56 names of `ntoskrnl.exe`, `HAL.dll` and `NDIS.SYS` unresolved, `unresolved total=00000038` |
| `wkn6mods-w2k-pre-r1` | Windows 2000 SP4, route B | `7dbd62ed06c368cde8a23b2fa2c0e32b00fb6c91579762834de9949e1eb89124` (first fix) | every `ntoskrnl.exe`, `HAL.dll` and `NDIS.SYS` name resolved; only the 8 `cng.sys` names unresolved, `unresolved total=00000008` |
| `wkn6mods-w2k-pre-r2` | Windows 2000 SP4, route B | `8a46b46f9a97e3230e7882d3c37cbb53b27cd391e0bffa9584d21471b332de26` (final) | the same: only the 8 `cng.sys` names unresolved |
| `wkn6mods-w2k3-pre-r1` | Server 2003, route C | `a18da271ab04be8eb228459df0b28347f1cc78c74d4a0866b8c2477ee662e426` (first fix, the XP and 2003 image) | only the 8 `cng.sys` names unresolved |
| `wkn6mods-w2k3-pre-r2` | Server 2003, route C | `88b7fa07c13b6feffa7dcdb7cd6680dd1f75f19fdaf73b4b78a9570bedcdfee4` (final, the XP and 2003 image) | only the 8 `cng.sys` names unresolved |

Each of the four runs after the fix installed the package (`EXIT install 0`) and, as the bind was refused, got no address (`CHECK dhcp FAIL`). For comparison, the Server 2003 run `nwifirig-w2k3-pre-r9` (`WKN6.SYS` `6af6ad532ac6598542c65fa225a5fa197cbc9e10b34847fdf9eb3c7ce68c2fbf`, built before this fix from a branch not yet in v1.3 that carries the `cng.sys` resolver) logged no unresolved name and `image DriverEntry status=00000000`: on Server 2003 the old `findNdis` already found the kernel, HAL and NDIS, so the 2003 runs show no change there. The rig has no Windows XP leg; XP runs the same route C image as Server 2003. A run that reaches the adapter on Windows 2000 waits for the `cng.sys` resolver to be in v1.3.
