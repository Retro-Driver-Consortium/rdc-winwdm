# Final round readiness

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

This record says which of the final-round readings of the [reading matrix](release-1-readings.md) can run the moment the release build of rdc-usb-windows (0.1.3.0) exists, which rig and which guest base each one takes, and what is still missing. It records preparation only: no job has been queued and no guest has been read for it. A leg marked ready has a rig, a wrapper and its bases and has run before on earlier binaries; none has been read on the final binaries. The WINWDM tasks are 0.10-R, 1.6-R, 3.2-R, 3.4-R, 3.5-R, 4.6-R, 4.7-R, 6.2-R, 6.3-R, 6.4-R, 6.7, 6.9-R and 7.4-R, with the end gate 7.8. Task 6.10-R is another lane's. The real-device LAN readings are the NDIS LAN lane's; the network legs here reuse its rig.

## What the round takes from the builds

- **rdc-usb-windows 0.1.3.0**: the qemu flavour's `winwdm` folder (`rdcuxhci.sys`, `rdcuehci.sys`, `rdcucm.sys`, their INFs, `rdcuhdu.sys`, `hidclass.sys`) and its class driver folders. The shared rig bundle of that release supplies the rigs of the installer, the gate and the USB4 readings; the NDIS rig used here is the NDIS LAN lane's copy, which is newer than the bundle's (it carries the WPA mode and the device emulators).
- **rdc-winwdm, the same round**: the output of `src/installer/collect_rc.py` after a whole `build_msvc.py` run and `build_gui.py --ndis`: `WDMHOST.SYS`, `HOSTCTL.EXE`, `WINWDM.386`, `WKNDIS.SYS`, `WKNDIS3.SYS`, `WKNDIS31.SYS`, `WKNDIS95.SYS`, `WKNDIS95.INF`, the `NT3` folder, `PMCHECK.EXE`, `KITCHK.EXE`, `INFO.EXE`, `GATETEST.EXE`, `WKGATE.SYS`, the probe images (`WKMISS.SYS`, `WKSHARE.SYS`, `WKCLASS.SYS`, `WKUSBD.SYS`, `WKLVLA.SYS` and the other level images, `WKCMPOW.SYS`, `CMSHUT.EXE`) and `USBD.SYS`.
- **Not built by either**: the MS-DOS 7.1 boot floppies of the Windows 95 set-up start (`BOOT98SE.IMG`, `BOOT95RT.IMG`), the test miniports `rdcutnet.sys` (class drivers) and `WKWLTEST.SYS`, and the guest media. These are carried over unchanged.

## The readings

Times are the honest maximum of each job; a whole leg usually ends sooner. Status: ready (restage and queue), unshaken (the rig exists but the leg is new, a capture leg, or depends on a file the stage lacks until the restage), needs rig, blocked.

