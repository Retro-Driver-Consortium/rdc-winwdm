# Final-round readings of five tasks: rig readings on NT 4.0 and Windows 95 OSR2

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

QEMU emulator readings for the readings 0.10-R, 1.6-R, 3.5-R, 4.6-R and 7.4-R whose rigs the [final-round readiness record](final-round-readiness.md) listed as missing. Each job named here is a single emulator reading on one guest: no real machine or device was read. The jobs ran on the remote guest machine's QEMU except where a job says it ran on this machine's QEMU. The guests are the NT 4.0 base and the Windows 95 OSR2 base (SHA-256 `61da28e6123dafedb79430a635afa5fd291c366306f51c5e0552beb2aea74d50`) of the final round. Raw captures (serial output, the debug console, screens, `result.json`, the queue logs) are kept by job name; the jobs of the two rig lanes are `wwrigs-*` and `ww95fix-*`.

No task is ticked by this record: each reading below meets a part of its task's text, and what is left is named with it.

## 4.6-R: NT 4.0 with the hosted USB boot disk missing

Job `wwrigs-w46-nt40-bootdisk-r3`, NT 4.0, host `WDMHOST.SYS` set to system start with `rdcuxhci.sys` (SHA-256 `73f0191af20d51806b17b4fe0a01b17c293e65fc8d1f67a29dd727f900665ae4`), `BootDiskWaitMs` 25,000 in the host key, a cold boot with `qemu-xhci` and no disk behind it. Queue exit 0 and every check passed: the host logged the 25,000 ms disk wait, then `host: USB boot disk timeout` at 38,078 ms by the debug console's clock, and the hosted xHCI controller stack had started, so the missing disk and not a missing controller ended the wait. An earlier run of the rig, `-r2` (the guest reached the logon too late for the harness, exit 1, with the same timeout line at 28,800 ms), and the first run are kept as development readings.

Read: record 0035, section 4.1, on NT 4.0. Left in task 4.6-R: the other readings its text lists, which this record does not touch.

## 0.10-R: NT 4.0 `HOSTCTL tree` and `WAVETEST play` through `WDMWAVE.DLL`

Job `wwrigs-w010-nt40-waveplay-r2`, NT 4.0, the ES1370 model with `es1370mp.sys` and `wdma_ens.inf` installed by `HOSTCTL install es1370 ... /quirks 2`, QEMU's wave file audio backend. Exit 0: `HOSTCTL tree` shows the ES1370 node, `WAVETEST play` reports 0 failures, and the wave file QEMU wrote holds audio (48,000 Hz, 2 channels, 197,528 frames, 4.12 s, 94.5% of the samples above 256, peak 8000). The package files are `WDMHOST.SYS` (SHA-256 `b7d461083f2d1ef4a4e2d9442e6d52fda04bb3f0de4b8808595eb8e2e946b77d`) and `HOSTCTL.EXE` (`976c9414a177fbe2bed6e4622f20a4a7d6ab5077e5d8791f4d425a29004fd668`).

This reading ran with no `-icount` option. The first run (`wwrigs-w010-nt40-waveplay`) stopped the harness with exit 3, and the runs without (`-b`) and with `-icount shift=auto,sleep=on` (`-c`) passed their other checks but left a wave file QEMU had not finished, which the audio check could not read. They are kept; `-r2` is the reading.

Left in task 0.10-R: the `NT3` cycles on NT 3.1 and 3.51, `INFO.EXE` and `KITCHK.EXE` on Windows 95, NT 4.0 Info and `NTSVC.EXE`, and the Setup and Uninstall readings on the other guests.

## 1.6-R: NT 4.0 `NdisGetVersion` with and without `NdisMaxLevel`

Job `wwrigs-w16-nt40-ndiscap`, NT 4.0, `WKNDIS.SYS` (SHA-256 `e70b7fc75fbbe1c7301fcce9daed95dfe0f82b600bbb6dea33eaefd100bbed04`) with `WKWLTEST.SYS`, three starts of one guest. Exit 0, 14 checks passed. Default start: `NdisGetVersion` 5.1 (`00050001`), a 5.1 registration accepted, `HOSTCTL maxlevel` reports no NDIS cap. After `HOSTCTL maxlevel` set the NDIS cap to 5.0: `NdisGetVersion` 5.0 (`00050000`), the 5.1 registration refused (`C0010004`), a 5.0 registration accepted, `wkndis` logged "maximum reported NDIS level 5.0 (NdisMaxLevel)", `HOSTCTL maxlevel` reads the cap. After the cap was cleared: 5.1 again, 5.1 accepted, no cap read.

Left in task 1.6-R: the same reading on NT 3.1, 3.50 and 3.51 and on Windows 95 retail and OSR2, and the level-image legs (`m3-nt35-level`, `m3-nt351-level`, `m3-nt40-level`).

## 3.5-R: the hosted exit on Windows 95 OSR2

### A rig package finding

