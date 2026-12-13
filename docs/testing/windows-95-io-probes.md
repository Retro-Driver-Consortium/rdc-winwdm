# Windows 95 I/O services: guest probes on retail and OSR2

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Readings of the Windows 95 I/O services of `WINWDM.386` (design record [0004](../design/0004-vmm-stage-2.md)) by a probe driver, `WKWWXIO.SYS` (`src/qa/wwx_io95.c`), loaded as a hosted driver. Every reading is on QEMU, a single reading per system; nothing here was read on a real machine.

## 1. Build read

The source commit is the branch head `ae1e9c48`. The `vmm` group was built and the import check of every `.386` image found no failed import.

| File | SHA-256 |
|---|---|
| `WINWDM.386` (release image) | `33052241cbfa0dc557e79f630e657014961257641b8cddbbf84ac6db1f1cecfc` |
| `WKWWXIO.SYS` | `bf9dd24712c213ad2bdd8ab72d8d090d8a0e70f3c9810c57610bea85a1cac7c8` |

## 2. Probes and the restart leg

The guest runs the thirteen probes (`shutdown-delete`, `timer-delete`, `dereference`, `async-direct`, `async-buffered`, `zw-events`, `object-security`, `current-process`, `volatile-key`, `device-registry-key`, `driver-registry-key`, `device-interface`, `invalidate-state`), shuts down, and starts again from the same disk. The restart leg checks that the volatile key made by the first run is gone (`volatile-key-gone`) and that the interface registration persisted (`interface-persist`, a REG_DWORD value). The reading also checks that only the one driver handled the shutdown pass and that no fatal exception or refused thread creation was logged.

| System | Result | Probes | Restart leg | Run time |
|---|---|---|---|---|
| Windows 95 retail | PASS, exit 0 | 13 of 13 | PASS | 396 s |
| Windows 95 OSR2 | PASS, exit 0 | 13 of 13 | PASS | 414 s |

Retail's registry editor refuses the boot floppy's MS-DOS 7.1, so the retail run imports the registry from the disk instead; the reading is otherwise the same.

## 3. Gateway aliasing legs

The gateway rig's aliasing legs (the `alias`, blocked-exit and recovery steps of record 0053, read through `STRMTEST.EXE`) failed on their first tries with "WDMKIT video transport unavailable": the rig had been given the release `WINWDM.386`, whose gateway does not advertise video until the guest ownership readings pass (`WK_GATE_VIDEO_TEST` builds only). The fault was the rig's, not the product's; the interface steps (`two`, `reuse`, `child`) passed throughout. The rig's evidence copy also dropped the subfolder files (a wrong backslash class in a regular expression), so the first failures left no guest output; both are corrected.

With the test-image `WINWDM.386` of the same build (`kitload/WINWDM.386`, SHA-256 `8035b194589b5a19738f26f1646197dd2e9aab429e3b67dbfd4c992b524d3aab`) and `STRMTEST.EXE`, `GATETEST.EXE`, `STREAM.SYS`, `WKSTRM.SYS` and `WKGATE.SYS` (unchanged since the earlier build), both systems print 17 PASS lines (two boots, the six commands, the batch end, the gateway start and seven capture checks) and no FAIL line:

| System | Result | PASS lines | Run time |
|---|---|---|---|
| Windows 95 retail | PASS, exit 0 | 17, no FAIL | 263 s |
| Windows 95 OSR2 | PASS, exit 0 | 17, no FAIL | 230 s |
