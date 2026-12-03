# WDM 1.20 XP step 3 gate replay

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

[Record 0063 sections 5 and 8.2](../design/0063-wdm-120-xp-standard.md)
apply questions 590(b) and 593 per profile. Each profile needs an
empty projected loss list against the original baseline and the
preceding default set before its partial bindings can move behind
`WdmApproximate`. The [preflight](wdm-120-xp-step3.md) was rerun against
the original SHA-256-matched import inventory. This replay uses the
landed providers through step 12 as checked by the step 13 inventory.

## Profile decisions

Each pair of counts is original baseline / preceding default. The
partial-only column covers confirmed default partials. The second
projection also withdraws hosted providers with qualification pending,
excluding the two protected 95 PCI imports. Both preserve the live
native HalDispatchTable cell on NT 3.51, 4.0 and adopted 2000. Its
legacy table layout still needs XP qualification. Both projections count
an image once per profile. All 13 profiles have losses even in the
partial-only projection. Each retains its preceding bindings. The
applied change moves zero rows and adds zero XP pairs.

| Profile | Gated | XP / 466 partial rows | Partial-only losses | Including pending losses |
|---|---|---:|---:|---:|
| 95 retail | No | 26 / 10 | 49 / 50 | 55 / 56 |
| 95 OSR2 | No | 26 / 10 | 49 / 50 | 55 / 56 |
| NT 3.1 | No | 14 / 14 | 95 / 95 | 108 / 108 |
| NT 3.50 | No | 14 / 13 | 95 / 96 | 109 / 110 |
| NT 3.51 | No | 15 / 13 | 106 / 107 | 119 / 120 |
| NT 4.0 | No | 11 / 10 | 108 / 109 | 122 / 123 |
| 98 FE | No | 1 / 7 | 38 / 43 | 38 / 43 |
| 98 SE | No | 1 / 7 | 40 / 45 | 40 / 45 |
| Me | No | 1 / 7 | 41 / 45 | 41 / 45 |
| 2000 RTM | No | 0 / 2 | 1 / 1 | 1 / 1 |
| 2000 SP1 | No | 0 / 2 | 1 / 1 | 1 / 1 |
| 2000 SP3 | No | 0 / 2 | 1 / 1 | 1 / 1 |
| 2000 SP4 | No | 0 / 2 | 1 / 1 | 1 / 1 |

The [image comparison](wdm-120-surface/xp-step3-gate-images.csv) gives
the removed imports, projected losses and pre-existing unresolved
imports for each affected or protected image. Join the withdrawn
module/name pairs by profile to the [candidate
rows](wdm-120-surface/xp-step3-gate-candidates.csv) for the missing
exact capability and retained provider. The [profile
summary](wdm-120-surface/xp-step3-gate-profiles.csv) records both
projections and the applied loss totals. Examples for maintainers
follow. The CSVs give the full lists.

| Profiles | Image | Retained binding | Exact capability owed |
|---|---|---|---|
| 95 retail and OSR2 | DRIVER/ac97intc.sys | MmAllocateContiguousMemorySpecifyCache and MmFreeContiguousMemorySpecifyCache | Cache policy, placement, coherent aliases and matched free. |
| NT 3.1 and 3.50 | DRIVER/3cwmcru.sys and SP3/ks.sys | RtlDeleteRegistryValue and RtlWriteRegistryValue for the former, KeSetImportanceDpc for the latter | Registry root, access and status semantics. DPC priority and queue placement. XP KS also has unresolved imports outside the two surfaces on these systems. |
| NT 3.51 and 4.0 | DRIVER/3cwmcru.sys and DRIVER/ac97intc.sys | RtlDeleteRegistryValue and RtlWriteRegistryValue for the former, the SpecifyCache pair for the latter | XP registry semantics and exact allocation and paired free. Keep native DPC importance on both and the native breakpoint on 4.0. |
| 98 FE, 98 SE and Me | SP3/stream.sys on all three and SP3/portcls.sys on SE and Me | MmMapLockedPagesSpecifyCache | Mapping address, cache and failure policy with paired unmap. Existing unresolved names for XP USBSTOR and KS are listed separately. |
| 2000 RTM, SP1, SP3 and SP4 | loose/sr.sys, if adopted | RtlHashUnicodeString | Full XP Unicode case folding and hash behavior. The scoped MmAdvanceMdl override also needs page ownership and matched release. |

