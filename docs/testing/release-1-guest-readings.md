# Release 1 guest readings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

These QEMU emulator readings are indexed by task in the
[later-release reading matrix](release-1-readings.md). The title records the scope when these runs were made. Each job ID identifies a
single reading unless two boots are specified. The job IDs identify
the queue logs and guest artifacts. Queue-log line references use
`../guestq/logs/<job-id>.log` in the evidence directory layout.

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
confirmed window startup.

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

On NT 3.1, `rel1r-0.10r-nt31-pci-r6` completed the same six NT3
Setup and Uninstall selections. The installed kernel matched each
selection, the live PCI diagnostic passed and the cycle cleaned up
between selections. The Info job `rel1r-0.10r-nt31-info-target`
produced no `TARGETS.TXT` because the launch command used a wait
switch unsupported on NT 3.1. The polling attempt
`rel1r-0.10r-nt31-info-target-r2` also produced no Info verdict
because the harness did not report PMCHECK's early exit. The
console rerun `rel1r-0.10r-nt31-info-target-r4` passed on all six
selections. Info showed each selected target, the installed kernel
matched and the live PCI diagnostic passed.

On NT 3.51, `rel1r-0.10r-nt351-info-target` also captured Info
displaying each of the six selected targets in `TARGETS.TXT`. Its
Setup, kernel match, live PCI diagnostic and Uninstall cycle passed
with the older `ww-next6` kit on NT3-INFO.IMG.

The jobs `rel1r-0.10r-nt351-info-target-r2`,
`rel1r-0.10r-nt351-nt3cycle-r2` and `rel1r-0.10r-nt40-nt3cycle-r2`
reported `Target selection cycle FAIL`. The `probes-full` kit
opened the optional components page, which PMCHECK's `/cycle` and
`/infocycle` do not drive. NT3-CURRENT-KIT.IMG and NT3-INFO-KIT.IMG
were rebuilt from the plain `probes27-msvc` kit with the 20,480-byte
`SETUP.EXE`. The components page still appeared in
`rel1r-0.10r-nt351-info-target-r3`,
`rel1r-0.10r-nt351-nt3cycle-r3` and `rel1r-0.10r-nt40-nt3cycle-r3`.
The probe stopped before target selection.

On the current plain kit, `rel1r-0.10r-nt351-info-target-r4` passed.
Setup selected all six targets, Info showed each selection, and
the installed kernel matched each selection and the live PCI
diagnostic passed.
The separate cycle `rel1r-0.10r-nt351-nt3cycle-r4` stopped before
target selection. Its console rerun `rel1r-0.10r-nt351-nt3cycle-r5`
passed the six-target cycle with the same kernel and live PCI
checks. Final removal after the last target remains to be checked
on NT 3.1 and 3.51.

On NT 4.0, `rel1r-0.10r-nt40-info-target` installed the NT3 wizard's
1.00 selection and created the WINWDM program group. `KITCHK.TXT`
reported a missing or incomplete Add/Remove Programs entry and the
cycle stopped. KITCHK expects the `Uninstall\WdmKit` entry with
`DisplayName` set to WINWDM on NT 4.0. The earlier NT3 wizard did
not write it.
[Design record 0054](../design/0054-nt-wizard-add-remove-programs.md)
records the decision to register the entry on NT 4.0 and later.
The rebuilt-kit jobs `rel1r-0.10r-nt40-info-target-r5` and
`rel1r-0.10r-nt40-nt3cycle-r5` passed the installed-kernel, live PCI
and Add/Remove checks for target 1.00. Info showed 1.00 in the Info
job. Both cycles stopped after selecting 1.05, before recording a
successful check for that target.

| NT 4.0 jobs | Evidence in the job's queue log | Result |
|---|---|---|
| `rel1r-0.10r-nt40-info-target-r7`, `rel1r-0.10r-nt40-nt3cycle-r7` | Installed image comparison and kernel check | 1.00 passed. Both 1.05 installs rolled back after `WkInstall` returned false. |
| `rel1r-0.10r-nt40-info-target-r8`, `rel1r-0.10r-nt40-nt3cycle-r8` | Lines 12-35 and 49 (Info), 12-34 and 48 (cycle) | 1.00 passed image comparison and kernel checks. At 1.05, Program Manager's DDE `CreateGroup` transaction returned error `0x4009` and Setup rolled back. |
| `rel1r-0.10r-nt40-info-target-r9`, `rel1r-0.10r-nt40-nt3cycle-r9` | Lines 4-14 | The probe expected a combo box and Setup used radio buttons. The cycle ended before the first selection or `WKINST.TXT`. A guest run with the matching probe is owed, including verification of the DDE retry. |

On Windows 95, `rel1r-0.10r-rtm-info-target` and
`rel1r-0.10r-osr2-info-target` reported empty Info text
(`Info painted b''`). The `rel1r-0.10r-rtm-info-target-r2` and
`rel1r-0.10r-osr2-info-target-r2` jobs reported the same result.
The screenshots showed Windows still starting when the launch
keystrokes were sent. With the harness waiting 270 seconds,
`rel1r-0.10r-rtm-info-target-r3` and
`rel1r-0.10r-osr2-info-target-r3` passed. Info displayed
`Active WDM target 6.0` on both editions, matching the staged image.
The full KITCHK checks and the NT 4.0 `NTSVC.EXE`, `HOSTCTL tree`
and `WAVETEST play` rows remain open.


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

