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

On Windows 95 retail (`rel1r-0.10r-rtm-ide-r2`) and OSR2
(`rel1r-0.10r-osr2-ide`), silent Setup placed `WINWDM.386` and
`UNINST.EXE` and silent Uninstall removed `WINWDM.386`. On both
editions, `INST.TXT` also listed `INFO.EXE` in the WINWDM folder,
`POSTSET.REG` recorded the WDMKIT `StaticVxD` value pointing to
the installed image, and there was no `POSTUN.REG` export for that
key. The jobs left full install-set comparison, folder cleanup and
cleanup of other settings unchecked. The retail INFOCHK reading
confirmed window startup. The installed target text is owed.

On NT 3.50, `rel1r-0.10r-nt35-pci-r2` passed the NT3 Setup and
Uninstall cycle for all six WDM selections (1.00, 1.05, 1.10, 1.20,
1.30 and 6.0). The installed kernel matched each selected image and
the live PCI diagnostic passed each time. The cycle checked cleanup
between selections.

INFOCHK confirmed window startup on NT 3.1
(`rel1r-0.10r-nt31-ide-info`), NT 3.51
(`rel1r-0.10r-nt351-ide-info`) and NT 4.0
(`rel1r-0.10r-nt40-ide-info`). These jobs ran Info without Setup
and did not capture the installed target text.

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

The worker startup shows that VWIN32 exposes
`_VWIN32_CreateRing0Thread`, as inferred from the success path in
record 0021, section 3.2. The log records worker creation without
naming the service.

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
override, `LevelsPending` and `IgnoreLevels` readings are owed.

On Windows 95 retail (`rel1r-1.6r-rtm-pci`) and OSR2
(`rel1r-1.6r-osr2-pci`), `WdmMaxLevel` in `[WINWDM]` lowered
the reported WDM level to 1.0. The hosted probe reported
`REL1R-LEVEL 1.0=1 1.10=0` (`run-debugcon.log`, lines 1 and 13 in
each job). The uncapped baseline and invalid and above-level values
remain owed.

## 3.2-R - Windows 95 USB keyboard and removal

On OSR2 (`rel1r-3.2r-osr2-uhci-kbd-r2`) and retail
(`rel1r-3.2r-rtm-uhci-kbd`), the UHCI controller and root hub
started, the USB keyboard enumerated, and live input reached Windows
programs and the DOS box through the HID class driver. UI focus
checks were outside the keyboard verdict.

In the OSR2 and retail removal jobs below, the guest logged surprise
removal and successful `REMOVE_DEVICE`. QEMU confirmed device deletion
before replug, and the guest logged the new UHCI connection and a
second successful `START_DEVICE`.

| Guest | Job | Evidence in `run-debugcon.log` |
|---|---|---|
| Windows 95 OSR2 | `rel1r-3.2r-osr2-uhci-remove-r4` | Initial start at line 94, removal at 108-109, replug at 111 and 125-126, second start at 137 |
| Windows 95 retail | `rel1r-3.2r-rtm-uhci-remove-r4` | Initial start at line 95, removal at 106-107, replug at 111-126, second start at 138 |

The earlier replug failure came from a stale `WINWDM.386` in the
rig. The `rdcuxhci.sys` readings and clean shutdown remain owed.

## 3.3-R - Windows 95 USBSTOR and FTDI

On retail (`rel1r-3.3r-rtm-uhci-usbstor`) and OSR2
(`rel1r-3.3r-osr2-uhci-usbstor`), `WINWDM.386` loaded the
unchanged outside `USBSTOR.SYS` from `SYSTEM32\DRIVERS` and
read `USBD.SYS` from the WINWDM folder. USBSTOR mapped 24,576
bytes with all 54 imports resolved. `DriverEntry`, `AddDevice`
and `IRP_MN_START_DEVICE` returned zero. The QEMU disk child
devnode was created. A device operation remains owed.

**Open.** The earlier OSR2 job `rel1r-3.3r-osr2-uhci-ftdi-r3`
bound `ftdibus.sys` to the FTDI 0403:6001 device and start returned
`c0000001`. The later jobs used the vendor INF's `ftserial.sys`
binding and staged the `ftsenum.sys` upper filter. On retail
(`rel1r-3.3r-rtm-uhci-ftdi-r4`) and OSR2
(`rel1r-3.3r-osr2-uhci-ftdi-r4`), `ftserial.sys` resolved
all 86 imports, and `DriverEntry` and `AddDevice` returned zero.
WINWDM faulted after `AddDevice` and no FTDI device operation was
observed. VMM filter support was still under development. The OSR2
filter build (`rel1r-3.3r-osr2-uhci-ftdi-r5`) faulted after
`AddDevice` before attaching `ftsenum.sys`. The retail filter
build (`rel1r-3.3r-rtm-uhci-ftdi-r5`) stopped before USB
enumeration when it could not open the controller's setup class.

Diagnostic runs, not readings: the legs `rel1r-3.3r-osr2-uhci-ftdi-r8`
and `rel1r-3.3r-rtm-uhci-ftdi-r8` ran a diagnostic `WINWDM.386` (SHA-256
`66d7cbfac8b5538450739a575959da9ed134a159157adb7266c151060d39411b`) that
logs a wait list holding no wait block. Both legs passed. Each logged the
line once, right after `AddDevice`: an object whose header words were 0, 1,
0 and 0 and whose entry was address 0. The change that followed (record
0052) has not been run in a guest.

## 4.1-R - NT 3.50 audio removal

The NT 3.50 USB audio job `rel1r-4.1r-nt35-uhci-r3` passed
playback, capture, MIDI loopback, stop and the removal hold check
(`guest/com1.log`, lines 104-130). The earlier USB audio hold
failure in `rel1r-4.1r-nt35-uhci-r2` is resolved. The WinMM
playback and capture readings for `ICHAUD.SYS` and `ES1370MP.SYS`
on NT 3.50 and 3.51 remain owed.

## 4.3-R - NT USBSTOR

Each job loaded the unchanged WDM 1.0 driver `USBSTOR.SYS` from
Microsoft Windows Me under `WDMHOST.SYS`. The jobs checked import
resolution and Plug and Play start for the QEMU USB hard drive on
UHCI. The hosted `WKSCSIT.SYS` probe ran SCSI INQUIRY and READ(10)
against the USBSTOR child disk PDO.

| Guest | Job | Device operation |
|---|---|---|
| Windows NT 3.1 | `rel1r-4.3r-nt31-uhci-usbstor-r3` | INQUIRY and READ(10) passed |
| Windows NT 3.50 | `rel1r-4.3r-nt35-uhci-usbstor-r3` | INQUIRY and READ(10) passed |
| Windows NT 3.51 | `rel1r-4.3r-nt351-uhci-usbstor-r3` | INQUIRY and READ(10) passed |
| Windows NT 4.0 | `rel1r-4.3r-nt40-uhci-usbstor-r3` | INQUIRY and READ(10) passed |

The NT 4.0 debug log records the host's `USBD.SYS` import
answers and a 24,576-byte USBSTOR image, with zero returns from
`DriverEntry`, `AddDevice` and `IRP_MN_START_DEVICE`. INQUIRY
returned 36 bytes with vendor QEMU and product QEMU HARDDISK.
READ(10) returned 512 bytes from seeded LBA 0, beginning with
`RDC-SCSI-READ-L0`. All four jobs passed the seeded read check.

FTDI's `ftserial.sys` calls the Win9x `VMM_Add_DDB` service
from `DriverEntry` and is ineligible as an NT driver for 4.3-R.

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
