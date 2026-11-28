# 0055. Native driver loading from hosted images

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"; (maintainers: "Yes, covers rdc-winwdm (Recommended)"), roadmap question 11), an independent review agreeing with the record as it stands.

**Roadmap:** none. This binding supports a storage front-end fix in
rdc-usb-function-drivers. The WINWDM roadmap has no task for the late storage attachment.

## 1. What it rests on

- [Roadmap task 3.2](../roadmap.md#phase-3---windows-95) calls for
  WINWDM's own loader on Windows 95, including with Microsoft's USB
  supplement installed.
- rdc-usb-function-drivers commit `8e1f75c4`, `docs/testing/storage-nt-side.md`, records
  the hosted Windows NT 4.0 attachment failure.
- [WDK 7.1.0 (7600.16385) `inc/ddk/wdm.h`](../references/README.md#the-second-stages-names-beyond-wdm-10-roadmap-task-32),
  SHA-256 `f9765604e76bdb36b3456b11ec5a22db4be09dbb5154563390aa0440781e148d`,
  declares `NTSTATUS NTAPI` with one `PUNICODE_STRING` argument.
  [Microsoft's ZwLoadDriver documentation](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-zwloaddriver)
  specifies the service registry path and `PASSIVE_LEVEL`.
- The [host test record](../testing/hosted-zwloaddriver.md) identifies the
  sampled NT kernels. End-to-end attachment with the binding has no guest reading.

## 2. What changes and what stays

The storage front end shares one x86 image across NT and the VMM backend.
On IDE-only NT 3.51 and 4.0, the late SCSI port can have no native disk-class
device to receive the rescan request. The front end calls `ZwLoadDriver`
from its kernel system thread at `PASSIVE_LEVEL`. Service selection and
handling the load result belong to the caller.

On NT, keep the existing named resolution of `ntoskrnl.exe!ZwLoadDriver`
in WDMHOST.SYS. The sampled NT 3.1, 3.5, 3.51 and 4.0 kernels export it by
name. A kernel without the export gets the usual unresolved import error.
The NT host needs no override, ordinal, or additional link-time import.

For the shared image, add the named entry `ZwLoadDriver` to `WkWdmExports`
in WINWDM.386. Windows 95 may have `NTKERN.VXD` from the USB supplement.
WINWDM's own loader binds WINWDM-hosted images to this entry even when
`NTKERN.VXD` is present. The stub returns `STATUS_NOT_IMPLEMENTED` without
reading the argument or loading a service. It is available at the loader's
default and opted-in levels and gives no WDM level credit.

## 3. Tests

Read the named export in the four sampled NT kernels. Run the hosted
resolution checks with and without a native export. Run the VMM WDM host
test through the named table with a service name, NULL and a poisoned
pointer. Check the built WDMHOST.SYS and WINWDM.386 imports.

The QEMU emulator readings owed are late attachment on IDE-only NT 3.51
and 4.0 with native class loading, drive assignment and read/write
comparison, and Windows 95 shared-image binding and IOS attachment.

## 4. Open points and questions

The design is agreed and the guest readings are owed. There are no
open roadmap questions for this binding.
