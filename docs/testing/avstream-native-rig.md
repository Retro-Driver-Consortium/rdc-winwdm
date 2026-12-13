# Native USB AVStream guest rig

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The rig prepares task 5.5-R readings for the native supplement in
[record 0050, sections 4 and 7](../design/0050-avstream.md). It uses
the original Windows XP SP3 camera image identified by the
[AVStream inventory](avstream-inventory.md), and the NT legs'
deterministic UVC model set to UVC 1.0 at full speed. QEMU presents it
on port 1 of an emulated PIIX3 UHCI controller through usbredir. Each
guest uses its own USB host controller and hub drivers. The rig
uses private qcow2 overlays over read-only bases.

Windows 2000 RTM passed every rig check in the single QEMU reading
`avs-9x-w2k-12`, including the capture lifecycle and interface withdrawal.
Windows 98 Second Edition and Me each captured eight changing frames
in their fourteenth QEMU readings. Guest-side camera interface withdrawal
on detach remains open on both, and Me's issuing-thread cancellation
remains open.

The guest rig generates a camera INF for the single emulated device ID
and stages the unchanged tester-supplied image on a private disk. The
base images, DOS boot floppies, camera image, and simulator remain local
inputs.

| Guest | Job | Configuration to read |
|---|---|---|
| Windows 2000 RTM | `avs-9x-w2k-5` | Stage the demand-start AVSUVC service with the adopted settings for `WKW120A.SYS` and the original image. The stub tries native KS and retries with the project's complete private KS group when a required native name is absent. The inventory identifies five missing names. |
| Windows 98 Second Edition | `avs-9x-98se-5` | Import the test devnode and supplement settings before the graphical boot. The test node uses `*NTKERN`, `WKW1209.SYS`, and `Parameters\WkW120Image`. The loader is staged under `SYSTEM` and `SYSTEM32\DRIVERS` and the original image under `SYSTEM`. The expected binding is the complete private KS group through VXDLDR. |
| Windows Millennium Edition | `avs-9x-me-5` | Import the test devnode and supplement settings before the graphical boot. The devnode selects the original XP image through `*NTKERN`. The expected binding is native KS and the supplement for kernel gaps. |
| Windows 98 First Edition | Prepared for offline preflight | Uses the same test INF and private-group qualification procedure as Second Edition. |

The first three QEMU runs all reported `FAIL setup and camera INF`
after about 240 seconds. Their floppies had neither `PREP.RUN` nor
`PREP.OK`. The Windows 2000 screen still showed `Log On to Windows`.
The Second Edition log ended its hardware prompts with
`9x box: ret (setup-w007-box.png)` while Windows installed the USB
Root Hub. The Me log recorded `9x box: ret (setup-w001-box.png)`
while Windows installed the Intel UHCI controller. Both 98-family
screens then showed Explorer, but the old taskbar check sampled the
black Start button border and coloured Quick Launch icons.

The retry jobs (`avs-9x-w2k-2`, `avs-9x-98se-2`, `avs-9x-me-2`)
answer the RTM base's Administrator logon and use the taskbar's
bevel to recognise the desktop before opening Run with Windows+R.
The rig records batch launch attempts, the last setup stage written
by the guest, and the screen at a marker timeout. These changes were
checked against the saved screens. The first runs stopped before
camera attachment.

The second runs ended at three different stages:

| Job | QEMU observation |
|---|---|
| `avs-9x-w2k-2` | The saved screen showed the taskbar and desktop. The log recorded `PREP.RUN: installing supplement` and `PREP.OK: FAIL` after the four-file CD copy. The overlay's NTFS journal contains the base kit file names, including `HOSTCTL.EXE`, and has no `WKW120A` entry. The batch used `C:\AVSKIT` for HOSTCTL, while the installer sets its path to `%windir%\WINWDM`. The marker does not identify which check failed. |
| `avs-9x-98se-2` | After the USB Root Hub progress box, the rig requested PREP and then sent Enter repeatedly to the generic Add New Hardware Wizard. The saved screens show `Please wait while Windows searches for Plug and Play devices...` with Cancel focused, followed by the earlier search page or a device list containing Plug and Play BIOS and Standard PCI Graphics Adapter (VGA). The log ends with `PREP.RUN: absent`. |
| `avs-9x-me-2` | Setup passed and the camera enumerated on UHCI. The saved copy prompt says `The file 'USBVIDEO.SYS' was not found.` and continued to show `C:\WINDOWS\OPTIONS\INSTALL` while the watcher reported typing other directories. SetupAPI selected `oemavs.inf` and SETUPLOG.TXT lists the camera under `[Not configured]`. The capture client reported `no more matching native camera capture interfaces`. |

The third runs used the installer-selected HOSTCTL path, explicit
setup and service stages in PREP.RUN, and a screen on a failed marker.
The QA installer makes the supplement section required and writes its
Windows 2000 placement decisions to SETUP.TXT. The Windows 98 family
batch verifies the destination is free and stages the loader image in
`SYSTEM32\DRIVERS` before publishing the INF. The test INF still selects
the loader and installs the capture interface. The private leg also
stages the original camera image under SYSTEM for its stub.

All three third runs exited 1 before obtaining a capture interface:

