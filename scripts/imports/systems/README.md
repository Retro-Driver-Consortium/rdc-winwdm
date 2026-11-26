# scripts/imports/systems

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The names each system gives an NT-format image, one folder per system, one name a line, sorted: what an import list's `# systems:` line holds its rows to (design record 0044, section 3.6). Where each came from, with each file's SHA-256, is `docs/testing/ndis-51-catalogs.md`.

| Folder | System | Files, and the module each stands for |
|---|---|---|
| `w98fe`, `w98se`, `me` | Windows 98 first edition, second edition, Me | `ndis.exp` for `ndis.sys`; `ntkern.exp` for both `ntoskrnl.exe` and `hal.dll`. **Inferred** from a run of name strings in `NDIS.VXD` and `NTKERN.VXD`, not read from an export directory |
| `w2k-rtm`, `w2k-sp1`, `w2k-sp3`, `w2k-sp4` | Windows 2000 and its service packs 1, 3 and 4 | `ndis.exp`, `ntoskrnl.exp`, `hal.exp` (the uniprocessor HAL), `usbd.exp`: the named exports of each file's export directory |
