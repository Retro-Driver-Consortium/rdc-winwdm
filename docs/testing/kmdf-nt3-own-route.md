# The own KMDF route on NT 3.1 to 3.51: the wizard, the host and HOSTCTL

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Design record [0101](../design/0101-own-kmdf-framework.md), "Amendment: the
own route on NT 3.1 to 3.51" (questions 1690 to 1693). This record holds
the guest readings the amendment's "Readings" paragraph requires before
its task is ticked. None is recorded yet.

## What each reading records

Each reading gives the guest configuration (release, processors, the file
systems of the system and kit drives), the job identifier, the SHA-256 of
the wizard (`nt3-4\SETUP.EXE`, `nt3-4\UNINST.EXE`), of the kit's helper
(`nt3-4\kmdf\WKWDFX.EXE`, `OWN.MET`) and of the pair (`WDFLDR.SYS`,
`WDF01000.SYS`), the selected route and the host's `State` (`HOSTCTL kmdf
status`, `Host state` line), and what survived each step.

## Host tests

The failure paths no guest brings about on demand are host tests and
altered copies, not readings:

- `src/qa/kmdfnt3_wizard_test.c` and `src/qa/kmdfnt3_wizard_test.py`: the
  wizard's receipt transitions against every helper exit code, each run cut
  off at each step and run again, the digest checks of Setup's and
  Uninstall's helper, the trust codes, the availability rules and the
  staging helpers; altered copies of `src/gui/kmdfnt3.c` and
  `src/gui/install.c` (Uninstall's order, the volume flush before the KMDF
  step).
- `src/qa/install_rollback_test.c`: Uninstall removing the framework first,
  and the KMDF step after the kit's volume flush.
- `src/installer/check_release.py selftest`: the kit's `SETUP.EXE` and
  `UNINST.EXE` held to the helper and `OWN.MET` they carry the digests of,
  and `make package` building the wizard after `OWN.MET`.
- `src/qa/kmdf_nt3_host_test.py` and `src/qa/wkwdfboot_alter.py`: the
  host's decision (`Host\State`), the processor eligibility, the
  `KeSetTargetProcessorDpc` lookup, NT 3.1's loader mutex and the boot
  publisher's promotion order.
- The host's per-processor threads on NT 3.1 and 3.50 with more than one
  processor: the verification verdict (bind status, self pointer, thread
  priority, distinct processors, timeout), the flush through the bound threads with its
  re-check, the processor-number map and the `WkWdfHost`
  `unconfigured` marker, with altered copies of each check.
- WKWDFX's 8.3 names (`<stem>.KNW`, the x86 sequence limit), a reset at each
  folder and each image of a staging with FAT's file indexes and without, an earlier release's long-name leftovers read and removed, the
  guard's bootstrap, the "install, registering" phase, the route-yielded
  and malformed-route rows and the retirement record, with altered copies.

## The SYSTEM hive after a power cut

NT 3.1, NTFS, one processor, QEMU, the disk's writes going through
(`cache=writethrough`). While a program ran, QEMU put a new overlay on the
disk every 0.3 seconds, so that each file below is the disk as a power cut
at that moment would leave it. On each, `SYSTEM` and `SYSTEM.ALT` were read
without replaying the NTFS log, and up to twelve were started. Every disk
with both files cut short was refused by the OS loader ("missing or
corrupt"), and every other one that was started came up.

| Program | Job | Disks with both files unusable | When |
|---|---|---|---|
| Setup of 1.7 before the flush | `kmdfnt3c-ser-17a` | 19 of 60 | 4.2 to 9.6 s |
| Setup of 1.6 (its values fitted; the hive did not grow) | `kmdfnt3c-ser-16a` | 0 of 44 | |
| A program that adds 2 service keys (the hive did not grow) | `kmdfnt3c-ser-zrega` | 0 of 42 | |
| The same with 40 keys | `kmdfnt3c-ser-zgrow` | 16 of 41 | 5.1 to 9.6 s |
| 40 keys, then `RegFlushKey` | `kmdfnt3c-ser-zflush` | 32 of 42 | 0.3 to 9.6 s |
| 40 keys, `RegFlushKey`, the volume flushed | `kmdfnt3c-ser-zvol` | 0 of 41 | |

The same reading of a new installation by the Setup with the flush, the
registry taking in the own KMDF:

| System | Job | Disks with both files unusable |
|---|---|---|
| NT 3.1, NTFS | `kmdfnt3c-nt31cut-sG12` | 0 of 71 |
| NT 3.1, NTFS, again | `kmdfnt3c-nt31cut-sG12b` | 0 of 71 |
| NT 3.1, FAT | `kmdfnt3c-nt31fatcut-sG12` | 0 of 71 |
| NT 3.50, NTFS (the hive did not grow, so the reading says little) | `kmdfnt3c-nt35bntfscut-sG12` | 0 of 83 |
| NT 3.51, NTFS | `kmdfnt3c-nt351ntfscut-sG12` | 0 of 76 |

On NT 4.0, whose Setup is the other one (`nt3-4\nt4\SETUP.EXE`), the damage was
never seen, with or without the flush: these series show no harm but do not
prove the fix there. NT 3.1 does prove it (19 of 60 without the flush against
0 of 142 with the flush after each step of Setup). The later series below, with
more cuts, still found 2 of 379.

| NT 4.0, NTFS | Job | Disks with both files unusable |
|---|---|---|
| New installation (the hive did not grow) | `kmdfnt3c-nt40ntfscut-sG12` | 0 of 140 |
| The same, Setup before the flush | `kmdfnt3c-nt40ntfscut-s26` | 0 of 142 |
| New installation, the hive filled first so that Setup made it grow | `kmdfnt3c-nt40ntfscut-fG12b` | 0 of 140 |
| The same, Setup before the flush | `kmdfnt3c-nt40ntfscut-f26b` | 0 of 135 |
| Upgrade from 1.6, the hive filled first (it did not grow) | `kmdfnt3c-nt40ntfscut-uG12b` | 0 of 127 |

The flush covers Setup, Uninstall, HOSTCTL and the programs Setup runs. It
does not cover a vendor's driver installed from RDC WinWDM Info, which makes
a service of its own (`src/gui/vendor.c`, unchanged since 1.6): on NT 3.1 to
4.0 a power cut right after such an install can still leave Windows without a
start. The maintainers leave this in 1.7 as a stated exception to the rule
that no High finding is open; it is the first item for 1.8.

With the flush after every registry commit of the helper and HOSTCTL too, and
the mixer's settings written by Setup (the package of commit 8b20450ef):

| System | Job | Disks with both files unusable | When |
|---|---|---|---|
| NT 3.1, NTFS, a disk every 0.06 s while the registry is written | `kmdfnt3c-nt31cut-dM3a` | 0 of 126 | |
| The same | `kmdfnt3c-nt31cut-dM3b` | 1 of 126 | 5.3 s |
| The same | `kmdfnt3c-nt31cut-dM3c` | 1 of 127 | 5.7 s |
| NT 3.51, NTFS | `kmdfnt3c-nt351ntfscut-sM3` | 0 of 67 | |
| NT 4.0, NTFS, the hive filled first | `kmdfnt3c-nt40ntfscut-fM3` | 0 of 152 | |

So on NT 3.1 a power cut can still leave Windows without a start: 2 of 379
disks. Each was one disk taken while the helper committed its record of the
builds (`Control\WkWdf\Builds`), and the disk 0.06 s later was good again.
That is read as the flush's own duration, about 0.1 s from the hive's write to
the file system's record: a commit that is not flushed leaves the disks bad
for seconds, as in the rows above. Flushing cannot close that time. All of
this is the emulator's reading, not a real PC's.

Whether such a disk can be recovered was not read: not the Last Known Good
menu, not CHKDSK and not a repair from other media. Of the two bad disks the
`SYSTEM` and `SYSTEM.ALT` files were saved, not the disks themselves.

## Not read yet

- NT 3.1 with the kit on NTFS and the system on FAT: install through the
  wizard, a KMDF 1.9 and a KMDF 1.11 client bound.
- NT 3.1 with the system and the kit both on FAT: install through the
  wizard, uninstall, and install again.
- NT 3.50 and NT 3.51: install through the wizard, a KMDF 1.9 and a KMDF
  1.11 client bound.
- `HOSTCTL kmdf route` to Microsoft's pair and back, where that pair is
  present, on each release.
- Removal through Uninstall, the restart and the second run that removes
  the files.
- An install, an upgrade over an installed kit and a removal, each
  interrupted (the guest reset) at the helper's run and completed by the
  next run.
- An interrupted upgrade resumed by Uninstall directly and by Setup again.
- Uninstall answered by exit code 6 and run again after the restart, the
  kit still in place between and `WDMHOST` set to start at boot, the second
  run succeeding.
- Direct Uninstall of a wizard installation with `WDMHOST` not registered.
- An upgrade from the previous release over a reset after the refresh,
  then direct Uninstall.
- Removal after the route was promoted to the same value, and after a
  switch away and back.
- An upgrade over a pair laid by hand.
- A refused capture (a removed build registration) followed by the HOSTCTL
  repair.
- NT 3.51 with two processors: a client bound, and a probe that queues DPCs
  on both processors and sees the flush drain them.
- NT 4.0's Explorer Setup path as a regression reading.

## Not read on a guest: NT 3.1 and 3.50 with more than one processor

No guest reading of the own route on NT 3.1 or 3.50 with more than one
processor is planned. NT 3.1's x86 media carry only vendors'
multiprocessor HALs (`HALAST`, `HALCBUS`, `HALNCR`, `HALOLI`, `HALSP`,
`HALWYSE7`), none of them an Intel MPS HAL, and QEMU emulates none of
their machines. NT 3.50's `HALMPS.DLL`, retail and Service Pack 3, halts
on QEMU with "HAL: APIC not verified" and "This HAL.DLL requires an MPS
versions 1.1 system" in jobs `kmdfnt3smp-a3` to `kmdfnt3smp-a8`, with
`-smp 2` and the CPU models `pentium,-pse`, `pentium,+apic`, `pentium2`,
`pentium3` and `qemu32`: its I/O APIC check accepts only 16 redirection
entries, and QEMU's I/O APIC has 24. The multiprocessor service on these
two releases rests on the host tests above and on WDMHOST's check at each
start, which refuses the own route with `refused processors` and a logged
reason when its per-processor threads do not each reach a distinct
processor.
