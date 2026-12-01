# Windows XP driver readings on the Windows 98 family

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

## Inputs and expected failures

For task 1.5-R, the USB class input is the Windows XP USB mass-storage
driver on an emulated USB mass-storage device. The PortCls input is the
Windows XP Ensoniq AudioPCI driver on an emulated ES1370
(`PCI\VEN_1274&DEV_5000`). Both are x86 driver images from tester-supplied
Windows XP Professional SP3 OEM media. Each is kept as supplied and is
staged in the guest under a distinct name to preserve the system's files.

| Media member | Version | Guest test name | SHA-256 of the extracted file |
|---|---|---|---|
| `I386/SP3.CAB`, `USBSTOR.SYS` | 5.1.2600.5512 | `XPSTOR.SYS` | `ed1dc52ee45f8ead3aec4b1f817bb25634141cf48295494c5947dce6cf7a9817` |
| `I386/DRIVER.CAB`, `ES1370MP.SYS` | 5.1.2501.0 | `XPAUDIO.SYS` | `a3912a649fbafc996233eb964381c52ec08ddb191bb3c06f9efe90065951a1f0` |

Cabinet SHA-256 values in the same order are
`0342bd87770400b214003e18abb6026adec6d28943cb6e10582557377415256a`
and `9f0aec7a42679bcb9fc8a6006d48df8fc8a923803ec37d5a1d832add4769ab9c`.
The XP `NTOSKRNL.EXE` export reference is version 5.1.2600.5512,
SHA-256 `6005a1a1db35481612ef76856a609954990f058bfc42dfa7b0d43402bf3f3dcf`,
from `I386/NTOSKRNL.EX_` on the same media.

Read the direct PE imports using `imports(..., kit_image=False)` in
`src/qa/check_nt_imports.py`. Compare module-qualified names with
`wdm-120-surface/native.csv` and rdc-usb-windows
`docs/gap-analysis/wdm9x.csv` at commit
`c65dc9faad9acdb3a4b0f119f7b28afdf5ad8b4b` (catalog SHA-256
`988aaa858d60144606ef97dfba0e572678f7be87faf12948b07d48c551111388`).
Verify the imports against XP using `exports(...)` from the same
module and the extracted kernel. Compare the class-library imports
against the Windows 98, 98 Second Edition and Me setup media library
exports with `exports(...)`, retaining the spelling of each import.

| Driver | System | Absent NTKERN names imported from `NTOSKRNL.EXE` | Absent library import |
|---|---|---|---|
| USBSTOR | 98 FE | `ExFreePoolWithTag`, `IoAllocateWorkItem`, `IoFreeWorkItem`, `IoQueueWorkItem`, `IoSetCompletionRoutineEx`, `IoSetStartIoAttributes`, `MmMapLockedPagesSpecifyCache` | `USBD.SYS!USBD_CreateConfigurationRequestEx` |
| USBSTOR | 98 SE | `ExFreePoolWithTag`, `IoAllocateWorkItem`, `IoFreeWorkItem`, `IoQueueWorkItem`, `IoSetCompletionRoutineEx`, `IoSetStartIoAttributes`, `MmMapLockedPagesSpecifyCache` | `USBD.SYS!USBD_CreateConfigurationRequestEx` |
| USBSTOR | Me | `ExFreePoolWithTag`, `IoSetCompletionRoutineEx`, `IoSetStartIoAttributes`, `MmMapLockedPagesSpecifyCache` | None |
| ES1370MP | 98 FE | `ExFreePoolWithTag`, `IoAllocateWorkItem`, `IoFreeWorkItem`, `IoQueueWorkItem` | None |
| ES1370MP | 98 SE | `ExFreePoolWithTag`, `IoAllocateWorkItem`, `IoFreeWorkItem`, `IoQueueWorkItem` | None |
| ES1370MP | Me | `ExFreePoolWithTag` | None |

The two Windows 98 USBD libraries publish
`_USBD_CreateConfigurationRequestEx@8`. The XP import is undecorated.
All direct PortCls names in the ES1370 image are present in the
corresponding setup media libraries. The HAL catalog covers both drivers'
HAL imports on all three systems.

`USBSTOR.SYS` also imports XP's `NTOSKRNL.EXE!MmHighestUserAddress`
data symbol. The 9x catalog has no row for it. The original supplement's native
table covered neither import. The readings below follow the later data
export and USBD alias. A guest's loader may stop at the first unresolved
import.

## Emulator readings

