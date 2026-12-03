# WDM 1.20 XP step 3: Partial-binding preflight

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

[Design record 0063](../design/0063-wdm-120-xp-standard.md) assigns zero
new XP pairs to this step. This checkpoint stops before the resolver
changes. The preflight projects import losses that require exact
providers or a maintainer decision. The option and WDM level logic
still run as they did at step 5.

The [gate replay](wdm-120-xp-step3-gate.md) records the profile
decisions based on the later checkpoints and the same audited imports.

## Recount and exposure

[The capability matrix](wdm-120-surface/xp-step3-capabilities.csv)
overlays steps 1, 2, 4 and 5 on the original audit. All sixteen NT
queued-lock rows retain their partial classification. Step 2 retains
two protected Windows 95 PCI default imports and ten cached-only
SpecifyCache rows. Step 4 supplies both Windows 95 resource reports
exactly and lifts their original hold. Step 1's existing option-only
forms are KeFlushQueuedDpcs on 95 and RtlGetVersion on NT 4.0 and
the four adopted 2000 profiles. Step 5 adds the Windows 95 nonpaged
validity query behind the option. These already gated forms are
outside the remaining count.

[The image comparison](wdm-120-surface/xp-step3-comparison.csv)
uses the XP SP3 audit's full import inventory
(254f392b980a475838364b31587529290a4686f4a2197393aeb760465b9c711c).
It checks each image's audited imports in the 148 and 466 surfaces
and lists the default imports the projection removes, including
on images that already have an unresolved audited import. It uses
the 466-name state table, the resolver table inventories and the
native supplement catalogues. For the 466 names, the original
model uses the current table inventory except where step 2's
manifest supplies a different original provider. In particular,
the original NT registry query was partial and the previous one
is exact. The counts cover named imports within those two surfaces.
The full load also depends on imports outside those surfaces, other
modules, resolver predicates and successful DriverEntry. The 2000
projection applies to a driver if adopted by the matching stub.

| Profile | Original XP partial | XP still default partial | 466 still default partial | Projected image losses vs original / previous |
|---|---:|---:|---:|---:|
| 95 retail | 15 | 11 | 10 | 39 / 39 |
| 95 OSR2 | 15 | 11 | 10 | 39 / 39 |
| NT 3.1 | 12 | 12 | 14 | 94 / 94 |
| NT 3.50 | 12 | 12 | 13 | 94 / 94 |
| NT 3.51 | 11 | 11 | 13 | 104 / 104 |
| NT 4.0 | 10 | 10 | 10 | 108 / 108 |
| 98 FE | 0 | 0 | 7 | 38 / 38 |
| 98 SE | 0 | 0 | 7 | 40 / 40 |
| Me | 0 | 0 | 7 | 41 / 41 |
| 2000 RTM | 0 | 0 | 2 | 1 / 1 |
| 2000 SP1 | 0 | 0 | 2 | 1 / 1 |
| 2000 SP3 | 0 | 0 | 2 | 1 / 1 |
| 2000 SP4 | 0 | 0 | 2 | 1 / 1 |

Count the 95 editions once for the 60 original and 56 remaining
XP rows in section 7. Count them separately for 75 original and
67 remaining. The previous total of 30 was a projection contingent
on exact queued locks and exact SpecifyCache providers. Sixteen
plus ten of those rows still need qualification.

## Contract review and maintainer cases

Maintainers' choice on landing the gate: land it for each Windows
version only once the later steps make the functions it needs exact
and no driver stops loading by default on that version, starting with
Windows 2000. Leftover losses return to the maintainers as named rows.
The [gate report](wdm-120-xp-step3-gate.md) lists those rows per
profile; no profile qualifies at the last checkpoint.

A projected held row binds in neither mode. A projected review
row has no default binding in the comparison and needs proof
before assigning an opted-in provider. An option-only row in the
projection describes the reduced contract considered for that
route. Existing default and opt-in bindings remain live at
this checkpoint.

