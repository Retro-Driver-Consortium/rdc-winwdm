# WDM 1.20 XP step 13 reporting checkpoint

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

This records the binding inventory, completion check and default-load
comparison for [0063](../design/0063-wdm-120-xp-standard.md), sections 4
and 5, step 13. It adds zero pairs. The backend level publishers are
still at step 12. The synthetic complete-profile test exercises the
reporting policy in the host model. The 98/Me registration and 2000
adoption paths still need end-to-end exact-default fixtures.

## Binding and level results

The [binding report](wdm-120-surface/xp-step13-bindings.csv) has 614
rows per profile. It carries each module/name pair, the default and
opted-in binding, the source receipt, and the outstanding qualification.
It replays the step capability checks against the resolver inventories
and catalogues. Step 3 is checked as a preflight. A hosted-pending row
keeps its existing default bind and needs XP contract evidence. The
native-verified classification records the native binding evidence.
For typed native data it also records the outstanding runtime address
and width check.

The exact-default gate and the opted-in 591(a) gate are false on all
13 profiles. A held pair also blocks XP-standard readiness independently.
The counts below are for the XP surface. The 466-name rows are in
the same report and are checked independently.

| Profile | Held | Default-retained or option-only | Lower default answer |
|---|---:|---:|---|
| 95 retail | 74 | 47 | 1.0 |
| 95 OSR2 | 74 | 47 | 1.0 |
| NT 3.1 | 57 | 22 | 1.10 |
| NT 3.50 | 51 | 22 | 1.10 |
| NT 3.51 | 42 | 21 | 1.10 |
| NT 4.0 | 37 | 19 | 1.10 |
| 98 FE | 95 | 10 | Native 1.0 |
| 98 SE | 94 | 10 | Native 1.0 |
| Me | 94 | 10 | Native 1.05 |
| 2000 RTM | 17 | 3 | Native 1.10 |
| 2000 SP1 | 17 | 3 | Native 1.10 |
| 2000 SP3 | 17 | 3 | Native 1.10 |
| 2000 SP4 | 17 | 3 | Native 1.10 |

For the per-profile blocker list, filter the binding report to the
running profile, surface XP and a nonempty readiness blocker. The
source receipt identifies the paired contract in the corresponding
step record. The early held sets need queue and lock interoperability
(step 1), verified cache policy and placement (step 2), resource and
PnP ownership (step 4), and mapping, section and pin lifetimes (step 5).
The dispatcher and CPU-dependent rows need native scheduler and object
qualification (step 6). Identity, system-version facts, case mapping,
file/registry handle lifetimes, timer delivery and UUID allocation are
tracked in steps 7 through 9. The security, verification and data-cell
rows need native ownership or typed address evidence (step 10). The
file and disk rows need bounded I/O and native handle provenance
(step 11). The range, DMA, controller and crash rows need native
range semantics, resource ownership and crash-reason dispatch
(step 12). In particular, all four 2000 profiles still hold the two
bug-check reason callbacks. Their native level remains 1.10.

The 95 and NT host opted-in publishers currently return 1.20.
Applying 591(a) while XP pairs are held would lower those answers.
That conflicts with the instruction to preserve every current answer.
Retiring the existing default partials under 590(b) and 593 also needs
exact replacements before changing the resolvers. No backend publisher,
cap, recovery path, or binding was changed at this checkpoint.

## Default-load comparison

The [audited comparison](wdm-120-surface/xp-step13-full.csv) uses the
unchanged XP SP3 inventory identified in the step 3 record. It checks
all 614 pairs per profile and each audited image with a tracked import.
The output lists the XP-extra importers, named class drivers, and
level-query importers. The [host-free comparison](wdm-120-surface/xp-step13-comparison.csv)
uses the checked XP audit and WINWDM class import allowlists. The two
controller binaries match the hashes in 0063 section 8.4.
Their [comparison](wdm-120-surface/xp-step13-controllers.csv) confirms
that the recorded xHCI image imports the level query, and that the
two PCI imports protected by question 592 still bind by default on 95.
The XP SP3 portcls.sys and ks.sys in the full inventory also import
the level query. The WINWDM class allowlists are checked separately.

Every original and step 12 default binding in the model is present in
the checkpoint. There are zero modeled default losses on all 13
profiles. The projected withdrawal column separately removes the
documented baseline-retained partial providers. It shows 49 potential
image losses per 95 edition, 57/59/71/74 on NT 3.1/3.50/3.51/4.0,
8/11/11 on 98 FE/SE/Me and 7 per adopted 2000 profile. These are
the image counts in the output cohort. Pending qualification by itself
does not remove a provider in this projection. Driver entry and the
effects of a different answer to a level query require guest readings.

With the original audit imports, controller binaries and NT kernel/HAL
pairs available, rerun the report as follows:

```text
python3 -I -B src/qa/wdxp_step13_manifest.py --imports IMPORTS.csv --controllers CONTROLLER_DIR --nt-exports NT_EXPORT_DIR
```

`make check` checks the staged inventory. `make xp-completion` prints
each incomplete XP pair and exits nonzero until both surfaces qualify
for the final level. The alteration suite checks missing and invented
rows, module and profile changes, partial default bindings, absent
native data proof, failed detection and registration, premature
supplement publication, and a code address in a data IAT entry.

## Steps 1 through 12 emulator readings