The base images were used read-only. The two unchanged XP files were
staged alongside the guest's files. The test assigned each staged file
to the device's NTKERN devnode, retaining the existing auxiliary media
loader and drivers when present. The supplemented legs used the Explorer
installer's WDM 1.20 component. The test build preselected that component
for a silent install and used the component's existing install code.
The initial option payload, including all 125 detector images, was read
back from individual First Edition and Me overlays. The subsequent data
and class-library probes bring the detector count to 127.

A separate probe mapped the two complete XP binaries and single-import
images through the native PE loader. It did not call either XP driver's
entry point. Its level result came from a static
`IoIsWdmVersionAvailable` import tested at minors 0, 0x05, 0x10 and
0x20. A second image used `MmGetSystemRoutineAddress` for the same
query if that image could be bound. The `LevelsPending` mark was read
separately from the reported level.

On a single pre-install start on First Edition, the static query
accepted 1.00 alone, the lookup image was refused, and each listed
NTKERN gap, including `MmHighestUserAddress`, was refused with
`PELDR_ERR_IMAGE_UNDEFINEDIMPORT` (-9). On a single unsupplemented
Second Edition start, both full XP images were refused with -9. The
single-import probes showed the same NTKERN gaps and the static query
accepted 1.00 alone. The loader gave an error other than -9 for both
USBD spellings in these early starts, so the guest probes did not
distinguish the spellings. The media export comparison above identifies
the difference.

On single pre-install or unsupplemented starts on all three systems,
the native PE loader refused both full images with -9. On Me, the
three work-item imports resolved. The other listed NTKERN gaps and
`MmHighestUserAddress` were refused with -9. Me accepted 1.00 and 1.05
and refused 1.10 and 1.20. The lookup image was refused on each system.
The six names held by question 502 were refused by the single-import
probes on all three systems. Those probes read availability only.

An unsupplemented Me run assigned both drivers to the emulated devices
and recorded the registry writes. The status codes captured at that
point describe the native drivers already running. That run stalled
before its post-restart report. Device Manager problem codes and starts
for the XP drivers cannot be inferred from the earlier status.

The two cold-restart Me USB-only legs reached the post-restart
report, once without the supplement and once with it. Before restart
each test assigned `XPSTOR.SYS` to the USB
devnode. Afterwards the devnode again named the native `USBSTOR.SYS`,
showed problem 0 and read the media marker. That read is a control for
the emulated device and media. XP USBSTOR functionality remains unread.

With the full Windows 98 VxD descriptor substituted in a scratch
First Edition package, a single cold restart reached the test with
`WdmApproximate=1` and the configured `WKW120.VXD` path. The VxD
logged `PELDR_ERR_IMAGE_UNDEFINEDDLL` (-12) when loading
`WKW120.SYS`. The mark was 1 at the later probe's `Device_Init` and
absent at `Kernel32_Initialized`. Both XP images still returned -9,
the static query accepted 1.00 and the lookup image was refused.
This sample used the scratch VxD and ran with no added devices.

The Me USB-only leg used the branch's unaltered VxD. It also logged
-12 loading `WKW120.SYS` after the installer had placed it and enabled
the option. The mark was 1 at the later probe's `Device_Init` and
absent at `Kernel32_Initialized`. The two XP images still returned -9,
and the static query still accepted 1.05 as its highest tested minor.
The lookup image remained unavailable. The installed image had the
`ntoskrnl.exe` and `hal.dll` descriptors and an extra `HAL.dll`
descriptor, detailed below.
The original loader service returns an undefined DLL error without
the module name
(`inc/win_me/vxdldr.h` from the XP DDK, SHA-256
`88b404b981799f8e2db0fab89bf38a36e0a4e0b9350407f7c4c49e2cf18ad2a4`).

## Supplement startup

On single cold restarts with the branch's supplement on First Edition,
Second Edition and Me, the installer enabled the option and each
`WKW120.VXD` ran from its registry key. On all three, the VxD's
`Device_Init` failed to load `WKW120.SYS` with -12.
The recovery mark was present at the later device-init probe and gone
at `Kernel32_Initialized`. At that later callback, an independent map
of the same installed library succeeded on each system. Each of the
401 common imports then resolved in a separate single-import probe.
The late diagnostic maps did not initialize the supplement or register
exports. This places the refusal at the supplement's startup point.