## Applied zero-loss check

The [import receipt](wdm-120-surface/xp-step3-gate-imports.csv) covers
653 distinct audited image identities and nine protected controller
or kit entries. It records their intersection with the 148 XP pairs
and 466 names. The replay verifies demand for all 148 against the
XP audit. It checks the class import allowlists and reads the two
controller PE import lists from the image hashes in section 8.4.
The section 8.4 hashes also identified the linked XP USBSTOR,
USB8023, KS, PortCls and Stream images. Their PE import lists matched
the receipt for all 58, 29, 139, 104 and 91 tracked pairs, respectively.
The script replays the capability CSVs against resolver tables,
the native catalogues, the generated supplement binding sets and the adopted
2000 overrides. Step 3's earlier projected column is historical.

Every modeled original default pair also binds in the preceding
set. Every profile kept that set for the applied comparison, so
every image that bound on either reference set still binds within
the two surfaces. The two 95 editions retain both PCI imports and
record 0064's exact report names. The 95 xHCI and EHCI images,
USBSTOR on NT and adopted 2000, USB8023 on all 13 profiles, and the
applicable WINWDM class variants on the default replay profiles have no missing
imports in those surfaces. The protected rows show which other
profile/image combinations already have unresolved names. In
particular the 95 inventory model shows a missing USBSTOR
MmHighestUserAddress cell for the section 8.4 image. The staged
default-load rig's USBSTOR image has SHA-256
`b92a6a1582287867d4950495c0a746f0f5d8831bc311061423f8645073e42d8c`.
Its 52 tracked imports are all covered on both 95 editions. Its
startup readings apply to that image. The scoped inventory leaves
out other modules, loader predicates, devices, and DriverEntry
behavior. The 98-family and 2000 comparisons apply to the supplement
and adoption paths.

## Host and guest verification

Run the receipt check with `make check`. To replay from the original
inputs and verify the receipt, use the XP audit import inventory,
the two section 8.4 controller images, and the four NT kernel/HAL
pairs arranged as in the step 12 test record.

```text
python3 -I -B src/qa/wdxp_step3_gate_manifest.py --imports IMPORTS.csv --controllers CONTROLLER_DIR --nt-exports NT_EXPORT_DIR
```

The projection checks single imports with the option off and on.
It expects a named refusal off and the partial form on for each
candidate, and preserves the held, exact, native and existing
option-only controls in the same model. The alteration tests also
exercise the current VMM option lookup and the current NT level
publisher. No changed runtime row needs a single-import guest
probe for this checkpoint.

No MSVC build is required for these host-only changes. For fresh
guest replay binaries use `vmm host nt class tests w32`. When a
profile qualifies for a runtime gate, also build the applicable
`w120 wkw120vxd w120stub` groups for supplement and adoption tests.

- 95 RTM and OSR2, with the option off. Run the section 8.4 xHCI and
  EHCI images on separate controllers or in separate runs. Require
  `0 missing`, `DriverEntry returned 00000000` and the matching PCI
  devnode's `START_DEVICE 00000000`, with PCI configuration access
  exercised and the root hub started. In the storage replay also
  require `usbstor.sys: DriverEntry returned 00000000` and
  `USB\VID_46F4&PID_0001\...` with `START_DEVICE 00000000`.
- NT 4.0 and 3.51, with the option off. Require the unchanged
  USBSTOR image and its dependencies to map, then
  `host: node <n> usbstor start device -> 0`. Check the protected
  class providers and the level-query callers in their normal paths.
- Read USB8023 through the existing native-protocol RNDIS rig on its
  applicable profiles. Require an active miniport and link plus
  100 matching replies to 100 numbered pings.
- For each future gated profile, run one linked single-import probe
  in both settings. Off requires the missing module/name and no
  probe entry. On requires the import to bind and the probe's
  `failures=0` marker. Read held refusals in both modes and compare
  the bound addresses for exact and native controls.
