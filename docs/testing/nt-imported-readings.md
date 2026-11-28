# The imported tree's readings on NT 3.1 to 4.0, as they stand

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Roadmap task 4.1, its first half: what the imported tree, WINWDM 1.1-pre, records of the NT kernel images (`WINWDM.SYS` and the `W1xx.SYS` targets) and of the driver host (`WDMHOST.SYS`) on NT 3.1, 3.50, 3.51 and 4.0, brought here from `src/qa/RESULTS.md` as it stands. Nothing here was run again: each line says what that file says was read, and names its evidence under `src/qa/evidence/`. Every reading is on QEMU, as `src/qa/RESULTS.md` says; where it gives a count of runs the line repeats it, and where it gives none the reading is not known to be more than single. Host-only: a record of records, nothing a guest shows.

## 1. The kernel images

The tree's first table and its sections "Version selection and shell", "Driver measurements" and "Host and build checks", on QEMU 10.0.13 with TCG, one x86 CPU and IDE.

| What was read | NT 3.1 | NT 3.50 SP3 (build 807) | NT 3.51 (build 1057) | NT 4.0 (build 1381) | Evidence |
|---|---|---|---|---|---|
| The six targets: the installed image compared with the distribution's, the loaded kernel's answer, live PCI and overlapped I/O | all six passed, with filtered I/O, a removal drain and the PCI counter | all six passed; the DMA control returned all 4,096 bytes | all six passed; the installed system-start driver loaded on the boot after a QEMU reset that followed a shutdown stall | all six passed; the registered uninstaller removed the service each time; target 6.0 passed a system restart | `nt31-targets.txt`, `nt350-targets.txt`, `nt351-targets.txt`, `nt4-targets.txt` |
| The cold boot | read | read | read | read | `nt31-cold-boot.txt`, `nt350-cold-boot.txt`, `nt351-cold-boot.txt`, `nt4-cold-boot.txt` |
| The native control: signature 0x574B, the filter's 3, an overlapped request, two writes to `pci-testdev`'s I/O BAR, the private bus's start, stop, restart, D3/D0 and removal | read | not named | read | read | `nt31-native.txt`, `nt351-native.txt`, `nt4-native.txt` |
| NT 3.1's two boot configurations: both passed the software I/O and reported error 2 for PCI before the fix for a HAL without a PCI bus handler, which then found the device | read | | | | `nt31-bootloaders.txt` |
| The installed kernel images byte for byte against the distribution's | eight Microsoft guests in all | | | | `installed-drivers.txt` |
| An 8,192-byte common buffer through the legacy HAL with QEMU's EDU device, 4,096 bytes each way, FNV-1a 0x103909c5 | read | read | read | read | `nt-edu-dma.txt` |
| Two line interrupts from the EDU device, each connected, raised, acknowledged and disconnected | IRQ 10 through the PC interrupt controller | line 10 through the PCI HAL | PCI line 0x14, vector 0x51 | line 10 through the PCI HAL | `nt-edu-interrupt.txt` |
| The optional `PORTCLS.SYS` and a client with a translated interrupt, three ISR orders | read | read | read | read | `nt-portcls-interrupt.txt` |
| The optional `KS.SYS`: properties, data intersection, a filter's pins and 512 bytes through the stream controls | read | read | read | read | `nt-ks-properties.txt` |
| The Info program starting and stopping drivers through the Service Control Manager | "on each guest" | | | | `native-driver-manager.txt` |
| NT 3.1's loader and section alignment: images aligned to 4,096 bytes entered `DriverEntry`, those aligned to 32 bytes returned error 193; NT 3.50, 3.51 and 4.0 entered all eight | read | read | read | read | `nt-pe-loader.txt` |
| SCSI registrations: NT 3.1 refused the 76-byte descriptor with `STATUS_REVISION_MISMATCH` and took 64 bytes, the others took both; the SDK's 80-byte descriptor reached the search callback on all four | read | read | read | read | `scsi-registration.txt` |
| The imports: 24 names from NTOSKRNL and six from HAL in the six images, against five export catalogs; NT 3.5 SP3's own files as well | catalog | catalog and the SP3 files | catalog | catalog | `nt-imports.txt`, `nt35-sp3-imports.txt` |

