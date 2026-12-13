# WDM 1.20 XP step 3 gate replay

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

[Record 0063 sections 5 and 8.2](../design/0063-wdm-120-xp-standard.md)
apply questions 590(b) and 593 per profile. Each profile needs an
empty projected loss list against the original baseline and the
preceding default set before its partial bindings can move behind
`WdmApproximate`. The [preflight](wdm-120-xp-step3.md) was rerun against
the original SHA-256-matched import inventory. This replay uses the
landed providers checked by the step 13 inventory,
plus the native-fold hash recorded in the [gate capabilities
receipt](wdm-120-surface/xp-step3-gate-capabilities.csv).

## Profile decisions

Each pair of counts is original baseline / preceding default. The
partial-only column covers confirmed default partials. The second
projection also withdraws hosted providers with qualification pending,
excluding the two protected 95 PCI imports. Both preserve the 98-family
critical-region pair and the live
native HalDispatchTable cell on NT 3.51, 4.0 and adopted 2000. Its
legacy table layout still needs XP qualification. Both projections count
an image once per profile. All four adopted Windows 2000 profiles
have empty loss lists for both projections. Each moves MmAdvanceMdl
behind WdmApproximate. The other nine profiles defer the gate. The
applied change adds zero XP pairs.

| Profile | Gated | XP / 466 partial rows | Partial-only losses | Including pending losses | FE fingerprint-dependent default images |
|---|---|---:|---:|---:|---:|
| 95 retail | No | 26 / 15 | 212 / 214 | 214 / 216 | 0 |
| 95 OSR2 | No | 26 / 15 | 212 / 214 | 214 / 216 | 0 |
| NT 3.1 | No | 14 / 13 | 95 / 95 | 108 / 108 | 0 |
| NT 3.50 | No | 14 / 12 | 95 / 96 | 109 / 110 | 0 |
| NT 3.51 | No | 15 / 12 | 106 / 109 | 119 / 122 | 0 |
| NT 4.0 | No | 11 / 9 | 107 / 110 | 121 / 124 | 0 |
| 98 FE | No | 1 / 12 | 144 / 151 | 144 / 151 | 25 |
| 98 SE | No | 1 / 12 | 139 / 144 | 139 / 144 | 0 |
| Me | No | 1 / 12 | 140 / 144 | 140 / 144 | 0 |
| 2000 RTM | Yes | 0 / 1 | 0 / 0 | 0 / 0 | 0 |
| 2000 SP1 | Yes | 0 / 1 | 0 / 0 | 0 / 0 | 0 |
| 2000 SP3 | Yes | 0 / 1 | 0 / 0 | 0 / 0 | 0 |
| 2000 SP4 | Yes | 0 / 1 | 0 / 0 | 0 / 0 | 0 |

On 98 FE, 98 SE and Me the 466 partial rows include KeDelayExecutionThread:
its default rows there are the system's delay (record 0109 section 3.1),
which the projection would withdraw, so the drivers that import it count
as projected losses.

On 98 FE, the pair is published only when the running NTKERN passes
the fingerprint. The call displacement may target the on-disk thunk
or the VMM rewrite to the resolved KfRaiseIrql/KfLowerIrql address.
Affected image rows carry `FE NTKERN fingerprint matched`. Their bind
and loss flags apply to that case. An unmatched fingerprint refuses
both names, so those images cannot bind through the pair in either
reference or in the applied set. The pair causes no withdrawal loss
on a match. For example, DRIVER/rthwcls.sys has both imports covered,
SP3/ks.sys still needs SeAccessCheck, and SP3/portcls.sys would lose
MmMapLockedPagesSpecifyCache in the hypothetical withdrawal. The
applied set preserves that mapping and the pair. The pair remains
class B because the 98 family lacks separate normal and special
kernel APC deferral and changes virtual IRQL in a critical region.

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

Run the receipt check with `make check`. Regenerate the projections
from the checked import receipt with `python3 -I -B src/qa/wdxp_step3_gate_manifest.py --write`.
To replay from the original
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

## Current step 13 binding inventory

