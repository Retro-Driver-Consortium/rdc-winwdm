# WDM 1.20 XP step 12 checkpoint

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The matrix accounts for 27 pairs and 70 XP SP3 image imports. It checks
steps 1, 2 and 4 through 11 for duplicate pairs. The implementation
adds the 98-family terminal call and checks ownership in the existing
Windows 95 DMA provider. The portable range-list and controller
providers are still owed. [Design record 0063](../design/0063-wdm-120-xp-standard.md).
[Capability matrix](wdm-120-surface/xp-step12-capabilities.csv).

| Profiles, each | Exact project path | Native | Retained partial | Opt-in partial | Held |
|---|---:|---:|---:|---:|---:|
| 95 retail and OSR2 | 1 | 0 | 7 | 0 | 19 |
| NT 3.1 | 0 | 13 | 0 | 0 | 14 |
| NT 3.50, 3.51 and 4.0 | 0 | 14 | 0 | 0 | 13 |
| 98 FE, 98 SE and Me | 1 | 7 | 0 | 0 | 19 |
| 2000 RTM, SP1, SP3 and SP4, adopted | 0 | 25 | 0 | 0 | 2 |

Windows 95 retains the seven legacy DMA names in the default set.
That provider supports bus masters, clips physical runs to the
transfer, and bounces narrow transfers within the adapter limit.
It refuses slave DMA and lacks the native cache policy and crash
register reservation. Its identity and bounced paths now check that
any supplied map registers came from the same adapter. An unrelated
adapter cannot copy back through or release those registers. NT and
the 98-family and 2000 catalogues supply their own legacy DMA calls
where marked native. [DMA adapter contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/getting-an-adapter-object).
[Map-register release contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nc-wdm-pfree_map_registers).

The 98-family supplement detects KeBugCheck independently and
supplies the one-argument entry through the existing native
KeBugCheckEx import. The four extra parameters are zero. The VMM
keeps its own terminal path. Hosted NT and adopted 2000 use the
native entry. Step 12 held reason callback imports in both modes on all
profiles. The VMM has a legacy crash callback list, but no dump
producer to deliver the documented reason payload. A private list on
the other profiles would miss native stops. [KeBugCheckEx contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-kebugcheckex).
[Reason callback contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/writing-a-bug-check-callback-routine).