| Guest | WKBUS notification and bus test | WKW110 surface and level |
|---|---|---|
| NT 3.1 | `rel1r-1.4r-nt31-notify` | |
| NT 3.50 | `rel1r-1.4r-nt35-notify` | `rel1r-1.4r-nt35-w110` |
| NT 3.51 | `rel1r-1.4r-nt351-notify` | `rel1r-1.4r-nt351-w110` |
| NT 4.0 | `rel1r-1.4r-nt40-notify` | `rel1r-1.4r-nt40-w110` |

The WKBUS jobs logged custom events, query remove, a notification
veto and cancellation, a PDO veto, and removal completion. The
eject statuses in `STEPS.TXT` were `C0000001` and then `00000000`,
and `TREE1-4.TXT` showed child removal. On NT 3.1 the job read the
refusal on child 1 and ran surprise removal last because the
runtime-added child was refused at `IoCreateDevice`. WKW110 mapped
and started on the PCI test device on each of its three NT guests.
Each reported 354 imported names, zero null entries and 61 checks
with zero failures. `LEVEL.TXT` reported automatic and implemented
WDM level 1.10. The NT probe images came from `wt/rel1r-probes`.
The binaries archived with all seven jobs matched the original
`probes27-msvc` build outputs by SHA-256.

| Binary | SHA-256 |
|---|---|
| `WKBUS.SYS` | `92370154897a22545db3a5f57bc49d3a09dee97a3bd6e04b151eb3c11e39625d` |
| `WKW110.SYS` | `ce84b29579b01bc6b2aa47870e16ce88ea77d9b30c1201828f59496211e0851b` |

On Windows 95 retail (`rel1r-1.4r-rtm-notify95-r2`) and OSR2
(`rel1r-1.4r-osr2-notify95-r2`), the corrected WKNOTIFY.SYS was
identical in both jobs (SHA-256 prefix `befc94832795`). It mapped
with 19 imports and none missing. DriverEntry, START and target PDO
registration succeeded. The logs show synchronous custom-event
delivery, the first query vetoed and cancelled, the second query
accepted, and removal completion (record 0005, section 3.7).
The initial `rel1r-1.4r-rtm-notify95` and
`rel1r-1.4r-osr2-notify95` jobs showed the same sequence.


## 1.5-R - WDM 1.20 supplement

| Guest and reading | Job | Evidence in the job's queue log |
|---|---|---|
| Windows 98 First Edition desktop option | `rel1r-1.5r-98fe-desktop-r6` | Lines 3-27 and 36-71. Default off and optional on both passed, including clean restarts, persisted settings and expected files. |
| Windows 98 Second Edition desktop option | `rel1r-1.5r-98se-desktop-r3` | Lines 5-24. Both Setup choices and persisted file and registry checks passed. The host and option-key queries returned error 2. The pass covers the desktop option. |
| Windows Me desktop option | `rel1r-1.5r-me-desktop-r6` | Lines 3-27 and 36-71. Default off and optional on both passed, including clean restarts, persisted settings and expected files. |
| Windows 98 First Edition USB | `rel1r-1.5r-98fe-usb-r7` | Lines 37-40, 68-88, 101-115 and 133-140. Class install returned error 2. Fallback registry writes and the binding restart succeeded, but the read boot enumerated an Unknown device with problem 28 and an empty Driver field. XPSTOR load and I/O remain unread. |
| Windows Me USB | `rel1r-1.5r-me-usb-r5` | Lines 30-81. INF binding persisted with `DevLoader=*ntkern` and `NTMPDriver=XPSTOR.SYS`. The devnode reported problem 2, with `DN_STARTED` clear. The diagnostic device open returned error 2 and never reached PELDR. XPSTOR load status, start and I/O remain unread. |
| Windows 2000 RTM service modes | `rel1r-1.5r-w2k-adopt-r3` | Lines 41-119. REL1L and REL1U started and stopped with the option on and off. The XPSTOR service-only attempt returned 1058. |
| Windows 2000 RTM XPSTOR PnP | `rel1r-1.5r-w2k-adopt-r6` | Lines 99-160, 375-460 and 562-578. PnP binding succeeded, the devnode reported `DN_STARTED` and problem 0, and removal and release restored the original demand-start service. The media scan missed the marker and retained no failing I/O status. |