The current binding report contains 614 readiness rows per profile and
supplemental rows for RtlMergeRangeLists, SeSinglePrivilegeCheck and
KeAcquireSpinLockRaiseToSynch. Regenerate it from the checked import
receipt with `python3 -I -B src/qa/wdxp_step13_manifest.py --write`.
The FE pair's conditional rows have zero unconditional bindings in
both mode columns. A matching NTKERN supplies the pair in either mode.

On 98 FE, 98 SE and Me the IoCreateNotificationEvent and
IoCreateSynchronizationEvent bindings provide case-insensitive local
events in the flat NTKERN root in kernel context. They return NULL for
names under `\BaseNamedObjects` and for calls outside kernel context.
NTKERN lacks a namespace shared with Win32 and NT kernel-handle scope.
A private namespace would leave Win32 and native NTKERN callers
resolving and closing different objects.
ReactOS: ntoskrnl/io/iomgr/ioevent.c was read for the initially
signaled event types and the kernel-handle request.

The 98-family KeAcquireSpinLockRaiseToSynch and KeDelayExecutionThread
forms apply to adopted images. The spin wrapper raises to DISPATCH_LEVEL
on a uniprocessor. The delay wrapper reports STATUS_SUCCESS for an
elapsed delay and passes other statuses through. Native 98 imports
keep their original addresses, and so does a Windows XP driver
loaded by NTKERN's own loader: it gets STATUS_TIMEOUT for an elapsed
delay and, on 98 SE and Me, a raise to 28. On 98 FE, which has no HAL
export for the spin lock, the supplement publishes the DISPATCH_LEVEL
form to every driver, so a natively loaded driver is exact there.
The step 13 matrix classes the delay and the SE and Me spin rows by the
native form (class C, record 0109 section 3) and the FE spin row exact. SeSinglePrivilegeCheck binds by default,
returning TRUE for KernelMode as XP does and FALSE for UserMode.
UserMode remains class C because NTKERN and VWIN32 provide no
authoritative effective process or impersonation token. A private
token store could not track arbitrary native callers' identity or
impersonation state. The earlier refusal applies to the old build.

## Range-list binding readings

RtlInitializeRangeList, RtlAddRange, RtlDeleteRange, RtlDeleteOwnersRanges,
RtlFindRange, RtlIsRangeAvailable, RtlFreeRangeList, RtlCopyRangeList,
RtlInvertRangeList, RtlGetFirstRange and RtlGetNextRange bind by default
through the shared wdmrange.c provider. The paths are WINWDM.386's
rangeExports on both 95 editions, WDMHOST.SYS fallback on NT 3.1
through 4.0, and WKW120 on 98 FE, 98 SE and Me. All eleven are
exact on those nine profiles, so the gate replay excludes them from
the withdrawal candidates. RtlMergeRangeLists remains held there.
Windows 2000 uses its native range-list exports. Step 12's historical
receipts describe the earlier refusal state.

The WWRNG.SYS emulator runs below each completed 39 checks with
zero failures and statuses matching XP SP3. The WWRNG.SYS SHA-256
was `7d29e578c874bd39360acf9b32d7c75fc1a1fe2cbbccf43b55fedbb5e6e720b2`.

| Profile | Job | Provider SHA-256 |
|---|---|---|
| 95 OSR2 | wwx98-rng-osr2-g1 | WINWDM.386 `9dc66cff529e7ee2cd4cf221755b1a3f11d8e3946030459fe1619013e42f373f` |
| NT 3.51 | wwx98-rng-nt351-g1 | WDMHOST.SYS `36a32a19103b2b85a9d0f74dfeaf47bacb1751273a8d8e34379268383835adf7` |
| NT 4.0 | wwx98-rng-nt40-g1 | WDMHOST.SYS `36a32a19103b2b85a9d0f74dfeaf47bacb1751273a8d8e34379268383835adf7` |