| Importer or measured cohort | Profiles | Import | Open issue |
|---|---|---|---|
| Bus-data and interrupt importers in the comparison, including DRIVER/atimtai.sys, DRIVER/dgapci.sys and SP3/rocket.sys | 95 retail and OSR2 | HalGetBusDataByOffset, HalSetBusData, HalGetInterruptVector, HalTranslateBusAddress | The configuration wrappers cover PCI only. The interrupt fallback ignores the bus instance and input vector. Address translation returns an identity address for a class of buses without proving ownership of the particular address. Hold the two routing answers pending proof. |
| Verify-device and process importers, including DRIVER/cdaudio.sys and loose/dxg.sys | 95 retail and OSR2 | IoSetHardErrorOrVerifyDevice, PsGetCurrentProcess | The first discards the referral and the second supplies a shared process object. Hold both until the relevant ownership and lifetime exist. IoRaiseInformationalHardError can be considered for opt-in logging because it returns FALSE for delivery. |
| DPC and queue importers, including DRIVER/diwan.sys, SP3/ks.sys and the NT 4.0 queued-lock cohort | 95 and NT profiles as listed in the comparison | KeSetTargetProcessorDpc, KeSetImportanceDpc, four in-stack queued locks | The target no-op needs a valid uniprocessor scope. Ordinary locks need an ownership, ordering and mixed-IRQL review. Hold the ignored NT importance setter and retain native importance on 3.51 and 4.0. SP3/ks.sys also has known unresolved imports outside the modeled surfaces on NT 3.1 and 3.50. |
| XP debugger importers, including loose/i8042prt.sys and loose/kbdhid.sys | NT profiles as listed in the comparison | DbgBreakPointWithStatus, KdEnableDebugger, KdDisableDebugger | The break fallback only logs and the control stubs report success with no state change. Hold them. Retain the NT 4.0 native breakpoint. Extended print forms can be considered for opt-in diagnostic output with limited filtering. |
| SpecifyCache importers, including SP3 AGP miniports and loose/ac97intc.sys | 95 and all four NT profiles | MmAllocateContiguousMemorySpecifyCache, MmFreeContiguousMemorySpecifyCache | The matched cached-only pair can refuse unsupported policies if it supplies no allocation in those cases. Read placement, per-page cache mode and paired free before claiming exact coverage. |
| XP stream.sys, portcls.sys, USBSTOR.SYS, ks.sys and the remaining mapping cohort | 98 FE, SE and Me | MmMapLockedPagesSpecifyCache | Read address, cache flags, failure behavior and paired unmap. The projection loses stream.sys on all three and portcls.sys on SE and Me within the two surfaces. USBSTOR.SYS and ks.sys have other unresolved modeled imports. The mapping name still needs qualification for each protected importer. |
| Remaining 98-family importers in the comparison | 98 FE, SE and Me | KeReadStateEvent, MmGetSystemRoutineAddress | The event read can consume and restore a signal across a racing waiter, so hold it. The lookup covers a limited set and requires static/lookup binding parity. The descriptor validators also need proof that results cannot be mistaken for complete validation. |
| Registry, file, stack, MDL, pool, runtime and security importers in the comparison | Each affected 95 and NT profile | See module/name list in the comparison | Preserve exact and native providers. Review registry caller roots and callback vetoes, file classes, real stack bounds, MDL ownership and cache state, priority, accounting and token or descriptor lifetime before deciding the scope of any retained partial forms. |
| loose/sr.sys if adopted | 2000 RTM, SP1, SP3 and SP4 | RtlHashUnicodeString | Case-insensitive hashing covers ASCII folding. A qualified full folding provider is owed for default binding. The separate partial MmAdvanceMdl override needs page ownership and release review before changing its scope. |

The CSV provides the remaining driver and imported-name lists for
all cases. Neither projected comparison authorizes a loss. The linked
XP USBSTOR.SYS matching section 8.4 had no changed import on NT 3.51
or 4.0. The staged rdcuehci.sys read had no changed import on either
95 edition. That staged file differs from the section 8.4 release
image. The two protected PCI controls and the exact NT registry
query carry forward from step 2 in the manifest. The seven kit
class import lists had no changed import on their applicable 95
or NT profiles. A linked replay with the required controller
images and dependencies is still owed.

## Verification and readings owed

Run the manifest without external inputs to verify the capability
matrix. To verify the image comparison, pass the full named import
inventory from the XP surface audit as --imports IMPORTS.csv.

The resolver implementation and its single-import and alteration
tests remain open. Exercise the option off and on for each changed
module/name/profile. Check named refusal, the retained option-only
binding, held refusal in both modes and exact or native address parity.
Alter default and opt-in membership, a held row, a native provider
and the interim 466-name level gate independently.

Once the resolver and tests are ready, build vmm, host, nt, w120,
wkw120vxd, w120stub and tests. Use class and w32 for protected class
and loader replays. Read 95 retail and OSR2 with WdmApproximate off
for rdcuxhci.sys and rdcuehci.sys, including PCI configuration
and controller start. Read default USBSTOR.SYS on NT 4.0 and 3.51
with its dependencies. Read the single-import probes in both modes
on the affected 95 and NT profiles, on 98 FE, SE and Me through the
supplement, and on 2000 RTM, SP1, SP3 and SP4 through adoption.
Check the loaded address for native controls and record the
unresolved name and whether DriverEntry ran for each refusal.