The tree records further NT readings of drivers it did not write (WDMHDA's `HDA.SYS`, Microsoft's `ICHAUD.SYS` and `HIDPARSE.SYS`, NCR's SCSI miniport, AUDIONT) under "Independent WDM driver binaries" and "Legacy NT hardware controls": readings of the system's own loader and of other drivers beside the kernel image. They stay where `src/qa/RESULTS.md` has them.

## 2. The driver host

The tree's section "WDM driver host (WDMHOST.SYS)", on QEMU 8.2.2 with TCG, `-cpu pentium`, 64 MB, an IDE system disk and QEMU's `AC97` device recorded by its wav backend.

| Guest | What was read | As recorded | Evidence |
|---|---|---|---|
| NT 4.0 (build 1381) | Microsoft's `ICHAUD.SYS` 4.90.2509.1, unchanged, under the host: mapped, started, its Topology and WavePci subdevices registered, 144,000 stereo frames played through a KS client | 996.98 Hz left and 1511.02 Hz right, no gap; three of three runs played | `host-ichaud-nt.txt` |
| NT 3.1 (build 528) | the same file, which NT 3.1's own loader refuses with error 193 | the same tone; three of four runs played, one stopped with 0x0000000A before the first filter was opened | `host-ichaud-nt.txt` |
| NT 4.0 | Microsoft's `ES1370MP.SYS` 4.90.2481.1 on QEMU's `ES1370` | the render pin ran through its states; QEMU played at 5512 Hz until the host's `PortQuirks` 2 was set, then at the rates asked, with occasional 10 ms dropouts | `host-es1370-nt4.txt` |
| NT 4.0 | `ICHAUD.SYS` through `WDMWAVE.DLL` (WinMM): four formats, looping, pause, positions, reset, `sndPlaySound`, Sound Recorder, the logon and logoff sounds, capture, the KS clock and events | passed as recorded | `host-winmm-nt.txt` |
| NT 3.1 | the same WinMM tests | passed with the host on demand start; with the host at system start NT 3.1 stopped with 0x0000000A, so `WDMWAVE.DLL` starts the host on first use | `host-winmm-nt.txt` |
| NT 3.1 | the host's start: the stops (0x0A, 0x1E) traced to 28 dispatch entries written into NT 3.1's 22-entry `DRIVER_OBJECT` | after the fix four of four demand-start runs passed, and at system start the logon sounds played; before it two of four runs stopped | `host-nt31-start.txt` |
| NT 4.0 | `ES1370MP.SYS` through `WDMWAVE.DLL` with QEMU's `-icount shift=3,sleep=off` | four formats played, the control tests, `sndPlaySound` and capture passed, `ICHAUD.SYS` passed again | `host-winmm-wavecyclic.txt` |
| NT 4.0 | `HOSTCTL install` of `WDMA_ENS.INF` | 240 `HKR` values imported for 10 hardware IDs and applied; WinMM listed the device | `host-winmm-nt.txt` |
| NT 3.1 and 4.0 | `HOSTCTL selftest` of the kernel services of `src/host/hkernel2.c` | read | `host-kernel-services.txt` |
| NT 3.50 SP3 | not run | "The disk copy did not boot under QEMU 8.2.2 before WINWDM was involved." | |
| NT 3.51 | not in the section | | |

## 3. Readings since the import

The [release 1 guest readings](release-1-guest-readings.md#41-r---nt-350-and-351-audio-playback-and-capture) record passing QEMU readings of `ICHAUD.SYS` and `ES1370MP.SYS` under the host on NT 3.50 and 3.51, with WinMM playback and capture through `WDMWAVE.DLL`. Since the import the host has been read on NT 3.5 and 3.51 in this repository's own records, with other drivers: `docs/testing/wdmhost-bus-drivers.md` (`WKBUS.SYS` and rdc-usb-windows' `rdcuxhci.sys`) and `docs/testing/wdm-110-surface.md` (`WKW110.SYS`).
