# scripts/imports/systems

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The names each system gives an NT-format image, one folder per system, one name a line, sorted: what an import list's `# systems:` line holds its rows to (design record 0044, section 3.6). The original catalogs and their source hashes are recorded in `docs/testing/ndis-51-catalogs.md`.

| Folder | System | Files, and the module each stands for |
|---|---|---|
| `w95` | Windows 95 retail | `ndis.exp`: 186 names inferred from the name strings in `NDIS.VXD` (SHA-256 `f532d3c2869af149e21e842d19cc29f08918bc682959a938f1f74f5b9f66b874`). The registered export table adds `NDIS_BUFFER_TO_SPAN_PAGES` and `DbgBreakPoint` for 188 names total (design record 0151). |
| `w98fe`, `w98se`, `me` | Windows 98 first edition, second edition, Me | `ndis.exp` and `ntkern.exp` are inferred from name strings in `NDIS.VXD` and `NTKERN.VXD`. `ntoskrnl.exp` and `hal.exp` are module-qualified catalogs of names registered by the VxDs. The import check prefers these over `ntkern.exp`. |
| `w2k-rtm`, `w2k-sp1`, `w2k-sp3`, `w2k-sp4` | Windows 2000 and its service packs 1, 3 and 4 | `ndis.exp`, `ntoskrnl.exp`, `hal.exp` (the uniprocessor HAL), `usbd.exp`: the named exports of each file's export directory |
| `xp-x86`, `w2k3-x86`, `w2k3-x64`, `vista-x86`, `vista-x64` | Windows XP (x86), Windows Server 2003 (x86 and x64, also Windows XP x64), Windows Vista (x86, x64) | `ntoskrnl.exp` and `hal.exp`: the names of the import libraries of WDK 7.1 for that target (`lib/wxp/i386`, `lib/wnet/i386`, `lib/wnet/amd64`, `lib/wlh/i386`, `lib/wlh/amd64`), read by `scripts/kitlib-names.py`; the kit's view of the system, not a read of the system's own export directory (design record 0088, section 2). |
| `xp-x64` | Windows XP Professional x64 Edition SP2 | `hal.exp` and `ndis.exp` are described below. `ntoskrnl.exp` for the amd64 loader (`wdfldr.sys.amd64.allow`, held by `src/qa/wdfldr_image_test.py` against the `ntoskrnl.exp` of `xp-x64`, `w2k3-x64` and `vista-x64`; check-imports reads no amd64 image): the named exports of the export directory of `ntoskrnl.exe` (SHA-256 `0415fa7f9319bb0c57bea7d439a5b73244bb5838510631c18222fbd081c878c0`), expanded from `AMD64\NTOSKRNL.EX_` of the XP x64 SP2 installation disc (ISO SHA-256 `ace108a116ed33ddbfd6b7e2c5f21bcef9b3ba777ca9a8052730138341a3d67d`), 1509 names. The `ntoskrnl.exp` of `w2k3-x64` and `vista-x64` are resolver tables, not export directories: the WDK 7.1 import libraries `lib\wnet\amd64\ntoskrnl.lib` (SHA-256 `6f7b0823ffed3dc3d0a4f6123480b63e24ce92370a5c6a911bd0a971edb414ed`, 1498 names) and `lib\wlh\amd64\ntoskrnl.lib` (SHA-256 `4aa305588e60407834d9745fcf15648fee4f9a8193f5b7f2fc20eb1806f00471`, 1869 names). |

The XP x64 SP2 `hal.exp` and `ndis.exp` are the sorted named exports
of version 5.2.3790.3959 of `hal.dll` (63 names, SHA-256
`7b7671166cde8cbb8af9ede79d0c4cd38208f77a5b59e7ba661d839a870a101e`)
and `ndis.sys` (351 names, SHA-256
`584da0561f1e106830b4958510862b8520885257b9f67a10a192d6a5ee384d4e`).
Expand `amd64/hal.dl_` and `amd64/ndis.sy_` from the x64 SP2 update
KB914961 (Microsoft Update Catalog entry
`61afea92-508d-4e9f-bf41-72d5bccf4d41`, package SHA-256
`62c6f31edc47f5a00651a83b6fa6edc7b4245dcf693d9233b6d0a79e52a5a57a`).
Read the names from each PE export directory's name pointer table.
The same package's kernel matches the XP x64 SP2 kernel hash above.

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
