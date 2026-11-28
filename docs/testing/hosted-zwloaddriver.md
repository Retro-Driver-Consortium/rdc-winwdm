# Hosted ZwLoadDriver import binding

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Design record [0054](../design/0054-hosted-zwloaddriver.md) covers the
binding. The hosted image imports `ntoskrnl.exe!ZwLoadDriver` by name.
The driver host resolves the live kernel's export through
`WhResolveImport` and `WhModuleExport`. The host's own import allowlist
records its link-time imports. On VMM the name is in `WkWdmExports`.

With the kernel and HAL files named in [the host's bus driver record](wdmhost-bus-drivers.md#3-imports),
run `python -I -B src/qa/host_resolve.py --exports DIR LIST` with one row
`ntoskrnl.exe!ZwLoadDriver` in LIST. All four NT releases resolved the name
with zero host-supplied entries and no missing import. PE export-directory
inspection found direct exports at native kernel ordinals 583 (NT 3.1),
672 (3.5), 764 (3.51) and 882 (4.0) for these specific kernel files.
Hosted images use the name across releases.

`make check` passed. The surface self-test passed 10 checks covering native
resolution, a missing native export and the surface tables. The VMM WDM
test passed 231 checks, including the named binding and calls with a
service name and NULL, both returning STATUS_NOT_IMPLEMENTED. The MSVC
6.0 whole build passed. The image import check counted 116 imports for
WDMHOST.SYS and 78 for WINWDM.386, both within their lists.

Owed in guests: NT 3.51 and 4.0 late attachment on an IDE-only boot,
native class loading and drive assignment with a read and write compare,
and shared-image loading and IOS attachment on Windows 95.