| Job | Saved QEMU screen and log |
|---|---|
| `avs-9x-w2k-3` | The timeout screen shows the classic `Run` dialog with `cmd.exe` selected. The rig repeatedly logged `Run dialog focus not confirmed for PREP.BAT` and ended with `PREP.RUN: absent`. Its focus check rejected the actual dialog. |
| `avs-9x-98se-3` | `PREP.OK: PASS` was followed by a `New Hardware Found` window naming `AVStream test camera`. `READ.OK: FAIL` and `no more matching native camera capture interfaces` followed. The supplement reported `WKW120: USBD configuration alias registered`. The probe entry and binding messages were absent. The disk had the INF and class loader settings. The stub was present in `SYSTEM32\DRIVERS` and the supplement directory. The reading stopped before a witnessed stub entry. |
| `avs-9x-me-3` | `PREP.OK: PASS` was followed by `Error: 0E : 0028 : 00017010`, then `Cmdninst has caused an error in USER.EXE.` SetupAPI logged `Interfaces installed.` and SETUPLOG.TXT left the USB instance under `[Not configured]`. The rig ended with `READ.RUN: absent`. The screens establish the failure during camera setup. They do not locate its cause inside the driver or the operating system. |

The fourth runs stopped before camera attachment:

| Job | Saved QEMU observation |
|---|---|
| `avs-9x-w2k-4` | `native camera INF stage error 0` confirms INF publication. `PREP.RUN: exporting adopted camera service` was followed by `PREP.OK: FAIL`. The batch required `AVSUVC.REG` from Regedit and the floppy had no such file. A subsequent boot with a direct query reported `FAIL open AVSUVC service key error 2`. The offline SYSTEM hive had the key in ControlSet001, and the hive from the booted overlay's ControlSet001 lacked it. |
| `avs-9x-me-4` | The Windows 98 boot floppy reached `AVS DOS registry import`, then the screen said `Incorrect MS-DOS version` when it ran Me's Regedit. The run ended at `DOS.OK: FAIL`. |
| `avs-9x-98se-4` | `DOS.OK: PASS` was followed by `FAIL waiting for PREP.OK: timed out after 240s`. The screen showed `Add New Hardware Wizard` for the `Intel 82371SB PCI to USB Universal Host Controller` with `Next >` focused. The new rig was waiting for RunOnce while native controller setup was waiting for input. |

The fifth runs all reached `PREP.OK: PASS` and enumerated the camera on
the native USB controller. None demonstrated an active capture interface.

| Job | Saved QEMU observation |
|---|---|
| `avs-9x-w2k-5` | `guest exited (0)` while waiting for `READ.OK`. The SYSTEM hive preserves `ImagePath=System32\DRIVERS\WKW120A.SYS` for `AVSUVC`, the camera devnode and a `#GLOBAL` registration under `KSCATEGORY_CAPTURE`. It has no camera interface under `KSCATEGORY_VIDEO`. The saved SetupAPI log contains no camera entry. `AutoReboot` was enabled. No trace records entry into the stub or which KS provider was selected. |
| `avs-9x-98se-5` | `FAIL timed out waiting for native camera interface to be present`. DOS exported `NTMPDriver=WKW1209.SYS`. The boot log and setup log match the seed, and the capture debug port is empty. The staged target exists in `SYSTEM`, while the stub requests `\SystemRoot\System32\Drivers\USBVIDEO.SYS`. No trace establishes entry into the stub or the private KS provider. |
| `avs-9x-me-5` | SetupAPI selected `Camera` in `oemavs.inf` and reported `Interfaces installed.` The root setup log still records the camera under `[Not configured]`. The timeout screen shows `Error: 0D : 0028 : 00000003`. The USB model records configuration 1 and streaming alternate 0. Neither the error screen nor those transactions identify a native KS callback or establish that the driver completed its entry. |

The unattended preparation follows the offline FAT staging in the
[XP driver readings](wdm-120-xp-drivers.md) and the DOS registry import
in the stream installer rig. A private raw seed holds the binaries,
INF, and startup batch. The rig verifies their bytes and creates a
qcow2 overlay for the guest. Windows 2000 also gets automatic logon,
RunOnce and the supplement options in its offline SOFTWARE hive. Its
batch publishes the INF and applies its demand-start service section
through SetupAPI after Windows starts. AVSTEST checks the active
service's image path, type, start mode, error control and target image,
then writes the values to `SERVICE.TXT` before attachment.

Windows 98 and Me boot a DOS setup floppy first. AUTOEXEC
imports the supplement and camera class/devnode keys and RunOnce into
the offline hives, then exports the keys for verification. Me uses the
1.44 MB El Torito floppy image at sector 21 of the tester's Windows Me
OEM 4.90.3000 ISO (`winme-4.90.3000-oem.iso`, SHA-256
`aa7b36e0249e3fe4f100a976a98d2e06f94635cbd6b247610001a4f37ccb67c4`).
The DOS image has SHA-256
`1320abddf0c76a664301afb6030becaa1ba8ada0f9354623d40654f5f65f88a4`.
Its private boot floppy sets the Windows path in MSDOS.SYS so Regedit
finds `CLASSES.DAT` on the guest disk. The DOS batch records progress
on the evidence floppy. On Me, writing to COM1 produced `Invalid
device request writing device COM1`. With the default boot paths,
Regedit reported `Unable to open registry (1,016) - A:\CLASSES.DAT`.
The known `INST_0` camera receives its native loader settings before
enumeration.
On Me this is intended to avoid the interactive class installation path
that faulted in the third reading. The fifth reading still faulted
during device setup.

