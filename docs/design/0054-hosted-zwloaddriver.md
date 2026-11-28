# 0054: Native driver loading from hosted images

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed by the maintainer's direction for the storage front end
to use the native routine (maintainers: "if the 9x side must list it, give
it a refusal stub returning STATUS_NOT_IMPLEMENTED or as the repo's convention says").

The storage front end shares one x86 image across NT and the VMM backend.
On IDE-only NT 3.51 and 4.0, the late SCSI port can have no native disk-class
device to receive the rescan request. The front end calls ZwLoadDriver
from its passive kernel system thread to start the installed disk class
service. Service selection and the load result belong to the caller.

On NT, use the existing named resolution of ntoskrnl.exe!ZwLoadDriver in
WDMHOST.SYS. The kernel exports it on NT 3.1, 3.5, 3.51 and 4.0. A kernel
without the export gets the usual unresolved import error. The NT host
needs no override, ordinal, or additional link-time import.

For the shared image, add the case-sensitive name ZwLoadDriver to
WkWdmExports on WINWDM.386. The WDK 7.1 wdm.h declaration gives the type
NTSTATUS NTAPI with one PUNICODE_STRING argument. On VMM the routine
returns STATUS_NOT_IMPLEMENTED without reading the argument or loading
anything. This supplies binding for the shared image and gives no WDM
level credit. It is available at the loader's default and opted-in levels.
[Microsoft ZwLoadDriver contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-zwloaddriver)

Read the four native kernel exports and run the hosted resolution check.
Run the VMM WDM host test through the named table and call the stub with a
service name and with NULL. Rebuild both images and check their imports.
The end-to-end NT 3.51 and 4.0 late attachment and Windows 95 shared-image
binding readings are owed.
