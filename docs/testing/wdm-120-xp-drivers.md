# Windows XP driver inputs for the Windows 98 family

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
Verify the imports against XP using `exports(...)` from the same Python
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
