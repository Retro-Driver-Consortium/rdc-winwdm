# Roadmap

The phases and tasks of the work, each with its state. A task is ticked only when its tests have been run and recorded in [testing/](testing/README.md) (`AGENTS.md`, "How work is done"). Tasks 0.1, 0.2 and 6.1 are ticked; tasks 0.3 and 0.4 are begun, each with a pointer to what has been done.

## The goal

WINWDM within the scope the maintainers set (`AGENTS.md`, "Purpose"):

- **WDM:** WDM 1.0 is the floor a release must complete; the target is WDM 1.20, the level of Windows XP, with 1.10 first, on every host: NT 3.1 to 4.0, Windows 95, and Windows 3.0 in 386 enhanced mode, 3.1 and Windows for Workgroups 3.11 (maintainers: "1.20 (XP) target, 1.10 first (Recommended)"). A host reports a level only once that level is implemented on it. At each level, a driver written to it builds from one source for both backends, and an unchanged driver binary of that level loads and runs on each host.
- **NDIS:** NDIS 5 miniports hosted beside each system's own NDIS 3.0 to 4.0, the target NDIS 5.1, the level of Windows XP, with 5.0 first (maintainers: "5.1 (XP) target, 5.0 first (Recommended)"); a host reports a level only once it is implemented. Beside each system's own NDIS (maintainers: "option B"), presented to it as miniports of its own version, Windows 95 first; on Windows 3.0 in enhanced mode and plain Windows 3.1, a protected-mode NDIS layer of rdc-winwdm's own (maintainers: "Full NDIS layer there").

