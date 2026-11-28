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
data symbol. The 9x catalog has no row for it. The supplement's native
table does not cover that symbol or the USBD export. The table above
records the confirmed static gaps. A guest's loader may stop at the first
unresolved import.

## Emulator readings

The base images were used read-only. The two unchanged XP files were
staged alongside the guest's files. The test assigned each staged file
to the device's NTKERN devnode, retaining the existing auxiliary media
loader and drivers when present. The supplemented legs used the Explorer
installer's WDM 1.20 component. The test build preselected that component
for a silent install and used the component's existing install code.
The payload, including all 125 detector images, was read back from
individual First Edition and Me overlays.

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

An unsupplemented Me run assigned both drivers to the emulated devices
and recorded the registry writes. The status codes captured at that
point describe the native drivers already running. That run stalled
before its post-restart report. Device Manager problem codes and starts
for the XP drivers cannot be inferred from the earlier status.