| Guest | Without supplement, both XP PE maps | Installed, both XP PE maps | Static level without / installed | Lookup without / installed |
|---|---|---|---|---|
| 98 FE | -9 | -9 | 1.00 / 1.00 | -9 / -9 |
| 98 SE | -9 | -9 | 1.00 / 1.00 | -9 / -9 |
| Me | -9 | -9 | 1.05 / 1.05 | -9 / -9 |

The samples measure PE binding. XP devnode start, audio playback and
capture, and USB I/O through the XP driver remain unread. The Me USB
device's successful media read used the native driver.

The `WKW120.VXD` and `WKW120.SYS` images used for the branch readings
have SHA-256
`8b2c5f3533f97b871919d06c4c9b0f1d1729342c2212e6f6d2275c9cf4d00d3a`
and `030c68d605c9836f3671be98ed026d4caa2788accae76d8a09ee78efbe503fbf`.
The import checks and the four targeted supplement host tests passed.

Moving the VxD later within the device-init range, to `0x163FFFFF`
just before CONFIGMG, also gave -12 in a single First Edition reading.
A one-name probe for each import module already bound at `0x16210001`
on that start. This rules out the absence of either whole module at
that sampled point. It does not identify the dependency that the full
image needed at its boot callback. A scratch Second Edition build
that tried registration at `Init_Complete` exited before the later
level probe and the desktop report. Neither experiment established
a working registration point within the sequence of design record
0039, section 3.5. Task 1.5-R and the name holds remain open.

### Unresolved module at Device_Init

Single cold restarts on each of Windows 98 First Edition, Second
Edition and Me reproduced -12 with the same installed image.
The PE import directory of that image contains three descriptors
with the literal names and counts below. The seven names in the
third descriptor duplicate names from the second.

| Import descriptor | Entries |
|---|---:|
| `ntoskrnl.exe` | 364 |
| `hal.dll` | 37 |
| `HAL.dll` | 7 |

At `Device_Init` at order `0x16210001`, a single import of
`ntoskrnl.exe!IoIsWdmVersionAvailable` and a single import of
`hal.dll!KeGetCurrentIrql` both bound on each system.
`_PELDR_LoadModule2` (service `27h:12h`) mapping the whole
supplement at the same callback reported -12 and filled the
unresolved-library and unresolved-import buffers with `WMIDRV.sys`
and `IoWMIAllocateInstanceIds` on all three. At
`Kernel32_Initialized`, the same image mapped and each of the four
WMI imports bound in a single-name probe. The loader can bind the
ordinary kernel and HAL tables at the early callback and fails
when it follows the WMI forwarder. The readings bracket when
`WMIDRV.sys` becomes available to the PE loader.

Read the raw PE32 import directory at data-directory index 1.
Each descriptor's Name RVA selects its literal DLL spelling,
and its import lookup table gives the count up to a zero thunk.
Inspect `NTKERN.VXD` from the same edition's setup media for
the adjacent strings `WMIDRV.IoWMIAllocateInstanceIds` and
`IoWMIAllocateInstanceIds`, each followed by a zero byte. The
other three adjacent pairs are
`WMIDRV.IoWMIRegistrationControl` / `IoWMIRegistrationControl`,
`WMIDRV.IoWMISuggestInstanceName` / `IoWMISuggestInstanceName`,
and `WMIDRV.IoWmiWriteEvent` / `IoWMIWriteEvent`. The same
pairs appear in the three media files:

| Guest | SHA-256 of `NTKERN.VXD` |
|---|---|
| 98 FE | `2feadb0da9cca62dceb0d326e32e59c685d424f3b3488ace05f5314ea5f98f60` |
| 98 SE | `fc635ee394f3bde5823c6b900e5ca4739a3f326b8fa611beb9122a0fc54e672e` |
| Me | `ab2d01dd05f9dbd3c09970c4b69702826701c166684a53b72f221ee19a66b950` |

Design record 0041, section 3.1, excludes the four WMI pairs
from the supplement's boot imports. The linked image passes the
397-name import allow list. The original image fails that check
on the four WMI imports. A copy of the generator with one WMI
import restored fails its self-test at 398 pairs.

### Import address table

A single Me cold restart with the WMI forwarders removed mapped
the library, resolved its private exports and finished detection.
It then reported a Windows protection error while initializing
`WKW120`. The traced library reached the call to initialize its
shutdown event and did not return from it.

