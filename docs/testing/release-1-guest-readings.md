# Release 1 guest readings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

These QEMU emulator readings are indexed by task in the
[release 1 readings](release-1-readings.md). Each job ID identifies a
single reading unless two boots are specified. The job IDs identify
the queue logs and guest artifacts.

## 0.9-R - Output names

Each job compared 29 output basenames, without regard to case, against
the guest's directory listings. The SDK libraries and non-release QA
images were outside the comparison, as listed in the job's `names.json`.

| Guest | Job | Matches |
|---|---|---|
| Windows 95 retail (4.00.950) | `rel1r-0.9r-rtm-ide` | None |
| Windows 95 OSR2 (4.00.1111) | `rel1r-0.9r-osr2-ide` | None |
| Windows NT 3.1 | `rel1r-0.9r-nt31-ide` | `SETUP.EXE` in `system32` |
| Windows NT 3.50 | `rel1r-0.9r-nt35-ide` | `SETUP.EXE` in `system32` |
| Windows NT 3.51 | `rel1r-0.9r-nt351-ide` | `SETUP.EXE` in `system32` |
| Windows NT 4.0 | `rel1r-0.9r-nt40-ide` | `SETUP.EXE` in `system32` |

On NT, `SETUP.EXE` is a generic kit basename kept separately from the
system copy. No replacement is intended. None of the listings
contained the intentional stand-in names `PORTCLS.SYS`, `KS.SYS` or
`USBD.SYS`. On Windows 95 the comparison used SYSTEM and IOSUBSYS.
Names inside `VMM32.VXD` were outside the directory listings.

## 0.10-R - Desktop Setup and Uninstall

On Windows 95 retail, `rel1r-0.10r-rtm-ide-r2` checked that silent
Setup placed `WINWDM.386` and `UNINST.EXE` and silent Uninstall removed
`WINWDM.386`. `INST.TXT` also listed `INFO.EXE`, and `POSTSET.REG`
recorded the `StaticVxD` value pointing to the installed image.
There was no `POSTUN.REG` export for that key. The run did not
itemise folder cleanup or cleanup of other settings, or compare the
three listed files against the full retail install set. INFOCHK
confirmed window startup only. The installed target text and the
OSR2 desktop cycle are owed.

## 1.3-R - VMM file services

Windows 95 retail (`rel1r-1.3r-rtm-ide`) and OSR2
(`rel1r-1.3r-osr2-ide-r3`) each logged the creation of the file
worker at `Kernel32_Initialized`, followed by a mapped `WKFS.SYS`
and successful `DriverEntry` (`run-debugcon.log`, lines 6-10).
Each serial log reported 24,576 bytes, matching the staged image,
and 13 imports with none missing (`run-serial.log`, lines 2-3).
On each system the driver created `\SystemRoot\REL1R.DAT`, wrote
and reread Z, queried a size of one byte, closed the file and opened
its own device `\Device\Rel1rFile` by name (`run-debugcon.log`,
lines 11-16).

The worker startup is consistent with the success path through
`_VWIN32_CreateRing0Thread` in record 0021, section 3.2. A direct
check of that VWIN32 service on retail remains owed.

## 1.4-R - VMM structured exceptions

On Windows 95 retail, both boots of `rel1r-1.4r-rtm-pci-r3` met
the expected markers for the repeat of
[vmm-seh-load-check.md](vmm-seh-load-check.md), sections 10 and 11.
In the handled boot, `WKLIBT.SYS` loaded and `DllInitialize`
succeeded. WINWDM admitted the image using the FS:[0] exception
chain under the narrowed load check. WKSEHV passed 22 checks,
including faults in the body and in another hosted image, and
`DriverEntry` and `START_DEVICE` returned zero. In the unhandled
boot, WKSEHU passed 21 checks before taking the deliberate
unhandled fault. WINWDM logged the fault and
KeBugCheckEx 0000001E C0000005.

## 1.6-R - HOSTCTL level caps