| Reading | Legs | Guests | Rig | Jobs | Status | Run time |
|---|---|---|---|---|---|---|
| 0.10-R | NT3 Setup, Info and Uninstall cycle; `INFO.EXE`; desktop Setup and Uninstall | NT 3.1, 3.50, 3.51, 4.0; Windows 95 retail and OSR2 | USB readings rig (`nt3cycle`, `info`, `desktop`) | 8 | ready | 25 to 45 min each |
| 0.10-R | `HOSTCTL tree` and `WAVETEST play` through `WDMWAVE.DLL` on NT 4.0; `KITCHK.EXE` on Windows 95; NT 4.0 `NTSVC.EXE` | NT 4.0, Windows 95 | none | 0 | needs rig | |
| 1.6-R | `maxnt` (WDM and NDIS caps by `HOSTCTL maxlevel`); level images (`m3-ntNN-level`); `WdmMaxLevel` in `SYSTEM.INI` | NT 3.1, 3.50, 3.51, 4.0; Windows 95 retail and OSR2 | USB readings rig; driver host rig (`level`) | 10 | ready (level legs unshaken) | 25 to 30 min each |
| 1.6-R | `WKNDIS.SYS` with `WKWLTEST.SYS`: `NdisGetVersion` and 5.1 registration with and without `NdisMaxLevel` | NT, Windows 95 | none | 0 | needs rig | |
| 3.2-R | stage 2 regression (`ww7-osr2-xhci-stage2`) on `rdcuxhci.sys`; keyboard through its class driver (UHCI and xHCI); removal, restart, shutdown | Windows 95 retail and OSR2 | gate rig; USB readings rig | 8 | ready (xHCI keyboard unshaken) | 30 to 40 min each |
| 3.4-R | `gate-osr2-r1` to `r6` and `gate-retail-r1` to `r6` (record 0029, section 5) | Windows 95 OSR2, retail | gate rig | 12 | ready (retail r6 unshaken: the last shake faulted in `GATETEST.EXE`) | 30 to 35 min each |
| 3.5-R | APM standby, vetoed standby, critical suspend, bounded shutdown, plain shutdown, Restart in MS-DOS mode, standby with `rdcuxhci.sys`; class stack standby on xHCI | Windows 95 OSR2, retail | APM rig of the USB readings rig | 16 | ready (xHCI legs unshaken) | 40 to 45 min each |
| 3.5-R | the hosted reboot trace of record 0038, section 3.3.1; the normal suspend row (Windows 95 itself stalls, issue 0003) | Windows 95 OSR2 | none | 0 | needs rig | |
| 4.6-R | `ehci` (NT 4.0, NT 3.1), `cmfilt` (NT 3.1, 3.50, 4.0), `rebuilt` (NT 3.1, 3.50, 3.51), xHCI HID and live input (NT 3.1, 3.50, 4.0), missing dependency, supplied `usbd.sys`, `SharedUserData` on all four, class name and GUID, host table `usbd.sys` routines (NT 4.0) | NT 3.1, 3.50, 3.51, 4.0 | driver host rig (portable copy); USB readings rig | 25 | unshaken (3 ready) | 35 to 40 min each |
| 4.6-R | NT 4.0 cold boot with the hosted USB boot disk missing and `BootDiskWaitMs` 25000 | NT 4.0 | none | 0 | needs rig | |
| 4.7-R | xHCI behind a tunnel published, started, read and withdrawn; new-bus configuration read (reading 18.5-R1) | NT 3.1, 3.50, 3.51, 4.0 | USB readings rig (`tunnel-dock`) with the USB4 emulator's QEMU | 4 | unshaken | 50 min each |
| 6.2-R, 6.3-R, 6.4-R, 6.7 | hosted CDC-ECM miniport ping through `WKNDIS.SYS` and the translators; unplug and replug; 8000-byte replug check | NT 4.0, 3.51, 3.1, 3.50; Windows 95 OSR2 and retail | NDIS rig (`nt4-usbnet`, `nt351-usbnet`, `nt31-usbnet`, `nt35-usbnet`, `w95-usbnet`, `w95-usbnet-large`, `w95rtm-usbnet`) | 7 | ready (retail unshaken) | 60 to 90 min each |
| 6.9-R | supplicant join of WPA2-PSK and WPA-PSK (NT 4.0, 3.51) | NT 4.0, 3.51 | NDIS rig (`nt4-wpa-wpa2` and the rest) | 4, held | blocked | |
| 6.9-R | joins on 95, 98, Me, 2000, NT 3.x; transition mode, WPA3-only refusal, wrong passphrase, rekey, TKIP MIC failure, the doors, the real Wi-Fi device | many | none | 0 | needs rig | |
| 7.4-R | `OEMSETUP.INF` traffic on NT 3.50; `WKNDIS95.INF` through the new hardware wizard on retail | NT 3.50, Windows 95 retail | NDIS rig | 2 (counted above) | ready (retail unshaken) | 90 min each |
| 7.4-R | desktop installer from a floppy on NT 4.0, `/S /NDIS`, adapter added and removed, forced NDIS-copy failure, NT 3.x wizard NDIS page, Windows 2000 RTM `/NDIS51=SERVICE` | NT 4.0, NT 3.x, Windows 95, Windows 2000 | none | 0 | needs rig | |
| 7.8 | the released rdc-usb-windows installed whole over this release; keyboard, mouse, stick behind a hub, USB network | Windows 95, NT 3.1, 3.50, 3.51, 4.0 | the installer rig of the shared bundle, composition not written | 0 | blocked | |

Totals: 94 jobs are written (52 ready, 38 unshaken, 4 blocked); the 90 that are not blocked have a combined maximum of about 3500 minutes. With the remote guest machine taking eight to ten at a time, a round of those jobs is about four to six hours of wall time, after about a quarter of an hour to restage and copy the stage (about 400 MB).