The following summarizes the orchestrator handoff and its completed run
logs. Run IDs identify the checkpoint legs. In the NT step 7 positive
logs, the recorded `RESULT` lines have `failures=0`; the old runner's
judge exited nonzero on those lines. Step 11 was staged and queued
during this checkpoint. Count each probe only in the mode and profile
recorded by its run.

| Profile | Recorded readings | Still owed |
|---|---|---|
| 95 retail | Step 4 resource/detection and step 6 default DPC (a1). Step 7 identity, conditions, process ID, SKU and version refusal in both modes (b1). Step 8 RTL, NLS, uppercase and divide legs (c1). Step 9 registry, reinit and zone legs (d1). Step 10 address, CPU, hard-error, security and verify legs (e1). | Remaining mode and provider cases in steps 1-2, 4-10; step 11 file/debugger/exception and disk refusals; step 12 probes and refusals. |
| 95 OSR2 | Step 4 resource/detection and step 6 default DPC (a1). Step 7 probes in both modes (b1). Step 8 RTL, NLS, uppercase and divide legs (c1). Step 9 registry, reinit and zone in both modes (d1). Step 10 address, CPU, hard-error, security and verify legs (e1). | Remaining cases in steps 1-2, 4-10; step 11 file/debugger/exception and disk refusals; step 12 probes and refusals. |
| NT 3.1 | Step 7 identity and conditions; process ID, SKU and version refusals (b1). Step 8 divide, NLS and RTL (c1). Step 9 registry, reinit and zone (d1). Step 10 address, CPU, descriptor and named hard-error, verify and system-data refusals (e1). | Steps 1-2 and 4-6 applicable cases, remaining step 7-10 mode/provider cases, step 11 file/disk/debugger/exception, step 12 probes and refusals. |
| NT 3.50 | Step 7 identity, conditions and SKU; process ID and version refusals (b1). Step 8 divide, NLS and RTL (c1). Step 9 registry, reinit and zone (d1). | Steps 1-2 and 4-6 applicable cases, remaining step 7-9 cases, steps 10-12. |
| NT 3.51 | Step 7 identity, conditions and SKU; process ID and version refusals (b1). Step 8 divide, NLS and RTL (c1). Step 9 registry, reinit, timer and zone (d1). Step 10 address, CPU, descriptor and verify; hard-error and system-data refusals (e1). | Steps 1-2 and 4-6 applicable cases, remaining step 7-10 cases, steps 11-12. |
| NT 4.0 | Step 7 identity, conditions, process ID and SKU; version refusal (b1). Step 8 divide, NLS and RTL (c1). Step 9 registry, reinit and zone (d1). Step 10 address, CPU, descriptor, hard error and verify; system-data refusal (e1). | Steps 1-2 and 4-6 applicable cases, including MP and cache-policy cases; remaining step 7-10 cases; steps 11-12. |
| 98 FE | No completed handoff leg for this profile. | Applicable readings in steps 1-2 and 4-12, using the registered supplement. |
| 98 SE | No completed handoff leg for this profile. | Applicable readings in steps 1-2 and 4-12, using the registered supplement. |
| Me | No completed handoff leg for this profile. | Applicable readings in steps 1-2 and 4-12, using the registered supplement. |
| 2000 RTM | No completed handoff leg for this profile. | Applicable readings in steps 1-2 and 4-12, using the adopted-image path. |
| 2000 SP1 | No completed handoff leg for this profile. | Applicable readings in steps 1-2 and 4-12, using the adopted-image path. |
| 2000 SP3 | No completed handoff leg for this profile. | Applicable readings in steps 1-2 and 4-12, using the adopted-image path. |
| 2000 SP4 | No completed handoff leg for this profile. | Applicable readings in steps 1-2 and 4-12, using the adopted-image path. |

Step 3 projected the migration; it has no standalone guest result.
Use the individual checkpoint records for the full case lists,
positive markers and named refusals. The step 12 crash case requires
`WWXPBUG: failures=0` followed by a recorded stop with
`E257120C 00000000 00000000 00000000 00000000`. Require
`WWXPRNG: failures=0` for successful adopted range runs. A refusal
requires a named unresolved import and no probe entry.

## Task 1.8-R emulator legs

The default storage startup replays on 95 retail, OSR2, NT 3.51 and
NT 4.0 passed through e1. The hosted marker is
`host: node <n> usbstor start device -> 0`. The logs reviewed for this
checkpoint establish storage start. The complete storage leg also
requires path ownership plus file copy, flush, reopen and byte-identical
readback with hashes and traces. Those full receipts are still owed
on each profile. NT 3.1, NT 3.50, 98 FE/SE, Me and the four 2000
profiles still need the storage start reading as well.

Every profile still needs the strict 148-import `WKXP120.SYS` leg,
with a linked import comparison, typed data references, no placeholder
binds and an observed level. Its missing pairs currently block
completion. Every profile still needs the native-protocol RNDIS leg,
with active miniport and link and 100 matching replies to 100 numbered
pings. Include supported MP emulator/HAL readings where applicable.
Request the USB/controller lane to run the storage and default xHCI/EHCI
initialization cases. Request the NDIS lane to run RNDIS with the
unchanged XP miniport. The checkpoint introduced no backend MSVC changes.
The final runtime step will need `vmm`, `host`, `w120`,
`wkw120vxd`, `w120stub`, and `nt class tests` for probe
builds. Use `w32` when the guest loader tools need rebuilding.
