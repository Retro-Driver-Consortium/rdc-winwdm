# 0002 - NDIS 5 miniports beside each system's NDIS

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"; (maintainers: "Yes, covers rdc-winwdm (Recommended)"), roadmap question 11), as it stood when it was merged into `dev`, the independent review held before the standards were merged into `dev` agreeing. The decisions it carries are the maintainers' (sections 2 and 5); section 5's answer was written in after that review and is theirs. A later change of the design is agreed once an independent review agrees it. Each part still gets its own record before code. Replaced by record 0172: rdc-winwdm keeps only WDM and KMDF from v1.4.

## 1. What this record is

Roadmap task 6.1: how rdc-winwdm's NDIS work is laid out, following the maintainers' decision on how it relates to each system's own NDIS. It names the parts, what each host NDIS version is, what cannot pass through, and, for Windows 3.0 and plain Windows 3.1, where the decision has nothing to sit beside, the maintainers' answer of a full NDIS layer there (section 5). It is a plan: each part gets its own record before code.

## 2. What it rests on

- **The scope** (maintainers): NDIS 3.0 to 5.0, not present yet (`docs/roadmap.md`, "Decided"); the level hosted (maintainers: "5.1 (XP) target, 5.0 first (Recommended)"): 5.1 the target, 5.0 first, each reported only once implemented; Windows 95 first (maintainers: "Windows 95 (Recommended)"); a WPA and WPA2 supplicant planned with the 5.1 host (maintainers: "Plan it now"; roadmap task 6.9); NDIS and the supplicant optional in the installer (roadmap task 7.4). These answers came after this record's review and are the maintainers'.
- **The decision** (maintainers: "option B"). Put to them as how rdc-winwdm's NDIS 5 support should relate to each system's own NDIS, with option A "replace each system's NDIS (rdc-winwdm provides the whole NDIS layer; full MAC drivers and 95's binary VxD drivers would need reimplementing)" and option B "sit beside the system's NDIS: rdc-winwdm hosts NDIS 5 miniports and presents each to the system as an ordinary miniport of the system's own NDIS version (an NDIS 3.1 VxD miniport on 95 and Windows for Workgroups 3.11, an NDIS 3.0/3.5/4.0 miniport on NT 3.1-4.0), translating calls; NDIS 3.0/4.0 miniports, full MAC drivers and 95's VxD drivers keep loading through the system's own NDIS untouched; protocols unchanged".
- **WINWDM as found** (record 0001): the NT and VMM backends, the driver host's PE loader on NT, the VMM backend's loader's first stage. Nothing of NDIS is in the tree.
- **Not read for this record:** the NDIS specifications and DDK documents of each version. Each part's record reads them and names them in `docs/references/README.md`, with their SHA-256. The host NDIS versions in section 3 are as the decision names them, to be confirmed from those documents.

## 3. The design

### 3.1 The shape

```
  the system's protocols (unchanged)
            |
  the system's own NDIS (3.0, 3.1, 3.5 or 4.0; untouched)
     |                         |
  its own miniports,        rdc-winwdm's translator for that version:
  MAC drivers, VxD          one ordinary miniport of the system's NDIS
  drivers (untouched)       per hosted adapter
                               |
                            rdc-winwdm's NDIS 5 miniport host
                               |
                            the NDIS 5 miniport (unchanged binary)
```

### 3.2 The parts

- **The NDIS 5 miniport host** (task 6.2): loads an unchanged NDIS 5 miniport, gives it the `NdisM...` and `Ndis...` services it imports, holds its adapters, and calls its handlers. One host for every system, written once over WINWDM's backends as the rest of WINWDM is (`AGENTS.md`, "One source, two backends"), its loading by the NT driver host's PE loader on NT and by the VMM backend's loader on Windows 95 and Windows for Workgroups 3.11 (Phases 3 and 4; on Windows 3.11 the loader's client is roadmap task 2.2).
- **One translator per host NDIS version** (tasks 6.3 and 6.4): registers with the system's own NDIS as an ordinary miniport of that version, one per hosted adapter, and translates between the system's calls and the hosted miniport's. Proposed: the translators share one table of what each version has, so that a version's translator is its differences:
  - an NDIS 3.1 VxD miniport, for Windows 95 and Windows for Workgroups 3.11;
  - an NDIS 3.0 miniport, for NT 3.1;
  - an NDIS 3.5 miniport, for NT 3.50 and 3.51;
  - an NDIS 4.0 miniport, for NT 4.0.
- **What stays the system's:** its NDIS, its protocols, its own miniports, its full MAC drivers and Windows 95's VxD drivers load and run as before, never replaced, removed or wrapped (`AGENTS.md`, "Beside, not instead").

## 4. What cannot pass through

To be designed (task 6.5); the points known now:

- **NDIS 5 Plug and Play and power events** on hosts whose NDIS has none: what the host does with a miniport's power and Plug and Play handlers, and what it tells the miniport when the system has no such event to give.
- **NDIS 5 features a host version lacks** (among the candidates: offloads, deserialized miniports, the newer OID sets, the WMI interface): for each, whether the translator hides it, emulates it, or refuses the miniport, decided feature by feature from the specifications, not from memory.
- **The VxD side on Windows 95 and Windows for Workgroups 3.11:** the hosted miniport runs on WINWDM's VMM backend while the system's NDIS 3.1 expects a VxD miniport; the translator is that VxD.

## 5. Windows 3.0 and plain Windows 3.1: a full NDIS layer

Windows 3.0 in 386 enhanced mode and plain Windows 3.1 have no NDIS 3, only real-mode NDIS 2, so option B has nothing to sit beside there (roadmap question 12, task 6.6):

- (a) no rdc-winwdm network support on those two systems;
- (b) a full NDIS layer there only;
- (c) a bridge to NDIS 2.

This record recommended (a). **Decided** (maintainers: "Full NDIS layer there"): (b), against the recommendation. On Windows 3.0 in 386 enhanced mode and plain Windows 3.1 only, rdc-winwdm provides a protected-mode NDIS layer of its own, since there is no NDIS 3 to sit beside; the system's real-mode NDIS 2 drivers are left as they are. Everywhere else option B stands. What the layer must give, and how the NDIS 5 miniport host and its protocols meet it there, is designed by a record of its own (roadmap task 6.8): the protocols that run on it (the system has no NDIS 3 protocols of its own), how it coexists with NDIS 2 drivers bound to the same adapter, and whether it shares the 3.1 translator's code.

## 6. What changes, what stays, and how it will be tested

Nothing changes until this record is agreed and each part has its own record. The test (task 6.7): an unchanged NDIS 5 miniport passing traffic through the system's own protocols on each host version, with the system's own NDIS drivers loading beside it, each reading named as on an emulator or on a machine.

## 7. Open points

- The full NDIS layer of section 5 (roadmap task 6.8), its record to come.
- The host NDIS versions of section 3.2, confirmed from each version's documents by the translators' records.