In that instrumented image, the linker map places the generated
`__imp__KeInitializeEvent` at RVA `0x8964`, within the
`ntoskrnl.exe` import descriptor's IAT range. The decorated
`__imp__KeInitializeEvent@12` used by the C call is at
`0x8db8`, past the `hal.dll` array's terminator and before
the `HAL.dll` array. Its file value is `0xafa0`, the
hint/name RVA for `KeInitializeEvent`. The PE loader resolves
only the thunk arrays reached through the import descriptors.
The C call thus used a cell outside the loader's IAT coverage.
The original image has the same defect at different RVAs, with
43 populated cells between its two HAL descriptors.

Record 0041, section 3.2, gives both call spellings the same
loader-bound import cell by linking only the generated import
libraries. The new linked-image check requires matching
lookup and IAT entries and full coverage of the IAT directory.
The original image is refused at the gap at RVA `0x7db4`.
Synthetic altered images with a gap, a mismatched cell or
terminator, or a repeated module are also refused. The library,
VxD and both 2000 stubs pass their individual import allow lists.

A single Me cold start with the corrected link and trace output
reached the end of initialization, registered the tables and
published their names. The early probe at order `0x16210001`
bound `ExFreePoolWithTag` and the six other names in the USBSTOR
kernel group before CONFIGMG. Both level queries later reported
1.05. The six question 502 imports and the separate remove-lock
import were refused with -9 at both probe callbacks. The mark
was present at `Device_Init` and absent at
`Kernel32_Initialized`.

### Corrected branch build

The branch VxD SHA-256 was
`8b2c5f3533f97b871919d06c4c9b0f1d1729342c2212e6f6d2275c9cf4d00d3a`.
The corrected SYS image SHA-256 was
`873e5f9f391ea95264bfb404c411c3004024e1200edd211fbf2538151f29a74b`.
Single supplemented cold starts on each of the three systems
mapped the library and bound all seven kernel names in the XP
USBSTOR import-gap group. The probe ran at `Device_Init` order
`0x16210001`, before CONFIGMG at `0x16400000`. That establishes
when the supplement's names are available to a boot devnode.
On each system the mark was set at that probe and absent at
`Kernel32_Initialized`. Static and lookup queries agreed on 1.00
on both Windows 98 editions and 1.05 on Me. The six question 502
names were still refused with -9. The separate
`IoReleaseRemoveLockAndWaitEx` probe bound on First Edition and was refused on Second Edition and Me.

The corrected library does not supply the data import
`NTOSKRNL.EXE!MmHighestUserAddress` or the class-library import
`USBD.SYS!USBD_CreateConfigurationRequestEx`. Neither is one of
the six question 502 holds. The complete USBSTOR image returned
-9 naming `MmHighestUserAddress` on all three systems. The
First Edition media USBD image explicitly retained in the PE
probe accepted `_USBD_CreateConfigurationRequestEx@8` and
refused the undecorated import. The Second Edition media probe gave the same two results. The Me media USBD image
accepted the undecorated import in a separate probe.

The ES1370 binary by itself returned -12 at the probe when
`portcls.sys` was absent from the loader's loaded modules.
First Edition's `KS.SYS` and `PORTCLS.SYS` from the matching
media, mapped temporarily from the fixture directory, allowed
it to map with return 0. Second Edition's installed
`PORTCLS.SYS` mapped and allowed the same complete PE to map.
Me's native PortCls image additionally needs
`drmk.sys!DrmGetContentRights`. On a single Me boot without
added devices, loading the same-edition `KS.SYS`, `DRMK.SYS`
and `PORTCLS.SYS` from the fixture let the full XP ES1370
image map with return 0. These are native class providers
outside the supplement, and the probe does not run the PE
entry point. The first supplemented First Edition hardware leg discovered
neither device. A second inspection through SetupAPI enumerated
23 present devnodes and again found neither target. Me's direct
registry-edit legs reverted to the native drivers after restart.
The Second Edition USB leg saw the target before restart with
problem 28 and did not reach the post-restart desktop report.


### Device installation and function

A First Edition retry with a Pentium II and 96 MB again found
neither emulated target among 23 devices before the requested
restart. It produced an early supplement probe on the next
boot but did not reach the desktop report. The First Edition
successful PE maps with the native class images retained were
separate map-only readings.

On Second Edition the audio-only retry selected the test INF.
Both the class installer and the direct setup installation
call returned `ERROR_FILE_NOT_FOUND` (2). An earlier
post-restart desktop report showed the ES1370 still with
problem 28 and no XP driver start. The combined leg and the
audio-only retry reached the kernel's later PE probe but
did not produce post-restart devnode or function reports.
The file the installation attempt needed was not identified.

