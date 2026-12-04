# WDM 1.20 XP step 3 gate replay

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

[Record 0063 sections 5 and 8.2](../design/0063-wdm-120-xp-standard.md)
apply questions 590(b) and 593 per profile. Each profile needs an
empty projected loss list against the original baseline and the
preceding default set before its partial bindings can move behind
`WdmApproximate`. The [preflight](wdm-120-xp-step3.md) was rerun against
the original SHA-256-matched import inventory. This replay uses the
landed providers through step 12, as checked by the step 13 inventory,
plus the native-fold hash recorded in the [gate capabilities
receipt](wdm-120-surface/xp-step3-gate-capabilities.csv).

## Profile decisions

Each pair of counts is original baseline / preceding default. The
partial-only column covers confirmed default partials. The second
projection also withdraws hosted providers with qualification pending,
excluding the two protected 95 PCI imports. Both preserve the live
native HalDispatchTable cell on NT 3.51, 4.0 and adopted 2000. Its
legacy table layout still needs XP qualification. Both projections count
an image once per profile. All four adopted Windows 2000 profiles
have empty loss lists for both projections. Each moves MmAdvanceMdl
behind WdmApproximate. The other nine profiles defer the gate. The
applied change adds zero XP pairs.

| Profile | Gated | XP / 466 partial rows | Partial-only losses | Including pending losses |
|---|---|---:|---:|---:|
| 95 retail | No | 26 / 10 | 49 / 50 | 55 / 56 |
| 95 OSR2 | No | 26 / 10 | 49 / 50 | 55 / 56 |
| NT 3.1 | No | 14 / 13 | 95 / 95 | 108 / 108 |
| NT 3.50 | No | 14 / 12 | 95 / 96 | 109 / 110 |
| NT 3.51 | No | 15 / 12 | 106 / 107 | 119 / 120 |
| NT 4.0 | No | 11 / 9 | 107 / 108 | 121 / 122 |
| 98 FE | No | 1 / 7 | 38 / 45 | 38 / 45 |
| 98 SE | No | 1 / 7 | 40 / 45 | 40 / 45 |
| Me | No | 1 / 7 | 41 / 45 | 41 / 45 |
| 2000 RTM | Yes | 0 / 1 | 0 / 0 | 0 / 0 |
| 2000 SP1 | Yes | 0 / 1 | 0 / 0 | 0 / 0 |
| 2000 SP3 | Yes | 0 / 1 | 0 / 0 | 0 / 0 |
| 2000 SP4 | Yes | 0 / 1 | 0 / 0 | 0 / 0 |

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
On adopted 2000, loose/sr.sys keeps its RtlHashUnicodeString binding.
Both hash algorithms (0 and 1) use X65599 over WCHARs. For the
case-insensitive form, WKW120.SYS resolves the running kernel's
RtlUpcaseUnicodeChar during initialization. WDMHOST.SYS imports that
routine from the native NT kernel. The Windows 2000 DDK ntddk.h
declares it as WCHAR NTAPI (WCHAR). The gate receipt checks the four
2000 export catalogues and, during the full replay, the four NT kernel
images. The VMM and the 98/Me supplement keep the partial Latin-1 fold.
The 466-name readiness check now counts 447 exact and 19 partial NT
host names, with 19 option rows and none missing.

**Open edge - XP SP3 Unicode table parity (question for the maintainers).** XP SP3's
table can differ for characters Unicode added after Windows 2000.
The adopted provider follows the running Windows 2000 system's table.
Decide whether XP SP3's mappings for those characters are also
required.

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
set. The adopted profiles omit MmAdvanceMdl by default in the
applied comparison. Every image that bound on either reference set
still binds within the two surfaces. The two 95 editions retain both PCI imports and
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

The host tests bind one import at a time through the adopted stub's
resolver chain and check runtime lookup in both modes. They check
the named MDL refusal, the opt-in provider, held refusals and default
exact and native controls. The hash test checks both algorithms,
invalid arguments, and a native stub that folds Cyrillic and Latin-1
characters. The 98-family thunk hashes with the portable Latin-1 fold
when the native upcase pointer is null. Altered copies exercise default
leakage, lost opt-in, a bypassed native fold, native fold selected on the
98 family, held bindings, native replacement and the
interim VMM option and NT level behavior.