## Bases and media

Every base a job names exists here and on the remote guest machine with the same SHA-256: Windows 95 retail and OSR2 (`win95-rtm-first.img`, `dos-win95-osr2.img`), Windows NT 3.1, 3.50, 3.51 and 4.0 (`nt31-base.img`, `nt35-base.img`, `nt351-base.img`, `nt40-base.img`) and the NT 4.0 CD image `nt40.iso`. The NT 3.50 and 3.51 sources of the network legs (`nt35src`, `winnt351.iso`) and the NT 3.1 sources (`nt31src`) are carried in the stage. The USB4 emulator's QEMU is on the remote guest machine in its tools folder. The second remote machine is switched off in the queue and holds no stage; jobs default to the first remote machine with the local machine as a fallback, and the submit script can add the second.

No base is missing for any leg listed above. Windows 98 First Edition and Second Edition, Me and Windows 2000 RTM bases exist on both machines, but no leg of this set uses them: the 6.9-R matrix would, and its rig is the part that is missing.

## Missing rigs and blocked readings

- **No leg (needs rig)**: the 0.10-R NT 4.0 `HOSTCTL tree` and `WAVETEST play` (the audio rig of the first release round is not kept); `KITCHK.EXE` beyond the target cycle; the 1.6-R `NdisMaxLevel` legs with `WKWLTEST.SYS`; the 3.5-R hosted reboot trace; the 4.6-R boot-disk wait on NT 4.0; the 7.4-R installer legs (silent `/S /NDIS`, adapter removal before the kit uninstall, forced NDIS-copy failure, the NT 3.x wizard NDIS page, Windows 2000 `/NDIS51=SERVICE`); the 6.9-R matrix beyond the NT 4.0 and 3.51 joins.
- **Capture legs**: the 4.6-R `missing-dep`, `usbd-file`, `shareduser`, `class` and `usbd-table` legs are new portable wrappers that put the probe image on the host and keep the host log and the floppy files. Their only pass test is that the host names the probe; the verdict is read from the kept raw logs. They are unshaken.
- **Blocked**: 6.9-R. The last NT 4.0 reading passed 9 of 15 checks: the supplicant service started but its pipe was never created, so no join was read. 7.8 waits for the 0.1.3.0 installer for Windows 95 and NT; the legs of the installer rig exist but the combination (install the released package over this release, then the four device readings) is not composed.

## Findings from the preparation

- The `NT3` folder of the current build, with the supplicant files `WKWPA.EXE` and `WKWPASVC.EXE`, is about 1.5 MB and no longer fits the 1.44 MB floppy of the target cycle. The restage builds the floppy without those two files, which the six-target cycle does not install, and says so in its package list.
- The rigs name the xHCI INF `rdcuxhci.inf`; the build names it `rdcuxhcw.inf`. The restage copies the build's file under the rig's name.
- A job placed on the first remote machine only is not checked by the queue's own preflight; the submit script asks each wrapper's dry run itself. Before the restage, 22 of the 90 jobs that would be queued (the driver host rig's) refuse because their package files are not in the stage yet; after a trial restage from an older build they pass.
- The network legs take the NDIS LAN lane's rig, not the shared bundle's, because the bundle's copy lacks the WPA mode.

## How the round is started

One script restages the package folders by file name from the two builds, writes the package list (every file as taken from the build, added, or kept with its reason), checks the manifest and the bases, copies the stage to the remote guest machine with hash checks, checks the site file there, and queues every job as one round at a low priority, not release-blocking, so that the jobs wait until the round is released. Without its submit option the same script is a dry run that queues nothing. Read the package list before queueing: a kept file is an old binary.

Raw captures behind each verdict (serial output, the debug console, screens) stay on the machine that ran the job until a checker has re-judged them and the result is merged.

## Readings since the preparation

The rigs the "needs rig" rows above lacked now exist for the 0.10-R NT 4.0 tree and wave play, the 1.6-R NT 4.0 `WKWLTEST.SYS` cap legs, the 3.5-R hosted reboot trace, the 4.6-R boot-disk wait and the 7.4-R NT 4.0 desktop installer; their single emulator readings are in [final-round-rig-readings](final-round-rig-readings.md). The restage must keep the `cmtrace` `WINWDM.386` in the `cm95` rigs' package folders: the release image there makes the 3.5-R cases stall at the desktop.
