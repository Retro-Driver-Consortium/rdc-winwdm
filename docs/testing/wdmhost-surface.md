# The driver host against the WDM 1.0 surface, and what it gives beyond it

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Roadmap task 4.2: `WDMHOST.SYS`'s services measured against Phase 1's WDM 1.0 surface (design record 0022), and what it supplies beyond it, kept as found (question 6). Host only: a reading of the host's source and of each NT release's own export tables; no guest can show it, so none was run. Behaviour is not measured here: design record 0022, section 4.3, states it by name from the records it cites, the driver host's part under "The driver host, NT 3.1 to 4.0".

## 1. What was read

- The host's tables in `src/host/*.c` and `src/kernel/*.c` at this record's commit, read by `src/qa/host_resolve.py`'s `host_table`, and its order of resolution (`resolve`).
- The `NTOSKRNL.EXE` and `HAL.DLL` of NT 3.1, 3.5, 3.51 and 4.0 that `wdmhost-bus-drivers.md`, section 3, names by SHA-256; the same files, their hashes checked again.
- The surface: `wdm-10-surface/surface.csv` and `coverage.csv`, 320 names.

## 2. Against the WDM 1.0 surface

`python3 -I -B qa/vxd_export_tables.py cover <surface.csv> <exports> <out>`, from a copy of `src` under WSL 2 (Python 3), printed "floor 320: WINWDM.386 stage 2 315; WDMHOST.SYS nt31 320 (host 148), nt35 320 (host 93), nt351 320 (host 86), nt40 320 (host 42)", and the CSV it wrote is byte for byte `wdm-10-surface/coverage.csv`: every one of the 320 names is given on each of the four releases, by the system's own export or by the host's, the same as when design record 0022 measured it. The names given in part, and why, are record 0022's section 4.3; nothing here changes them.

## 3. Beyond the surface

A script outside this repository read the same tables and files (its output is `wdmhost-surface/beyond.csv`):

- **Kernel and HAL names:** the host's tables for `ntoskrnl.exe` and `hal.dll` hold 294 names; 168 of them are in the surface, and 126 are not. Each of the 126 resolves on every release; the host gives 123 of them on NT 3.1, 103 on NT 3.5, 94 on NT 3.51 and 77 on NT 4.0, the system's own export the rest. These include WDM 1.10 services covered by design record 0005 (among them work items, remove locks and callback objects), the names covered by design record 0003, section 3.9, HAL configuration calls, C run-time helpers, and other compatibility exports already present in the host's tables, including `IoGetAttachedDevice`, `PsGetVersion` and `IoCreateSystemThread`.
- **The class framework stand-ins:** 30 `PORTCLS.SYS` names, 5 `KS.SYS` names and 7 `USBD.SYS` names, from the host's own tables (`WhPortClsExports`, `WhKsExports`, `WhUsbdExports`); a `usbd.sys` file, where there is one, is used before the last table (design record 0024).
- **The WINUSB bridge:** `src/host/husb.c`, which gives a hosted driver USB devices of WINUSB's NT driver (`README.md`); it has no export table and is not counted.

All of it is kept as found: nothing is taken out, and nothing is added for this task.

## 4. Not read

- Behaviour, beyond what record 0022, section 4.3, already states.
- In a guest: nothing; a guest cannot show a count of names.