On Me the delayed test INF installation succeeded. On the
next cold boot the supplement again mapped and bound its
new names before CONFIGMG. Windows raised error 06 before
the later level probe or desktop report. An emulator trace
recorded a ring-zero invalid-opcode exception at linear
address `0xC150FEC4`; the first bytes at that address were
`FF FF FF FF`. A separate trace recorded the exception at
`0xC150DE24`. The calling path to those bytes was not
identified. There is no XP audio start or function reading
from those boots. The separate Me PE and level readings above
completed with the same supplement build.

### Data import and class spelling

The [XP driver compatibility surface](wdm-120-surface/xp-driver-compat.csv)
records these two imports separately from the XP routine inventory.

The data-export build (design record 0041, section 4.8) has
`WKW120.SYS` SHA-256
`8273a22d3092cbacf64cbf35cc04c2950292a0b659827e7ffbb82df36b6ed8c`
and `WKW120.VXD` SHA-256
`6442dc28d1ba2238ac83953806671ba1f4e2fcb5b1ccb8bd6baa4213f923bd63`.
A single cold start on each of 98 First Edition, Second Edition
and Me bound an x86 imported data cell and dereferenced it before
CONFIGMG. The value was `0x7FFFFFFF` on all three. The Win32
`GetSystemInfo` maximum application address was the same on
each guest. Without the supplement the data import was refused.
The six question 502 imports were still refused at this stage on
all three. The First and Second Edition static and lookup probes
still agreed on 1.00. The Me audio boot fault occurred before the
late level probes.

The linked-image check accepted a resident data cell with the
expected value and refused copies whose export RVA pointed to code
or a forwarder, or whose cell contained the wrong value.
The registration host test kept the native name when present and
registered the address of the cell when absent.

On a single Second Edition USB cold restart the early probe mapped
the installed `USBD.SYS`, whose decorated export was present.
With its address temporarily registered as an additional
`usbd.sys` name, both single-import spellings and the complete XP
USBSTOR image mapped with result 0 before CONFIGMG. The probe
removed the table and released its reference. With native USBD
loaded later, the decorated import again mapped and the
undecorated import and complete XP image were refused with -9.
This is a PE map reading. It does not call DriverEntry.

The Second Edition audio fixture initially returned error 2 in
both installation calls even with source media sections and the
driver beside the INF. Staging the INF in the Windows INF
directory as well let the native hardware wizard discover it.
On that single retry it requested a restart, and the fixture's
subsequent class-installer call returned success. The node showed
problem 2 before the last requested restart. The last boot gave
a system message before the desktop report. The installation now
gets past error 2, with XP audio start and function still owed.

On First Edition a Pentium configuration with a 100 MHz TSC
setting and paced emulation reached the desktop on both boots.
A preceding configuration had stopped initializing NDIS on the
restart. The paced leg still found neither target in its device
scan. The base has no loose `PCI.VXD` or `PCIMP.PCI` in the
system folder and the scan printed no PCI children. The next
fixture adds the matching edition's PCI enumerator and starts
with the native class files staged only where absent.

### Me fault caller

A further Me audio cold restart, with the data-export build,
logged exception 06 at `0028:C1510FB4`. The last executed
blocks were `0xC180E09B`, `0xC1510FB0` and `0xC1510FB2`.
Two sequences of instruction bytes around the last caller match
the Me media `PCI.VXD` at file offsets `0xDF2E` and
`0xDE5D`, with the same address-to-file displacement.
The file SHA-256 is
`5fcb833b90693617fc8003e3d84e48e7b24058cd579096a43e28effeae61cb58`.
The block at `0xC180E09B` is the PCI routine's register-pop,
`leave` and `ret` epilogue at file offset `0xDF7B`.
It returned to `0xC1510FB0`, which held data, and execution
reached four `FF` bytes at `0xC1510FB4`. The debug log puts
`WINWDM.386` code at `0xC006D488` through `0xC0091948`.
The branch's supplement map places `ExFreePoolWithTag` at RVA
`0x6C34`. The opcode and surrounding instruction bytes identify
the native PCI epilogue as the immediate caller. The trace entered
the PCI routine at `0xC180DC80` from a block at `0xC18120B8`.
The latter's bytes match `MMDEVLDR.VXD` at file offset
`0x2C11` (SHA-256
`595a64b5741b3dd610dd549ba72c8038652c9ae3697668c726f0033b0cc10ee0`).
That block saves the four nonvolatile registers and passes five
stack arguments to its indirect call at `0xC18120D3`. The PCI
return should resume at `0xC18120D6`. The trace establishes the
failed return path, with the origin of the wrong return slot
still unverified.