The desktop option row is read on all three Windows 98 and Me guests.
See [the XP driver readings](wdm-120-xp-drivers.md) for earlier
supplement and driver evidence and [question 502 below](#question-502---wdm-120-guest-facts)
for the remaining named-event and registry-handle readings. The
roadmap task 1.5-R lists the full supplement coverage required.

## 1.6-R - HOSTCTL level caps

The `HOSTCTL maxlevel` jobs used the hosted `WKLEVEL.SYS` probe
on all four NT guests.

| Guest | WDM cap | Per-image overrides and recovery | NDIS cap |
|---|---|---|---|
| NT 3.1 | `rel1r-1.6r-nt31-maxlevel` | `rel1r-1.6r-nt31-override-r3` | `rel1r-1.6r-nt31-ndis-r3` |
| NT 3.50 | `rel1r-1.6r-nt35-maxlevel` | `rel1r-1.6r-nt35-override` | `rel1r-1.6r-nt35-ndis` |
| NT 3.51 | `rel1r-1.6r-nt351-maxlevel` | `rel1r-1.6r-nt351-override` | `rel1r-1.6r-nt351-ndis` |
| NT 4.0 | `rel1r-1.6r-nt40-maxlevel` | `rel1r-1.6r-nt40-override` | `rel1r-1.6r-nt40-ndis` |

The WDM cap jobs reported 1.10 by default, 1.0 with the lower cap,
and 1.10 with invalid or above-level caps and after clearing the cap.
The override jobs read per-image settings with WKLVLA, WKLVLB and
WKLVLIB. An interrupted start left `LevelsPending=1`. The next
start ignored the overrides and cleared the mark. `IgnoreLevels=1`
also bypassed the overrides. The NDIS jobs read `NdisGetVersion`
and successful 5.1 registration by default and after clearing the cap.
A 5.0 cap reported 5.0, refused 5.1 registration with `C0010004`,
and still accepted 5.0 registration.

Both NT 3.1 reruns passed with the corrected host image.
`rel1r-1.6r-nt31-override-r3` passed setup, overrides, recovery and
`IgnoreLevels`, with an intentional power cut at the `WKSTOP`
marker between overrides and recovery. `rel1r-1.6r-nt31-ndis-r3`
passed the default, capped and cleared version and registration checks.

On Windows 95 retail (`rel1r-1.6r-rtm-maxlevel`) and OSR2
(`rel1r-1.6r-osr2-maxlevel`), the hosted probe reported 1.0 by
default, 1.10 with `WdmApproximate=1`, and 1.0 after adding
`WdmMaxLevel=1.0` in `[WINWDM]`. It kept 1.10 with an invalid cap
under the opt-in and kept the default 1.0 with an above-level cap.
The Windows 95 NDIS jobs `rel1r-1.6r-rtm-ndis` and
`rel1r-1.6r-osr2-ndis` staged WKNDIS.SYS outside the loader's
library directory. With the corrected rig, `rel1r-1.6r-osr2-ndis-r2`
passed the default, capped and cleared version and registration
checks. `rel1r-1.6r-rtm-ndis-r2` passed the default phase, but still
reported and accepted 5.1 with the 5.0 cap. The USB URB returned
`C0000010`, and WKWLTEST returned `C0010006` (adapter not found).
The cleared phase was not run. The original NT 3.1 override and NDIS
jobs stopped with `STOP 0x0D`. See
[the host fix](#46-r---nt-hosted-hid-and-host-load).

The Windows 95 cap reruns used the miniport-only 5.1 probe after the
boot-cap handoff. Both editions completed default, capped and cleared
boots. Default and clear reported `00050001` and accepted 5.1
registration. The cap reported `00050000`, refused 5.1 with
`C0010004` and accepted 5.0 with status `00000000`.

| Guest | Job | Evidence in the job's queue log |
|---|---|---|
| Windows 95 retail | `rel1r-1.6r-rtm-ndis-r6` | Lines 207-208, 235, 441-443, 469, 675-676 and 703 |
| Windows 95 OSR2 | `rel1r-1.6r-osr2-ndis-r6` | Lines 13-14, 40, 52-54, 79, 91-92 and 118 |

The published cap and override readings are complete. For the additional
matrix, Windows 98 SE, Me and 2000 have native levels only (maintainers).
A default native level reading suffices on each. Those guests' capped
NDIS variants are outside the required matrix.

| Guest | Matrix jobs | Reading |
|---|---|---|
| Windows NT 3.51 and 4.0 | `rel1r-1.6m-{nt351,nt40}-{default,w100,w110,approx}-{audio,storage,ndis,n50-ndis}` | All 32 jobs passed. The queue logs (line 14) record the WDM level and non-silent playback, storage read and write/readback, or NDIS 5.1 registration and 5.0 fallback as applicable. |
| Windows 98 Second Edition | `rel1r-1.6m-98se-default-storage-r2` | Queue log line 72. Native WDM 1.00 with the supplement, XPSTOR start, marker read and write/readback passed. |
| Windows 95 OSR2 | `rel1r-1.6m-osr2-{default,w100,w110}-storage` | Queue log line 5 in each job. Driver start and file read/write with host readback passed at the default and both capped levels. |
| Windows 95 OSR2 | `rel1r-1.6m-osr2-approx-storage-r3` | Queue log lines 4-10 and 14-31. WDM 1.20, driver start and the initial read from D: passed. Host readback recovered 8192 bytes. The guest timed out before `ST WRITE` and `ST END`. The write and completion verdict is owed. |
| Windows 95 OSR2 | `rel1r-1.6m-osr2-{default,w100,w110,approx}-{ndis,n50-ndis}` | Queue log lines 3-5 and 46 in each job. All eight timed out awaiting version and 5.1 registration markers that the staged plain 5.0 probe lacked. The traffic and registration rows are owed with the 5.1 probe. |

Default native NDIS level readings on Windows 98 SE, Me and 2000
remain to be recorded in this matrix.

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
rig. In `rel1r-3.2r-rtm-shutdown-r2` and
`rel1r-3.2r-osr2-shutdown-r2` the keyboard, root hub and UHCI
controller each answered the power shutdown successfully. The log
recorded three stacks told, zero passed over and the completed
shutdown pass. The guest reached the Safe-to-turn-off screen.
| Guest | Job | Evidence in the job's queue log |
|---|---|---|
| Windows 95 OSR2 | `rel1r-3.2r-osr2-xhci-stage2` | Line 6. The stage-2 regression passed with the larger image. |
| Windows 95 OSR2 | `rel1r-3.2r-osr2-xhci-live` | Lines 5-26. xHCI keyboard start, class input, removal, fresh start and clean shutdown passed. |
| Windows 95 retail | `rel1r-3.2r-rtm-xhci-live` | Lines 5-26. The same live keyboard checks passed. |
| Windows 95 retail and OSR2 | `rel1r-3.2r-rtm-xhci-cmstopstart-r4`, `rel1r-3.2r-osr2-xhci-cmstopstart-r4` | Lines 7-38 and 54-56. Stop and enable succeeded. The immediate status had `DN_STARTED` clear. The same devnode later completed `REQUEST_START` and `START_DEVICE` successfully and reported started. The early check ended the test before post-restart key input. |

Later single emulator readings with `WINWDM.386` of `dev` `db916e98`
([Windows 95 USB readings](w95usb-readings.md)) read live input after
CONFIGMG stopped and enabled the same devnode, on both editions
(`w95usb-cmkeys-95osr2-r2`, `w95usb-cmkeys-95rtm-r2`), and the
retail xHCI resources (memory `febf0000` length `4000`, IRQ 10) with
the hosted interrupt claimed (`w95usb-keys-95rtm-r1`).

## 3.3-R - Windows 95 USBSTOR and FTDI

On retail (`rel1r-3.3r-rtm-uhci-usbstor`) and OSR2
(`rel1r-3.3r-osr2-uhci-usbstor`), `WINWDM.386` loaded the
unchanged outside `USBSTOR.SYS` from `SYSTEM32\DRIVERS` and
read `USBD.SYS` from the WINWDM folder. USBSTOR mapped 24,576
bytes with all 54 imports resolved. `DriverEntry`, `AddDevice`
and `IRP_MN_START_DEVICE` returned zero. The QEMU disk child
devnode was created. No storage device operation was exercised on
either Windows 95 guest.

On retail (`rel1r-3.3r-rtm-uhci-ftdi-r11`) and OSR2
(`rel1r-3.3r-osr2-uhci-ftdi-r11`), the release `WINWDM.386`
came from merged `dev` commit `95bfe1f` (SHA-256 prefix
`b7ffb36f90533ff5` in both guest images). The jobs used the
unchanged Windows 98 FTDI driver pair on the FTDI 0403:6001 USB
device. The vendor INF binds `ftserial.sys` with `ftsenum.sys`
as its upper filter. The function driver resolved all 86 imports,
`DriverEntry` and `AddDevice` returned zero, the upper filter's
`AddDevice` returned zero, and `IRP_MN_START_DEVICE` returned
zero (`run-debugcon.log`, lines 85, 88, 92, 98 and 100 on OSR2).
Each `qtrace.log` records 64 FTDI `READ_EEPROM` vendor
requests (0xC090) in addition to enumeration traffic. The device
operation was EEPROM reads, not a COM-port open or serial byte
exchange.

The first OSR2 job (`rel1r-3.3r-osr2-uhci-ftdi-r3`) bound
`ftdibus.sys` and its start failed. The retail and OSR2 `-r4` jobs
used the vendor INF binding and faulted after AddDevice. With the
filter build from `wt/rel1r-filt` at `730b292`, OSR2
(`rel1r-3.3r-osr2-uhci-ftdi-r5`) still faulted before the filter
attached, and retail (`rel1r-3.3r-rtm-uhci-ftdi-r5`) stopped at
the controller setup class before USB enumeration.

The earlier `rel1r-3.3r-rtm-uhci-ftdi-r8` and
`rel1r-3.3r-osr2-uhci-ftdi-r8` jobs exercised the same driver pair
and operation with a diagnostic image (SHA-256 prefix
`66d7cbfac8b55384`). That image logged a wait list holding no wait
block just after AddDevice. The release-image jobs completed without
that diagnostic or the fault seen on earlier images (record 0052).

Later single emulator readings ([Windows 95 USB readings](w95usb-readings.md))
opened COM3 through `rdcuser.sys` on QEMU's FTDI `usb-serial` behind
`qemu-xhci` on both editions and exchanged 4,096 bytes each way at
9600 and 115200 8N1 (`w95usb-ser-95osr2-r1`, `w95usb-ser-95rtm-r1`).
They also read the bytes received before a removal, a write while the
adapter was away and the shutdown pass with the adapter present
(`w95usb-sergone2-95osr2-r1`, `w95usb-sergone2-95rtm-r1`), and the
USB storage stick's drive, data compare, pull and replug on both
editions through `rdcumsc.sys`.

## 3.5-R - Windows 95 APM and shutdown

The OSR2 APM and pending-shutdown readings used the `dev`
CONFIGMG trace build of WINWDM.386 (SHA-256 prefix
`b2575f36ac164218` for the initial jobs).

- `rel1r-3.5r-osr2-noanswer` read the pending-shutdown case.
  The driver left both shutdown requests pending. The pass skipped
  the unanswered requests at their bounds, the clock reached the
  whole-pass deadline, the interrupt gate closed, and PCI containment
  disabled bus mastering and completed.
- `rel1r-3.5r-osr2-suspend-r2` read standby and resume.
  CONFIG_APM 0 and 4 queried and slept the newer stack first at
  pass 0, thread 0, IRQL 0. The BIOS reached state 1. CONFIG_APM 6
  restored S0 on resume, older stack first.
- `rel1r-3.5r-osr2-veto-r2` read a vetoed standby. The newer
  stack agreed, the older stack vetoed, and the newer stack received
  S0. CONFIG_APM 0 returned `18` and the BIOS recorded state 5.
  CONFIGMG sent no TEST_STANDBY_FAILED.
- `rel1r-3.5r-osr2-critical-r2` reached BIOS state 2 on critical
  suspend without a hosted query or sleep IRP. CONFIG_APM 8 on critical
  resume found no stack asleep and sent nothing, as in record 0038,
  section 3.1.

The corresponding OSR2 `-r3` jobs reproduced those APM paths.
Normal suspend stalled on the later recovery step, including in
`rel1r-3.5r-osr2-suspend-r4`, `rel1r-3.5r-osr2-veto-r4` and
`rel1r-3.5r-osr2-critical-r4`. In `rel1r-3.5r-osr2-suspend-r4`,
`run-debugcon.log` lines 68 to 70 show APM event 2 followed by two
state 4 reports and no `CONFIG_APM 1` callback. The single OSR2
control, `rel1r-3.5r-osr2-bare-r1`, reached BIOS state 1 on
standby without WINWDM installed (`run-debugcon.log` lines 2 to 5).
On normal suspend it showed the same event 2 and two state 4
reports (lines 6 to 8), with no state 2 within 300 seconds.
The `run-final.png` captures from both legs show the same garbled
text-mode display. The separate retail control,
`rel1r-3.5r-rtm-bare-r1`, reports in its queue log
(`rel1r-3.5r-rtm-bare-r1.log`, lines 5 to 6) that standby
reached BIOS state 1 and normal suspend failed to reach BIOS state 2
without WINWDM.

The OSR2 normal-suspend row reads as Windows 95 behaviour in this
QEMU configuration ([issue 0003](../issues/0003-osr2-normal-apm-suspend-stalls.md)).
For the APM part of record 0038, WINWDM's guest evidence covers
standby and resume (`CONFIG_APM 0/4/6`) in
`rel1r-3.5r-osr2-suspend-r2` and `rel1r-3.5r-osr2-suspend-r4`,
veto (`CONFIG_APM 0` returned `18`) in `rel1r-3.5r-osr2-veto-r2`,
and critical resume (`CONFIG_APM 8` with nothing asleep) in
`rel1r-3.5r-osr2-critical-r2`.
The normal-suspend callbacks remain unread in a guest:
`TEST_SUSPEND` (1), `TEST_SUSPEND_FAILED` (3),
`TEST_SUSPEND_SUCCEEDED` (5) and `RESUME_SUSPEND` (7).
The [record 0038 host tests](windows-95-sleep-and-shutdown.md)
exercised the S3 translation with a CONFIGMG stand-in.

The retail jobs `rel1r-3.5r-rtm-veto-r4`,
`rel1r-3.5r-rtm-noanswer-r4`, `rel1r-3.5r-rtm-suspend-r4`
and `rel1r-3.5r-rtm-critical-r4` used the `dev` `7ebe8de`
CONFIGMG trace image. The live PCI devnode had no software key
(CR_NO_REGISTRY_HANDLE, 0x1C), and CONFIGMG reported no `Driver`
value on its hardware key (CR_NO_SUCH_VALUE, 0x25). The probe's
AddDevice failed when it tried to read its configuration. The rig
now stages Enum entries under both PCI ID spellings. The retail
`-r5` reruns still failed to start the stacks. The original retail
enumdump job exited before boot because the runner rejected its case.
The single retail emulator rerun `rel1r-3.5r-rtm-enumdump-r2` exported
`ENUMPCI.REG` (lines 105-121), with `Driver` at both exact short-form
instance paths, and `USBCLASS.REG`, with both software keys and their
`Mode` values. The debug log shows the devloader registering both PCI
nodes (lines 4-5). That code path follows a successful `NTMPDriver` read.
After `Init_Complete`, the same log shows both CONFIGMG errors and failed
`AddDevice` calls (lines 9-29). The OSR2 enumdump job reported a successful export. Its
export files were not available with the local artifacts.

The four retail `-r8` emulator jobs reached the direct Enum lookup
in record 0051. Their queue logs show RegOpenKey returning
ERROR_LOCK_FAILED (0xA7), followed by the failed AddDevice.

The four retail `-r9` emulator jobs used the `fe31ed4a` trace image
(SHA-256 prefix `e8684f08f4cdb129`). DOS readback matched the staged
image. Both PCI stacks replayed and reached START_DEVICE in each job.
The replay's successful private-DWORD calls passed the driver-reference
match that image required. The WKCMPOW log read Mode 0 for the observer and
the selected Mode for the affected stack. The veto leg passed its power
checks, including a later suspend and resume. The critical and suspend
legs missed the BIOS state 2 marker. The no-answer leg passed over the
pending shutdown requests and missed the containment completion marker.
The queue logs for `rel1r-3.5r-rtm-{critical,noanswer,suspend,veto}-r9`
hold the traces. The amended image and its boot timing trace remain owed.
The xHCI configuration, shutdown and restart to MS-DOS, and OSR2
hosted reboot trace remain owed.

On retail, `rel1r-3.5r-rtm-{critical,noanswer,suspend,veto}-r7`
missed the first PCI start marker. In the corresponding `-r8` jobs
(queue log lines 4-8 and 122-130), the guest confirmed the candidate
image. The Enum fallback open returned `A7`.
`IoOpenDeviceRegistryKey(PLUGPLAY_REGKEY_DRIVER)` and the
WKCMPOW `AddDevice` each returned `C0000010`. The stacks
never reached the requested power operations. Retail hosted power
and bounded shutdown, normal-suspend callbacks on both editions,
the hosted reboot trace on OSR2, and the xHCI shutdown and
restart-to-MS-DOS readings remain owed.

## 4.1-R - NT 3.50 and 3.51 audio playback and capture

The NT 3.50 USB audio job `rel1r-4.1r-nt35-uhci-r3` passed
playback, capture, MIDI loopback, stop and the removal hold check
(`guest/com1.log`, lines 104-130). The earlier USB audio hold
failure in `rel1r-4.1r-nt35-uhci-r2` is resolved.

All four PCI audio jobs below passed. Each started the named driver
under WDMHOST. WinMM playback through WDMWAVE.DLL produced audio
samples in QEMU's WAV backend. WinMM capture through WDMWAVE.DLL
filled the entire capture buffer with the silence supplied by QEMU's
`none` backend. Each queue log records the three passes at lines
14-16.

| Guest | Driver | Job |
|---|---|---|
| NT 3.50 | `ICHAUD.SYS` | `rel1r-4.1r-nt35-ichaud-r3` |
| NT 3.50 | `ES1370MP.SYS` | `rel1r-4.1r-nt35-es1370-r3` |
| NT 3.51 | `ICHAUD.SYS` | `rel1r-4.1r-nt351-ichaud-r3` |
| NT 3.51 | `ES1370MP.SYS` | `rel1r-4.1r-nt351-es1370-r3` |

The earliest NT 3.51 jobs (`rel1r-4.1r-nt351-ichaud` and
`rel1r-4.1r-nt351-es1370`) used the WAV backend for capture, which
provided no input. The four `-r2` jobs, including
`rel1r-4.1r-nt35-ichaud-r2` and `rel1r-4.1r-nt35-es1370-r2`,
completed both WinMM phases with the capture backend changed. Their playback verdicts failed
because the harness expected finalized WAV lengths after QEMU was
forcibly stopped. The NT 3.50 capture jobs each returned all 960,000 expected bytes.
The ICHAUD playback output was checked for nonzero samples. The
ES1370 playback file was recorded for that run without decoding
its samples. The combined hosted PCI verdict also failed.
The corrected WAV check and the combined verdict passed on all
four reruns.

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

## 4.4-R - NT controller ownership

All four boots passed on each of the four NT guests.

| Guest | WINUSB first | Host first, default | Host first, demand | Host first, mask 8 |
|---|---|---|---|---|
| NT 3.1 | `rel1r-4.4r-nt31-xhci-winusb-first` | `rel1r-4.4r-nt31-xhci-default-r2` | `rel1r-4.4r-nt31-xhci-demand-r2` | `rel1r-4.4r-nt31-xhci-mask8-r4` |
| NT 3.50 | `rel1r-4.4r-nt35-xhci-winusb-first` | `rel1r-4.4r-nt35-xhci-default-r2` | `rel1r-4.4r-nt35-xhci-demand-r2` | `rel1r-4.4r-nt35-xhci-mask8-r4` |
| NT 3.51 | `rel1r-4.4r-nt351-xhci-winusb-first` | `rel1r-4.4r-nt351-xhci-default-r2` | `rel1r-4.4r-nt351-xhci-demand-r2` | `rel1r-4.4r-nt351-xhci-mask8-r4` |
| NT 4.0 | `rel1r-4.4r-nt40-xhci-winusb-first` | `rel1r-4.4r-nt40-xhci-default-r2` | `rel1r-4.4r-nt40-xhci-demand-r2` | `rel1r-4.4r-nt40-xhci-mask8-r4` |

The queue logs show both controllers reserved for WINUSB on its first
boot and that already-loaded settings were ignored. The host-first
default and demand jobs checked ownership with `WDMHOST Start=1`.
Both controllers were left to WINUSB, and its start-state probe was
present in the default boot and absent in the demand boot.

In the split jobs (queue log lines 4-23 on NT 3.1 and 4-22 on the
other guests), WINUSB owned EHCI and WDMHOST owned xHCI. Each
controller's isolated USB mouse report reached the NT pointer class.
The earlier `mask8-r3` jobs had captured an EHCI report without
pointer motion. The `mask8-r4` jobs completed both input checks.

WDMHOST users never have WINUSB/USBNT installed (maintainers).
WINUSB-bridge-only behaviour is therefore outside this reading.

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
two root hubs and the keyboard below one hub. On NT 3.51,
`rel1r-4.6r-nt351-tree` recorded a started controller and its root
hub in `TREE.TXT`.

| Guest | Job | Reading |
|---|---|---|
| NT 3.1 | `rel1r-4.6r-nt31-ehci-r3` | With the corrected host, EHCI started and enumerated the QEMU USB mouse. |
| NT 4.0 | `rel1r-4.6r-nt40-ehci-r2` | EHCI controller started and enumerated the QEMU USB mouse with the root hub bound by the INF. |
| NT 4.0 | `rel1r-4.6r-nt40-bootdisk` | With `BootDiskWaitMs=25000` and the USB boot disk absent, the cold boot logged `host: USB boot disk timeout (25023 ms)`. |
| NT 4.0 | `rel1r-4.6r-nt40-class` | `WKCLASS` read class `WinWdmProbe` and GUID `{2A41F1CF-1210-40AD-9B58-574B434C4153}`, matching its INF. |
| NT 4.0 | `rel1r-4.6r-nt40-usbd-table` | With USBD.SYS absent, the host supplied both imports. `USBD_CalculateUsbBandwidth` returned 196 and `USBD_Debug_LogEntry` returned to the probe. |
| NT 3.1, 3.50, 3.51 and 4.0 | `rel1r-4.6r-nt31-usbd-order-r3`, `rel1r-4.6r-nt35-usbd-order-r2`, `rel1r-4.6r-nt351-usbd-order-r2`, `rel1r-4.6r-nt40-usbd-order-r2` | USBSTOR resolved USBD imports from the supplied file when present and from the host table when absent. |
| NT 3.50, 3.51 and 4.0 | `rel1r-4.6r-nt35-missing-dep`, `rel1r-4.6r-nt351-missing-dep`, `rel1r-4.6r-nt40-missing-dep` | The host diagnosed the missing WKABSENT.SYS dependency and the unresolved import. |

`SharedUserData->NtMajorVersion` matched the guest on NT 4.0
(`rel1r-4.6r-nt40-shared`). The probe read 0.0 where the version
fields are absent on NT 3.1, 3.50 and 3.51
(`rel1r-4.6r-nt31-shared-r3`, `rel1r-4.6r-nt35-shared`,
`rel1r-4.6r-nt35-shared-r3` and `rel1r-4.6r-nt351-shared`).
The NT 3.1 and NT 3.50 reruns also verified that `PsGetVersion`
returned 3.10 and 3.50, respectively.
[Question 20](../roadmap.md#open-questions) records option (a) as
taken under delegation. It calls for asking rdc-usb-windows to
use `PsGetVersion` or `RtlGetVersion` for the NT 6.2 check where
the fields are absent. These runs exercised WKSHARE's version
query. The rdc-usb-windows caller change remains unverified.

NT 3.1 hit `STOP 0x0D` (MUTEX_LEVEL_NUMBER_VIOLATION) in
`rel1r-1.6r-nt31-ndis`, `rel1r-1.6r-nt31-override`,
`rel1r-4.6r-nt31-shared`, `rel1r-4.6r-nt31-missing-dep`,
`rel1r-4.6r-nt31-ehci-r2` and `rel1r-4.6r-nt31-usbd-order-r2`.
The WDMHOST fix is merged in `1410cf5`, which replaces the affected
USB bridge mutexes with synchronization events. These jobs predate
the fixed host image. The shared-page rerun is recorded above.
The NT 3.1 override and NDIS reruns passed, as recorded under
[1.6-R](#16-r---hostctl-level-caps).

The NT 3.1 missing-dependency check with the corrected host, the
bridge upper filter and the xHCI HID and live input checks remain owed.

The hosted xHCI keyboard reruns `rel1r-4.6r-nt31-xhci-hid-r2`,
`rel1r-4.6r-nt35-xhci-hid-r2` and `rel1r-4.6r-nt40-xhci-hid-r2`
passed enumeration, live input through the NT class driver and
removal (queue log line 11 on NT 3.1 and line 10 on the other two).

## 4.7-R - NT USB4 tunnel

| Guests | Jobs | Reading |
|---|---|---|
| NT 3.1 and 4.0 | `rel1r-4.7r-nt31-xhci-tunnel`, `rel1r-4.7r-nt40-xhci-tunnel` | Attach reached tunnel-up, then bridge numbering refused with outcome 7 before publication. See `runs/rel1r-4.7r-nt31-xhci-tunnel/guest/debugcon.log` lines 957-962 and `runs/rel1r-4.7r-nt40-xhci-tunnel/guest/debugcon.log` lines 964-969. |
| NT 3.1 and 4.0 | `rel1r-4.7r-nt31-xhci-tunnel-r5`, `rel1r-4.7r-nt40-xhci-tunnel-r5` | Queue log lines 3-16 record completion of the PCI walk. Trace setup failed on a duplicate command argument before cable attach. |
| NT 3.50 and 3.51 | `rel1r-4.7r-nt35-xhci-tunnel-r4`, `rel1r-4.7r-nt351-xhci-tunnel-r4` | Queue log lines 12-20 record `STOP 0x7B` with second parameter `C0000034` before the driver-host query. |

Tunnel publication, start, device operation and withdrawal, and a
hosted configuration read on the newly numbered bus remain owed on
all four guests. The all-guest check that the walk ends before any
discovered stack starts remains open.

## Question 502 - WDM 1.20 guest facts

Each job pattern below covers Windows 98 First Edition (`98fe`),
Second Edition (`98se`) and Me (`me`).

| Jobs | Evidence in each job's queue log |
|---|---|
| `rel1r-q502-{98fe,98se,me}-device-queue`, `rel1r-q502-{98fe,98se,me}-irp-reuse` | Lines 19-34 and 19-33 respectively. The native device-queue and IRP reuse checks passed. |
| `rel1r-q502-{98fe,98se,me}-event-state-r6` | Lines 18-22 and 47-56. With the public supplement binding, two synchronization-event reads returned 1. The native wait succeeded and the next read returned 0. This supersedes the `-r4` result in which the first read consumed the signal. |
| `rel1r-q502-{98fe,98se,me}-{notification,synchronization}-event-r5` | Lines 19-28. Native `ZwCreateEvent` returned `C000003A` on the probe's named directory. |
| `rel1r-q502-{98fe,98se,me}-{notification,synchronization}-event-r6` | Lines 16-25. The first public create with a root-level name produced no object, handle or status marker. The failing internal call is unknown. Creation, named reopen and waits remain unread. |
| `rel1r-q502-{98fe,98se,me}-registry-handle-r4` | Lines 38-61. With independent fixture handles, `ZwDeleteValueKey` deleted the value and returned success, but its caller handle was closed (`ZwClose` returned `C0000008`). The control value stayed readable. Caller-handle preservation remains open. |

## 6.10-R - Windows 98 First Edition native NDIS registration

`rel1r-6.10r-fe-ndis50` (queue log lines 6-24) loaded the
probe through native NTKERN. Native `NdisMRegisterMiniport` accepted
the major-5, 60-byte NDIS 5.0 characteristics with status `00000000`.
This completes the First Edition registration row. The NDIS 5.1
traffic and shutdown rows on OSR2 and NT 4.0, the Second Edition
export/import gate and Second Edition and Me traffic, and the Windows
2000 RTM loader, power and surprise-removal checks remain owed.

## 7.4-R - NT 3.50 OEM option

In `rel1r-7.4r-nt35-ide-r2`, NT 3.50 Network Setup displayed
the WINWDM OEM option. Adapter selection and addition, translator
start, services, bindings, traffic and adapter removal remain owed.

On NT 4.0, `rel1r-7.4r-nt40-desktop-copy` ran the staged
desktop installer from floppy with `/S /WDM=1.05`. The listing
showed the installed kit and driver. After silent removal, only
the uninstaller itself remained in the kit folder, and WINWDM.SYS
was gone from the system drivers folder.

The original NT 3.1 and 3.50 wizard jobs
(`rel1r-7.4r-nt31-nt3-wizard`, `rel1r-7.4r-nt35-nt3-wizard`)
used an unsupported wait switch and produced no verdict. The
NT 3.1 attempt `rel1r-7.4r-nt31-nt3-wizard-r2` also produced no
verdict because the replacement launch command exceeded its
floppy allocation.

On NT 3.1 (`rel1r-7.4r-nt31-nt3-wizard-r3`), NT 3.50
(`rel1r-7.4r-nt35-nt3-wizard-r2`) and NT 3.51
(`rel1r-7.4r-nt351-nt3-wizard`), the wizard defaulted to NDIS off,
installed and cleaned up the expected files with NDIS off and on,
and rolled back on a forced NDIS copy failure. The NT 3.51 run
used the `probes-full` NT3 build. Adapter addition and removal
remain owed.

The Windows 95 desktop option jobs
`rel1r-7.4r-rtm-desktop-options` and
`rel1r-7.4r-osr2-desktop-options` verified the WDM and NDIS files
and cleanup with NDIS off and on. Their forced-copy-failure check
failed. Those jobs' logs do not establish the cause or what the
installer kept or rolled back. On NT 4.0
(`rel1r-7.4r-nt40-desktop-options`), the staged NSIS 3.11
installer returned without placing WINWDM.SYS.

`rel1r-7.4r-rtm-desktop-options-r2` and
`rel1r-7.4r-osr2-desktop-options-r2` failed the forced-copy check
because the harness expected the WDM files to remain. The run
diagnosis recorded a full rollback on both editions. The retail
`DIR.TXT` shows only the pre-created `NDIS\WKNDIS.TMP` directory
and its parent directories. The corrected harness checks for a full
rollback and skips uninstall in the copy-failure phase.

`rel1r-7.4r-nt40-desktop-options-r2` installed the NDIS-off layout.
The setup exit code was 0, and `DIR.TXT` lists WINWDM.SYS, INFO.EXE,
NTSVC.EXE and the HOST directory. The cleanup check failed because
the uninstall command returned before removal completed. The harness
now passes `_?=` with the kit directory so it can wait for removal.

The reruns `rel1r-7.4r-rtm-desktop-options-r3`,
`rel1r-7.4r-osr2-desktop-options-r3` and
`rel1r-7.4r-nt40-desktop-options-r3` passed silent NDIS off and on,
file cleanup and forced-copy rollback. The `-r4` runs repeated the
pass on both Windows 95 editions. The interactive components and
default checks and the adapter steps remain owed.

The Windows 2000 RTM QEMU run `rel1r-7.4r-w2k-ndis51-adopt` passed
the stub presence checks. Line 1 of `adopt/guest/floppy/ADOPT.TXT`
names WKWLTEST. The service export `ADOPT.REG` shows the stub in
ImagePath and the saved original path. The rig returned FAIL after
launching `UNINST.EXE /S` at line 12 of `adopt/RUN.CMD`. The NSIS
launcher returns after starting a temporary copy, so the immediate
stub checks at lines 13 and 14 raced the removal. The run left no
`RELEASE.TXT` or `AFTER.REG` to establish the outcome of removal.

The single Windows 2000 RTM QEMU rerun
`rel1r-7.4r-w2k-ndis51-adopt-r2` passed on an emulated Pentium.
The NDIS-enabled installer used stock NSIS 3.13 x86-Unicode. The
project's release build uses ANSI NSIS 3.11 with the i386 patch.
The packed files were read back and checked by size and SHA-256,
including both loader stubs.

In the rerun's `adopt/RUN.CMD`, Setup used `/S /NDIS51=WKWLTEST`
and uninstall used `/S _?=%windir%\WINWDM` to wait for removal.
Under `adopt/guest/floppy/`, `SETERR.TXT` and `UNINERR.TXT` both
report 0. The batch found `WKN51.SYS` and `WKN51U.SYS` after Setup
and confirmed both were gone after uninstall. `ADOPT.TXT` names
WKWLTEST and `ADOPT.REG` shows its ImagePath pointed to `WKN51.SYS`
with the original `WKWLTEST.SYS` path saved. `RELEASE.TXT` reports
that no adopted miniport remains. The service export `AFTER.REG`
matches `BEFORE.REG` except for the empty Parameters key left when
HOSTCTL removes its adoption values. `IMAGE.TXT` reports that the
installed `WKWLTEST.SYS` matches the seeded binary byte for byte.
`DONE.TXT` and the run log both report PASS.