The wwe9rng emulator jobs wwx98-98fe-hj-rng-r8, wwx98-98se-hj-rng-r8
and wwx98-me-hj-rng-r8 each completed 21 checks with zero failures;
the 39-check probe ran on the 98 family as WWE9RNGX.SYS in
wwx98-98fe-gh-g2, wwx98-98se-gh-g2 and wwx98-me-gh-g2.
The [full range-list readings](wdm-120-98-family.md#range-lists-95-nt-31-to-40-the-98-family-and-windows-xp-sp3)
cover all nine profiles, including 95 retail, NT 3.1 and NT 3.50.
Each QEMU reading matches Windows XP SP3 line for line. The final
probe has 40 checks (an empty-list inversion added, record 0109
section 7), four conflict callback calls and matching shared and
conflict flags; the 39-check readings above are superseded by it.

## Guest probes for the current bindings

To repeat the range-list reading, build `src/qa/wwrng.c` with
`src/qa/wwrngbuild.py` (plain on 95 and NT, `--e9` on XP SP3,
`--tag WWE9RNGX --e9` on the 98 family) and run it on each
profile. Compare the statuses, outputs, callback calls and shared
and conflict flags in the log. The calls
below also describe additional cases for a wider comparison.

| Import | Call and observation |
|---|---|
| RtlInitializeRangeList | Initialize a caller-allocated list. Check empty links and zero count, flags and stamp. |
| RtlAddRange | Insert inclusive endpoints. Try shared and conflicting overlaps both with and without override and compare status, member flags and stamp. |
| RtlDeleteRange | Delete a matching endpoint/owner tuple, then repeat it. Check STATUS_RANGE_NOT_FOUND on the second call and the surviving members' flags. |
| RtlDeleteOwnersRanges | Mix two owners, delete one and confirm only its ranges are removed, including within an overlapping group. |
| RtlFindRange | Request aligned space between occupied ranges and at the upper endpoint. Compare returned start, exhaustion and conflict callback behavior. |
| RtlIsRangeAvailable | Test overlapping shared/exclusive entries, attribute masks and a rejecting or accepting conflict callback. Check the boolean and status. |
| RtlFreeRangeList | Free a populated list, verify the empty state and reuse it. Compare stamp and iterator invalidation with XP. |
| RtlCopyRangeList | Copy an overlapping list, mutate the source and check the copy is independent. Force allocation failure and check cleanup. |
| RtlInvertRangeList | Invert overlapping, adjacent and boundary ranges. Compare the complement and failure cleanup. |
| RtlGetFirstRange | Read an empty and a populated list. Check output pointer, return status and the first member. |
| RtlGetNextRange | Iterate in both directions, then check exhaustion and a stale iterator after mutation. |
| RtlMergeRangeLists | Load a driver with a static import on each hosted profile. Require a named unresolved import and no entry. |

Use separate adopted and native 98 FE, 98 SE and Me drivers where
specified. Probe both option modes for the partial bindings.

| Import | Call and observation |
|---|---|
| KeEnterCriticalRegion | On FE try matching thunk calls before and after native rewriting, and an unmatched fingerprint. With a match, enter twice and compare virtual IRQL and deferral of both normal and special APCs. On mismatch require refusal and no driver entry. SE and Me use the native pair. |
| KeLeaveCriticalRegion | Leave the nested region twice on each 98 profile. Check that the first leave preserves the region and the final leave restores virtual IRQL and releases deferral. On unmatched FE require named refusal. |
| KeAcquireSpinLockRaiseToSynch | Resolve the adopted HAL import and acquire/release from PASSIVE_LEVEL. Check DISPATCH_LEVEL under the lock and restored IRQL on release. Confirm native SE and Me retain their original address and raise to 28. FE has no native export: a natively loaded driver binds the published form and gets DISPATCH_LEVEL. |
| KeDelayExecutionThread | Call an adopted elapsed delay and an alertable delay interrupted by an alert or user APC. Expect STATUS_SUCCESS for expiry and the original interrupt status otherwise. Confirm the native import keeps its address and returns STATUS_TIMEOUT on expiry. |
| SeSinglePrivilegeCheck | Import the name on all three 98 systems and call it with a privilege LUID in KernelMode and UserMode. Expect TRUE and FALSE respectively, including for a privilege XP can grant to an authorized user token. |
| IoCreateNotificationEvent | Create/reopen a flat root name in kernel context with different casing and check same object, initially signaled, and no consumption by a wait. Try a nested name under BaseNamedObjects and a user-context call. Expect NULL with no handle published. |
| IoCreateSynchronizationEvent | Repeat the case-insensitive create/reopen and both refusals. For the local event, the first wait consumes the signal and the next zero-time wait times out. |