What the imported tree already does is recorded, as found, in design record 0001; it reaches beyond WDM 1.0 in places (its targets 1.05 to 6.0, the driver host's WDM 1.10 services, PortCls and KS), kept as found (question 6).

## Decided

Decided by the maintainers and carried into the phases below. A decision is quoted where it was given in words, and its line is not changed.

For this repository:

- **The scope** (maintainers): WDM 1.0 on Windows 3.0 Enhanced mode through Windows 95 and NT 3.1 to 4.0, and NDIS 3.0 to 5.0, not present yet; WDM 1.0 is now the floor, the levels below the target.
- **The WDM level on every host** (maintainers: "1.20 (XP) target, 1.10 first (Recommended)"), after they asked "What is the highest we can go in terms of effort to reward ratio? Keep in mind we have to support Win 3.0 enhanced.": WDM 1.20, the level of Windows XP, as the target on NT 3.1 to 4.0, Windows 95, and Windows 3.0 in 386 enhanced mode, 3.1 and Windows for Workgroups 3.11; 1.10 first, because the rdc-usb drivers need it; each level reported only once it is implemented. The backend work is the same at every level, and the additions are mostly portable library code. WDM 1.0 stays the floor a release must complete (Phase 1, tasks 1.4 and 1.5).
- **The NDIS level hosted** (maintainers: "5.1 (XP) target, 5.0 first (Recommended)"): NDIS 5.1, the level of Windows XP, as the target, 5.0 first, each level reported only once it is implemented; beside each system's own NDIS, Windows 95 first, a full layer on Windows 3.0 and plain 3.1 (Phase 6).
- **A WPA and WPA2 supplicant** (maintainers: "Plan it now"), after they asked "Is this supplicant program universal?" and were told: one supplicant serves every NDIS 5.1 Wi-Fi driver that implements the WPA OIDs, through the standard 802.11 OIDs; wpa_supplicant's NDIS backend, under the BSD licence, is the candidate; each system needs a small path to the driver (a protocol driver and a Win32 program on NT and Windows 95, a form inside the driver on Windows 3.x, which has no Win32); WPA2 is the ceiling, and a WEP-only driver cannot do WPA (task 6.9; question 18).
- **The supplicant's base** (maintainers: "wpa_supplicant (Recommended)"), the option reading "Mature, already has the NDIS 802.11 backend; port its per-system path.": wpa_supplicant, its NDIS 802.11 backend, its per-system path ported; its notices kept and its provenance recorded in `docs/legal-provenance.md` (question 18, task 6.9).
- **WPA3** (maintainers: "WPA2 + transition mode only (Recommended)"), the option reading "Supplicant targets WPA/WPA2; docs say WPA3-only networks are out of reach with hosted XP-era drivers, and transition-mode networks work over WPA2.", the reason given them: WPA3 needs SAE and management frame protection (802.11w) in the driver and its firmware, and the NDIS 5.1 802.11 interface and the drivers of Windows XP's era have neither. So the supplicant targets WPA and WPA2; a WPA3-only network cannot be joined through a hosted driver; a network in WPA3 transition mode is joined over WPA2 (task 6.9).
- **WINWDM's authors** (maintainers: "Winwdm initial idea came from yeokm1. Coauthored by yeokm1 and ages2001."): the initial idea from yeokm1; coauthored by yeokm1 and ages2001; the copyright holder stays the Retro Driver Consortium (question 10).
- **The installer's choice** (maintainers: "WINWDM installer needs to give users a choice whether to install the NDIS, if they install NDIS, whether to install the supplicant as well"): NDIS is an optional component, the supplicant offered only with it (task 7.4).
- **The licence** (maintainers: "WINWDM license is meant to GPL 2 or later. Please change it"): the code under the GNU General Public License version 2 or (at your option) any later version, SPDX `GPL-2.0-or-later`; `LICENSE` holds the text of version 2, `README.md`, "License", the statement. The tree arrived under the MIT License ("Copyright (c) 2026 WINWDM contributors"), which the first commit of `main` keeps; the third-party notices in `licenses/` are kept as they are.
- **The blanket agreement covers this repository** (maintainers: "Yes, covers rdc-winwdm (Recommended)") (question 11).
- **`bin/` stays until the build reproduces** (maintainers: "Keep until build reproduces (Recommended)") (question 1): then it is removed and each release is recorded in `releases/` (tasks 0.7 and 0.11).
- **A full NDIS layer on Windows 3.0 in enhanced mode and plain Windows 3.1** (maintainers: "Full NDIS layer there") (question 12): there alone, rdc-winwdm provides a protected-mode NDIS layer of its own (task 6.8).
- **The documents' licence** (maintainers: "CC BY 4.0 (Recommended)") (question 7): CC BY 4.0, `LICENSE-docs.md`, the Retro Driver Consortium as the holder.
- **Questions 2 to 6, 8, 9 and 13 to 15** (maintainers: "Accept all (Recommended)"): each takes the recommendation given with it ("Open questions").
- **NDIS: Windows 95 first** (maintainers: "Windows 95 (Recommended)"): the NDIS 3.1 VxD translator (task 6.3) is the first host (Phase 6).
- **The WDM version `WDMHOST.SYS` reports on NT 3.1 to 4.0** (maintainers: "Report 1.10 (Recommended)"): 1.10; WDM 1.0 stays the minimum a release must complete (task 4.2).
- **Windows 95 with Microsoft's USB supplement** (maintainers: "Bypass: own loader (Recommended)"): `WINWDM.386` loads drivers by its own loader on every Windows 95, with or without the supplement's `NTKERN.VXD` (task 3.2).
- **USBNT's licence** (maintainers: "Yes, USBNT too (Recommended)"): USBNT 1.3 and WINUSB's `src/nt` are GPL-2.0-or-later, so their code may come in with its provenance recorded (`docs/legal-provenance.md`).
- **The WINUSB bridge beside a hosted host controller driver** (maintainers: "Either, never both on one controller (Recommended)"): the bridge stays; one controller is driven by one stack only (task 4.4).
- **NT service keys** (maintainers: "rdc-usb-windows installer writes them (Recommended)"): rdc-usb-windows's installer writes the keys `WDMHOST.SYS` reads; `WDMHOST.SYS` documents the form it expects (task 4.5).
- **The copyright holder** (maintainers: "Yes, Retro Driver Consortium (Recommended)"): the Retro Driver Consortium, in `README.md`'s line and in every file written new here, in the SPDX form of `src/mmdrv/wdmwave.c` (questions 7 and 10).
- **NDIS beside each system's own NDIS** (maintainers: "option B"), put to them as how rdc-winwdm's NDIS 5 support should relate to each system's own NDIS, with option A "replace each system's NDIS (rdc-winwdm provides the whole NDIS layer; full MAC drivers and 95's binary VxD drivers would need reimplementing)" and option B "sit beside the system's NDIS: rdc-winwdm hosts NDIS 5 miniports and presents each to the system as an ordinary miniport of the system's own NDIS version (an NDIS 3.1 VxD miniport on 95 and Windows for Workgroups 3.11, an NDIS 3.0/3.5/4.0 miniport on NT 3.1-4.0), translating calls; NDIS 3.0/4.0 miniports, full MAC drivers and 95's VxD drivers keep loading through the system's own NDIS untouched; protocols unchanged". Carried by Phase 6 and design record 0002.

Decided for every RDC repository (rdc-usb-windows `docs/roadmap.md`, "Decided for every RDC repository", and the decisions it points to), as they bear here:

- **Toolchains:** "Each part keeps its source project's toolchain".
- **Dates and tags** (maintainers: "Don't cite upstream tag anywhere. Just use the repos as-is. Year can keep 2026. Anywhere else no dates.").
- **Documents count as source** for the text rule (maintainers: "Docs count as source").
- **Blanket agreement: existing and future** (maintainers: "Existing and future"): every `AGENTS.md` draft and design record, and every record written later once an independent review agrees it. It covers this repository (maintainers: "Yes, covers rdc-winwdm (Recommended)") (question 11).

The licence statement "GPL-2.0-or-later" for the code of the RDC repositories, and CC BY 4.0 for their documents, is decided for the RDC USB repositories; this repository's code now has the same statement (above). How the documents and new files are stated here is question 7.

## The phases at a glance

| Phase | What | Depends on |
|---|---|---|
| 0 | Foundations: the import recorded, the rules, the checks, the provenance | none |
| 1 | WDM 1.0 defined and measured against what exists | 0 |
| 2 | Windows 3.0 and 3.1x in 386 enhanced mode, the VMM backend | 1 |
| 3 | Windows 95, the VMM backend | 1 |
| 4 | Windows NT 3.1 to 4.0, the NT backend and the driver host | 1 |
| 5 | The class modules: PortCls, KS, USBD | 4 |
| 6 | NDIS 5 miniports beside each system's NDIS | 0; 2, 3 and 4 for their hosts |
| 7 | The first release from this repository | 1 to 4; 6 as the maintainers decide |

## Phase 0 - Foundations

**Aim:** the repository can take work: the import recorded as placed, its rules, layout and checks written, its sources and their licences recorded.

**Tasks:**

- [x] 0.1 `AGENTS.md` agreed, under the maintainers' blanket decision (maintainers: "Yes, covers rdc-winwdm (Recommended)"), question 11. Done: see `AGENTS.md`, agreed as it stood at the merge into `dev`, the independent review held before the standards were merged into `dev` agreeing.
- [x] 0.2 The tree imported as the maintainers placed it, byte for byte, as the first commit of `main`, and checked against its `SHA256SUMS`. Done: every one of its 295 entries matches; 15 files other than `SHA256SUMS` itself are not listed in it (`docs/testing/import-and-host-tests.md`).
- [ ] 0.3 `docs/legal-provenance.md`: what is original, what is third-party, what the built files carry, the declarations taken from other projects, the evidence's third-party captures. Begun: see `docs/legal-provenance.md`, with the licence changed to GPL-2.0-or-later at the maintainers' decision; questions 7, 9 and 10; questions 16 and 17 answered (`src/mmdrv/wdmwave.c`'s notice; the Open Watcom runtime, task 0.10).
- [ ] 0.4 The checks run by the build: the text rule (ASCII, CRLF, no control byte but TAB, CR and LF) and an explicit list of the imports each binary may use. Begun: `scripts/check-text.py`, with its self-tests and its exceptions (question 4), run by hand (`docs/testing/import-and-host-tests.md`); not yet run by the Makefile or `src/installer/cloud-build.sh`. The import list: the tree's `src/qa/check_nt_imports.py` read and taken up or replaced.
- [ ] 0.5 The text normalised where that changes no meaning. Begun: line endings to CRLF in the working tree but for the files the build or a host needs with LF (eight, seven since `SHA256SUMS` left tracking), and the typographic punctuation of `README.md`, `src/qa/RESULTS.md` and one evidence file in ASCII; `make check` passing before and after. Not ticked until question 4 is answered.
- [ ] 0.6 The layout decided: `SHA256SUMS` no longer tracked (question 2, decided (maintainers: "Accept all (Recommended)"); done: it is kept in the first commit of `main` and ignored by `.gitignore`), and where tests and evidence live (question 15); `bin/` is decided (maintainers: "Keep until build reproduces (Recommended)"): it stays until the build reproduces from source (task 0.7), then task 0.11 removes it.
- [ ] 0.11 Once task 0.7 has reproduced every file of `bin/` from source (maintainers: "Keep until build reproduces (Recommended)"): `bin/` removed from `dev` by one commit, a `releases/` folder made that records what each release contained (each file's name and SHA-256, as rdc-usb-windows's `releases/` does), the imported tree's `bin/` recorded there as the first entry, and `README.md`, "Install", pointed at the release in wording the maintainers approve.
- [ ] 0.7 The build reproduced from source on a recorded toolchain, each tool with its version and source, every output compared with `bin/` as placed (`README.md`, "Build on Linux"; `src/qa/check_media.py`). The README names two toolchains, "MinGW-w64 headers 12, GCC 14, NASM 2.16.03" for its tested build and "GCC 13 and MinGW-w64 11 headers" for the distributions in `bin/`; which one is recorded is part of this task.
- [ ] 0.8 A test plan: for each target system, the guests and the readings, and which are on an emulator.
- [ ] 0.9 The names: the RDC prefix or not (question 3); each output name checked for collisions with system files before it is chosen.
- [ ] 0.10 The Win16 and Win32 programs (`WIN3` and `NT3` Setup, Info and Uninstall, `NTSVC.EXE`, `KITCHK.EXE`, `HOSTCTL.EXE`, `WDMWAVE.DLL` where it links it, and the QA programs) rebuilt without Open Watcom's runtime (maintainers: "Rebuild without it (Recommended)"; question 17), as rdc-usb-dos writes its own helpers: a design record first, listing each program's calls into the runtime (in `src/gui`, `<stdio.h>`, `<string.h>`, `<direct.h>` and `<dos.h>`, among others) and what replaces each, the Win16 start-up included; each rebuilt program checked to link nothing of Open Watcom's library and read on its guests; GCC's runtime library notice added to `licenses/` for `WDMHOST.SYS`'s `libgcc`. Not begun: the build host has no Open Watcom for Linux, and the work is not a small change.

**Depends on:** none.

**Exit:** questions 2 to 4 and 7 answered; tasks 0.10 and 0.11 done; the text check stops a build on a planted fault; the build reproduced (task 0.7).

## Phase 1 - WDM 1.0 defined and measured, then 1.10 and 1.20

**Aim:** what WDM 1.0, the floor, is, as a list a fresh clone can check, and what each backend supplies of it; then the levels above it, 1.10 first and 1.20 the target (maintainers: "1.20 (XP) target, 1.10 first (Recommended)").

**Tasks:**

- [ ] 1.1 The WDM 1.0 surface written down from a named source: the names Windows 98 first edition's `NTKERN.VXD` exports for WDM drivers and the WDM 1.0 DDK's `wdm.h`, each with its SHA-256 in `docs/references/README.md`. The tree's `src/qa/wdm_coverage.py` and its evidence `wdm-surface.csv` and `wdm-classification.csv`, read against the reference the README names (`wdm.h` of the WDK 10.0.28000.2526 package, WDM 6.0), are read first.
- [ ] 1.2 Each backend's coverage of that surface: implemented, implemented in part (with what is missing), not implemented, not possible on that system.
- [ ] 1.3 The gaps closed, each by a design record, with host tests where the logic can run on the build host.
- [ ] 1.4 WDM 1.10 on every host (NT 3.1 to 4.0, Windows 95, Windows 3.0 in 386 enhanced mode, 3.1 and Windows for Workgroups 3.11): its surface written down from a named source as task 1.1, each backend's coverage, the gaps closed; a host reports 1.10 only once it is implemented there. First, because the rdc-usb drivers need it. The driver host on NT already reports 1.10 (task 4.2).
- [ ] 1.5 WDM 1.20, the level of Windows XP, the target, the same way, after 1.10.

**Depends on:** 0.

**Exit:** the surface and the coverage recorded; every gap has a record or is marked not possible with its reason.

## Phase 2 - Windows 3.0 and 3.1x in 386 enhanced mode

**Aim:** WDM 1.0 drivers, from source and unchanged, on Windows 3.0, 3.1, 3.11 and Windows for Workgroups 3.11 in 386 enhanced mode, through the VMM backend.

**Tasks:**

- [ ] 2.1 The kernel image's readings on each system brought into `docs/testing/` from `src/qa/RESULTS.md` as they stand, with what was read named.
- [ ] 2.2 A client for the VMM backend's PE loader on Windows 3.x ("Windows 3.1 has no client for the loader yet", `README.md`), designed by a record.
- [ ] 2.3 Unchanged WDM 1.0 binaries started on each system through it, after Phase 1's gaps for this backend are closed.

**Depends on:** 1.

**Exit:** an unchanged WDM 1.0 driver read starting and doing I/O on each of the four systems, the readings recorded as emulator or machine readings.

## Phase 3 - Windows 95

**Aim:** the same on Windows 95, retail and OSR2.

**Tasks:**

- [ ] 3.1 The kernel image's readings and the PE loader's first stage (`src/qa/evidence/vmm-pe-loader.txt`) brought into `docs/testing/`.
- [ ] 3.2 The loader's second stage: Plug and Play resources, interrupts through VPICD, DPCs, timers and events on the VMM backend, as `README.md`, "WDM driver images on Windows 95 and 98 (first stage)", lists what is still needed; designed by a record. On every Windows 95, with or without the `NTKERN.VXD` of Microsoft's USB supplement, `WINWDM.386` loads drivers by this loader of its own and does not use the supplement's (maintainers: "Bypass: own loader (Recommended)").
- [ ] 3.3 Unchanged WDM 1.0 binaries started on both editions.

**Depends on:** 1.

**Exit:** as Phase 2, on Windows 95 retail and OSR2.

## Phase 4 - Windows NT 3.1 to 4.0

**Aim:** the same on NT 3.1, 3.50, 3.51 and 4.0, through the NT backend and the driver host.

**Tasks:**

- [ ] 4.1 The readings of the kernel image and of `WDMHOST.SYS` brought into `docs/testing/` as they stand; the host's readings on NT 3.50 and 3.51, which `README.md` says were not run, taken.
- [ ] 4.2 The host's services measured against Phase 1's WDM 1.0 surface, and what it supplies beyond it (WDM 1.10 services, PortCls, KS, the WINUSB bridge) kept as found (question 6). The host reports WDM 1.10 (maintainers: "Report 1.10 (Recommended)"); WDM 1.0 stays the minimum a release must complete.
- [ ] 4.3 Unchanged WDM 1.0 binaries started on each release.
- [ ] 4.4 The WINUSB bridge kept beside hosted host controller drivers, either one on a controller, never both (maintainers: "Either, never both on one controller (Recommended)"): how the host keeps a controller to one stack, designed by a record and read.
- [ ] 4.5 The service keys `WDMHOST.SYS` reads on NT, documented: the key form it expects (the service, the `Drivers` key, each driver's values, `PortQuirks`, the interfaces), for rdc-usb-windows's installer to write (maintainers: "rdc-usb-windows installer writes them (Recommended)"); in a user document under `docs/using/`.

**Depends on:** 1.

**Exit:** as Phase 2, on the four NT releases.

## Phase 5 - The class modules

**Aim:** the optional `PORTCLS.SYS`, `KS.SYS` and `USBD.SYS` and the driver host's PortCls and KS, as far as the scope needs them.

**Tasks:**

- [ ] 5.1 What WDM 1.0 drivers in the scope need of each module, from Phase 1; the rest kept as found.
- [ ] 5.2 The modules' readings brought into `docs/testing/` as they stand.

**Depends on:** 4.

**Exit:** set by the maintainers with question 6.

## Phase 6 - NDIS 5 miniports beside each system's NDIS

**Aim:** NDIS 5 miniports hosted by rdc-winwdm and presented to each system as an ordinary miniport of the system's own NDIS version, translating calls, as decided (maintainers: "option B"). NDIS 3.0 and 4.0 miniports, full MAC drivers and Windows 95's VxD drivers keep loading through the system's own NDIS, untouched; protocols are unchanged. On Windows 3.0 in 386 enhanced mode and plain Windows 3.1, which have only real-mode NDIS 2, a protected-mode NDIS layer of rdc-winwdm's own (maintainers: "Full NDIS layer there"; task 6.8).

Order (maintainers: "Windows 95 (Recommended)"): Windows 95 first, through the NDIS 3.1 VxD translator (task 6.3), then Windows for Workgroups 3.11 on the same translator, then the NT translators (task 6.4).

Levels (maintainers: "5.1 (XP) target, 5.0 first (Recommended)"): NDIS 5.0 first, then 5.1, the target; a host reports a level only once it is implemented.

**Tasks:**

- [x] 6.1 Design record 0002 agreed. Done: `docs/design/0002-ndis-beside-the-system.md`, agreed under the blanket decision (maintainers: "Yes, covers rdc-winwdm (Recommended)"), the independent review held before the standards were merged into `dev` agreeing.
- [ ] 6.2 The NDIS 5 miniport host: loading an NDIS 5 miniport, the `NdisM` services it imports, its handlers, one host for every system, over WINWDM's backends.
- [ ] 6.3 The translator to NDIS 3.1 VxD miniports, for Windows 95 and Windows for Workgroups 3.11; the first host (maintainers: "Windows 95 (Recommended)").
- [ ] 6.4 The translators to NT's NDIS: 3.0 (NT 3.1), 3.5 (NT 3.50 and 3.51) and 4.0 (NT 4.0); one translator per host NDIS version, sharing what the versions share.
- [ ] 6.5 What cannot pass through, designed: NDIS 5 Plug and Play and power events on hosts that have none, and the other NDIS 5 features a host version lacks (record 0002, section 4).
- [ ] 6.6 Windows 3.0 in enhanced mode and plain Windows 3.1, which have no NDIS 3 (only real-mode NDIS 2), so that there is nothing to sit beside: decided (maintainers: "Full NDIS layer there") (question 12), carried by task 6.8.
- [ ] 6.7 The readings: an NDIS 5 miniport's traffic through each system's own protocols, on each host version.
- [ ] 6.8 The full NDIS layer for Windows 3.0 in 386 enhanced mode and plain Windows 3.1 only (maintainers: "Full NDIS layer there"; record 0002, section 5): a protected-mode NDIS layer of rdc-winwdm's own, since those systems have only real-mode NDIS 2, designed by its own record first: the NDIS version it presents, the protocols that run on it, how the NDIS 5 miniport host plugs into it, its coexistence with NDIS 2 drivers bound to the same adapter, and what it shares with the 3.1 translator of task 6.3; then its readings on both systems.
- [ ] 6.9 A WPA and WPA2 supplicant, designed alongside the NDIS 5.1 host by a record of its own (maintainers: "Plan it now"): one supplicant for every NDIS 5.1 Wi-Fi driver that implements the WPA OIDs, through the standard 802.11 OIDs; WPA2 the ceiling, a WEP-only driver unable to do WPA; on each system a small path to the driver: a protocol driver and a Win32 program on NT 3.1 to 4.0 and Windows 95, a form inside the driver on Windows 3.0, 3.1 and Windows for Workgroups 3.11, which have no Win32. Its base is wpa_supplicant (maintainers: "wpa_supplicant (Recommended)"; question 18): its NDIS 802.11 backend taken, its per-system path ported, its notices kept and its provenance recorded in `docs/legal-provenance.md` in the commit that brings it. Its ceiling is WPA2 (maintainers: "WPA2 + transition mode only (Recommended)"): a WPA3-only network cannot be joined, since WPA3 needs SAE and management frame protection (802.11w) in the driver and its firmware, and the NDIS 5.1 802.11 interface and the drivers of Windows XP's era have neither; a network in WPA3 transition mode is joined over WPA2. The user documents say so. Installed only with NDIS (task 7.4).

**Depends on:** 0; Phases 2, 3 and 4 for the backends each translator runs on.

**Exit:** an unchanged NDIS 5 miniport read passing traffic through the system's own protocols on Windows for Workgroups 3.11, Windows 95 and each NT release, the system's own NDIS drivers still loading beside it; and through rdc-winwdm's own NDIS layer on Windows 3.0 and plain Windows 3.1 (task 6.8).

## Phase 7 - The first release from this repository

**Aim:** a release cut by a maintainer from `dev`, with what it contains recorded.

**Tasks:**

- [ ] 7.1 What the release contains, decided by the maintainers.
- [ ] 7.2 Its binaries in a release and its contents recorded in `releases/` (task 0.11, question 1 decided), and where its checksums live (question 2).
- [ ] 7.3 The user documents say what the software does, the test results moved to `docs/testing/` (question 14; maintainers: "Accept all (Recommended)"). Begun: `README.md`'s results moved to `docs/testing/readme-results.md`; its new pointer sentence is a draft for the maintainers.
- [ ] 7.4 The installer's components (maintainers: "WINWDM installer needs to give users a choice whether to install the NDIS, if they install NDIS, whether to install the supplicant as well"): WDM alone installs when NDIS is not chosen; the NDIS layer (Phase 6, tasks 6.2 to 6.4 and 6.8) is an optional component, offered on every system where it applies; the WPA supplicant (task 6.9) is offered only when NDIS is chosen and depends on it; removing NDIS removes the supplicant. Designed with `src/gui`'s and `desktop.nsi`'s wizards; the wording a draft for the maintainers.

**Depends on:** 1 to 4; 6 as the maintainers decide.

**Exit:** the maintainers cut it.

## Open questions

Each is for the maintainers; the possible answers are listed with a recommendation. An answered question keeps its number and carries the maintainers' answer, quoted. A phase that names a question does not close before it is answered.

1. **Whether `bin/` stays tracked.** The imported tree tracks 31 built files in `bin/` (kernel images, installers, SDK archives, the floppy image, the INF); `README.md`, "Install", points users at `bin/WINWDM.IMA`. None of rdc-usb-core, rdc-usb-windows, rdc-usb-dos and rdc-usb-class-drivers tracks a build output: each ignores its output folders and binary extensions, and rdc-usb-windows records what each release contained in `releases/`. (a) Keep `bin/` tracked as placed until the build is reproduced from source (task 0.7), then remove it from `dev` by one commit, record each release's files and SHA-256 in a `releases/` folder, and point `README.md` at the release; (b) remove it from `dev` now; (c) keep it tracked, refreshed by `src/installer/release.py` at each release. **Recommended: (a)**: nothing is lost before the build is shown to reproduce it, and the end state matches the other RDC repositories. **Decided** (maintainers: "Keep until build reproduces (Recommended)"): (a); `bin/` stays until task 0.7 reproduces it from source, then task 0.11 removes it and records each release in `releases/`.
2. **Whether `SHA256SUMS` stays tracked.** It is the listing `src/installer/release.py` writes into the release archive. It lists 295 files, each matching the import, and leaves out 15 files of the tree besides itself; since the normalisation, every converted file on `dev` differs from its line. (a) Stop tracking it on `dev`; `release.py` keeps writing it into each archive; the import's own check is recorded in `docs/testing/import-and-host-tests.md`; (b) keep it and regenerate it with every change; (c) keep it unchanged as the record of the import. **Recommended: (a).** **Decided** (maintainers: "Accept all (Recommended)"): (a): `SHA256SUMS` is no longer tracked; `release.py` keeps writing it into each archive. Done: it is kept in the first commit of `main` and ignored by `.gitignore`.
3. **An RDC prefix for names.** The RDC USB repositories name their output files `rdcu...` within 8.3 and their settings `RdcUsb...`. Here: `WINWDM.SYS`, `WINWDM.386`, `W100` to `W130`, `WDMHOST.SYS`, `HOSTCTL.EXE`, `WDMWAVE.DLL`, `KITCHK.EXE`, the service `WDMHOST`, the setting `PortQuirks`, the SDK's `Wk`/`WK_` identifiers, and the stand-ins `PORTCLS.SYS`, `KS.SYS`, `USBD.SYS`, which must keep the framework's names. (a) Keep WINWDM's names, the product being WINWDM; (b) an RDC prefix for output files and settings (for example `rdcw...`), within 8.3 and after a collision check, the stand-ins and the SDK's identifiers unchanged; (c) (b) and the identifiers too. **Recommended: (a)**: WINWDM is its own product and its SDK's names are an interface drivers are built against; nothing is renamed until this is answered. **Decided** (maintainers: "Accept all (Recommended)"): (a): WINWDM's names are kept; nothing is renamed.
4. **The LF files under the CRLF rule.** The build runs on a Linux host and relies on LF in eight files: `SHA256SUMS` (written so), `src/installer/DISK.TXT` and `src/installer/QEMUAUD.INF` (`mkmedia.sh` and the Makefile add a CR to each line; a CRLF source would give CR CR LF), the two shell scripts and the two Python scripts with a `#!` line (run directly by a Linux host), `src/installer/nsis-i386.patch` (applied to NSIS's LF source). (a) Keep the eight as named exceptions, as now; (b) CRLF everywhere, with a launcher that gives `sh` the lines without CR, as rdc-usb-dos does for its `build.sh`, and the Makefile and `mkmedia.sh` changed to add no second CR, by a design record; (c) as (a) for now and (b) once the build is reproduced (task 0.7). **Recommended: (c).** **Decided** (maintainers: "Accept all (Recommended)"): (c): the LF files stay named exceptions until the build is reproduced (task 0.7); then (b) may be taken up by a record. Seven since `SHA256SUMS` left tracking.
5. **Dates, labels and paths in the imported text.** Not changed by the normalisation; listed here. Dates: `src/qa/evidence/host-es1370-nt4.txt` line 188, `host-nt31-start.txt` line 2, `host-winmm-nt.txt` line 2, `host-winmm-wavecyclic.txt` line 2, `vmm-pe-loader.txt` lines 1 and 2, each giving the day a reading was taken. Labels of who ran a reading: "worker WD2" and "worker WD3" in those files and in `src/qa/RESULTS.md`'s headings "Rebuilt distribution (worker WD2)" and "PE loader in the VMM backend (WD3)", and "WINAUDIO agent" in `host-nt31-start.txt` line 11. Paths: the default `/workspace/.wdm-tools` in `src/installer/cloud-build.sh` line 5 and `src/qa/qemu_guest.py` line 37 (code), with `README.md`'s "the provisioned cloud workspace"; `/tmp/winwdm-surface.csv` and the `/path/to/...` placeholders in `src/qa/RESULTS.md` line 142. No machine's home path, drive path or host name was found. (a) Take the dates and labels out of `RESULTS.md` and the evidence by one commit of text only, leave the code's default path until a record changes it; (b) leave the imported records as they stand, the rules applying to new text; (c) (a) and the code's default too. **Recommended: (a).** **Decided** (maintainers: "Accept all (Recommended)"): (a): the dates and the labels of who ran a reading taken out of the evidence and `src/qa/RESULTS.md` by one text-only commit; the code's default path left. Done. "The WINAUDIO agent" in `host-nt31-start.txt`, which names the guest test program the reading used, was left.
6. **The scope and what goes beyond it.** The scope is WDM 1.0 (maintainers). The imported tree's reference is WDM 6.0 (`README.md`, first paragraph), its default target 6.0, five more targets 1.00 to 1.30, its driver host supplying WDM 1.10 services, PortCls and KS, and its guests include Windows 98 first edition and ReactOS. (a) Keep all of it as found; WDM 1.0 is what a release must complete, the rest is neither extended nor removed until asked; (b) narrow the tree to WDM 1.0 and the in-scope systems; (c) widen the scope to what the tree does. **Recommended: (a).** **Decided** (maintainers: "Accept all (Recommended)"): (a): the tree is kept as found; WDM 1.0 is the floor a release must complete.
7. **The licence statement of documents and new files.** The copyright part is answered (question 10): the copyright holder of `README.md`'s line and of every file written new here is the Retro Driver Consortium (maintainers: "Yes, Retro Driver Consortium (Recommended)"), the option put to them being that `README.md` and every new file name the Retro Driver Consortium as the copyright holder, matching `src/mmdrv/wdmwave.c`. A new source file's notice, in its opening comment, is the form of `wdmwave.c`: "Copyright (c) 2026 Retro Driver Consortium." and "SPDX-License-Identifier: GPL-2.0-or-later"; where a file has a named original author, the first line also names that author, as "Copyright (c) 2026 Retro Driver Consortium. Original author: ages2001." does in `wdmwave.c`, the form agreed in the rdc-usb repositories. The documents' licence is answered below. As first put (history): The code is GPL-2.0-or-later (maintainers: "WINWDM license is meant to GPL 2 or later. Please change it"), with the line "Copyright (c) 2026 WINWDM contributors" carried from the MIT `LICENSE` into `README.md`, "License"; no source file but `src/mmdrv/wdmwave.c` carries a notice (question 16). The RDC USB repositories state CC BY 4.0 for their documents in `LICENSE-docs.md` and put the line "Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng." in their `README.md` and new files. (a) As the RDC USB repositories: CC BY 4.0 for the documents in a `LICENSE-docs.md`, and the copyright line the maintainers give for `README.md` and new files; (b) GPL-2.0-or-later for the documents too, new files carrying no notice of their own, as the imported files; (c) (a) for the documents, new files as (b). **Recommended: (a)**, the form the decision for the code already follows; the documents written by the standards (`AGENTS.md`, `docs/`) carry no notice until this is answered. **Decided** (maintainers: "CC BY 4.0 (Recommended)"): (a), the documents under CC BY 4.0 in `LICENSE-docs.md`, in the rdc-usb repositories' form, with the Retro Driver Consortium as the holder.
8. **The toolchain beside the other RDC repositories' rules.** Each part keeps its toolchain (decided for every RDC repository), and WINWDM's is a Linux cross build: MinGW-w64 GCC and binutils, NASM, JWlink, Open Watcom 2 for Linux, NSIS 3.11 built from source with `nsis-i386.patch`, mtools, Python 3 with Pillow for the artwork. Three of the other repositories' coding rules read differently here: "no C runtime library in driver or core code" (the driver host links `-lgcc` and supplies "C runtime names" to hosted drivers, `README.md`); building with MSVC 6.0 and the DDKs (not used here); and the import lists checked by the build (task 0.4). (a) Keep WINWDM's toolchain and its runtime as they are, the coding rules here written as `AGENTS.md` has them; (b) move toward the other repositories' kits; (c) keep the toolchain and take `-lgcc` out by a record. **Recommended: (a).** **Decided** (maintainers: "Accept all (Recommended)"): (a): WINWDM's toolchain is kept (MinGW-w64, JWlink, NSIS, and Open Watcom for building only); the rebuild without Open Watcom's runtime of question 17 (task 0.10) stands.
9. **Third-party captures in the evidence.** `src/qa/evidence` tracks 47 screenshots of Microsoft Windows and ReactOS guests and a 89-byte capture of QEMU keyboard reports (`hid-keyboard.bin`); `README.md`, "License", says "Windows guest screenshots document interoperability". The other RDC repositories track no third-party binary. (a) Keep them as the tree's evidence, recorded in `docs/legal-provenance.md`; (b) move them to a git-ignored folder with their SHA-256 recorded; (c) keep the text evidence only. **Recommended: (a).** **Decided** (maintainers: "Accept all (Recommended)"): (a): the screenshots and the capture are kept, recorded in `docs/legal-provenance.md`.
10. **Authorship.** The imported `LICENSE` named "WINWDM contributors", the line `README.md`, "License", carried until the answer below, and `wdmwave.c` names "ages2001"; `src/host/husb.c` says its structure layouts follow "winusbcli.h of WINUSB (GPL-2.0, same author), version 3". (a) Record in `docs/legal-provenance.md` who the contributors are and who "same author" is, as the maintainers give it; (b) leave the record as it is. **Recommended: (a).**

    **The copyright part answered** (maintainers: "Yes, Retro Driver Consortium (Recommended)"): `README.md`'s line now names the Retro Driver Consortium in place of "WINWDM contributors", and every new file carries the same holder in the SPDX form of `src/mmdrv/wdmwave.c` (`AGENTS.md`, "Third-party material and provenance"; `docs/legal-provenance.md`). `wdmwave.c` keeps "Original author: ages2001.". **The authorship part, in part:** "ages2001" is WINUSB's author (https://github.com/ages2001/WINusb), as rdc-usb-windows's `docs/legal-provenance.md` records, the "same author" of `src/host/husb.c`, and the original author of `src/mmdrv/wdmwave.c`. **The rest answered** (maintainers: "Winwdm initial idea came from yeokm1. Coauthored by yeokm1 and ages2001."): the initial idea came from yeokm1, and WINWDM is coauthored by yeokm1 and ages2001, recorded in `docs/legal-provenance.md`, "Authorship". The copyright holder stays the Retro Driver Consortium. Question 10 is answered.
11. **The blanket agreement here.** (a) It covers this repository as it covers the RDC USB repositories: `AGENTS.md` and every record agreed once an independent review agrees it; (b) every record here goes to the maintainers. **Recommended: (a).** **Decided** (maintainers: "Yes, covers rdc-winwdm (Recommended)"): (a). `AGENTS.md` and records 0001 and 0002, which an independent review agreed before the merge into `dev`, are agreed (tasks 0.1 and 6.1).
12. **NDIS on Windows 3.0 in enhanced mode and plain Windows 3.1** (record 0002, section 5). They have no NDIS 3, only real-mode NDIS 2, so option B has nothing to sit beside there. (a) No rdc-winwdm network support on those two; (b) a full NDIS layer there only; (c) a bridge to NDIS 2. **Recommended: (a)**: it keeps the work within the decision as given, and Windows for Workgroups 3.11, which has NDIS 3.1, is covered; (c) can be taken up later by its own record if asked for, and (b) is the option A the maintainers did not choose, for two systems. **Decided** (maintainers: "Full NDIS layer there"): (b), against the recommendation: a protected-mode NDIS layer of rdc-winwdm's own on those two systems only (task 6.8; record 0002, section 5).
13. **The 15 files outside `SHA256SUMS`.** `src/host/husb.c`, `src/kernel/vxd_loader.c`, `src/qa/bugcheck_gdb.py`, `src/qa/load_client.c`, `src/qa/usb_test_drv.c`, `src/qa/vmm_load_test.c`, `src/qa/w9x_boot.py`, `src/qa/wkusbt.inf` and seven evidence files (`host-nt31-start.txt`, `host-usb-bridge.txt`, `host-usb-iso.txt`, `host-usb-urb.txt`, `host-winmm-wavecyclic.txt`, `rebuild-matrix.txt`, `vmm-pe-loader.txt`) are in the tree but not in its listing, so they were added after it was written. (a) Read them as part of the import, as placed; (b) set them apart until the maintainers say where they came from. **Recommended: (a)**, with question 2. **Decided** (maintainers: "Accept all (Recommended)"): (a): the 15 files are part of the import, as placed.
14. **Testing status in `README.md`.** The other RDC repositories keep it out of user documents; the imported `README.md` carries the guest results. (a) Move the results into `docs/testing/` by one commit, `README.md` keeping what the software does, its wording otherwise the maintainers'; (b) leave `README.md` as it is. **Recommended: (a)**, with the maintainers approving the new wording. **Decided** (maintainers: "Accept all (Recommended)"): (a). Done: the results moved word for word to `docs/testing/readme-results.md` (task 7.3).
15. **Where tests and evidence live.** The tree keeps them in `src/qa` and `src/qa/evidence`; the other RDC repositories use `tests/` and `docs/testing/`. (a) Leave them where they are, cited by path; (b) move them, every citing path updated in the same commit. **Recommended: (a).** **Decided** (maintainers: "Accept all (Recommended)"): (a): `src/qa` stays where it is.
16. **The notice of `src/mmdrv/wdmwave.c`.** Its line 15 reads "Copyright (c) 2026 ages2001. MIT License (see LICENSE).", and `LICENSE` now holds the GPL. It is the only source file with a notice, and whether "ages2001" is one of the maintainers is not recorded, so it was not changed. (a) "ages2001" is a maintainer and the file the project's own: its line changed to name GPL-2.0-or-later, by one commit; (b) "ages2001" is a separate contributor: the file keeps its MIT notice, and the MIT text it points to is kept beside it (in `licenses/` or in the file), with its copyright line; (c) the contributor agrees to GPL-2.0-or-later and the line is changed as (a). **Recommended: (a)** if the maintainers confirm it, otherwise (c), with (b) until the contributor answers.

    **Decided** (maintainers: "change to GPL 2.0 or later also change to retro driver consortium"): the line changed to name GPL-2.0-or-later with the Retro Driver Consortium as the copyright holder, in the form of the rdc-usb repositories' notices (rdc-usb-windows, for example `src/nt/ntinq.h` line 19 and `src/include/rdcu_cm_snap.h` line 9): "Copyright (c) 2026 Retro Driver Consortium. Original author: ages2001." and "SPDX-License-Identifier: GPL-2.0-or-later". The "Original author" part follows the rdc-usb repositories' decided form ("include name of original author"), naming the author the file's line named before; whether the maintainers want it so is open to them.
17. **The third-party parts beside GPL-2.0-or-later.** What each part states, from `licenses/` and the build (`docs/legal-provenance.md`, "Third-party notices"), recorded without a conclusion: the Win16 and Win32 programs (`SETUP.EXE`, `INFO.EXE`, `UNINST.EXE`, `KITCHK.EXE`, the QA programs) link the Open Watcom runtime, under the Sybase Open Watcom Public License 1.0; `bin/DESKTOP/SETUP.EXE` carries NSIS's zlib stub and its nsDialogs and System plugins, under the zlib/libpng license (NSIS's LZMA module, under the Common Public License 1.0, is not the stub `README.md` names); the kernel images use mingw-w64's DDK headers, stated public domain, and its import libraries, under the notice's first stanza, ZPL-2.1; `WDMHOST.SYS` links GCC's `libgcc`, for which `licenses/` has no notice; `src/host/husb.c` follows structure layouts of WINUSB's `winusbcli.h`, stated "GPL-2.0, same author". rdc-usb-dos, also GPL-2.0-or-later and built with Open Watcom, links nothing of Open Watcom's library and writes its helpers new (its `docs/legal-provenance.md`). (a) Keep the Open Watcom runtime, with an additional permission for linking it written beside the licence statement by the copyright holders, and GCC's runtime library notice added to `licenses/`; (b) rebuild the Win16 and Win32 programs without Open Watcom's runtime, as rdc-usb-dos does, by a design record, and add GCC's notice; (c) record it as it stands and change nothing. **Recommended: (a)** as the immediate step, (b) if the copyright holders do not all give the permission; the judgement on each part is the maintainers'.

    **Decided** (maintainers: "Rebuild without it (Recommended)"): (b), the Win16 and Win32 programs rebuilt without Open Watcom's runtime, as rdc-usb-dos does, by a design record (task 0.10), with GCC's runtime library notice added to `licenses/`. Until the rebuild, the programs in `bin/` and the build link the runtime as before.
18. **The supplicant's base** (task 6.9). (a) wpa_supplicant, its NDIS backend, under the BSD licence, brought in with its provenance recorded in `docs/legal-provenance.md` and its notices kept; (b) a supplicant written new here, wpa_supplicant read as documentation. **Recommended: (a)**: it already speaks the 802.11 OIDs of NDIS 5.1 drivers, its NDIS backend is under the BSD licence, and its notices would be kept and its provenance recorded; the work here is the path to the driver on each system. **Decided** (maintainers: "wpa_supplicant (Recommended)"), the option reading "Mature, already has the NDIS 802.11 backend; port its per-system path.": (a); its notices are kept and its provenance recorded when it comes in (task 6.9).
