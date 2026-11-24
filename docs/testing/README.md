# Test records

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Records of test runs: what was run, on what, and what was read. A record carries no date; it names the commit it read and the versions of what it ran on (`AGENTS.md`, "Commits and tracked text"). A reading on an emulator is called that, and a single reading is called single.

The imported tree's own records are `src/qa/RESULTS.md` and `src/qa/evidence/`, read as they stand; every guest reading in them is on QEMU. They are brought into this folder as the phases of `docs/roadmap.md` take each system up.

- [readme-results.md](readme-results.md): the guest and host results the imported `README.md` stated, moved here word for word (roadmap question 14); every reading on QEMU.
- [import-and-host-tests.md](import-and-host-tests.md): the import checked against its `SHA256SUMS`; the tree's host tests (`make check`) before and after the text normalisation; the text check on the tree and on planted faults.
- [build-reproduction.md](build-reproduction.md): the NT kernel images, the class modules, the driver host and `HOSTCTL.EXE` built from source on a recorded toolchain and compared with `bin/` (roadmap task 0.7, in part).
- [wdmhost-bus-drivers.md](wdmhost-bus-drivers.md): design record 0003's host tests, import resolution and guest readings on QEMU of the driver host with child PDOs, filters, removal, restart and shutdown, and `rdcuxhci.sys` under it on NT 3.1, 3.5, 3.51 and 4.0; its evidence in [wdmhost-bus-drivers/](wdmhost-bus-drivers/).
- [vmm-stage-2.md](vmm-stage-2.md): the VMM images built again from source, the first stage's image byte for byte; the stage-2 services' host tests; the Windows 95 guest readings of design record 0004.
- [wdm-110-surface.md](wdm-110-surface.md): design record 0005's names, host tests and guest readings on QEMU: a driver that imports every name of WDM 1.10's `wdm.lib` on NT 3.1, 3.5, 3.51 and 4.0 and, with the names the VMM backend supplies, on Windows 95 OSR2.
- [import-lists.md](import-lists.md): `scripts/check-imports.py` and the lists of `scripts/imports` read on the images built from source and on `bin/`, on planted faults and against two other readers; the Makefile's `tree-check` on a fresh clone (roadmap task 0.4); host-only.
- [vmm-seh-load-check.md](vmm-seh-load-check.md): design record 0007's load check on the VMM backend: host tests, and a driver that stores at FS:[0] refused and allowed on Windows 95 OSR2, and what FS the VMM's calls and a hardware interrupt bring there, on QEMU.
- [nt-imported-readings.md](nt-imported-readings.md): the imported tree's readings of the NT kernel images and of the driver host on NT 3.1 to 4.0, brought from `src/qa/RESULTS.md` as they stand (roadmap task 4.1); nothing run again.
- [wdm-110-notify.md](wdm-110-notify.md): design record 0005's target device notification on the driver host (section 3.8) and design record 0006's level override (section 12): host tests and guest readings on QEMU on NT 3.1, 3.5, 3.51 and 4.0, with the host before the third part as the reading before; its evidence in [wdm-110-notify/](wdm-110-notify/) and [reported-levels/](reported-levels/).
- [vmm-file-services.md](vmm-file-services.md): the host tests of design record 0008, files for hosted drivers on Windows 95, and the surface they give the VMM backend; host only, the guest readings wait for the combined round.
- [win3x-imported-readings.md](win3x-imported-readings.md): the imported tree's readings of the VMM kernel images on Windows 3.00, 3.10, 3.11 and Windows for Workgroups 3.11, brought from `src/qa/RESULTS.md` as they stand (roadmap task 2.1); nothing run again.
- [vmm-win3x.md](vmm-win3x.md): design record 0009's host tests and guest readings on QEMU, single readings: the Windows 3.x platform, its settings, the device tree and the image reads by nested execution at `Init_Complete` on Windows 3.1 and Windows for Workgroups 3.11; on Windows 3.0 the same lines and a return to the MS-DOS prompt, as in a control boot; no driver started yet.