### Branch build with data and USBD alias

The branch images have SHA-256
`3d6b4a34f9767e490064ebc4390eb9ec872437eb87fe65aeb4208b5d6b9f4164`
for `WKW120.SYS` and
`dd0b495ff477cf4f1886d40e99a55d2002f6638c87fd5fbc0e2655d623725319`
for `WKW120.VXD`. The host tests covered 72 registration
checks, 68 platform checks, 23 USBD routine checks, and the
boot import and image generators. The import lists held the
library at 397 pairs and the VxD at 16 services.

On single First Edition and Second Edition cold boots with the
branch build, the VxD reported the USBD alias registered before
CONFIGMG. Both USBD spellings and the unchanged XP USBSTOR PE
bound at that point, and again at the later probe. The static
and lookup queries answered 1.00. First Edition reached the
desktop in the map-only leg. Second Edition reached the late
probe on the setup restart, without a completed device-start
report in that leg.

A single Me map-only cold boot with the branch build refused
the USBD import before the native class dependency was loaded.
With matching media KS, DRM, PortCls and USBD temporarily retained
at the later callback, the native undecorated import resolved and
both complete XP images mapped. The decorated-only probe was
refused. The branch VxD added no USBD alias. The static and lookup
probes agreed on 1.05. Neither XP entry point was called by this
reading.

A First Edition hardware leg using the same-edition PCI
enumerator reached the hardware wizard, which identified the
PCI-to-ISA bridge. The wizard requested more restarts than the
initial rig allowed. The leg stopped before reporting whether
the fixture selected either XP driver. A Me audio run that
disabled the separate WINWDM VxD registration installed the
test INF, then encountered page fault 0E at `0028:80004000`
before the late probe or desktop report. This is a different
failure from the traced PCI return. The run still gives no
audio start or function result.

The Me audio retry then used the native audio INF's class
registration and installed the unchanged XP file through it
after installing the supplement. The INF installation returned
success. The following cold start still gave exception 06, at
`0xC14FE2E4`. A separate ACPI-disabled run reached the desktop
but enumerated no ES1370 target. It gives no comparison of
audio function. A run without the Sound Blaster emulation
companion did not complete the native class file-copy wizard
or reach the device report. The Second Edition audio fixture logged
its supplement setup restart and then encountered exception 0E at
`0028:A6840FED`, before the XP driver install or devnode check on
that run.
A retry that attached audio after supplement setup reached the
wizard with the XP INF selected. Its display was corrupted and
it did not progress to the fixture report.

With more enumeration restarts allowed and both targets
attached after supplement setup, First Edition's wizard
identified the UHCI controller and the XP ES1370 test device.
The wizard stopped at exception 0E (`0028:A50CC683`) before a
start reading. That leg establishes audio target discovery. A separate
combined leg handled three enumeration restarts after staging PCI and
stopped after accepting another restart prompt, this one in the XP ES1370
wizard. The fixture logged no supplement or XP device installation stage.

The USB-only retry then enumerated the UHCI controller, its
root hub and the QEMU mass-storage child. The fixture selected
the XP USBSTOR INF and SetupAPI returned success. The final
boot was at its startup screen when the run ended. A retry from that
post-install disk reached the Safe Mode desktop and produced neither a
supplement probe nor a device report.

On the delayed Second Edition USB hardware leg, the native
`NTMAPHLP.PDR` repeatedly reported an invalid dynamic VxD call
to device `004F`, service 1. The XP DDK's `inc/win_me/vmm.h`
names 004F as `NTMAP_DEVICE_ID` at line 229. The matching
Second Edition `NTMAP.INF` names the helper as the IOS port
driver for `USBSTOR\GenDisk`. The matching `SBP2.INF`
attaches `NTMAP.SYS` as an upper filter for its storage device.
The original USB fixture had no mapper filter. The error
occurred after the alias and PE map passed, and before the
fixture could report XP devnode start or file I/O. That run's final
screen was still at the firmware's hard-disk boot message.

For the retry, the fixture's device software key set the
bulk transport flag to 1, and its hardware install section
set `UpperFilters` to `NTMAP.SYS`, following the native
mapper pairing. The Second Edition media file SHA-256 is
`6e453d9645a3b674c112a7c7770e5788f3d336e154f20b4f1808991186c53c04`.
The supplement was installed before the emulated UHCI controller
and storage target were attached. The fixture selected its XP
USBSTOR INF and SetupAPI returned success.