The NT 3.1, 3.50, 3.51 and 4.0 jobs (`rel1r-1.6r-nt31-ide`,
`rel1r-1.6r-nt35-ide`, `rel1r-1.6r-nt351-ide` and
`rel1r-1.6r-nt40-ide`) set `WdmMaxLevel` to 1.0. HOSTCTL
reported an effective cap of 1.0 and implemented level 1.10.
`NdisMaxLevel` set to 5.0 round-tripped in each guest. The
jobs reported zero hosted devices. The WDM probe, uncapped baseline,
invalid and above-level values, and clearing the cap are owed.
WKNDIS/WKWLTEST, `NdisGetVersion`, 5.1 registration and
default restoration are owed for the NDIS cap. The per-image
override, `LevelsPending`, `IgnoreLevels` and Windows 95 cap
readings are separate checks.

## 3.2-R - Windows 95 OSR2 USB keyboard

In `rel1r-3.2r-osr2-uhci-kbd-r2`, `WINWDM.386` loaded, the
controller and root hub started, and the HID class driver and keyboard
started. Live keyboard input reached Windows programs and the DOS
box. Two UI focus checks failed outside the keyboard verdict. The
controller was UHCI. The `rdcuxhci.sys` stage-2, resource and
interrupt checks, stop and restart, and clean shutdown remain owed.

**Open.** `rel1r-3.2r-osr2-uhci-remove-r3` logged disconnection,
surprise removal and successful removal. QEMU showed the keyboard
reattached, but the guest logged no new UHCI connection or second
device start during the observation window.

## 3.3-R - Windows 95 OSR2 FTDI start

**Open.** In `rel1r-3.3r-osr2-uhci-ftdi-r3`, the FTDI
0403:6001 device enumerated and `ftdibus.sys` mapped with no
missing imports. `DriverEntry` and AddDevice returned zero.
`START_DEVICE` returned c0000001 and no serial echo was
observed. The cause of the start failure is open.

## 4.1-R - NT 3.50 audio removal

**Open.** In `rel1r-4.1r-nt35-uhci-r2`, the USB audio run passed
playback, capture and the MIDI loop. After surprise removal the host
logged four open handles and waited. The hold check failed and no
final removal was logged. The `ICHAUD.SYS` and `ES1370MP.SYS`
WinMM readings on NT 3.50 and 3.51 are still owed.

## 4.3-R - NT 4.0 USBSTOR start

On NT 4.0, `rel1r-4.3r-nt40-uhci-usbstor-r2` loaded
`\SystemRoot\System32\drivers\usbstor.sys` under `WDMHOST.SYS`.
The host's own routines resolved the `USBD.SYS` imports when
the file was absent. USBSTOR mapped 24,576 bytes and returned
zero from `DriverEntry` (`guest/debugcon.log`, lines 13-18).

The QEMU USB hard drive (`USB\VID_46F4&PID_0001`) enumerated
on UHCI. `AddDevice` and `IRP_MN_START_DEVICE` returned zero,
and USBSTOR reported a child disk PDO with no hosted function
driver (`guest/debugcon.log`, lines 74-86). A storage read or write
remains owed on NT 4.0. NT 3.1, 3.50 and 3.51 remain owed.

## 4.6-R - NT hosted HID and host load

In `rel1r-4.6r-nt31-uhci`, `rel1r-4.6r-nt35-uhci` and
`rel1r-4.6r-nt40-uhci`, the keyboard (0627:0001) enumerated,
the HID class module and `rdcuhdu.sys` mapped, and the device
started with one collection. The guest debug logs recorded its
removal. All three jobs used `rdcuehci.sys` in UHCI mode.
Live input and the `rdcuxhci.sys` configuration remain owed.

The NT 3.1, 3.50 and 3.51 HOSTCTL cap jobs listed under 1.6-R
showed `WDMHOST.SYS` loaded and running. The NT 3.1 and 3.50
HID jobs also captured `HOSTCTL tree` output in `TREE.TXT`.
Each tree showed five started nodes: two UHCI controllers, their
two root hubs and the keyboard below one hub. The tree check
remains owed on NT 3.51.

## 7.4-R - NT 3.50 OEM option

In `rel1r-7.4r-nt35-ide-r2`, NT 3.50 Network Setup displayed
the WINWDM OEM option. Adapter selection and addition, translator
start, services, bindings, traffic and adapter removal remain owed.