The final-round stage held the release `WINWDM.386` (SHA-256 `554ed8593424f2bad0753f02177b8f0d66070344b4d5ef44217216e9728eba9e`) in the `cm95` rig's package folder. The rig reads trace lines that only the `cmtrace` build writes, so with the release image the guest reached the desktop, the debug console (`run-debugcon.log`) stopped after the file worker was made (3,097 bytes), and the stall looked like a regression of `dev`. It is not one. With the `cmtrace` image built from `dev` (`WINWDM.386` SHA-256 `c395f956ffe405fc0bf977edef9e844dbd9ed6b745de5bfdfb158752fd1d440b`), the stock `cm-restart` case passes all 10 checks on this machine's QEMU (job `ww95fix-restart-dev-loc`; its own log ends "exit 0" after 208 seconds) and on the remote guest machine (`ww95fix-restart-dev-b3`), and the older `cmtrace` image (`454909060ccae4bb9596b61f93c4fad7969ec909dba4c5edc66182a295b44a0e`) passes the same case there (`ww95fix-restart-hlt5-b3`). The release-image control on the same rig (`ww95fix-restart-devrel-b3`) had not ended when this record was written and is not read here; the stalled run is `wwrigs-w35-osr2-reboot-trace` (the stock-case run `wwrigs-w35-osr2-restart-ctl` left a one-line queue log and no evidence folder). Every 3.5-R `cm*` job needs the `cmtrace` image in its package folder.

### The shutdown, reboot and MS-DOS restart traces

Jobs `ww95fix-trace2-reboot` ("Restart") and `ww95fix-trace2-dos` ("Restart in MS-DOS mode"): both stacks started at 174 s, the exit keys were sent at 216 s, and all 13 checks passed in each, as in the shutdown trace: both stacks told, none passed over, the clock advanced in the pass, the interrupt gate closed, containment finished, and no stop or remove reached a hosted stack before the shutdown began. The "Shut down" trace (`ww95fix-trace2-shutdown`, stacks started at 168 s, keys at 210 s) passed all 13 checks the same way.

What CONFIGMG sent the two hosted test stacks (WKCMPOW), in the same order at every exit read: at the exit, functions 0x13 and 0x12 (neither named in `vxd_vmm.h`, answered by the default), then `CONFIG_SHUTDOWN` (0x0d), every one with subfunction 0. `CONFIG_PREREMOVE` (0x0c) and `CONFIG_PREREMOVE2` (0x0e) were never sent, so the "CONFIGMG preremove" log line of `vxd_pnp.c` never appeared. The checks of the first rig version (jobs `ww95fix-trace-reboot`, `-shutdown` and `-dos`) required that line with subfunction 1 or 2 and failed only on those three checks; the rig now reads the 0x13, 0x12, 0x0d sequence and reports a 0x0c line without requiring it. This corrects the assumption of design record 0038, section 3.3.1 (see the note there): on this guest the branch of `vxd_pnp.c` that keeps hosted stacks started at a preremove with subfunction 1 or 2 is not exercised.

Left in task 3.5-R: the same traces on Windows 95 retail, the normal-suspend row ([issue 0003](../issues/0003-osr2-normal-apm-suspend-stalls.md)), the xHCI standby legs with a device, and the later-release readings its text lists.

## 7.4-R: the desktop installer from a disk on NT 4.0

Job `ww95fix-desktop-r3`, NT 4.0, the NSIS desktop installer built with the NDIS and WPA components (`SETUP.EXE` SHA-256 `f162cd638c9618e58965f299b95ce302bd2101016006262e209edb1e8df0a808`) read from a FAT16 disk. Exit 0, 17 of 17 checks passed:

- `Setup /S`: exit 0, the kit placed, no NDIS layer; silent Uninstall exit 0 and nothing but `UNINST.EXE` left.
- `Setup /S /NDIS`: exit 0, the translators and `OEMSETUP.INF` in the kit's `NDIS` folder, the host `WKNDIS.SYS` in `System32\Drivers`, no staged copy left; silent Uninstall exit 0 and the NDIS folder, the kit files and the host removed.
- `Setup /S /NDIS` with a foreign `WKNDIS.SYS` already in `System32\Drivers`: exit 2, the kit installed and no NDIS files written, the foreign file untouched (15 bytes before and after the kit's removal), the kit removed.

An earlier run read exit 0 for the refusal, and `desktop.nsi` was suspected of not returning its `SetErrorLevel 2`. The cause was the rig: NT 4.0's `START /W` returns no exit code for a program that is not a console program, so every Setup read 0 whatever it returned. `RUNEXIT.EXE` (source `runexit.c`, built with MSVC 6.0 by the rig's `build.py`) starts a program, waits and exits with its code; the rig now reads Setup and Uninstall through it, and the refusal reads 2. No change to the installer was needed. The runs `ww95fix-desktop-ctl1` (with `START /W`) and `ww95fix-desktop-ctl2` (the first run with `RUNEXIT.EXE`; its extra control, `RUNEXIT cmd /c exit 2`, read 0 because NT 4.0's `cmd /c exit` does not pass the code on, while Setup's 2 was read in the same run) are kept.

Left in task 7.4-R: Windows 95, NT 3.x and Windows 2000 RTM, the components page, the adapter added from the `NDIS` folder, and the later-release readings its text lists.

## Evidence

Under the jobs' names in the two lanes' evidence folders: for `wwrigs-*`, `result.json` or the queue log, `guest__floppy__*.TXT` and the debug console of each job; for `ww95fix-*`, `result.json`, `run-debugcon.log`, `host.log`, the screens and the queue log. The rigs are `legs.py`, `cmtrace.py`, `cmleg.ps1` and `RUNEXIT.EXE` of the final-round stage.