On the single measured cold restart, the supplement bound
both USBD spellings and the full XP PE before CONFIGMG.
The target was started with problem 0, and its installed
devnode named `XPSTOR.SYS` under `*ntkern`. The test read the
known marker, wrote and closed a new file, and reopened it
and verified the payload byte for byte. It saw the marker and
successful readback at drive letters D and F on the same
emulated USB device. The static and lookup level probes
agreed on WDM 1.00.

On Me, the USB fixture preserved the native `USBNTMAP.SYS`
upper filter and installed the XP INF successfully. The next
cold boot reached the late probe, and XP USBSTOR mapped with
the native USBD provider retained. The desktop was visible,
but the post-restart fixture wrote no device or function
report. The pre-restart node's problem 0 describes the driver
running before the INF was applied. The separate Me USB run that reached
the desktop before its own driver installation reported neither a fixture
stage nor a device result. Its early and late full-image probes returned
-9 before setup.

Two further Me USB runs reached the supplement setup restart without
reaching the fixture's XP INF installation stage. The hot-attach run
never reached its trigger to reconnect the storage child. Its final
screen showed the desktop, with no fixture stage or device report. The
mapper trial used the Second Edition-style INF and staged Me's own
`NTMAP.SYS`. Windows reported exception 0D at `0028:00000003`
after restarting and stalled at New Hardware Found. The hot-attach run's
screen handler had also issued repeated Skip File commands while the
fixture was waiting. The two runs' late
full-image probes returned -12 without the native class provider retained.
The cause of the exception was not established.

The final USB retries resumed from copies of the two post-install guest
disks. Both saved installation reports named the XP INF and recorded
SetupAPI success. Readback of both disks matched the branch supplement
hashes above and the original XP USBSTOR hash. The First Edition copy
used Normal as its startup menu default. The Me fixture booted with
the UHCI controller and deferred attaching the storage child until
the desktop report began.

First Edition still entered Safe Mode. The desktop reading recorded the
supplement registry key and enabled option, but no USB target. The debug
channel had no supplement probe output. This leaves the normal-start
result unread. The reason that the saved guest still entered Safe Mode
after the boot-menu change was not established.

Me reached the desktop and accepted the storage attach request. The
completed device report showed the UHCI controller and root hub both
started with problem 0. It found no mass-storage child in the sampling
window, so there was no XP devnode start or file I/O to check. The reason
the child was absent at the sample was not established. Before the
desktop attach, the early PE probe returned -12 naming the unavailable
USBD provider. The later probe mapped the complete XP image and both
level queries returned 1.05. All six question 502 names and the separate
remove-lock name were refused with -9 at both callbacks.

The status below combines the probes and hardware legs for each unchanged
XP image. The level is the highest WDM minor accepted by the OS query.
Without the supplement those values come from the static query. With it,
the static and lookup queries agreed. "Mapped" describes the separate
native PE probe, which did not call the target's entry point. "Class
libraries" means the probe retained the matching native dependencies.

| System | Driver | Without supplement: PE / start / function / level | With supplement: PE / start / function / level |
|---|---|---|---|
| 98 FE | USBSTOR | -9 / unread / unread / 1.00 | Mapped / INF installed, retry in Safe Mode / unread / 1.00 |
| 98 FE | ES1370MP | -9 / unread / unread / 1.00 | Mapped with class libraries / target found, wizard fault 0E / unread / 1.00 |
| 98 SE | USBSTOR | -9 / unread / unread / 1.00 | Mapped / started, problem 0 / read and verified write / 1.00 |
| 98 SE | ES1370MP | -9 / unread / unread / 1.00 | Mapped with class libraries / INF installed, start unread / unread / 1.00 |
| Me | USBSTOR | -9 / unread / unread / 1.05 | Mapped with class libraries / INF installed, no child at retry sample / unread / 1.05 |
| Me | ES1370MP | -9 / unread / unread / 1.05 | Mapped with class libraries / fault 06, isolation fault 0E / unread / 1.05 |

The native Me USB read is a device and media control. Second Edition
verified XP USBSTOR start and file read and write. First Edition and Me
still need XP USBSTOR start and I/O readings. XP ES1370MP start, playback
and capture remain unread on all three systems. Task 1.5-R remains open.

## Task 1.5-R diagnostic follow-up