The affected MSVC groups are `host nt w120 wkw120vxd w120stub tests`.
The tests group also needs the class build outputs when those are
absent. The linked drivers and guest behavior are owed.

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
- On Windows 2000 RTM, SP1, SP3 and SP4, adopt WWXPGTM.SYS
  in fresh boots with the option off and on. Off requires
  `WKW120: load refused module=ntoskrnl.exe name=MmAdvanceMdl`
  and no probe entry. On requires `WWXPGTM: failures=0` and success.
  Check that the supplement's runtime lookup returns NULL off and
  the scoped provider on. Require `WWXPGTH: failures=0` in both
  modes for the exact hash and `WWXPUP: failures=0` for native
  uppercase controls. For the held control, adopt WWXPRSN.SYS in
  both modes and require a named bug-check reason callback refusal
  and no probe entry.
- With the option off, replay USBSTOR on adopted 2000 and require
  successful driver entry and START_DEVICE. Replay the applicable
  KS, PortCls and Stream paths through filter creation and start,
  and require success. Read USB8023 with the RNDIS markers above.

## Guest readings taken for the 2000 gate

Windows 2000 RTM (5.00.2195) read in QEMU (Pentium III, 256 MiB, ACPI
off) on the maintainers' base image, with a rig that places WKW120.SYS
and the stubs in System32\Drivers, registers the probe by an INF
(AddService), sets WdmApproximate in the kit's key, adopts it with
HOSTCTL wdm120 adopt and starts it with net start. A probe starts only
when its checks have no failure. Kernel DbgPrint is not captured on
this rig, so a refusal is judged by the failed start of an adopted,
otherwise unchanged probe; the named load-refused line is not read.

Option off and on, started with failures=0: WWXPGTH (the exact hash,
Cyrillic and Latin-1 case-insensitive values and the algorithm 2
refusal) and WWXPUP (native uppercase control). WWXPGTM (MmAdvanceMdl,
the gated row): started with the option on; adopted but failed to
start with the option off (system error 2001), the refusal. Runs
wwnames4-w2k-gth-on-a4, gth-off-b1, gtm-on-b1, gtm-off-b1, up-on-b1
and up-off-b1; image hashes are in the lane scratch (WKW120.SYS
8c9a6a04448223ae018de06121ac42b277302b35d7dc83a89719e91f4dea9085,
WKW120L.SYS
a178ac2281c91ccc1c6b637e68d56facae02cfebc272faac53d50f507c025dff,
WWXPGTH.SYS
8173cadc51d96f9e801bed71886a0ab9699d24d70b68307a185c20c3bfefd532,
WWXPGTM.SYS
fbfc9e34b2871dd6c53252810050440a8623940fa239e3a9e9583ae8bc590bfc).

Default load, option off, on the branch build: USBSTOR on NT 4.0 and
NT 3.51 (wwnames4-nt40-usbstor-h1, wwnames4-nt351-usbstor-h1: `host:
node <n> usbstor start device -> 0`, with the NT host now importing
RtlUpcaseUnicodeChar, WDMHOST.SYS
107881e2fcd8ae337f4cb65b1b9dce476aac49a86dd80b849103c4c9c65fafa6). The
Windows 95 default-load legs (USBSTOR on RTM and OSR2) passed on the
WINWDM.386 of the sibling Windows 95 branch, which this branch does
not change.

Not read, named for the maintainers: the 2000 SP1 and SP4 images (no
base image exists), the 98 FE, 98 SE and Me profiles (no probe loader
rig; a probe image has to be bound to a root-enumerated devnode behind
WKW120.VXD), the XP sr.sys image on adopted 2000 itself (not in the
lane's media), USBSTOR and USB8023 on adopted 2000, and a debugger
capture of the load-refused line. On 2000 SP3 the four probes were
attempted (`wwnames4-w2ksp3-*-c1`): WWXPGTH with the option off
started, and the other three ended before the command when the guest
shut down at logon, a rig failure; SP3 is read for that one probe only.