The sixth runs put the camera image in both `SYSTEM` and
`SYSTEM32\DRIVERS` on the 98 family. Their private seed starts the
supplement with a `device=` line in the existing `[386Enh]` section of
`SYSTEM.INI`. The Windows 2000 seed disables automatic restart after a
stop so the rig can retain the screen. The `WK_AVS_QEMU_TRACE=1` build of
the supplement and its stubs logs image read, KS provider selection,
target entry status, private `KsInitializeDriver`, `AddDevice`,
`StartDevice`, and interface registration and enabling through the
emulator's debug port. Me continues to use its own AVStream provider.

The sixth readings stopped at these points:

| Guest | Last step observed |
|---|---|
| Windows 2000 RTM | The stub entered and recorded `WKW120: AVStream stub DriverEntry`. The stop screen identifies `0xBF4ED2E2` in `WKW120A.SYS` (base `BF4EC000`) and a read from address zero. At RVA `0x12e2` the stub dereferences the value it just read from `InitSafeBootMode`. There is no target image or KS bind trace. |
| Windows 98 Second Edition | The supplement recorded `WKW120: Device_Init`. CONFIGMG reported `CONFIGMG devnode USB\VID_046D&PID_094C\INST_0 result 0 status 088006a4 problem 2` (`CM_PROB_DEVLOADER_FAILED` in the Windows 98 DDK's `CFG.H`). Camera stub entry is unobserved. |
| Windows Millennium Edition | The supplement recorded `WKW120: Device_Init`. SetupAPI recorded `Installing section Camera.Interfaces from c:\windows\inf\oemavs.inf.` and `Interfaces installed.` The simulator recorded USB configuration 1 and streaming alternate 0. The saved screen shows `Error: 0D : 0028 : 00000003` and SETUPLOG.TXT records the camera under `[Not configured]`. Native image load, driver callbacks and interface enabling are unobserved. |

The seventh Windows 2000 reading uses the exported Safe Mode word
directly through the IAT. In the RTM guest's `ntoskrnl.exe`
(SHA-256 `a89254608f243574e99210afc103d0e3f272d91a1277f8e4599e47343a042769`),
the PE export for `InitSafeBootMode` names RVA `0x69424`. The
kernel writes the DWORD 1, 2 or 3 to that address when selecting the
Safe Mode setting. The host test uses the same scalar data contract.

The private 98-family bridge now treats `PELDR_ERR_IMAGE_UNDEFINEDDLL`
as absence when probing its own module, in addition to
`PELDR_ERR_IMAGE_UNDEFINEDIMPORT`. The first status can occur when
the module itself has no table yet, as distinguished by the Windows 98
DDK's `VXDLDR.H`. The trace build logs detector status before and after
registration. The seventh Me job also starts the test devnode through
the traced probe. It checks the runtime bind against the native KS
group and requires successful target `DriverEntry`. The cause of the
sixth run's Me fault is still open.

The seventh QEMU runs each reached the loader stub, read the target
image and bound its complete KS group.

| Guest | Last step observed |
|---|---|
| Windows 2000 RTM | `WKW120: private AVStream group bound`, `AVStream: KsInitializeDriver`, then `WKW120: AVStream target DriverEntry NTSTATUS=0xc000000d`. The timeout screen shows `STOP: 0x00000050` and `PAGE_FAULT_IN_NONPAGED_AREA`. AddDevice and START are unobserved. |
| Windows 98 Second Edition | `WKW120: private AVStream group bound`, `AVStream: KsInitializeDriver`, then `WKW120: AVStream target DriverEntry NTSTATUS=0xc000000d`. The device reports `result 0 status 088006a4 problem 2`. SetupAPI sees a registered capture interface with `flags 00000000` and no video interface. AddDevice, START and driver-side interface enabling are unobserved. |
| Windows Millennium Edition | `WKW120: native KS group bound` and `WKW120: AVStream target DriverEntry NTSTATUS=0x00000000`. SetupAPI records `Interfaces installed.`, SETUPLOG.TXT still lists the camera under `[Not configured]`, and the simulator records configuration 1 and streaming alternate 0. The timeout screen shows `Error: 0D : 0028 : 00000003`. The trace cannot distinguish native AddDevice, START or driver-side interface enabling. |

The private initializer accepted only descriptor version `0x100` in
these readings. XP DDK 5.1.2600.1106 `inc/crt/ks.h` documents zero for
earlier descriptors. The publisher's [KSDEVICE_DESCRIPTOR contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ks/ns-ks-_ksdevice_descriptor)
also permits an early provider to treat `0x110` flags as zero. The
eighth build accepts both documented versions through the common
descriptor fields, keeps filter-array validation, and traces the
version and the failing validation or allocation branch. The seventh
trace did not record which branch returned the error.

For the native Me binding the eighth trace build observes the adopted
driver's WDM AddDevice callback and START dispatch. The wrappers use the
Windows 2000 DDK `ntddk.h` driver dispatch types and current IRP stack
location, call the native dispatch routines with the original arguments,
and return their status. A START dispatch returning
pending is only a dispatch witness. The capture-interface scan still
requires an active interface. The rig saves the live guest's registers
before removal if the interface or capture step fails.

The eighth QEMU runs completed DriverEntry and AddDevice on all three
guests. An enabled capture interface was unobserved on all three.

| Guest | Last startup step observed |
|---|---|
| Windows 2000 RTM | Private START returned `AVStream: StartDevice completed NTSTATUS=0xc00000bb`. The timeout screen showed `STOP: 0x0000001E` and `KMODE_EXCEPTION_NOT_HANDLED`. |
| Windows 98 Second Edition | Private START returned `AVStream: StartDevice completed NTSTATUS=0xc00000bb`. CONFIGMG reported `result 0 status 19806ea6 problem 10`. SetupAPI listed a capture interface with `flags 00000000` and no matching video interface. |
| Windows Millennium Edition | After `WKW120: native AddDevice NTSTATUS=0x00000000`, the trace ended at `WKW120: native START dispatch entered`. SetupAPI logged `Interfaces installed.` and the camera was listed under `[Not configured]`. The simulator saw configuration 1 and streaming alternate 0. The screen showed `Error: 0D : 0028 : 00000003`. |

The USB bus query is a startup prerequisite (see
[step 4](avstream-step-4.md#camera-requirements)). It requests
USBDI version 1, with a 36-byte x86 buffer. In the Me media's
`USBD.SYS` identified in [step 6](avstream-step-6.md#media-and-provider-selection),
the USB bus GUID comparison at RVA 0x78b selects the path at RVA
0x710. That path returns success with version 0, size 32, and writes
through offset 0x1c, leaving the version 1 speed callback unset. The
eighth run did not record the USB bus query status on any guest.

The ninth rig build adapts this query for its emulated full-speed UHCI
camera. It asks the installed stack first and records the returned
status, size and version. A valid version 1 answer passes through. A
version 0 answer keeps the system's context and callbacks and adds the
full-speed answer for the fixture. A stack that declines the query
receives a fixture interface with the known USB link speed and
reference-counted device context. A successful query transfers one
reference, and an explicit InterfaceReference requires its own matching
InterfaceDereference. The host fixture checks both balances. The adopted
camera's reference calls and their relationship to the detach faults
remain unverified.
[IRP_MN_QUERY_INTERFACE](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/irp-mn-query-interface)

Bus time, bandwidth and direct
isochronous OUT are unavailable on this fallback. All URBs continue
through the installed USB stack. The adapter is enabled only in the
rig build and the capture checks still require the active interface and
stream. The private provider also records the lower START and the
minidriver callback status separately.

The ninth QEMU readings stopped at these points:

| Guest | Last startup step observed |
|---|---|
| Windows 2000 RTM | The private provider logged `AVStream: AddDevice completed`, `AVStream: StartDevice`, and `AVStream: lower START NTSTATUS=0x00000000`. The last line was `WKW120: UHCI fixture supplied USBDI V1`. The minidriver START return and interface registration and enabling are unobserved. The stop was `STOP: 0x0000001E (0xC0000005,0x81650895,0x00000000,0x00000000)`. |
| Windows 98 Second Edition | The supplement reached `WKW120: AVStream bridge recheck status=0x00000000`. The rig saw `PREP.RUN: waiting for camera attachment`, then six zero bytes in `PREP.OK` and `FAIL setup and camera INF`. The last setup screen showed Finish for the Intel UHCI controller. The rig exited before attaching the camera, so no camera stub entry or image load was observed. |
| Windows Millennium Edition | After `WKW120: native AddDevice NTSTATUS=0x00000000` came `WKW120: native START dispatch entered` and finally `WKW120: UHCI fixture extended native USBDI V0`. SetupAPI logged `Interfaces installed.` and SETUPLOG.TXT lists the camera under `[Not configured]`. The USB model reached configuration 1, alternate 0 and completion of the brightness-control requests. The timeout screen still showed `Windows is installing the software for your new hardware.` No START return or driver-side interface registration or enabling was observed. |

The 2000 stop dump has a return address of `0x8051352c` immediately
after a call through ECX at `0x8051352a` in the RTM kernel identified
above. The kernel path passes four arguments to the WMI registration
callback. The XP DDK 5.1.2600.1106 `bin/wppconfig/rev1/km-init.tpl`
and `km-header.tpl` define a six-argument callback registered through
`IoWMIRegistrationControl` with flag `0x80000000`. The exception was a
read at zero inside the callback. The two tracing entry points already
use the supplement's failure answers where the system lacks them.

The tenth rig build also refuses callback-mode WMI registration from
the adopted camera and logs its action. Other WMI actions use the
resolved system routine. This is a camera-only fixture control for
the incompatible tracing callback on 2000 and the same registration
path on Me, where the ninth run did not establish the cause of the
START stall. It leaves the system's WMI service running and adds no
system exports. The rig waits for a complete floppy marker before
advancing, including when FAT publishes the file before its contents.

The tenth QEMU readings reached these points:

| Guest | Last startup step and first capture failure |
|---|---|
| Windows 2000 RTM | `AVStream: IoRegisterDeviceInterface NTSTATUS=0x00000000` and `AVStream: IoSetDeviceInterfaceState NTSTATUS=0x00000000` for capture and video, followed by `AVStream: StartDevice completed NTSTATUS=0x00000000`. SetupAPI records `Device install finished successfully` and the capture and video interfaces have `flags 00000001`. The simulator committed the format and emitted frames. The floppy's data sectors contain `allocator framing items 1 extent 38400 queue 2` and `FAIL submit read error 1784`, although the directory entry for CAPTURE.TXT did not preserve the output. |
| Windows 98 Second Edition | `AVStream: IoRegisterDeviceInterface NTSTATUS=0x00000000` and `AVStream: IoSetDeviceInterfaceState NTSTATUS=0x00000000` for capture and video, followed by `AVStream: StartDevice completed NTSTATUS=0x00000000`. CONFIGMG reports `result 0 status 19886ace problem 0`. CAPTURE.TXT reports `FAIL pin property 1 on pin 0 error 50 bytes 0`. The simulator never left streaming alternate 0. |
| Windows Millennium Edition | `WKW120: native AddDevice NTSTATUS=0x00000000`, `WKW120: native START dispatch entered`, and finally `WKW120: UHCI fixture extended native USBDI V0`. SetupAPI records `Interfaces installed.` and SETUPLOG.TXT still lists the camera under `[Not configured]`. The simulator records configuration 1, alternate 0 and the brightness-control requests. No native START return or driver-side interface registration or enable was observed. |

The eleventh rig gives the native UVC client the x86
`KSSTREAM_HEADER` followed by `KS_FRAME_INFO`, as STRMTEST does using
Windows 2000 DDK `inc/ksmedia.h`. It checks the returned byte count
against the size submitted. The private provider traces the minimum
header size if a request is too short. The client flushes its disk log
before streaming and before tearing down a failed capture and attempts
the normal STOP transitions after a read failure from RUN. Error 1784
alone does not identify the exact failing buffer check.

The private 98-family provider's pin property requests have no native
`MmMapLockedPagesSpecifyCache` address and return `STATUS_NOT_SUPPORTED`
when capturing their user buffers. The `WK_AVS_QEMU_MAP98=1` qualification
build supplies the existing 98-family mapper from record 0041, section
4.7 to the private provider's guarded capture path. The host fixture
checks which mapper is selected and exercises the mapping flag and
failure cleanup. A guest reading that forces the native mapping to
fail is still owed.

For the Me START stall, the `WK_AVS_QEMU_KS_START=1` build brackets
`KsAcquireDevice`, `KsReleaseDevice` and `KsCreateFilterFactory` at the
adopted driver's imports and calls the same resolved native routines.
The XP DDK `inc/crt/ks.h` declares these calls. The Me KS image in
[step 6](avstream-step-6.md#media-and-provider-selection) holds its device
mutex across the minidriver START callback (RVA `0xf336`). Its lock
entry at RVA `0xfd10` calls `ExAcquireFastMutexUnsafe`. The tenth trace
cannot establish whether the minidriver attempted that acquisition or
reached factory creation, so the retry records both boundaries. Me's
batch also waits 20 seconds before its first SetupAPI scan, which
can block while installation is in progress.

The eleventh QEMU readings reached these points:

| Guest | Last startup step and first failure |
|---|---|
| Windows 2000 RTM | `AVStream: IoRegisterDeviceInterface NTSTATUS=0x00000000` and `AVStream: IoSetDeviceInterfaceState NTSTATUS=0x00000000` for capture and video, then `AVStream: StartDevice completed NTSTATUS=0x00000000`. CAPTURE.TXT says `payload changed between 7 consecutive frame pairs` and `AVSTEST: PASS 8 of 8 frames`. The simulator committed 160 x 120 YUY2 at 38400 bytes per frame and streamed on alternate 5. Lifecycle and interface removal passed. The rig's frame verdict rejected CRLF before matching the format and frame lines. |
| Windows 98 Second Edition | `AVStream: IoRegisterDeviceInterface NTSTATUS=0x00000000` and `AVStream: IoSetDeviceInterfaceState NTSTATUS=0x00000000` for capture and video, then `AVStream: StartDevice completed NTSTATUS=0x00000000`. The capture interface has `flags 00000001`. The client enumerated pin 0 and selected YUY2, then logged `FAIL open native pin 0 error 1784`. The simulator stayed on alternate 0. |
| Windows Millennium Edition | `WKW120: native AddDevice NTSTATUS=0x00000000`, `WKW120: native START dispatch entered`, and finally `WKW120: native KsAcquireDevice entered`. SetupAPI logged `Interfaces installed.` and the camera remained under `[Not configured]`. No return from the acquisition or START, factory creation, or active capture interface was observed. |

The twelfth rig normalizes the log's line breaks before checking the
Windows 2000 frame witness. The regression uses CRLF as saved by the
guest and still requires the matching UVC commit.

On 98 Second Edition, the base's KSUSER.DLL (SHA-256
`57b1ed8de59ede57218fbb21651cadc6e4ab67a340700d71b99b5afbb46cf231`)
passes a 32-bit pointer after the pin class and separator in the
counted filename (`KsCreatePin` at RVA `0x1287`, helper at `0x1180`).
The base's KS.SYS confirms that shape in the helper at RVA `0xb2e3`
called by `KsValidateConnectRequest`. The private provider formerly
expected the full connection and format inline. The qualification build
captures the separate request through the guarded 98-family mapper,
bounds its size, and validates the copied record through the same pin
checks. The host checks exercise a short format, a mapping failure, and
a valid connect. This path uses the `WK_AVS_QEMU_MAP98=1` build from above.

For Me, the twelfth qualification build substitutes a copied descriptor
and dispatch table for the adopted driver's native `KsInitializeDriver`
call. Only the Start callback is wrapped. An Acquire/Release pair on
that callback's KS device and calling thread borrows the mutex native
KS already holds. Other calls use the resolved native routines. This
uses the XP DDK `inc/crt/ks.h` device declarations and the publisher's
[device mutex contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/stream/device-mutex-in-avstream).
The host checks exercise matching calls, calls for another device or
thread, and calls outside Start. Factory creation and interface
enablement are still guest checks.

## Twelfth QEMU readings

Windows 2000 RTM job `avs-9x-w2k-12` is a single QEMU emulator
reading of commit `5052bac6`. The guest used its native UHCI stack and
the complete private AVStream group. The simulated full-speed UVC 1.0
camera committed 160 x 120 YUY2 at 38400 bytes per frame, then streamed
on alternate 5. CAPTURE.TXT recorded
`payload changed between 7 consecutive frame pairs` and
`AVSTEST: PASS 8 of 8 frames`. The lifecycle and removal witnesses are
from CYCLE.TXT and REMOVE.TXT.

```text
PASS cancel on issuing thread exit
PASS STOP with another thread's read pending
PASS read after restart
PASS close from another thread
AVSTEST: PASS 8 of 8 frames
no more matching native camera capture interfaces
```

The queue log ended with exit 0.

```text
PASS w2k original camera hash, staged disk and registry inputs, and private overlay
PREP.OK: PASS
READ.OK: PASS
PASS setup and camera INF
PASS native camera capture interface
PASS UVC 1.0 full-speed isochronous stream
PASS eight complete changing frames in the committed format
PASS capture lifecycle
PASS camera interface gone after removal
PASS adopted service selected WKW120A.SYS
PASS camera entry completed
PASS private AVStream group bound
PASS private AVStream device started
```

The other two jobs are each a single QEMU emulator reading of the same
commit. The queue logs, CAPTURE.TXT, CYCLE.TXT, READ.RUN and the simulator
trace show where each check stopped.

| Guest and check | Last step reached |
|---|---|
| Windows 98 Second Edition, `avs-9x-98se-12`, stream and frames | `PASS native camera capture interface`. CAPTURE.TXT reached `selected pin 0 format 0`, then `FAIL open native pin 0 error 1784` and `AVSTEST: FAIL 0 of 8 frames`. The simulator stayed on alternate 0 and reported `"frames": 0`. The debug log has no pointer-capture status. |
| Windows 98 Second Edition, lifecycle and interface removal | The queue recorded `READ.RUN: reading frames`, `READ.OK: FAIL` and `QMP accepted camera removal`. The batch did not enter the lifecycle stage or the post-removal interface scan. |
| Windows Millennium Edition, `avs-9x-me-12`, lifecycle | CAPTURE.TXT reported `AVSTEST: PASS 8 of 8 frames`. In CYCLE.TXT, `payload changed between 7 consecutive frame pairs` preceded `FAIL expected cancellation, status 00000000 bytes 0` and `AVSTEST: FAIL 8 of 8 frames`. STOP with a pending read, restart and pending close were not reached in this lifecycle run. |
| Windows Millennium Edition, interface removal | The queue recorded `READ.RUN: reading lifecycle`, `READ.OK: FAIL` and `QMP accepted camera removal`. The post-removal interface scan was not reached. |

## Thirteenth rig

The 98 Second Edition batch selects the client's counted inline
NtCreateFile pin-open request, already used on 2000. The private provider
validates the same pin and format through its inline path. The client
reports the raw NTSTATUS if that request fails. This retry isolates
native capture from the KSUSER pointer-form pin open that failed in
round twelve. The cause of that pointer-form failure is unconfirmed.

On native Windows 9x the client now requests cancellation with
`CancelIo` on the issuing thread and waits for completion before the
thread exits. It still requires `STATUS_CANCELLED` and zero returned
bytes. Me's KERNEL32.DLL (SHA-256
`8fa6c29b7977af9f1b6c350de0fcd40be6da8e8a5ddefe6ea61dde76eb9888ff`)
exports `CancelIo` at RVA `0x2cec0`. The
[Win32 CancelIo contract](https://learn.microsoft.com/en-us/windows/win32/api/ioapiset/nf-ioapiset-cancelio)
places the cancellation request on the thread that issued the I/O.
The existing 2000 lifecycle witness still requires cancellation on
thread exit.

The batch records capture success or failure and independently checks
interface removal if a pre-detach SetupAPI scan still finds the camera.
The host issues the detach after the guest reports that it is ready.
The removal check requires the pre-detach match and a successful
post-detach scan with the interface absent.

The thirteenth jobs are each a single QEMU reading of commit
`c4a02a7b` on the native PIIX3 UHCI controller. Both obtained an active
capture interface and read eight changing 38400-byte YUY2 frames at
160 x 120. The simulator used UVC 1.0 full-speed isochronous transfers
on streaming alternate 5. Neither client reported valid frame
timestamps. The Second Edition run bound the private AVStream group.
Me bound its native KS group. Its trace ends with
`WKW120: native KS Start callback NTSTATUS=0x00000000` and
`WKW120: native START dispatch NTSTATUS=0x00000000`.

| Job | Last lifecycle steps in CYCLE.TXT and the batch |
|---|---|
| `avs-9x-98se-13` | `PASS CancelIo on issuing thread`, `PASS STOP with another thread's read pending`, `PASS read after restart`, `PASS close from another thread`, and `AVSTEST: PASS 8 of 8 frames`. The batch's next process found the active camera in ATTACHED.TXT, then it wrote `READ.OK: PASS`. |
| `avs-9x-me-13` | `payload changed between 7 consecutive frame pairs`, `FAIL expected cancellation, status 00000000 bytes 0`, and `AVSTEST: FAIL 8 of 8 frames`. The run stopped at the cancellation verdict, before the pending STOP, restart and pending close subtests. The client reached its final summary after cleanup without a close error, and the batch's next process found the active camera in ATTACHED.TXT before it wrote `READ.OK: FAIL`. |

Both queue logs then say `QMP accepted camera removal`,
`REMOVED.RUN: waiting for interface removal`, and
`FAIL waiting for DONE.TXT: timed out after 135s`. Neither evidence
floppy yielded REMOVE.TXT or DONE.TXT. The Second Edition timeout
screen says `A fatal exception 0E has occurred at 0028:C00312EE.`
Me's says `Error: 0E : 0028 : C0030BA2`. Both screens were waiting
for a key. The timeout measures how long the host waited while the
guests were faulted. The simulator logged `interrupt_receiving` with
`"start": false` before the detach, and its `disconnected` line
appeared at QEMU shutdown. The QMP reply establishes that QEMU
accepted the request. The saved monitor inventory was taken before
removal. The traces did not instrument the removal dispatch or
interface disable in this build, so these readings cannot establish
whether SURPRISE_REMOVAL, REMOVE_DEVICE, or interface disable ran.

## Fourteenth rig

The native Win9x cancellation check also reads the Win32
`GetOverlappedResult` result while the pin is open. The first test
reads it on the issuing thread after its completion event signals
and before the thread exits. A cancelled completion still requires
zero bytes and either `ERROR_OPERATION_ABORTED` or the existing
native `STATUS_CANCELLED` witness. A zero status with zero bytes
alone still fails. The closed-pin test retains its existing native
completion check.
[Win32 GetOverlappedResult contract](https://learn.microsoft.com/en-us/windows/win32/api/ioapiset/nf-ioapiset-getoverlappedresult)

On the 98 family the batch gives unplug processing 20 seconds before
it enters SetupAPI, so its first scan no longer starts at the same
marker that triggers detach. The host saves the USB bus inventory
before and after `device_del` and requires the camera to leave that
inventory. This establishes emulator-side removal. The guest-side
verdict still requires an active pre-detach match and a successful
post-detach scan that finds no active camera. The host allows 155
seconds for the added 20-second guest delay and saves registers if
DONE.TXT does not arrive. The client reports close success and the
start of the post-detach scan. The trace build records surprise and
final remove dispatch in both providers' paths and brackets the
private provider's interface disable call. On Me, the post-detach
SetupAPI scan supplies the interface witness.
A host smoke run with the same simulator and QEMU UHCI controller
observed the camera in the USB inventory before device_del and absent
after it.
[QEMU QMP device_del contract](https://www.qemu.org/docs/master/interop/qemu-qmp-ref.html#command-device-del)

## Fourteenth QEMU readings

Each job is a single emulator reading of `72816255` on native UHCI.
Both before snapshots contain `Port 1, Speed 12 Mb/s, Product USB
Redirection Device, ID: camera`. Both after snapshots omit that
device and both queue logs say `QMP confirmed camera gone from QEMU
USB bus`. Windows 98 and Me send REMOVE_DEVICE alone on physical
unplug. [Windows remove IRP order](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/understanding-when-remove-irps-are-issued)

| Guest | Last removal steps | Capture lifecycle |
|---|---|---|
| `avs-9x-98se-14` | `AVStream: REMOVE_DEVICE dispatch entered`, then `AVStream: interface disable NTSTATUS=0x00000000` after each of `0x6994ad05` (video) and `0x65e8773d` (capture). The lower REMOVE return and post-detach scan are unobserved. The timeout screen says `A fatal exception 0E has occurred at 0028:C00312EE.` | `PASS CancelIo on issuing thread`, `PASS STOP with another thread's read pending`, `PASS read after restart`, `PASS close from another thread`. |
| `avs-9x-me-14` | `WKW120: native REMOVE_DEVICE dispatch entered`. Native KS dispatch return, interface disable and the post-detach scan are unobserved. The timeout screen says `Error: 0E : 0028 : C0030BA2`. | `FAIL expected cancellation, status 00000000 bytes 0` and `Win32 overlapped completion error 0`. The client logged `capture pin closed` and `capture filter closed`. |

Both runs ended with `FAIL waiting for DONE.TXT: timed out after 155s`.
The traces bound the failing intervals but do not identify the faulting
routine. Both read eight changing frames.

## Fifteenth rig

The private provider disables its interfaces and retires outstanding
reads with STATUS_DEVICE_REMOVED and zero bytes. It closes the file
instances before the minidriver's Remove callback and keeps the
factories and their object bags valid until that callback returns.
The provider then frees the factories and detaches from the lower
stack. [KSFILTERFACTORY lifetime](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ks/ns-ks-_ksfilterfactory)

For an adopted driver bound to native KS, the supplement attaches a
filter above the native device. The filter forwards the original
stream IRP and observes its completion while native KS owns the
queue. An empty successful completion with the IRP cancel flag set
returns STATUS_CANCELLED. During detach, the filter stops admitting
reads, asks native KS to cancel pending reads and returns them with
STATUS_DEVICE_REMOVED and zero bytes. Native KS registers its interfaces
through NTKERN. The supplement's interface APIs see only its own store,
so the filter leaves withdrawal and factory cleanup to native KS. The
post-detach SetupAPI scan is the guest check for withdrawal. Windows 98
and Me issue final removal alone on physical unplug.
[Windows remove IRP order](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/understanding-when-remove-irps-are-issued)

The native filter and the private removal changes in this section have
no guest reading recorded here. The host fixtures exercise both bindings
with the pin closed and with a pending read. The native fixture covers surprise followed by
final removal, cancellation that completes inline, and a cancelled
read that the provider finishes during final removal. The native
binding trace also brackets the minidriver's Remove callback.

The capture client keeps its byte-count storage alive for the
lifetime of each overlapped request. A failed issuing-thread
cancellation verdict still fails the lifecycle check, even if STOP,
restart and pending close pass.
[Win32 DeviceIoControl contract](https://learn.microsoft.com/en-us/windows/win32/api/ioapiset/nf-ioapiset-deviceiocontrol)

## Windows 98 Second Edition removal shim

The per-device URB removal guard was tested on the host only.
`avstream_objects_test` seeds the USB removal flag without changing PnP
state so it can verify that failed START preserves the flag and
successful START clears it on the same device. It dispatches PnP IRPs
for two devices and checks that START after surprise removal is rejected, URBs
fail only for the removing device, and another device's START leaves
that failure in place. It checks local URB completion and status,
including a short header, and exercises URB rejection in the minidriver
Remove callback. It checks unregistration after REMOVE and AddDevice
failure.

The Windows 98 Second Edition guest reading is blocked. The fixed
`avs9xfix-98se-closed-3` and v1.3 baseline `avs9xfix-98se-closed-4`
jobs both ran to the end. Setup, VxD, probe bridge and group bind passed.
The verdict "private AVStream device started" was false in both runs,
so neither reached capture or produced a removal reading. Jobs
`avs9xfix-98se-closed-1` and `avs9xfix-98se-closed-2` died at startup
before producing a reading.

Waitable system threads, deferred close and native read cancellation are
likely prerequisites for the native device to start. These runs did not
establish that dependency. An earlier 98 Second Edition run recorded a
removal hang in `usbhub` with the first form of this guard present. A
cure remains unverified. Not read: any removal on a guest, the window
between the guard's check and the forward, and an orderly removal with
the device still attached, where the guard also fails the minidriver's
abort and select-interface URBs.

## Running the rig

Build the supplement for QEMU with `build_msvc.py --avstream-qualification
--out <rig-build> w120 wkw120vxd`. The option enables the debug-port trace
and requires a directory separate from `src/build`, which packaging reads.
Set `WK_AVS_QEMU_UHCI`, `WK_AVS_QEMU_WPP`, `WK_AVS_QEMU_MAP98`, or
`WK_AVS_QEMU_KS_START` to `1` only for the fixtures needed in that run.
The earlier runs enabled `WK_AVS_QEMU_TRACE=1` along with those switches.
The regular build rejects enabled `WK_AVS_QEMU_*` switches, including
`WK_AVS_QEMU_TRACE=1`.

Before the camera is attached, the Windows 98 and Me watcher answers
native hardware setup prompts so the controller and hub can finish
installation. On 98 Second Edition it leaves the UHCI wizard alone
while Next is disabled and Cancel has focus. RunOnce launches the test
batch. The batch writes its
progress to `PREP.RUN`, `READ.RUN` and
`REMOVED.RUN` on the floppy. The host attaches the camera after the
batch publishes `PREP.OK` and issues removal after `READ.OK`. The batch
waits for a matching interface before starting capture and requires a
successful SetupAPI scan without the interface after removal.

`AVSTEST /native` enumerates the system's capture interfaces through
SetupAPI and selects the active interfaces of the simulated camera's
USB instance. `AVSTEST /native-status` records CONFIGMG devnode flags and
problem numbers when the guest can answer, and the registered capture
and video interfaces with their SetupAPI flags. On Windows
2000 it reuses the NT pin-open path. The Windows 98 family resolves
`KsCreatePin` from the guest's KSUSER.DLL, then issues the same raw KS
property and stream requests through Win32. The pin-open contract and
x86 request layouts are in the XP DDK 5.1.2600.1106 `inc/crt/ks.h`.
The hosted NT and Windows 95 gateway modes keep their existing paths.

The rig saves the device interface and pin selection, video format,
frame byte counts, checksums and any valid timestamps. It compares
eight changing frames to the UVC commit and requires a nonzero
streaming alternate. It then tries cancellation, STOP and restart,
pending close, and interface disappearance following device removal.
The private 98-family mapping path is enabled for qualification by
`WK_AVS_QEMU_MAP98=1`. The 98 Second Edition frame readings exercised
this path from user mode. Its mapping-failure reading is still owed.
The default provider's limits are described in
[step 6](avstream-step-6.md#qualification-and-limits).

`avstream_native_read.py selftest` checks the native INF variants,
batch staging order, registry settings, frame verdict and queue job IDs.
Offline preparation (`--prepare`) checks the staged file bytes, DOS
input media or Windows 2000 hive settings, and the private overlay.
The smoke check (`--smoke --port PORT`) runs the same preparation and
boot through `PREP.OK`, lets the batch exit, and saves a desktop screen.
In QEMU, Windows 2000, 98 Second Edition and Me each reached `PREP.OK:
PASS` and the desktop with the camera disconnected. Windows 2000
logged `native camera service install error 0` and `PASS AVSUVC service
configuration`. Its desktop screen still showed `Found New Hardware`
for `Communications Port`. The live path
requires the queue's owner, job ID and port.
Each run keeps `inputs.json`, `result.json`, guest setup and capture
logs, the supplement's debug-port output, and the USB model's protocol
observations. The host copies the available SetupAPI and 98-family boot
and setup logs from the overlay after QEMU exits. Windows 2000 also
records the staged service configuration. Removal here follows the
lifecycle test with the pin
closed. Removal with a pending read, power transitions, clean
missing-group controls, a native KS audio control, and a second
capture driver remain separate readings.