In the single Windows Me QEMU reading `rel1r-1.5r-me-usb-r8`, SetupAPI
applied the XP USBSTOR INF. The native UHCI controller and root hub
reported problem 0, and the XPSTOR devnode reported problem 2. Both
diagnostic VxD opens returned Win32 error 2. XPSTOR PE loading, device
start and media I/O remain unread.

In the single Windows 2000 QEMU reading `rel1r-1.5r-w2k-adopt-r9`, both
REL1 probes started and stopped with each configured choice. The exports
showed 01200120 with either choice, leaving the option-off level unread.
The XPSTOR device reported problem 0 and the exports showed demand start.
The release log records restoration of the original image paths. In the
earlier single QEMU reading `rel1r-1.5r-w2k-adopt-r3`, the command to
start XPSTOR returned error 1058 in the fixture without a USB devnode.

In the single First Edition QEMU reading `rel1r-1.5r-98fe-usb-r10`, the
runner saw restarts during native PCI enumeration, retried before
supplement Setup, then recorded the Setup and bound-device restarts.
The final report showed no started XP USB devnode.

The following are diagnostic changes and plans, not guest readings.
The revised Me probe dynamically links the diagnostic VxD and records
its initialization separately from the map request, including the
unresolved library and symbol on a bind failure. The Windows 2000
fixture is intended to trace Start before and after adoption, device
installation and release. Clearing the on-phase probe values before the
off phase would distinguish fresh values from stale ones. The First
Edition runner retries a clean exit before Setup and still requires the
separate Setup restart. Follow-up to the incomplete First Edition and
Me desktop exports calls for recording the stock wizard and comparing
Regedit exports across a normal reboot (design record 0042, section 4.7).

## PortCls synchronization before Connect

On Windows 98 FE, SE and Me, the relocated word at native vtable slot 8
is `CInterruptSync::Init`, which `PcNewInterruptSync` calls before
returning. The copy retains that entry before its bookkeeping fields.

The host tests for design record 0042, section 4.12, ran with
`make -C src check` on Linux. The WKW120.SYS test passed 741 checks,
including argument forwarding, callback status and lock ownership, IRQL
restoration, and sharing the copied interface table. The WKW120.VXD
adapter test passed 121 checks, including the opt-in and release of
module references after a failed registration.

With `WKW120_PORTCLS_MEDIA` set to a directory holding the original
PortCls files in its `98fe`, `98se` and `me` subdirectories, the
optional checks matched the fixed prefix at all three media RVAs. The
files were read as PE32 images with `src/qa/wkw120_alias_test.py selftest`.
An ordinary `make check` skips the three media cases when
`WKW120_PORTCLS_MEDIA` is unset.

| Media file | File version | RVA | SHA-256 |
|---|---|---|---|
| Windows 98 FE `portcls.sys` | 4.10.1998 | 0x1940 | `255e3ffba8704391078572cc099b56639e3e30e88b396b7dcedaea28154c0809` |
| Windows 98 SE `portcls.sys` | 4.10.2222 | 0x1DF0 | `c219603d7ba78ded4bbcd1d9636e68f9bc435d3914ac50f7a95d6c44e2c61b1e` |
| Windows Me `portcls.sys` | 4.90.3000.1 | 0x263E | `1038db09f223428de255f703d5e4522c97a4ba58bac5f5a67adffa3bfbd63592` |

In a single QEMU run per guest with the first override build
(`f84e1164`) and the option on, Windows 98 SE and Me both logged
`WKW120: PortCls interrupt synchronization alias registration failed`
at Device_Init. A later probe at Kernel32_Initialized mapped the
matching class images in dependency order, KS.SYS, DRMK.SYS where
present, and PORTCLS.SYS. On Me the XP ES1370 driver still bound the
native factory and stopped with exception 06 at start.

At the branch head described by "Record the proposed PortCls override
and current host results", the Linux host binaries passed 794
WKW120.SYS checks and 239 WKW120.VXD adapter checks. The added cases exercise the native
GetKInterrupt call, both recognized byte prefixes and a modified
prefix, class dependency order, absent versus unbindable DRMK.SYS,
and the registration log and reverse release. With the media present,
all three PE32 cases also passed the relocation and slot 3 checks.
At this head the optional check also found the relocated code pointer
immediately following slot 7. For First Edition, Second Edition and Me
the target RVAs were 0xF440, 0x15EB0 and 0x161DA, respectively. This
static check leaves calls through that word unread.

The follow-up images still need all three guest readings of the
registration, factory binding and ES1370MP start in record 0042,
section 4.12, with the option-off control.
