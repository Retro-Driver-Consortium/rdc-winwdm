# Hosted ZwLoadDriver import binding

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Design record [0055](../design/0055-hosted-zwloaddriver.md) covers the
binding. WDMHOST resolves the running NT kernel's named export through
`WhResolveImport` and `WhModuleExport`. WINWDM.386 supplies the named
binding through `WkWdmExports`.

## 1. Host and inputs

The host checks read the sources of branch `wt/fdstor-zwload` at
`9510b888`, the commit that first contained this record.
`make check` and the VMM WDM test ran on Ubuntu 26.04.1 LTS under WSL 2,
with GCC 15.2.0, GNU Make 4.4.1, Python 3.14.4 and i686 MinGW-w64 GCC
13-win32 for the layout check. The sampled-kernel check ran with Python
3.14.4 on Windows.

The image checks used the Windows-host build of `7d86fa9b`. WDMHOST.SYS
and WINWDM.386 were built with MSVC 6.0, the Windows 2000 and NT 4.0
DDKs, and on the VMM side NASM and JWlink
([build kits](../references/README.md#the-kernel-images-kits-design-record-0028)).
The driver source differs from that build only in a comment.

## 2. What was run and observed

Run `python -I -B src/qa/host_resolve.py --exports DIR LIST` with one
row `ntoskrnl.exe!ZwLoadDriver` in LIST and the kernel and HAL files
identified in [the host's bus driver record](wdmhost-bus-drivers.md#3-imports)
and [design record 0007](../design/0007-vmm-structured-exceptions.md).
The four sampled file sets (NT 3.1, 3.5, 3.51 and 4.0) each resolved the
name with zero host-supplied entries and no missing import.

`make check` passed, including 105 test binary invocations and 26
scripted self-tests in its two test loops. The surface self-test counted
10 checks of native resolution, a missing native export and the surface
tables. The VMM WDM host test passed 232 checks. Its named-table calls
with a service name, NULL and a poisoned non-NULL pointer all returned
`STATUS_NOT_IMPLEMENTED`.

`make imports` passed for 53 images, including 116 imports for WDMHOST.SYS
and 78 for WINWDM.386. The import check in `make check` passed for 36
images and its reader self-test passed 88 cases.
The package import check passed for 24 images.

## 3. Guest readings owed

IDE-only NT 3.51 and 4.0 late attachment with native class loading, drive
assignment and a read/write compare, and Windows 95 shared-image loading
and IOS attachment, are owed on QEMU.
