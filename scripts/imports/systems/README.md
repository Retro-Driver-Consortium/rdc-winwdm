# scripts/imports/systems

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The names each system gives an NT-format image, one folder per system, one name a line, sorted: what an import list's `# systems:` line holds its rows to (design record 0044, section 3.6). The original catalogs and their source hashes are recorded in `docs/testing/ndis-51-catalogs.md`.

| Folder | System | Files, and the module each stands for |
|---|---|---|
| `w98fe`, `w98se`, `me` | Windows 98 first edition, second edition, Me | `ndis.exp` and `ntkern.exp` are inferred from name strings in `NDIS.VXD` and `NTKERN.VXD`. `ntoskrnl.exp` and `hal.exp` are module-qualified catalogs of names registered by the VxDs. The import check prefers these over `ntkern.exp`. |
| `w2k-rtm`, `w2k-sp1`, `w2k-sp3`, `w2k-sp4` | Windows 2000 and its service packs 1, 3 and 4 | `ndis.exp`, `ntoskrnl.exp`, `hal.exp` (the uniprocessor HAL), `usbd.exp`: the named exports of each file's export directory |

The First Edition `ndis50.exp` contains the additional names from
`WKN50F.SYS` (record 0044, section 3.3.2). Host checks use the union of
the native and supplemental NDIS catalogs for the First Edition
fixture and compare the supplement catalog with the generated export
definition. The provider's own imports use only the native catalogs.

For the 98-family `ntoskrnl.exp` and `hal.exp`, use
`docs/gap-analysis/wdm9x.csv` from rdc-usb-windows at commit
`2a11a8e14abe78f5cc057148170753436e867d18`, Git blob
`36904c256dd1d50307f95aa684bbff4fbd6f777f` (design record 0041,
section 2). Read the `98 FE`, `98 SE` and `ME` columns for
`w98fe`, `w98se` and `me` respectively. For each system and module,
select rows with the corresponding `module` (`ntoskrnl.exe` or
`hal.dll`) and a nonempty system cell other than `missing`. Write
the selected `name` values in ASCII order, one per line. The kernel
and HAL files contain 386 and 38 names for First Edition, 400 and 39
for Second Edition, and 406 and 39 for Me.