At WDM 6.00, the Windows 95 VMM loader binds the pair as kernel
imports. Both routines return FALSE and leave the record untouched.
The NT host also binds the pair at 6.00, returning TRUE for a valid
registration or deregistration and updating the record. Neither
provider dispatches reason callbacks. The matrix records the step 12
checkpoint. [Design record 0165, section 7](../design/0165-intel-ac-8260-on-98-se.md#7-nt-40-and-windows-95-import-binding-on-route-a).

## Default comparison

The model checks every one of the 614 tracked pairs before checking
the images. For every profile, every pair and every image that
default-bound under either the original or the pre-step baseline
also default-binds after step 12. The full comparison uses the
original XP SP3 inventory with SHA-256
254f392b980a475838364b31587529290a4686f4a2197393aeb760465b9c711c.
The per-import CSV has 910 data rows and each image CSV has 299 data
rows. The native columns were checked against the four NT kernel/HAL
export pairs and the checked-in 98-family and 2000 catalogues.
[Pair comparison](wdm-120-surface/xp-step12-comparison.csv).
[XP image comparison](wdm-120-surface/xp-step12-images.csv).
[Full image comparison](wdm-120-surface/xp-step12-full.csv).

| Profiles, each | Original / pre-step / current images default-bound out of 23 | Current with option | Default losses |
|---|---:|---:|---:|
| 95 retail and OSR2 | 1 / 1 / 1 | 1 | 0 |
| NT 3.1 | 7 / 7 / 7 | 8 | 0 |
| NT 3.50 | 9 / 10 / 10 | 11 | 0 |
| NT 3.51 | 11 / 12 / 12 | 12 | 0 |
| NT 4.0 | 12 / 13 / 13 | 14 | 0 |
| 98 FE, 98 SE and Me | 0 / 0 / 0 | 0 | 0 |
| 2000 RTM, SP1, SP3 and SP4, adopted | 15 / 18 / 18 | 19 | 0 |

Reproduce with `python3 -B src/qa/wdxp_step12_manifest.py --imports
IMPORTS.csv --nt-exports EXPORT_DIR`. The export directory is arranged
as described by `src/qa/host_resolve.py`. This compares modeled named
bindings. Linked image imports and driver startup require separate
checks.

## Checks and readings

The DMA host test reads common buffer addresses and ownership, the
adapter channel and IRQL, register bounds, direction and short
physical runs. The VMM crash test reads log order, callback record
state, duplicate registration, removal, payload length and invocation
order. The supplement test traps a call into native KeBugCheckEx,
reads all five arguments and verifies that execution reaches the
terminal hook. Alterations change the range probe's endpoint fixture,
the VMM DMA address and the VMM callback order.
The default-loss alteration moves one retained DMA name behind the
option and must fail the comparison. The WSL host run passed the
stage-2 DMA suite with no leaks, 110 VMM object checks and 975
WKW120.SYS checks. The text and list checks passed.

Build MSVC groups `vmm`, `w120`, `wkw120vxd` and `tests`.
Build `nt` and `class` first for the tests group. Use `host` and
`w120stub` for the corresponding guest kits if fresh outputs are needed.
Use `w32` if the loading tools are absent. Run the generated
supplement export and image import checks on the linked outputs.

Run in both option modes on each listed profile. Use the step 12
judge with the uppercase probe name and log. For refusal, include a
named missing-import diagnostic and pass `--unresolved NAME`. The
judge requires the absence of a DriverEntry marker on refusal.

| Profiles | Positive readings | Refusals |
|---|---|---|
| 95 retail and OSR2 | WWXPBUG through the VMM. | WWXPRNG on a range name and WWXPRSN on a reason name. |
| NT 3.1, 3.50, 3.51 and 4.0 | WWXPBUG through WDMHOST. | WWXPRNG on a range name and WWXPRSN on a reason name. |
| 98 FE, 98 SE and Me | WWXPBUG via the published WKW120 supplement. | WWXPRNG on a range name and WWXPRSN on a reason name. |
| 2000 RTM, SP1, SP3 and SP4, adopted | WWXPBUG through the native route and WWXPRNG with `WWXPRNG: failures=0`. | WWXPRSN on a reason name. |

WWXPBUG deliberately stops the guest. Run it last in a disposable
guest and require the single `WWXPBUG: failures=0` line followed by
the observed terminal stop. After verifying the guest stopped, record
`WWXPBUG STOP: E257120C 00000000 00000000 00000000 00000000` in the
judge log using the values from the debugger or VMM crash line.
WWXPRNG uses the 2000 DDK's range structures and signatures and tests
inclusive endpoints, iterator invalidation, ownership, copy, invert,
aligned find and the conflict callback. Its assertions still need a
native reading before they can be used to qualify a portable list.

## Remaining work

Supply the range family as a unit on 95, hosted NT and 98-family
systems after reading the native behavior, including shared and
conflicting ranges, reverse iteration and rollback on allocation
failure. Implement or verify one controller queue owner on 95 and
the 98 family, including callback action and deletion with work
pending. Find a verified beep service or qualify an unsupported
result. The held dump register paths require native reserved
resources, and the held reason callbacks require real crash reason
dispatch and payloads. Dedicated guest assertions for native DMA,
controller and beep paths, and refusal readings for individually
held controller and dump imports, are still owed.
[Controller creation contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/creating-controller-objects-and-controller-extensions).
[Controller allocation contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/allocating-controller-objects-for-i-o-operations).

If a later DMA guest reading needs changes to USB or host-controller
files, request those changes from their lane. The ownership checks in
this checkpoint use the generic adapter and a synthetic MDL.
