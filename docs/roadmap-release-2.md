# Roadmap, release 2

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The tasks of release 2 and later, moved out of [roadmap.md](roadmap.md), which is release 1. Each keeps the number it had, so that the design records, the test records and the questions that cite "task N.M" stay right; the two files hold every task number once (`scripts/README.md`, "The two roadmaps"). The goal, the decisions, the phases at a glance and the open questions are in [roadmap.md](roadmap.md); a phase named here is that phase there, and a question number is a question of that file.

What release 2 holds, as the maintainers set it (maintainers: "Release 2 (Recommended)"; question 246): WDM 1.20 on every host, the Windows 3.x driver host once its own end is explained and the Windows 3.x NDIS layer, and the WPA and WPA2 supplicant; the supplicant, task 6.9, is since in release 1, the maintainers having brought it into the first release on Windows 95, 98, ME, NT 3.1 to 4.0 and 2000, and is in [roadmap.md](roadmap.md), its Windows 3.x form staying here with tasks 6.6 and 6.8 (design record 0036, section 3.14). The work already done on these tasks stays as recorded on their lines.

## Phase 1 - WDM 1.20

**Tasks:**

- [ ] 1.5 WDM 1.20, the level of Windows XP, the target, the same way, after 1.10. Release 2 (maintainers: "Release 2 (Recommended)"; question 246): not part of the first release.
  Begun, names only (`docs/testing/wdm-120-trivial-names.md`; question 316): the trivial names of the gap note (`docs/testing/wdm-120-ndis51-gap.md`) closed on both backends, 57 on `WINWDM.386` and 33 on `WDMHOST.SYS`, host-tested with altered copies, the lists of `docs/testing/wdm-120-surface/` updated; the nine names that third-party images import are among them. No host reports WDM 1.20, the moderate and hard names and every NDIS name are open, thirteen trivial names are deferred as moderate on one backend or both (question 316), and the images were not built and no guest was read. The task stays release 2 (question 246).
  Moderate names (`docs/testing/wdm-120-moderate-names.md`; questions 368 to 371): 15 of the VMM backend's 32 moderate names closed on `WINWDM.386` (the resource forms, the release for a thread and the owner pointer, `IoSetStartIoAttributes`, `IoReportTargetDeviceChangeAsynchronous`, the bug check callbacks, symbolic links opened by name, no object security, three exact security descriptor routines), none of the driver host's 14, each needing what the NT releases keep inside; and, outside the 1.20 library, the contiguous memory SpecifyCache pair the drivers import (both on `WDMHOST.SYS`, the free on `WINWDM.386`) and seven names WDMEX supplies, on `WINWDM.386`. Host-tested with 52 altered copies; the lists of `docs/testing/wdm-120-surface/` and the gap note updated. No host reports WDM 1.20; the nt, host, vmm and selftest groups were built and their imports checked; no guest was read. The task stays release 2 (question 246).

## Phase 2 - Windows 3.0 and 3.1x in 386 enhanced mode

**Tasks:**

- [ ] 2.3 Unchanged WDM 1.0 binaries started on each system through it, after Phase 1's gaps for this backend are closed. Release 2 (maintainers: "Release 2 (Recommended)"; question 246): not part of the first release. Since question 304 (maintainers): release 1 for Windows 3.1 and Windows for Workgroups 3.11, as an experimental driver host; Windows 3.0 once its own end is explained; the standard Windows 3.11 and the Windows 3.x USB stack that makes a device usable (class drivers' upper sides, a setup that writes `[WINWDM]`, the Windows 3.x NDIS of tasks 6.6 and 6.8) stay release 2. Begun: an unchanged driver of rdc-usb-windows, `rdcuxhci.sys`, started on Windows 3.1, Windows for Workgroups 3.11 and Windows 3.0 in QEMU, its controller and root hub started and a USB device enumerated, single emulator readings (`docs/testing/vmm-win3x.md`, section 9). Open: the standard Windows 3.11 (no base); Windows 3.0, which ends by itself after its drivers start, also with no `[WINWDM]` section; `PageUseAlign`; a driver from outside this project. Ticked when each system's reading is recorded.

## Phase 6 - NDIS 5 miniports beside each system's NDIS

**Tasks:**

- [ ] 6.6 Windows 3.0 in enhanced mode and plain Windows 3.1, which have no NDIS 3 (only real-mode NDIS 2), so that there is nothing to sit beside: decided (maintainers: "Full NDIS layer there") (question 12), carried by task 6.8.
- [ ] 6.8 The full NDIS layer for Windows 3.0 in 386 enhanced mode and plain Windows 3.1 only (maintainers: "Full NDIS layer there"; record 0002, section 5): a protected-mode NDIS layer of rdc-winwdm's own, since those systems have only real-mode NDIS 2, designed by its own record first: the NDIS version it presents, the protocols that run on it, how the NDIS 5 miniport host plugs into it, its coexistence with NDIS 2 drivers bound to the same adapter, and what it shares with the 3.1 translator of task 6.3; then its readings on both systems.
  What the supplicant needs of the Windows 3.0 and 3.1 layer, and the points this task's record must answer, with a proposed direction (an NDIS 3.1 protocol interface and a packet driver interface, the packet driver first): design record 0036, section 3.14; question 399, left to this task's record. Nothing built.
