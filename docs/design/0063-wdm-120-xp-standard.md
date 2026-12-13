# 0063 - WDM 1.20 to the XP standard

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"; (maintainers: "Yes, covers rdc-winwdm (Recommended)"), roadmap question 11), an independent review agreeing. Its questions 590 and 591 are answered by the maintainers (section 6): 590 by (b), not the recommended (c), and 591 by (a). The amendment for the answers to 590 and 591 is agreed once its own independent review agrees it (`AGENTS.md`, "How work is done").

**Roadmap:** 1.8 and 1.8-R, following task 1.7 and question 583.

## 1. What this record is

Task 1.8 adds the 148 demanded kernel and HAL module/name pairs found by
task 1.7 to the 466 names of `wdm.lib` covered by tasks 1.5 and 1.6.
The target is the XP x86 ABI and behaviour for those pairs on Windows 95
retail and OSR2, NT 3.1, 3.50, 3.51 and 4.0, Windows 98 FE and SE, Me and
Windows 2000. The measured 2000 inputs are RTM, SP1, SP3 and SP4. Detect
capabilities on other builds independently. Windows 3.x keeps its own
surface and level. The supplement and stubs keep the system's native WDM
and NDIS in place. A 2000 stub affects only its adopted images.

## 2. What it rests on

- Task 1.7 at `a4792f90`: [audit, inputs and hashes](../testing/xp-surface-audit.md),
  [surface](../testing/wdm-120-surface/xp-surface.csv),
  [work list](../testing/wdm-120-surface/xp-worklist.csv) and
  `src/qa/xp_surface.py`. The demand counts are imports by distinct XP
  images for each pair. A sum across names counts an image once for each
  name it imports. A catalog proves a spelling exists in a measured
  build; a source table proves a binding was inventoried. Each still
  needs the ABI and contract checks below.
- Design records [0039](0039-wdm-120-beside-a-native-wdm.md),
  [0040](0040-wdm-120-remaining-names.md),
  [0041](0041-wdm-120-supplement-names.md) and
  [0042](0042-wdm-120-opt-in.md) supply the resolver orders, common imports,
  detectors, object ownership, level rules and option recovery.
- XP DDK 5.1.2600.1106 `inc/ddk/wdm/wxp/wdm.h` and
  `inc/ddk/wxp/ntddk.h`, and WDK 7.1.0 7600.16385
  `inc/ddk/{wdm,ntddk,ntifs}.h`. Section 7 indexes kit lines by name.
  Conditional declarations and macros require reading the surrounding x86
  branch. Confirm actual XP COFF import kinds, decoration, stack cleanup,
  parameter and object layout, IRQL and return behaviour before building a
  thunk. A later WDK declaration is corroboration only where its contract
  agrees with XP. The header and library hashes used by the audit are in
  its input table. The WDK 7.1 headers used here have SHA-256s
  `f9765604e76bdb36b3456b11ec5a22db4be09dbb5154563390aa0440781e148d`
  (wdm.h) and
  `5e2f8a81e82ae74bbbafaaf4e0ab9712e123d13ee751e4dee55c0941eff1e39c`
  (ntddk.h).
- xHCI98 at `044021d0178de83f8c6b0818bc3aa1ecc10cc2f5`, inspected
  read-only. Each group starts with its precedent. An avoided name here
  means the checked driver sources and import gates offer no implementation
  of it for this purpose. Reuse design facts only. Write every new body in
  this tree, including portable code.

## 3. How the names are supplied

Section 7 gives the original audit state for every name and backend. In
each group below, keep a proven native binding where listed and verify
its XP contract. NT means all four versions individually, with the
version-specific gaps in section 7. The 98 family means FE, SE and Me,
each with its own detection and registration. 2000 means the four
measured stub profiles. For existing project bindings, apply the same
contract tests as for a new binding. A proposed fallback applies where
the corresponding native service is absent. Questions 590 and 593 govern
partial bindings across both the 148 XP-extra pairs and the 466 names in
`wdm.lib`. Step 2 qualifies exact forms needed for default loading before
step 3 moves the remaining safe partial rows behind `WdmApproximate`.
With the option off, refuse an import of an option-only row and name it.
Question 316(b) also applies with the option on. Hold a name whose
result could be mistaken for a security grant, a usable address, a real
resource claim or a notification that cannot occur. Failure on invalid
input can be part of an exact implementation. Failure on a valid input
that XP handles remains a limitation. The Windows 95 resource reports
satisfy this rule through [record 0064](0064-windows-95-resource-reports.md)
and bind by default.

WINWDM's `vxd_loader.c:241` and `vxd_lookup.c:22` use common kernel
and HAL tables. Check the imported module against the XP pair when adding
entries, and share WDM declarations with the NT backend. NT uses the
existing override, native kernel/HAL and fallback order in
`src/host/hexport.c:66`, including its bus-data wrappers and NT-specific
overrides. Detect optional primitives through the loaded images and
keep static imports to the relevant allow lists. A version gate selects
a verified ABI when needed. It does not establish that an export exists.

On the 98 family extend `mkw120sys.py` and the detector lists with
module-qualified pairs. Register an absent name only when its whole
contract group can use the objects on that host. Use the common imports
or a typed address obtained from a detector for an optional primitive.
Existing native halves of pairs keep their providers. On 2000 use
`src/w120/wkw120stub.c:311` and `:332` with `mkw120stub.py`: existing
scoped overrides, documented native resolution and then supplement
entries. Generate an audited allow list for safe native lookups and
never ask the old system resolver blindly for a missing name
(`src/kernel/wkw120ask.h`). Supply module-qualified HAL fallbacks when
needed. A mixed family may use a scoped NT or 2000 binder override only
if every creator, user and destructor in scope agrees on ownership.
On 98, inability to use a native object without replacing the native
half is a reason to hold the binding. The runtime routine lookup shall
agree with static function binding for the names it can express. It
shall not present a data address as a callable routine.

### 3.1 Bus data, address translation and resource ownership

xHCI98 uses native `HalGetBusData` from offset zero
(`scripts/import-gate/xhci98-imports.allow:176-181`), uses the offset
calls on its MSI path (`src/msi4nt.h:3493-3507`), and takes translated
start resources in place of `HalTranslateBusAddress` (import gate:222).
Take the bus-owner and translated-resource approach where the native
route is available. The client avoids the other resource APIs and
cannot substitute for drivers that import them.

- **95.** The four partial bus-data calls in `vxd_pci.c:98` serve PCI
  only. In step 2 make `HalGetBusData` and `HalSetBusDataByOffset`
  exact for PCI on retail and OSR2 (maintainers, question 592). Use
  the validated bus owner, serialized access and XP's absent-slot,
  offset and short-transfer results. Keep these two names in the
  default binder at every step. Dispatch other bus types separately.
  Serve them where exact, expose a safe partial bus-type route only
  with the option, and leave an unsupported route unsupplied under
  316(b). For the other two bus-data calls apply the same contract
  tests, with step 2 qualifying them early if default loading needs
  them. For the partial translations (`vxd_irq.c:234-261`), prove the
  assigned resource, bridge window and IRQ routing for the device's
  bus. Refuse unknown routes and unrepresentable physical addresses.
  Supply description, configuration and detected-device queries over
  CONFIGMG and the hosted tree. Assignment requires the system's
  resource arbiter. Record 0064 supplies exact `IoReportResourceUsage`
  and `IoReportResourceForDetection` in both modes on Windows 95. The
  arbiter checks hosted claims and the allocated CONFIGMG configurations
  and preserves the previous claim on a failed replacement.

- **NT.** Keep `hexport.c:25-32` forwarding the four bus-data calls to
  native handlers with the hosted PCI route for buses the HAL lacks.
  Keep native translations and description queries. Detect the older
  HAL's slot/assignment capabilities, especially on 3.1. Use the NT
  resource map and the hosted PnP tree where applicable. The host's
  report wrapper and a host-only detected devnode need proof of
  native arbitration and enumeration before exact classification.
- **98/Me.** Preserve native pairs per edition. Detect CONFIGMG, PCI
  and resource services for the missing variants; translate resources
  in the system's domain. Supply the missing `HalSetBusData` exactly
  by forwarding to native `HalSetBusDataByOffset` at offset zero,
  preserving the byte count (XP DDK `ntddk.h:19843-19864`). An offset
  read can use a verified native prefix read where byte-count semantics
  match. Missing bus or arbitration services impose the same limits as
  on 95.
- **2000.** All 13 are catalogued native. Verify native fallback
  addresses and that slot/claim calls belong to the running HAL.
- **Tests.** Valid and absent bus/function, misaligned and truncated
  transfers, read-only registers, bridge I/O versus memory windows,
  shared IRQ, invalid route, tree and description callbacks, conflict
  override, failed publication and rollback of the claim.

### 3.2 Process, thread and version

xHCI98 looks up `RtlGetVersion` on demand (`src/cm/cm_oscnt.c:337`),
avoids a general `PsGetVersion` import on 98
(`scripts/import-gate/xhci98-imports.allow:214`) and imports it in the
NT power-filter build (`src/pfw/nt/pfw-sys-imports.allow:9`). Take
capability detection, with the supplemental version contract below.
Its x86 HCD gate does not use the other identity APIs.

- **95.** Source thread identity from the scheduler's actual current
  thread, and process identity from a verified VMM process/context
  service with lifetime tracking. The partial shared process object
  in `vxd_hio.c:1091` cannot model NT EPROCESS. The constant PID and
  scheduler pointer in `vxd_sched.c:899-900` need review despite the
  audit's E marks. Any synthetic IDs or process objects serve hosted
  contexts only, with stable per-context identity, no native object
  interchange and no promise for foreign contexts. Read the actual
  OS build and product facts; give FALSE for the NT advanced-server
  predicate on a non-NT host.
- **NT.** Keep the host's current-thread and old version bindings
  after ABI verification. Bind the process alias to verified
  `IoGetCurrentProcess`; return creator IDs, distinct from attached
  process identity, only from an available verified query. Discover
  `PsGetCurrentProcessId` natively on NT 4.0 and verify its semantics.
  Without a documented source of a creator ID on the older kernel,
  leave that row held or partial. Use native product/SKU data for
  `MmIsThisAnNtAsSystem` where the export is absent and the facts
  suffice.
- **98/Me.** Keep catalogued process/thread exports where present,
  else use typed native aliases if the object and lifetime agree.
  Exact NT identity and IDs require a native source. Use the running
  system's version facts as the fallback for available helpers when
  the supplemental tier is unavailable. Once the required bindings
  are published, `PsGetVersion`, `RtlGetVersion` and
  `RtlVerifyVersionInfo` use Windows XP 5.1.2600 at option 1 and
  Windows 7 6.1.7601 Service Pack 1 at option 2. Both options use the
  system's own `IoIsWdmVersionAvailable` answer by import and lookup.
  The recorded installed-version answers for Second Edition and Me
  came from earlier supplement builds.
  [Design record 0042, section 4.2](0042-wdm-120-opt-in.md#interim-wdm-level-on-windows-98-and-me).
  [Issue 0012](../issues/0012-win98se-option-1-version-helpers.md).
- **2000.** Use verified `IoGetCurrentProcess` and
  `KeGetCurrentThread` aliases for the absent public spellings, and
  native IDs and product facts. Build the three absent version
  helpers over those facts.
- **Tests.** Compare thread versus process identity through a thread
  switch and process attach/detach. Check stale IDs, a missing
  provider, and separate creator and current process. The portable
  version trio checks basic and extended struct sizes, termination
  and service pack data, hierarchical major/minor/build comparisons,
  masks and condition operators, invalid combinations and mismatch
  status. Check workstation/server facts without inferring them from
  the WDM level.

### 3.3 DPCs, dispatcher and locks

xHCI98 uses ordinary `KfAcquireSpinLock` and `KfReleaseSpinLock`
(`scripts/import-gate/xhci98-imports.allow:110-111`) and avoids queued
locks and flushing in that gate. Its NT power filter imports
`KeNumberProcessors` (`scripts/import-gate/xhcipfw-imports.allow:14`).
Take the distinction between library spelling and native ABI and
derive processor facts from the running scheduler.

- **95.** Give the four in-stack calls one queued lock protocol over
  the XP handle layout and the backend's IRQL primitives. Normal
  acquire saves old IRQL, normal release restores it; AtDpcLevel
  variants leave it alone. Preserve queue handoff and ordering on
  supported CPUs, including a release racing an enqueue; no pool
  allocation. On 95 retail and OSR2, bind both pairs by default. The normal
  pair uses hal.dll and the AtDpcLevel pair uses ntoskrnl.exe, as in the XP
  import audit. The hosted plain spin-lock entries use UP IRQL exclusion
  without putting a plain-lock sentinel in the queued lock word.
  The baseline-retained partial target setter in `vxd_sched.c` binds
  by default. The UP queue owns only processor zero and ignores the
  target. The setter stores zero for processor zero and preserves the
  field for other numbers. XP stores Number + MAXIMUM_PROCESSORS
  without validation. Exactness requires matching XP's field encoding
  and qualifying dispatch through the UP queue. Give flush a scheduler barrier for queued
  callbacks, including the running callback and correct IRQL. The XP flush
  contract requires PASSIVE_LEVEL at entry. The hosted implementation
  also requires an initialized scheduler and refuses other calls.
  [Microsoft KeFlushQueuedDpcs reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-keflushqueueddpcs)
  Review
  low/medium/high importance, pulse, priorities, mutex reads,
  affinity masks and processor count against the scheduler, rather
  than crediting a field store alone.
- **NT.** All four editions' four partial in-stack calls
  (`hkernel.c:204-235`) use plain locks. Replace them as a family with
  an XP-shaped queued protocol for hosted-owned locks. Keep partial or
  hold where the same lock can pass to a native user with an
  incompatible protocol. Use the native target setter on 3.51/4.0
  and native importance on 3.51/4.0. On 3.1/3.50 the target setter
  needs processor-targeted queue primitives. The baseline-retained
  partial importance no-op in `hkernel2.c` binds by default and keeps
  the native queue's default importance. Exactness requires verified
  native queue ordering. A later host-owned queue can give those
  semantics for its DPCs alone.
  A flush that drains only hosted work stays partial on every NT
  release without a verified native barrier. Translate dispatcher
  operations through the native ABI wherever available.
- **98/Me.** Keep native importance and SList ops where detected.
  Read the active processor count from the verified scheduler and
  publish corresponding count and mask. Use the shared lock code
  with verified native IRQL and atomic helpers on exclusively
  supplement-compatible lock objects; native/portable mixtures must
  use one protocol. DPC target, importance and flush require NTKERN
  or VMM scheduler participation for native queues. Keep local
  approximations partial and hold unsafe mixes.
- **2000.** Keep native dispatcher and DPC setters. Supply the four
  queued names as one stub-scoped group with the same lock ownership
  rule. Flush requires a barrier reaching the system DPC queues.
  A stub-only sentinel cannot by itself prove the native drain.

Supply the remaining callable gaps as follows:

- `ExTryToAcquireFastMutex` (98/Me): portable fastcall try-acquire using the
  native `FAST_MUTEX` layout (XP DDK `inc/win_me/wdm.h:6223-6229` and XP
  `wdm.h:7905-7911`). Verify the protocol with native acquire and release.
  Raise to APC_LEVEL, atomically claim a free mutex, record the owner and
  saved IRQL on success and restore IRQL on failure. Hold until native
  interoperability is verified.
- `KeRaiseIrqlToDpcLevel` (98/Me): typed wrapper over native `KfRaiseIrql`
  at DISPATCH_LEVEL, returning the old IRQL (XP DDK
  `inc/win_me/wdm.h:6053-6059`).
- `KePulseEvent` (98/Me and NT 3.1/3.50): held until a verified dispatcher
  primitive can perform the pulse as one operation with XP wakeup,
  prior-state and wait semantics.
- `KeReadStateMutex` (98/Me): portable read of the native mutex's
  `Header.SignalState` after verifying the dispatcher layout (XP DDK
  `inc/win_me/wdm.h:5562-5569,5636-5642,5793`).
- `KeSetBasePriorityThread` (95 and 98/Me): held until a verified scheduler
  primitive can set the actual base priority with XP increment and
  previous-value semantics.
- `KeAcquireSpinLock` and `KeReleaseSpinLock` (95 and 98/Me): stdcall
  `hal.lib` thunks over the host's verified `KfAcquireSpinLock` and
  `KfReleaseSpinLock` fastcall targets. Store the acquired IRQL result
  through the caller's old-IRQL pointer and pass that value to release, as
  in the XP x86 macros (`wdm.h:7467-7468`).
- `Exfi386InterlockedDecrementLong` (95, NT 3.1 and 98/Me): portable
  fastcall wrapper over a verified atomic decrement, mapping its new value
  to the XP negative, zero or positive result (`ntddk.h:6782-6802`).
- `InterlockedExchangeAdd` (98/Me): portable fastcall atomic add using a
  verified 32-bit compare-exchange retry loop, preserving ordering and
  returning the old value (`ntddk.h:6844-6847`).
- `ExfInterlockedCompareExchange64` (all 12 profiles, including 2000):
  portable fastcall entry over locked CMPXCHG8B, returning the original
  64-bit value (`ntddk.h:6864-6871`). Detect the instruction before binding,
  using the capability behind `PF_COMPARE_EXCHANGE_DOUBLE` (`ntddk.h:9384`,
  `src/kernel/wdmcpu.c`). On a CPU without CMPXCHG8B hold the name in both
  modes, refuse imports and leave XP readiness incomplete.

- **Tests.** Check x86 HAL fastcall and kernel import forms at the
  real call site. Exercise FIFO, three-way handoff, enqueue/release
  races, nesting, IRQL restoration, priority and target, queue
  cancellation and flush concurrent with insertion and execution.
  Verify mutex, event, mask and priority returns, including a fast
  mutex shared with native acquire and release. For compare-exchange,
  decrement, exchange-add and SList, check XP old-value and result
  conventions, alignment, contention, overflow and ordering. Verify
  strict import refusal on a CPU without CMPXCHG8B.

### 3.4 Memory and mappings

xHCI98 keeps DMA through the adapter and avoids `MmGetPhysicalAddress`
in its HCD gate (`scripts/import-gate/xhci98-imports.allow:210`);
Stor98 imports `MmIsAddressValid` on NT
(`scripts/import-gate/stor98-imports.allow:27`). Take adapter ownership
for DMA and preserve the actual memory-query APIs for XP clients.

- **95.** Extend the VMM page allocator in `vxd_mem.c:285-322`.
  The partial Allocate/Free SpecifyCache pair currently uses cached
  memory and filters ranges after allocation, with the cache request
  ignored. Require a verified physical limit, boundary and cache
  policy before publication. Use the VMM's owned pages and mapping
  services for noncached and video pairs only if the attributes and
  absence of conflicting aliases can be established. Preserve page
  holds and free by allocation provenance. Review physical address,
  validity and section locks against their actual residency rules.
- **NT.** Keep native mapping and memory primitives where present.
  The partial Allocate/Free SpecifyCache pair on all four releases
  (`hwdm.c:387-415`) accepts cached allocations, filters placement,
  and frees by base. Exact needs a verified allocator able to honor
  noncached and write-combined requests where XP supports them,
  placement and boundary without unsafe aliases, and a matched free.
  Keep the cached subset partial until then. Never substitute an
  uncached I/O mapping alongside cached RAM. Fill nonpaged validity
  only with a native query or validated owned-region rule.
- **98/Me.** Keep native contiguous allocate/free and address queries
  as listed. Bridge cache and mapping operations through proven VMM
  page services with native provenance. A supplement-owned region
  cannot stand for arbitrary NTKERN pages.
- **2000.** The 19 pairs are catalogued native. Verify cross-module
  resolution and paired mapping and unmapping on each profile.
- **Limits and tests.** Unsupported session mappings, system views,
  secure/unsecure memory and remapping user addresses require the
  actual memory manager's view, pin, teardown and protection
  semantics. Supply only over an equivalent native primitive or a
  fully owned region. Otherwise hold them. Test physical zero,
  overflow and 4 GiB edges, low/high limits, crossing boundaries,
  fragmentation, all cache modes, no alias, section reference
  lifetime, bad addresses, process exit while pinned, unmap/free
  pairing and failure cleanup. A failed mapping never grants access.

### 3.5 Data exports

xHCI98's Stor98 uses the native `MmSystemRangeStart` cell on NT
(`src/stor98/src/cmlinknt.c:94-95,151` and
`scripts/import-gate/stor98-imports.allow:27-28`). Its NT power filter
uses the processor count cell. Take real typed data imports. The
driver gates offer no provider for the other five cells.

- **Bind the cell.** The VMM loader writes the resolved address to
  the PE IAT (`vxd_loader.c:568-575`); NT's host does the same in
  `hload.c:995-1009` after `WhResolveImport`. Publish the address of aligned,
  resident, read-only-by-contract storage for the lifetime of the
  image; when a native value can change, bind its native address.
  Resolve the same module/name for code and data, but verify the
  linked export and import kind, indirections and section. A data
  miss must refuse the load even with the test loader's
  `WK_LOAD_RUN`; the VMM function placeholder is executable bytes.
  The XP IAT alone does not identify a consumer's operand type, so
  use the known data manifest and verify the actual probe operands.
- **98/Me and 2000.** Generalize the 98 DATA export precedent in
  `mkw120sys.py:341` and `wkw120list-xp98.txt`, and register only
  verified cells under their own library using the VxD tables.
  Preserve existing native data. For 2000 add typed native DATA
  import-table entries to the stub's verified system set as needed,
  following `wkw120stubsys.c` and permitting a static import only
  across builds where that pair is proved present. Check that the
  resolver returns the address in the proper section or use the
  typed import; do not infer data support from its routine lookup.
- **Address limits.** `MmHighestUserAddress` and
  `MmSystemRangeStart` are pointer-valued cells and
  `MmUserProbeAddress` is an integer-valued cell on XP x86 (XP
  `ntddk.h:9290-9297`, WDK `ntddk.h:7493-7500`). The highest address
  is inclusive; a probe boundary and the start of system space are
  different facts. Use the running system's verified native values.
  Correct the NT fallback defect in `src/host/hkernel.c:754,822`:
  it binds `MmUserProbeAddress` to `0x7ffeffff`, the highest user
  address. Use a separate integer cell for the verified guard-page
  boundary, `0x7fff0000` for the standard XP x86 address split
  (XP DDK `inc/ddk/wxp/ntddk.h:9290-9297` for the XP data ABI
  and `inc/ddk/w2k/ntddk.h:6049-6051` for the constants).
  Review the 98 `0x7fffffff` alias (`wkw120.c:46-47`) against the
  same distinction. On 95 and the 98 family,
  a hosted limit may only describe a deliberately enforced address
  domain with validated per-context probes. An address comparison by
  itself never proves ownership, access or residency. Hold a cell
  where the boundary cannot safely be represented.
- **Other cells.** For `HalDispatchTable`, XP `ntddk.h:20354-20400`
  and WDK `ntddk.h:11569-11614` distinguish the provider's exported
  table from the client's pointer. Bind the table address with the
  verified XP layout and version; the import's one indirection is the
  IAT. On NT and 2000 check native version, size and callable slots
  before passing through. An older live table cannot be advertised
  as XP's version. On 95, 98/Me and older NT without a matching
  table, hold it unless every required typed slot can be backed, or
  there is an approved reduced table with safe typed failures.
  `KdDebuggerEnabled` is a byte from live debugger state. A constant
  FALSE is truthful only where the backend cannot enable a debugger.
  `NlsMbOemCodePageTag` is a BOOLEAN about the active OEM code page
  (XP `wdm.h:1428-1440`), not the ANSI code page. Use verified native
  data or source it from the same OEM conversion tables each
  backend actually uses. Keep a fixed value partial if the code page
  can change or lacks a reliable source. `KeNumberProcessors` in
  section 3.3 is also data; match its x86 size and ABI.
- **Tests.** Dereference each cell from a real typed import. Check
  alignment, size, storage, section and lifetime, address-versus-value,
  a live change where supported, exact boundary layout, debugger
  state, SBCS and DBCS OEM cases, all reachable dispatch slots,
  wrong version and missing data. Never promote a conservative
  stand-in to exact merely because it binds.

### 3.6 Security descriptors and access

The xHCI98 HCD provisions devices with `IoCreateDevice`
(`scripts/import-gate/xhci98-imports.allow:74`); no demanded Se
provider was found in the driver sources/gates. Its consumer approach
does not give XP token or ACL semantics.

- **95.** A portable descriptor validator can be exact with the XP
  documented structures. Assignment and deassignment for project
  descriptors need a matched allocator and inheritance. Access checks
  need a real subject context, mappings, owner, privileges and access
  mode. No equivalent native NT token/ACL substrate was identified.
  Hold full access checks and assignment to native objects; permit
  only a documented hosted subset if approved. Never synthesize a
  successful access decision.
- **NT.** Preserve native Se exports as each version provides them.
  Fill a missing validator with portable code. Pair assignment and
  free, using native subject/security functions where the complete
  contract can be established. Do not construct native tokens in
  private layouts.
- **98/Me.** Native assignment/deassignment where detected must stay
  paired. The validator can use portable descriptor logic; missing
  access and assignment semantics have the same token/ownership
  limitation as 95. **2000.** Use the four native pairs.
- **Tests.** Absolute and self-relative descriptors, bad lengths and
  offsets, principals, null versus empty DACL, allow and deny order,
  generic mapping, privilege and impersonation, inherited ACLs,
  allocation failure and deassignment exactly once.

### 3.7 Hard errors and verification

xHCI98 avoids these five names in its driver gates; its HCD uses
ordinary device and interface operations
(`scripts/import-gate/xhci98-imports.allow:74,167`). Keep error
propagation as a baseline; the client approach supplies no UI or
verification provider.

- **95.** Replace the partial no-op `IoSetHardErrorOrVerifyDevice`
  (`vxd_hio.c:1090`) with per-IRP and per-thread referral state plus
  a device reference. Use the owning volume's verify path and clear
  state on completion or thread teardown. The partial
  `IoRaiseInformationalHardError` logs instead of presenting an
  error (`vxd_obj.c:1062`). A UI bridge would need a verified
  session/thread route, asynchronous lifetime and response policy.
  Logging can remain partial with a truthful delivery result.
- **NT.** Keep native hard-error operations where exported. Bridge
  missing thread mode and device-to-verify calls only over a proven
  native referral/mode primitive; state private to hosted I/O
  cannot see native referrals. **98/Me.** Keep native bindings if
  detected and route through a verified NTKERN/VMM equivalent. A
  private verify queue or log-only user notification has the same
  limitations as 95. **2000.** Use the five native calls.
- **Tests.** Set and retrieve device, replace and clear the reference,
  removal during verify, suppression and mode restore, no session or
  reporting failure, and exact completion and ownership rules for
  the hard-error IRP.

### 3.8 Files, disks and volume names

xHCI98 avoids the demanded file/partition helpers in its kernel
driver gates. Its HCD obtains an object with
`IoGetDeviceObjectPointer` (`scripts/import-gate/xhci98-imports.allow:189`).
Take normal file and device open paths and keep object/handle kinds
distinct.

- **95.** Implement `ZwOpenFile` over the `vxd_file.c` worker and
  handle table, preserving `FILE_OPEN`, caller options, sharing, access,
  status block and close ownership. Native NT object attributes and
  names outside the hosted/IFSMgr domains remain limited. Implement
  common disk parsing portably over sector I/O and verify drive
  aliases via the actual mounted volume. An emulated partition map
  cannot take the place of the system's boot or mount state.
- **NT.** Keep native opens and disk operations where available.
  Use `ZwCreateFile` with open disposition for a missing equivalent;
  use detected older HAL/IOCTL disk services with the correct
  object and media ownership. **98/Me.** Use native `ZwCreateFile`
  for the open path and verified block/volume I/O for disk routines,
  subject to the same system boot/mount limitation.
- **2000.** Keep native `ZwOpenFile`,
  `RtlVolumeDeviceToDosName` and boot information. Alias
  `IoVolumeDeviceToDosName` only after matching output allocation
  and status semantics. Bridge the other absent names over verified
  disk IOCTLs and native primitives. Portable parsing may supply
  read/signature and MBR operations, once the contract is verified.
  Disk creation, writes, verify, partition updates and system
  partition setting require the real owner's locking, invalidation,
  layout and boot-state semantics. Missing GPT or native authority
  means hold the unsupported operation or document an approved
  MBR-only subset. No raw write substitute on a mounted volume.
- **Tests.** Path and object options, sharing and access failures,
  short reads and close, variable sector size, MBR primary and
  extended entries, GPT header/entry CRC and overflow, signature,
  sparse/malformed media, native volume buffer ownership, power-loss
  and concurrent mount/write failures on disposable images.

### 3.9 Exceptions, stack inspection and debugger

xHCI98 uses `DbgPrint` in the HCD gate
(`scripts/import-gate/xhci98-imports.allow:127`), avoids these
extended debugger and exception entries there, and supplies no
general provider. Take its logging approach for a reduced diagnostic
path only.

- **95.** Use WINWDM's x86 exception chain in `wkseh_disp.c:141`
  for the two non-returning status raises, limited to contexts where
  it owns the chain. The partial `DbgPrintEx` in `vxd_obj.c`
  needs XP component/level filtering, correct varargs, output and
  return semantics. Route debugger control and break status through
  a verified debugger service; a log or raw breakpoint is partial
  and the latter is unsafe without a handler.
- **NT.** Preserve native raises and break status where exported.
  Use verified `ExRaiseStatus` for missing raises, with the actual
  exception status and unwind. On NT 3.1/3.50/3.51 the partial
  `DbgBreakPointWithStatus` logs and ignores the break. On all four
  releases partial `DbgPrintEx` and `vDbgPrintEx` lack native XP
  filter semantics, and partial `KdEnableDebugger` and
  `KdDisableDebugger` have fixed results
  (`hkernel.c:812`, `hkernel2.c:683-692`). Exact needs the live
  kernel debugger and equivalent filtering and state transitions.
  Where absent, offer a scoped logger only as partial and refuse
  unsupported debugger operations truthfully.
- **98/Me.** Keep native raises where listed and use the native
  raise primitive otherwise. Extended logging, breakpoint and
  debugger control have the same host-state limitation. **2000.**
  Keep native entries except the two missing extended print forms.
  A wrapper can apply software filters to hosted output while the
  native debugger owns its state, so it stays partial without parity.
- **Tests.** Catch and unwind the two statuses, verify non-return
  and address, test mixed native/host frames and malformed chains.
  Use checked x86 stack bounds and frame conventions for caller and
  frame-chain queries. FPO, foreign stacks, unavailable bounds and
  missing user walks require a proved unwinder or a documented
  partial walk. Test frame count and termination, recursion, masks,
  formatting/truncation, disabled debugger results and typed ABI.

### 3.10 Strings, arithmetic and bitmaps

xHCI98's gate imports `RtlInitUnicodeString`
(`scripts/import-gate/xhci98-imports.allow:157`) and avoids the
demanded routines in this group. That consumer idiom does not
replace their contracts.

Use the portable library on 95, and for gaps on each NT version and
98/Me; 2000 keeps native calls. Reuse `wdmrtl.c` and `bitmap.c`.
For case-insensitive byte and Unicode operations source the host's
actual case tables. ASCII folding is partial when XP-compatible
non-ASCII mappings cannot be supplied. Match counted-string
truncation and length changes, bitmap search/tie rules, signed
large-integer division and optional remainder under the x86 ABI.
Test empty, embedded NUL, odd and maximum lengths, mixed case and
non-ASCII pages, prefix versus equality, zero-run boundaries, every
base and overflow for conversion, negative quotient/remainder and
divide faults. Check each export decoration and return layout.

### 3.11 DMA, controllers and beep

xHCI98 avoids the named legacy HAL adapter and buffer functions and
uses `IoGetDmaAdapter` and its operations table
(`scripts/import-gate/xhci98-imports.allow:97,211-213`). Take the
single adapter's ownership model. XP clients still need the imported
legacy route.

On 95 extend `vxd_dma.c` and the hosted dispatcher for DMA/controller
objects. Keep the present mapped adapter group only after verifying
common buffer addresses, map registers and limitations of the VMM
DMA provider. On NT keep each available native call and adapt a
missing call over the same adapter and queue owner. On 98/Me keep
the native pairs listed and use native adapter operations where the
object ABI matches, with a controller object wholly owned by the
supplement if all its entry points are absent. 2000 keeps all 13
native calls. Give controller allocation one serialized owner, with
callback/deferred-action semantics and removal cleanup. Use a
verified native timer/speaker service for beep or a documented
unsupported result. Crash-dump registers require reserved,
crash-safe native resources and stay held without them. Test
common buffers, width, direction, register starvation, partial
transfers, adapter release, callback order, teardown with work
pending, speaker failure and no ordinary allocation on the dump path.

### 3.12 Range lists

xHCI98 offers no range-list provider in its driver gates, using the
translated resource list instead
(`scripts/import-gate/xhci98-imports.allow:222`). Take translated
inputs where applicable; they cannot implement the range-list ABI.

On 95, all NT gaps and each of 98 FE, SE and Me, supply the complete
portable XP structure and iterator family over the backend's pool.
On 2000 preserve the native family as a unit. Do not mix a portable
list or iterator with native mutations unless layouts, lifetimes and
pool ownership are proved interchangeable. Match inclusive 64-bit
intervals, shared/conflicting ranges, owners and flags; allocate
before publishing changes. Test initialization, add/delete and
owner removal, copy/invert, availability with callbacks, aligned
find with shared/blocked ranges, first/next and mutation, endpoint
overflow and out-of-memory rollback.

### 3.13 Bug checks and reason callbacks

xHCI98's Stor98 gate imports `KeBugCheckEx` in its amd64 build
(`scripts/import-gate/stor98-imports.allow:46`); the driver gates
offer no reason-callback provider. Take a native terminal call when
available, with no assumption that it dispatches a new callback class.

On 95 route `KeBugCheck` through the existing hosted crash path
(`vxd_obj.c:1028-1052`). Add reason registration and callback
dispatch before that path stops, with no locks requiring a live
peer and no allocations at crash time. It is partial for crashes
outside WINWDM and for dump reasons the VMM cannot provide. On
all four NT releases, and 98/Me, pass through the native bug check
or use a verified `KeBugCheckEx` adapter. A private reason list
cannot observe native bug checks. On all four 2000 profiles use the
native bug check; reason callbacks require native dump integration
that the catalogued interfaces do not show. Hold unsupported
reasons unless a safe partial form is approved. Do not register a
callback with success when no matching reason can ever fire.
Test callback record state, duplicate registration, deregistration,
crash ordering, reason-specific payload sizes, reentrancy and
non-return via a controlled crash hook.

### 3.14 Reinitialization, registry, timers, zones and UUIDs

xHCI98 uses dispatcher timers and Stor98 uses native registry opens
(`scripts/import-gate/xhci98-imports.allow:103`,
`scripts/import-gate/stor98-imports.allow:31`); the gates offer no
provider for the ten demanded entries. Take native timing and
registry operations when they preserve the caller's semantics.

On 95 use the hosted boot/reinit queue and the VMM registry. Emulate
timer handles through the host's object and scheduler services only
where access, naming, expiration and wait/cancel lifetimes agree.
On NT use native calls first, fill schedule gaps with the host's
boot pass and registry helper gaps with the existing registry
wrappers. True boot reinitialization requires a boot start before
the relevant phase. On 98/Me use the native zones where detected,
bridge registry and timers to native objects only when their
ownership and namespace match, and hold boot callbacks where
supplement initialization misses the boot phase. On 2000 take
all ten native calls. Implement the zones portably where absent
with the XP layout and alignment. UUID creation needs a verified
unique seed or persistent epoch/sequence, clock rollback handling
and XP status rules; a host-local counter alone is partial.
Test boot versus normal reinit ordering and counts, missing phase,
registry roots and errors, zone alignment and extension failure,
timer handle rights/signal/cancel races and close, and UUID
collisions, restart and rollback cases.

## 4. Level reporting and binding

Use two gates. The task 1.5/1.6 readiness tests continue to cover the
466 names and their approved opt-in forms. The XP gate covers the
148 additional pairs for the running backend. Default 1.20 requires
both surfaces to be exact, including validated native pass-throughs:
no missing, partial, held or unknown row and no failed detection or
registration. Never take an opt-in row as proof for the default. Retain
the existing lower answers while this condition is false. Under the
maintainers' answer to question 591, (a), the opted-in 1.20 answer keeps
its 466-name meaning through step 12, with XP readiness reported
separately. From the final step, step 13, it also requires all 148
pairs bound in the opted-in set. A qualified partial binding can count
toward the opted-in set for its surface. Default 1.20 requires exact
coverage, and a held pair prevents XP-standard readiness.

Task 1.8's rule to report 1.20 "without the user's option"
(maintainers; question 583) amends question 516(a) for the fully exact
case only. This changes record 0042 sections 4.2 and 4.6 for level
reporting and completeness, section 4.9 for the published snapshot
and stub table, and sections 4.8 and 4.10 for their tests and readings.
The existing option remains required for an approximate 1.20 answer.

- Windows 95 retail and OSR2 start at 1.0. `WkPlat31WdmImplemented` and
  `WkIoSetReportedLevel` publish the verified level, with
  `WdmMaxLevel` only lowering it. `IoIsWdmVersionAvailable` keeps its
  existing major/minor comparison.
- NT 3.1, 3.50, 3.51 and 4.0 start at the host's 1.10. Apply each
  detected backend's gate before `WhLevelImplemented` determines the
  ceiling. Keep the per-image fixed answers of `hload.c:999` and
  `hkernel.c:441`, the system-wide lookup answer, `WdmMaxLevel` and
  the `LevelsPending` recovery. A per-image setting never raises the
  ceiling.
- 98 FE and SE start at the system's 1.0 and Me at 1.05. Use record
  0042's level table and registered snapshot. For an exact default,
  publish the single version override last once both gates pass for the
  running set. Before publication, after a registration failure or
  during recovery, return the system's answer for the default. Static
  imports and the supplement's lookup must agree once the table is
  published. Images already bound keep their IAT entries.
- 2000 RTM, SP1, SP3 and SP4 start at native 1.10. Only adopted drivers
  get the stub's raised answer, through both its static override and its
  lookup, after the matching runtime gate passes. An unrecognized build
  uses the native answer until qualified. When both exact gates pass,
  the stub's static answer and lookup report 1.20 without the option
  under the same amendment. Apply 0042's Safe Mode and recovery rules
  to the opt-in and retain the native answer during recovery. On
  98/Me and 2000 a raised answer gives TRUE for
  major 1 through minor 0x20 and delegates other queries to the system
  as in 0042.

## 5. Steps and checks

1. **Queued locks, DPC flush and version** (6 pairs, 15 image imports).
   Implement sections 3.2 and 3.3's four queued lock names,
   `KeFlushQueuedDpcs` and `RtlGetVersion` first, as the task specifies.
   Include the minimal typed binder and capability manifest. Test the
   queue/IRQL cases, drain barrier, version buffer shapes and native
   fallback order. Alter a calling convention, one half of an
   acquire/release pair, the drain completion and the reported build.

2. **Exact bindings required for default loading** (4 XP-extra pairs,
   66 image imports, plus `RtlQueryRegistryValues` from the 466 names).
   Make `HalGetBusData` and `HalSetBusDataByOffset` exact for PCI on
   95 retail and OSR2 (section 3.1). Make the SpecifyCache allocate/free
   pair exact on each backend where possible (section 3.4). Verify the
   native pair on 2000. For any backend where exactness cannot be
   established, record the backend, affected drivers and missing
   capability for the maintainers before deciding the gating change.
   Make NT's `RtlQueryRegistryValues` exact, including the watched
   path in `src/host/hreg.c:230-235`. Test expansion from the correct
   environment, dispatch and table flags, missing keys, callbacks and
   vetoes, and the native route on each NT release. A default binding
   has to remain exact when the option is enabled too.

   Run the before/after import comparison in section 8 for both
   surfaces. Bring forward any further exact binding needed to
   preserve default loading. This includes checking the native
   supplement's partial defaults and the registry write/delete
   wrappers, and checking all protected images in section 8.4. Count
   a pair once in its assigned group even if its default-load work
   moves forward. Before each merge verify the previous step's
   default-load set and the original baseline with the option off.
   Require both rdc-usb-windows controllers to load by default on
   Windows 95 retail and OSR2 at every step. Read the PCI contract and
   controller start as well as import resolution. Test the NT and 95
   class and storage drivers with their dependencies. Keep any new
   unapproved regression out of the merged sequence and record
   unresolved cases for the maintainers (section 8.6).

3. **Gate the remaining partial bindings** (0 new XP pairs). Calculate
   the move from the manifests as they stand when this step lands.
   In the preflight, section 7's 60 baseline partial rows count the two Windows 95
   editions once. The step 1 checkpoint still classifies all 16 NT
   queued-lock rows as partial. Of the 12 rows targeted by step 2,
   the two protected PCI names keep their default bindings and all ten
   SpecifyCache rows remain partial. Record 0064 moves two Windows 95
   report rows from partial to exact and supersedes their hold. This
   leaves 56 baseline partial rows still default-bound, or 67 when
   counting each Windows 95 edition separately. An additional seven
   XP rows are already option-only (step 1 adds six and step 5 adds
   one, counting Windows 95 once). See the step 3 preflight in section
   8.2 for per-profile counts and projected exposure.

   Also apply the gate to the 466-name surface on each affected
   profile, preserving exact and native providers and existing
   option-only entries. Apply the same rule to a newly supplied partial contract.
   Neither of the two protected PCI imports moves behind the option.
   Decide per profile under questions 590(b) and 593. Compare both
   surfaces across the full audited inventory against the original
   baseline and the preceding default set. Apply the gate only when
   both loss lists are empty and the inventory and provider model
   account for the protected imports. Keep the preceding bindings
   on a profile with losses or missing coverage. Report its drivers,
   rows and required exact forms to the maintainers.

   **Maintainers' choice:** land this gate for each Windows version only
   once the later steps make the functions it needs exact and no driver
   stops loading by default on that version, starting with Windows 2000.
   Leftover losses return to the maintainers as named rows (driver, row
   and the exact form it needs).

   Route safe partial bindings through `WkApproximateExports`
   (`src/kernel/vxd_approx.c`) on 95 and `WhApproximateExports`
   (`src/host/hwdm.c`) on NT, with the relevant module and profile.
   On 98/Me and the scoped 2000 stubs, use the independently generated
   default and opted-in sets. Keep a verified native binding where
   present, including NT's `KeSetImportanceDpc` on 3.51 and 4.0 and
   `DbgBreakPointWithStatus` on 4.0. Keep record 0064's exact
   `IoReportResourceUsage` and `IoReportResourceForDetection` in the
   Windows 95 default binder. Review partial results against 316(b),
   including hard-error delivery, debugger control and cache policy.

   For each changed row, test a single import with the option off
   and on. The default refuses a safe partial row with the name in
   the log, the opted-in resolver binds it, and both refuse a held
   row. Exact and native forms bind in both modes. Alter a partial
   row into the default set, drop one from the opted-in set, bind a
   held row, replace a native provider with a partial form, and
   change the 466-name meaning prematurely (591(a)). The applied
   Windows 2000 gate and its loss counts are recorded in section 8.2.

4. **Bus data, address translation and resource ownership** (11 pairs, 130
   image imports). Finish section 3.1, excluding the two names counted in
   step 2. Bind both Windows 95 resource reports through record 0064's
   exact provider in both modes. Exercise bridge and arbiter tests. Alter
   a non-PCI request to succeed, remove one HAL-module entry and restore
   the Windows 95 report hold.

5. **Memory and mappings** (17 pairs, 107 image imports). Finish section
   3.4 beyond the two SpecifyCache names counted in step 2. Exercise page
   ownership, placement and cache tests. Alter the cache mode and free a
   foreign mapping.

6. **DPCs, dispatcher and locks** (14 pairs, 62 image imports). Add the
   remaining callable names in section 3.3. Exercise dispatcher and
   interlocked tests. Alter affinity, DPC importance and the observed
   old value. See the [step 6 checkpoint](../testing/wdm-120-xp-step6.md).

7. **Process, thread and version** (8 pairs, 85 image imports). Add the
   remaining names in section 3.2. Exercise process identity and
   version-condition tests. Alter an NT version/capability pairing and an
   attached process ID.

8. **Strings, arithmetic and bitmaps** (12 pairs, 66 image imports). Add the
   remaining names in section 3.10. Exercise counted strings, arithmetic
   and bitmap tests. Alter a case table, length update and carry.

9. **Reinitialization, registry, timers, zones and UUIDs** (10 pairs, 48
   image imports). Add the remaining names in section 3.14. Exercise
   startup, object handle, zone and UUID tests. Alter the boot order, close
   path and restart sequence. See the
   [step 9 checkpoint](../testing/wdm-120-xp-step9.md).

10. **Security descriptors and access, Hard errors and verification, Data
   exports** (16 pairs, 146 image imports). Add the remaining names in
   sections 3.6, 3.7 and 3.5, and bind `KeNumberProcessors` from section
   3.3 with the typed data-cell binder. Exercise security, verify and
   data tests. Alter a deny result, device reference and an IAT data
   address, and restore NT's wrong `MmUserProbeAddress` boundary of
   `0x7ffeffff` in an altered copy.

11. **Files, disks and volume names, Exceptions, stack inspection and
   debugger** (23 pairs, 72 image imports). Add the remaining names in
   sections 3.8, 3.9. Exercise file, disk, unwind and debugger tests. Alter
   a CRC, open disposition, exception status and debugger filter.

12. **Range lists, DMA, controllers and beep, Bug checks and reason
   callbacks** (27 pairs, 70 image imports). Add the remaining names in
   sections 3.12, 3.11, 3.13. Exercise range iteration, adapter ownership
   and crash dispatch. Alter an endpoint, a DMA address and a callback
   order.

13. **Reporting and final probe** (0 new pairs). Check all 148 bindings with
   their generated declarations, then apply the gates in section 4.
   Under 591(a), switch the opted-in 1.20 answer here to require complete
   opted-in sets for both the 466 names and the 148 XP pairs. Exercise
   the fully exact default on 98/Me and 2000 through static binding
   and lookup with the option off, and the fallback when either gate
   fails or publication fails. Alter a partial row, an unverified data
   export and a failed registration into a falsely complete profile.
   Confirm the final level gate preserves the required default loads,
   including drivers that query the level during initialization.
   Record the 1.8-R legs separately.

After each step run the host suites in `make check`, the generated
exports and image import checks, and the XP audit selftest. Test each
module/name/backend entry, even native entries, against the mock
binding order and against the linked images or checked system
catalogs. For every supplied function give its row at least one XP
contract assertion and an applicable boundary, error, ownership or
IRQL assertion. Use the group's cases above, with both sides of each
pair and system inputs where they can cross the boundary. For a held
name assert refusal and no side effects. For an approved partial name
assert its exact supported subset and its documented limitation, and
that it binds only with the option (590(b)).
Failure injection includes allocation, resolution and installation
rollback. A host model cannot prove scheduler parity, firmware
topology, hardware cache policy, or native object lifetime. Qualify
those paths on the affected guest before marking them exact.

Extend `python src/qa/xp_surface.py levelcheck` from "148 demanded names
classed" to "no demanded name missing" on all 12 profiles. During
implementation show the missing and partial pairs per profile, and
fail the completion check for any missing pair, including one held
for a proof. Check the default and opted-in manifests independently.
Under 590(b) the default manifest binds only exact and native-verified
rows; the opted-in manifest also binds the documented partial rows, each
actually bound only with the option. The exact gate accepts only exact
and native-verified rows. Regenerate and compare the work list without changing the task
1.7 demand set. Prove the checks with altered copies: drop a name or a
backend, change a module or spelling, invent an exact or native row,
delete an option note or test, make detection disagree with a catalog,
remove a linked implementation, bind an option-only or partial row by
default against 590(b), publish a premature level, and substitute a code
address for data.
The actual image import checks remain required for each target.

### 5.1 Task 1.8-R emulator readings

Build `WKXP120.SYS` with a retained named PE import for every demanded
pair, including actual typed data references. Compare its linked import
directory against the 148-pair manifest so macros, decoration, dead
code and module aliases cannot silently shorten the probe. Load via
WINWDM on 95, WDMHOST on NT, VXDLDR/NTKERN with the supplement on
98/Me, and the adoption stub on 2000. Log the backend, detected
providers, result of strict binding, reported level and a safe
argument/value check per exercised contract. Read the default and
opted-in runs independently where applicable. Use separate controlled
runs for destructive operations and deliberate faults. A probe that
uses a missing-import placeholder or merely logs an unresolved name
fails.

In each guest attach one emulated USB disk through the applicable host
controller stack. Load the tester's unchanged XP `USBSTOR.SYS`, prove
it owns the storage path, copy a known file to the disk, flush and
reopen it, and read it back byte-identical. Save sizes, hashes and the
comparison; retain traces from the controller and function-driver stack.
Then with an emulated USB RNDIS device, use the tester's unchanged XP
`usb8023.sys` through the NDIS 5.1 host and the system's protocols, as
in records 0043 and 0044. Confirm active miniport and link, send 100
numbered pings to the emulator peer through that interface and record
100 matching replies out of 100. Record the WDM and NDIS setups and
any failed or skipped leg separately. Task 6.13 and a working
controller/transport are dependencies of this end-to-end reading.

Record all three legs for 95 retail and OSR2, NT 3.1, 3.50, 3.51 and
4.0, 98 FE and SE, Me and 2000 RTM, SP1, SP3 and SP4. Exercise a
multiprocessor emulator with a matching supported HAL where the
target supports it, in addition to the baseline. Log emulator and
guest versions, HAL and relevant binary hashes, test command,
configuration and observed result in a new record under
`docs/testing/`. The tester supplies the XP drivers and guest media.
An opt-in pass proves only the recorded approximate run. A missing
leg keeps task 1.8-R open.

## 6. Questions

- **590: Partial XP contracts.** (a) Require exact XP behaviour to bind any
  of the 148 pairs, withdrawing existing partial bindings until exact. (b)
  Offer individually documented, safe partial contracts only under the
  existing `WdmApproximate` option, moving existing partial bindings behind
  it. (c) Retain the 60 baseline partial backend rows bound with or without
  the option (including Windows 95's `HalGetBusData` and
  `IoReportResourceUsage` and NT's in-stack queued locks). Count a retained
  partial row toward 1.20 only with the option, as in record 0040 section
  5.1 answer 2 and record 0042 section 3.4. Apply (b) to newly supplied safe
  partial contracts. **Recommended: (c).** Drivers that bind today can still
  load with their existing settings. Hold a new name if callers could
  mistake a result for a security grant, usable address, actual resource
  claim or notification that cannot occur. No partial row qualifies an exact
  level. Existing task 1.5 bindings retain their own decisions.
  **Answered** (maintainers): (b), not the recommended (c). Every
  approximate (partial) name, the 60 existing baseline partial rows and
  every new one, goes behind the `WdmApproximate` option; a driver that
  needs one does not load unless the option is on. Question 316(b)'s rule
  stays: never return a false success. A name whose result could be
  mistaken for a security grant, a usable address, a real resource claim
  or a notification that cannot occur stays unsupplied even with the
  option on. Questions 592 and 593 settle the scope and ordering.
  The hold in question 594 is superseded by record 0064. Sections 3-5
  apply these decisions and section 8 records the impact.

- **591: Meaning of the opted-in 1.20 answer.** (a) Keep the 1.5/1.6
  opted-in answer through step 10 of record 0063, with the XP readiness
  result reported separately. In step 11, switch the opted-in 1.20 gate to
  require both the 466-name and the 148-pair opted-in sets to be complete.
  (b) Make the XP binding gate a condition of the existing 1.20 option as
  soon as the first 1.8 step lands, lowering the answer while the work
  proceeds. **Recommended: (a).** This preserves the earlier option during
  staged work and ensures the eventual XP-standard answer requires every
  demanded pair to bind. It needs approved wording for the interim
  distinction. If a safe binding remains unavailable, record the blocker and
  keep XP-standard readiness open.
  **Answered** (maintainers): (a). The 466-name meaning of the opted-in
  1.20 answer holds through the last implementation step, step 12 of
  record 0063 (step 10 when the question was put), and XP readiness is
  reported separately. From the reporting step, step 13 (step 11 when
  the question was put), the opted-in 1.20 answer also requires all 148
  pairs. Applied in sections 4 and 5.

- **592: Windows 95 PCI and contiguous memory.** **Answered** (maintainers):
  Make `HalGetBusData` and `HalSetBusDataByOffset` exact for PCI on Windows
  95 before gating partial bindings. Both names always bind by default.
  Dispatch other bus types separately, exact where possible, otherwise
  unsupplied or option-only under 316(b). Require `rdcuxhci.sys` and
  `rdcuehci.sys` to load by default on retail and OSR2 at every step. Make
  `MmAllocateContiguousMemorySpecifyCache` and
  `MmFreeContiguousMemorySpecifyCache` exact where possible on each backend
  and list unresolved cases for the maintainers.

- **593: Scope and order of the partial-binding gate.** **Answered**
  (maintainers): Apply 590(b) to both the 148 XP-extra pairs and the partial
  names among the 466 `wdm.lib` names. Make `RtlQueryRegistryValues` exact
  on the NT host first, along with any binding needed to preserve default
  loading on NT 3.1 to 4.0 or Windows 95 for XP `portcls.sys`,
  `USBSTOR.SYS`, `rdcuxhci.sys`, `rdcuehci.sys` and WINWDM's `STREAM.SYS`,
  `PORTCLS.SYS`, `KS.SYS`, `USBD.SYS` and `WKNDIS.SYS`. Preserve default
  loading at each merged step by qualifying the exact forms before gating
  the remaining partial rows. Re-run the impact tables in that order. Report
  any unresolved driver, backend, name and reason to the maintainers.

- **594: Windows 95 resource reports.** **Superseded by record 0064.**
  The maintainers' original hold under 316(b) covered
  `IoReportResourceUsage` and `IoReportResourceForDetection` in both
  modes. The old providers reported success and cleared the supplied
  conflict flag without arbitration. Record 0064 records the maintainers'
  later decision and supplies exact providers for both reports.

## 7. Demanded names and baseline bindings

The order in each status vector is Windows 95 (WINWDM.386),
NT 3.1 / 3.50 / 3.51 / 4.0, 98 FE / SE / Me, and 2000
RTM / SP1 / SP3 / SP4. Each letter is the task 1.7 observation:
S is system, E is exact in the audit, P is partial and M is missing.
Step 3 acts on rows still partial after the step 1, 2, 4 and 5
checkpoints, including record 0064.
A safe partial row binds only with the option and a held row binds
in neither mode.
E reflects the audit's source classification. The contract review in
section 3 can downgrade it. The status vector is evidence for selecting
each group's proposed path. It is not a new compatibility result.
XP references use the two XP headers above; WDK references use
`inc/ddk`. A dash means no direct declaration was indexed in the
checked WDK headers. A macro or alternate architecture reference is
a lead to the x86 declaration and import library, never an ABI choice
by itself.

### 7.1 Bus data, address translation and resource ownership

The Windows 95 baseline marks both resource reports P. Their current
provider is exact under record 0064.

| Name | Library | Images | Baseline | XP DDK | WDK 7.1 |
|---|---|---:|---|---|---|
| `HalAssignSlotResources` | hal.lib | 3 | M / MSSS / SSS / SSSS | ntddk.h:19817 | ntddk.h:10985 |
| `HalGetBusData` | hal.lib | 17 | P / EEEE / SSS / SSSS | ntddk.h:19900 | ntddk.h:11097 |
| `HalGetBusDataByOffset` | hal.lib | 27 | P / EEEE / MMM / SSSS | ntddk.h:19912 | ntddk.h:11114 |
| `HalGetInterruptVector` | hal.lib | 9 | P / SSSS / SSS / SSSS | ntddk.h:19831 | ntddk.h:11004 |
| `HalSetBusData` | hal.lib | 1 | P / EEEE / MMM / SSSS | ntddk.h:19843 | ntddk.h:11022 |
| `HalSetBusDataByOffset` | hal.lib | 32 | P / EEEE / SSS / SSSS | ntddk.h:19855 | ntddk.h:11041 |
| `HalTranslateBusAddress` | hal.lib | 22 | P / SSSS / SSS / SSSS | ntddk.h:19867 | ntddk.h:11056 |
| `IoAssignResources` | ntoskrnl.lib | 6 | M / MSSS / MMM / SSSS | ntddk.h:17060 | ntddk.h:9947 |
| `IoGetConfigurationInformation` | ntoskrnl.lib | 25 | E / SSSS / SSS / SSSS | ntddk.h:17422 ntifs.h:11057 | ntddk.h:10031 ntifs.h:11057 |
| `IoQueryDeviceDescription` | ntoskrnl.lib | 15 | M / SSSS / MMM / SSSS | ntddk.h:17746 | ntddk.h:10079 |
| `IoReportDetectedDevice` | ntoskrnl.lib | 9 | M / MMMM / MMM / SSSS | ntddk.h:19109 | ntddk.h:10530 |
| `IoReportResourceForDetection` | ntoskrnl.lib | 5 | P / MMMM / MMM / SSSS | ntddk.h:19471 | ntddk.h:10766 |
| `IoReportResourceUsage` | ntoskrnl.lib | 8 | P / EEEE / SSS / SSSS | ntddk.h:17829 | ntddk.h:10151 |

### 7.2 Process, thread and version

| Name | Library | Images | Baseline | XP DDK | WDK 7.1 |
|---|---|---:|---|---|---|
| `MmIsThisAnNtAsSystem` | ntoskrnl.lib | 8 | M / MSSS / MMM / SSSS | ntddk.h:14016 | ntddk.h:9083 |
| `PsGetCurrentProcess` | ntoskrnl.lib | 12 | P / MMMM / SSS / MMMM | wdm.h:111 ntddk.h:124 ntifs.h:95 | wdm.h:167 ntddk.h:85 ntifs.h:95 |
| `PsGetCurrentProcessId` | ntoskrnl.lib | 20 | E / MMMS / MMM / SSSS | ntddk.h:14892 | ntddk.h:9597 |
| `PsGetCurrentThread` | ntoskrnl.lib | 16 | E / EEEE / SSS / MMMM | wdm.h:112 ntddk.h:125 ntifs.h:10418 | wdm.h:19968 ntddk.h:9432 ntifs.h:10418 |
| `PsGetCurrentThreadId` | ntoskrnl.lib | 6 | E / MMMS / MMM / SSSS | ntddk.h:14895 | ntddk.h:9606 |
| `PsGetVersion` | ntoskrnl.lib | 5 | M / EEES / MMM / SSSS | ntddk.h:14901 | ntddk.h:9618 |
| `RtlGetVersion` | ntoskrnl.lib | 2 | M / MMMM / MMM / MMMM | ntddk.h:4486 | ntddk.h:4881 |
| `RtlVerifyVersionInfo` | ntoskrnl.lib | 9 | M / MMMM / MMM / MMMM | ntddk.h:4492 | ntddk.h:4891 |
| `VerSetConditionMask` | ntoskrnl.lib | 9 | M / MMMM / MMM / MMMM | ntddk.h:4475 | ntddk.h:4865 |

### 7.3 DPCs, dispatcher and locks

| Name | Library | Images | Baseline | XP DDK | WDK 7.1 |
|---|---|---:|---|---|---|
| `ExTryToAcquireFastMutex` | hal.lib | 4 | E / ESSS / MMM / SSSS | wdm.h:7954 ntddk.h:12078 | wdm.h:16477 |
| `ExInterlockedFlushSList` | ntoskrnl.lib | 4 | E / EEEE / MSS / SSSS | wdm.h:8299 ntddk.h:12423 | wdm.h:16869 |
| `ExfInterlockedCompareExchange64` | ntoskrnl.lib | 3 | M / MMMM / MMM / MMMM | wdm.h:4554 ntddk.h:6867 | wdm.h:12262 |
| `Exfi386InterlockedDecrementLong` | ntoskrnl.lib | 1 | M / MSSS / MMM / SSSS | ntddk.h:6800 | ntddk.h:5977 |
| `InterlockedExchangeAdd` | ntoskrnl.lib | 1 | E / EEES / MMM / SSSS | wdm.h:4531 ntddk.h:6844 | wdm.h:1272 ntddk.h:1026 |
| `KeAcquireInStackQueuedSpinLock` | hal.lib | 4 | M / PPPP / MMM / MMMM | ntddk.h:11598 | wdm.h:15283 |
| `KeAcquireInStackQueuedSpinLockAtDpcLevel` | ntoskrnl.lib | 1 | M / PPPP / MMM / MMMM | ntddk.h:11619 | wdm.h:15312 |
| `KeAcquireSpinLock` | hal.lib | 1 | M / SSSS / MMM / SSSS | wdm.h:7467 ntddk.h:11440 | wdm.h:15182 |
| `KeFlushQueuedDpcs` | ntoskrnl.lib | 3 | M / MMMM / MMM / MMMM | wdm.h:7113 ntddk.h:10873 | wdm.h:14471 |
| `KeNumberProcessors` | ntoskrnl.lib | 26 | E / SSSS / MMM / SSSS | wdm.h:113 ntddk.h:126 ntifs.h:98 | wdm.h:170 ntddk.h:88 ntifs.h:98 |
| `KePulseEvent` | ntoskrnl.lib | 2 | E / MMSS / MMM / SSSS | ntddk.h:10974 | ntddk.h:8336 |
| `KeQueryActiveProcessors` | ntoskrnl.lib | 18 | E / EEEE / MMM / SSSS | ntddk.h:11794 | wdm.h:15637 ntddk.h:8478 |
| `KeRaiseIrqlToDpcLevel` | hal.lib | 7 | E / EEES / MMM / SSSS | ntddk.h:8187 | wdm.h:11808 ntddk.h:5775 |
| `KeReadStateMutex` | ntoskrnl.lib | 1 | E / SSSS / MMM / SSSS | wdm.h:7247 ntddk.h:11014 | wdm.h:14657 |
| `KeReleaseInStackQueuedSpinLock` | hal.lib | 4 | M / PPPP / MMM / MMMM | ntddk.h:11607 | wdm.h:15296 |
| `KeReleaseInStackQueuedSpinLockFromDpcLevel` | ntoskrnl.lib | 1 | M / PPPP / MMM / MMMM | ntddk.h:11627 | wdm.h:15324 |
| `KeReleaseSpinLock` | hal.lib | 1 | M / SSSS / MMM / SSSS | wdm.h:7502 ntddk.h:11475 | wdm.h:15222 |
| `KeSetBasePriorityThread` | ntoskrnl.lib | 3 | M / SSSS / MMM / SSSS | ntddk.h:11075 | ntddk.h:8376 |
| `KeSetImportanceDpc` | ntoskrnl.lib | 3 | E / PPSS / SSS / SSSS | ntddk.h:10857 | wdm.h:14450 ntddk.h:8316 |
| `KeSetTargetProcessorDpc` | ntoskrnl.lib | 13 | P / MMSS / MMM / SSSS | ntddk.h:10864 | wdm.h:14459 ntddk.h:8325 |

### 7.4 Memory and mappings

| Name | Library | Images | Baseline | XP DDK | WDK 7.1 |
|---|---|---:|---|---|---|
| `MmAllocateContiguousMemory` | ntoskrnl.lib | 15 | E / SSSS / SSS / SSSS | ntddk.h:14309 | wdm.h:19412 ntddk.h:9211 |
| `MmAllocateContiguousMemorySpecifyCache` | ntoskrnl.lib | 13 | P / PPPP / MMM / SSSS | ntddk.h:14316 | wdm.h:19423 ntddk.h:9222 |
| `MmAllocateNonCachedMemory` | ntoskrnl.lib | 1 | M / SSSS / MMM / SSSS | ntddk.h:14341 | ntddk.h:9281 |
| `MmFreeContiguousMemory` | ntoskrnl.lib | 22 | E / SSSS / SSS / SSSS | ntddk.h:14326 | wdm.h:19460 ntddk.h:9259 |
| `MmFreeContiguousMemorySpecifyCache` | ntoskrnl.lib | 4 | P / PPPP / MMM / SSSS | ntddk.h:14332 | wdm.h:19469 ntddk.h:9268 |
| `MmFreeNonCachedMemory` | ntoskrnl.lib | 1 | M / SSSS / MMM / SSSS | ntddk.h:14347 | ntddk.h:9290 |
| `MmGetPhysicalAddress` | ntoskrnl.lib | 39 | E / SSSS / SSS / SSSS | ntddk.h:14297 | ntddk.h:9191 |
| `MmIsAddressValid` | ntoskrnl.lib | 7 | E / SSSS / MMM / SSSS | ntddk.h:14354 | ntddk.h:9300 |
| `MmIsNonPagedSystemAddressValid` | ntoskrnl.lib | 2 | M / SSSS / MMM / SSSS | ntddk.h:14361 | ntddk.h:9310 |
| `MmLockPagableSectionByHandle` | ntoskrnl.lib | 8 | E / EESS / MMM / SSSS | ntddk.h:14393 | ntddk.h:9320 |
| `MmMapUserAddressesToPage` | ntoskrnl.lib | 2 | M / MMMM / MMM / SSSS | ntddk.h:14102 | ntddk.h:9094 |
| `MmMapVideoDisplay` | ntoskrnl.lib | 1 | M / MMMS / MMM / SSSS | ntddk.h:14282 | ntddk.h:9171 |
| `MmMapViewInSessionSpace` | ntoskrnl.lib | 1 | M / MMMM / MMM / SSSS | ntddk.h:14452 | ntddk.h:9382 |
| `MmMapViewInSystemSpace` | ntoskrnl.lib | 1 | M / MMSS / MMM / SSSS | ntddk.h:14437 | ntddk.h:9361 |
| `MmSecureVirtualMemory` | ntoskrnl.lib | 2 | M / MMSS / MMM / SSSS | ntddk.h:14421 | ntddk.h:9340 |
| `MmUnmapVideoDisplay` | ntoskrnl.lib | 1 | M / MMMS / MMM / SSSS | ntddk.h:14290 | ntddk.h:9182 |
| `MmUnmapViewInSessionSpace` | ntoskrnl.lib | 1 | M / MMMM / MMM / SSSS | ntddk.h:14460 | ntddk.h:9394 |
| `MmUnmapViewInSystemSpace` | ntoskrnl.lib | 1 | M / MMSS / MMM / SSSS | ntddk.h:14445 | ntddk.h:9372 |
| `MmUnsecureVirtualMemory` | ntoskrnl.lib | 2 | M / MMSS / MMM / SSSS | ntddk.h:14429 | ntddk.h:9351 |

### 7.5 Data exports

| Name | Library | Images | Baseline | XP DDK | WDK 7.1 |
|---|---|---:|---|---|---|
| `HalDispatchTable` | ntoskrnl.lib | 7 | M / MMSS / MMM / SSSS | ntddk.h:20386 | ntddk.h:11602 |
| `KdDebuggerEnabled` | ntoskrnl.lib | 6 | M / SSSS / MMM / SSSS | wdm.h:7754 ntddk.h:11850 | wdm.h:16031 |
| `MmHighestUserAddress` | ntoskrnl.lib | 5 | M / EEEE / EEE / SSSS | ntddk.h:9290 | ntddk.h:5913 |
| `MmSystemRangeStart` | ntoskrnl.lib | 1 | M / MMMM / MMM / SSSS | ntddk.h:9291 | ntddk.h:5914 |
| `MmUserProbeAddress` | ntoskrnl.lib | 12 | M / EEEE / MMM / SSSS | ntddk.h:9292 | ntddk.h:5915 |
| `NlsMbOemCodePageTag` | ntoskrnl.lib | 7 | M / MSSS / MMM / SSSS | wdm.h:1429 ntddk.h:2360 | wdm.h:7898 |

### 7.6 Security descriptors and access

| Name | Library | Images | Baseline | XP DDK | WDK 7.1 |
|---|---|---:|---|---|---|
| `SeAccessCheck` | ntoskrnl.lib | 19 | M / SSSS / MMM / SSSS | wdm.h:10107 ntddk.h:14755 | wdm.h:19901 |
| `SeAssignSecurity` | ntoskrnl.lib | 13 | M / SSSS / SSS / SSSS | wdm.h:10075 ntddk.h:14723 | wdm.h:19845 |
| `SeDeassignSecurity` | ntoskrnl.lib | 9 | M / SSSS / SSS / SSSS | wdm.h:10101 ntddk.h:14749 | wdm.h:19886 |
| `SeValidSecurityDescriptor` | ntoskrnl.lib | 2 | M / MSSS / MMM / SSSS | wdm.h:10135 ntddk.h:14783 | wdm.h:19954 |

### 7.7 Hard errors and verification

| Name | Library | Images | Baseline | XP DDK | WDK 7.1 |
|---|---|---:|---|---|---|
| `IoGetDeviceToVerify` | ntoskrnl.lib | 3 | M / MSSS / MMM / SSSS | ntddk.h:17453 | ntddk.h:10038 |
| `IoRaiseHardError` | ntoskrnl.lib | 3 | M / SSSS / MMM / SSSS | ntddk.h:17760 | ntddk.h:10096 |
| `IoRaiseInformationalHardError` | ntoskrnl.lib | 12 | P / SSSS / MMM / SSSS | ntddk.h:17768 | ntddk.h:10107 |
| `IoSetHardErrorOrVerifyDevice` | ntoskrnl.lib | 16 | P / SSSS / MMM / SSSS | ntddk.h:17975 | ntddk.h:10180 |
| `IoSetThreadHardErrorMode` | ntoskrnl.lib | 5 | M / MMMS / MMM / SSSS | ntddk.h:17776 | ntddk.h:10118 |

### 7.8 Files, disks and volume names

| Name | Library | Images | Baseline | XP DDK | WDK 7.1 |
|---|---|---:|---|---|---|
| `HalExamineMBR` | ntoskrnl.lib | 2 | M / MMMM / MMM / MMMM | ntddk.h:18549 | ntddk.h:10191 |
| `IoCreateDisk` | ntoskrnl.lib | 1 | M / MMMM / MMM / MMMM | ntddk.h:18593 | ntddk.h:10249 |
| `IoGetBootDiskInformation` | ntoskrnl.lib | 2 | M / MMMM / MMM / SSSS | wdm.h:12058 ntddk.h:17154 | wdm.h:22435 |
| `IoReadDiskSignature` | ntoskrnl.lib | 1 | M / MMMM / MMM / MMMM | ntddk.h:18651 | ntddk.h:10322 |
| `IoReadPartitionTable` | ntoskrnl.lib | 1 | M / SSSS / MMM / MMMM | ntddk.h:18560 | ntddk.h:10206 |
| `IoReadPartitionTableEx` | ntoskrnl.lib | 4 | M / MMMM / MMM / MMMM | ntddk.h:18600 | ntddk.h:10259 |
| `IoSetPartitionInformation` | ntoskrnl.lib | 1 | M / SSSS / MMM / MMMM | ntddk.h:18571 | ntddk.h:10221 |
| `IoSetPartitionInformationEx` | ntoskrnl.lib | 1 | M / MMMM / MMM / MMMM | ntddk.h:18614 | ntddk.h:10279 |
| `IoSetSystemPartition` | ntoskrnl.lib | 2 | M / MMMM / MMM / MMMM | ntddk.h:18666 | ntddk.h:10344 |
| `IoVerifyPartitionTable` | ntoskrnl.lib | 1 | M / MMMM / MMM / MMMM | ntddk.h:18630 | ntddk.h:10299 |
| `IoVolumeDeviceToDosName` | ntoskrnl.lib | 3 | M / MMMM / MMM / MMMM | ntddk.h:18660 | ntddk.h:10334 |
| `IoWritePartitionTableEx` | ntoskrnl.lib | 2 | M / MMMM / MMM / MMMM | ntddk.h:18607 | ntddk.h:10269 |
| `RtlVolumeDeviceToDosName` | ntoskrnl.lib | 1 | M / MMMM / MMM / SSSS | ntddk.h:4348 | ntddk.h:4735 |
| `ZwOpenFile` | ntoskrnl.lib | 15 | M / SSSS / MMM / SSSS | wdm.h:14969 ntddk.h:22229 | wdm.h:28546 |

### 7.9 Exceptions, stack inspection and debugger

| Name | Library | Images | Baseline | XP DDK | WDK 7.1 |
|---|---|---:|---|---|---|
| `DbgBreakPointWithStatus` | ntoskrnl.lib | 2 | M / PPPS / MMM / SSSS | ntddk.h:2788 | wdm.h:8409 |
| `DbgPrintEx` | ntoskrnl.lib | 2 | P / PPPP / MMM / MMMM | ntddk.h:2849 | wdm.h:8457 |
| `ExRaiseAccessViolation` | ntoskrnl.lib | 11 | M / MMSS / SSS / SSSS | ntddk.h:13374 | ntddk.h:8645 |
| `ExRaiseDatatypeMisalignment` | ntoskrnl.lib | 5 | M / MMSS / SSS / SSSS | ntddk.h:13368 | ntddk.h:8633 |
| `KdDisableDebugger` | ntoskrnl.lib | 2 | M / PPPP / MMM / SSSS | wdm.h:7771 ntddk.h:11867 | wdm.h:16047 |
| `KdEnableDebugger` | ntoskrnl.lib | 2 | M / PPPP / MMM / SSSS | wdm.h:7776 ntddk.h:11872 | wdm.h:16055 |
| `RtlGetCallersAddress` | ntoskrnl.lib | 7 | M / SSSS / MMM / SSSS | ntddk.h:2167 | ntddk.h:4481 |
| `RtlWalkFrameChain` | ntoskrnl.lib | 3 | M / MMMM / MMM / SSSS | ntddk.h:2177 | ntddk.h:4503 |
| `vDbgPrintEx` | ntoskrnl.lib | 1 | M / PPPP / MMM / MMMM | ntddk.h:2859 | wdm.h:8471 |

### 7.10 Strings, arithmetic and bitmaps

| Name | Library | Images | Baseline | XP DDK | WDK 7.1 |
|---|---|---:|---|---|---|
| `RtlCharToInteger` | ntoskrnl.lib | 2 | M / SSSS / MMM / SSSS | ntddk.h:2313 | ntddk.h:4515 |
| `RtlCompareString` | ntoskrnl.lib | 3 | M / SSSS / MMM / SSSS | ntddk.h:2420 | ntddk.h:4549 |
| `RtlCopyString` | ntoskrnl.lib | 2 | M / SSSS / MMM / SSSS | ntddk.h:2405 | ntddk.h:4527 |
| `RtlEqualString` | ntoskrnl.lib | 8 | M / SSSS / MMM / SSSS | ntddk.h:2429 | ntddk.h:4562 |
| `RtlFindNextForwardRunClear` | ntoskrnl.lib | 2 | M / MMMM / MMM / SSSS | wdm.h:2799 ntddk.h:3914 | wdm.h:9674 |
| `RtlLargeIntegerDivide` | ntoskrnl.lib | 6 | M / SSSS / MMM / SSSS | ntddk.h:3103 | ntddk.h:4620 |
| `RtlLargeIntegerNegate` | ntoskrnl.lib | 5 | M / SSSS / MMM / SSSS | wdm.h:1925 ntddk.h:2998 | wdm.h:8646 |
| `RtlPrefixUnicodeString` | ntoskrnl.lib | 9 | M / SSSS / MMM / SSSS | ntddk.h:2504 | ntddk.h:4587 |
| `RtlUpcaseUnicodeChar` | ntoskrnl.lib | 10 | E / SSSS / MMM / SSSS | ntddk.h:2549 | wdm.h:8100 |
| `RtlUpcaseUnicodeString` | ntoskrnl.lib | 16 | E / SSSS / MMM / SSSS | ntddk.h:2513 | ntddk.h:4600 |
| `RtlUpperChar` | ntoskrnl.lib | 1 | M / SSSS / MMM / SSSS | ntddk.h:2413 | ntddk.h:4538 |
| `RtlUpperString` | ntoskrnl.lib | 2 | M / SSSS / MMM / SSSS | ntddk.h:2439 | ntddk.h:4575 |

### 7.11 DMA, controllers and beep

| Name | Library | Images | Baseline | XP DDK | WDK 7.1 |
|---|---|---:|---|---|---|
| `HalAllocateCommonBuffer` | hal.lib | 2 | E / SSSS / SSS / SSSS | wdm.h:14167 ntddk.h:20947 | wdm.h:26515 ntddk.h:12021 |
| `HalAllocateCrashDumpRegisters` | hal.lib | 2 | M / MSSS / MMM / SSSS | ntddk.h:19891 | ntddk.h:11082 |
| `HalFreeCommonBuffer` | hal.lib | 2 | E / SSSS / SSS / SSSS | wdm.h:14191 ntddk.h:20971 | wdm.h:26540 ntddk.h:12034 |
| `HalGetAdapter` | hal.lib | 2 | E / SSSS / SSS / SSSS | ntddk.h:19924 | ntddk.h:11130 |
| `HalMakeBeep` | hal.lib | 2 | M / SSSS / MMM / SSSS | ntddk.h:19935 | ntddk.h:11144 |
| `IoAllocateController` | ntoskrnl.lib | 2 | M / SSSS / MMM / SSSS | ntddk.h:16981 | ntddk.h:9903 |
| `IoCreateController` | ntoskrnl.lib | 3 | M / SSSS / MMM / SSSS | ntddk.h:17250 | ntddk.h:9974 |
| `IoDeleteController` | ntoskrnl.lib | 3 | M / SSSS / MMM / SSSS | ntddk.h:17361 | ntddk.h:10011 |
| `IoFlushAdapterBuffers` | hal.lib | 3 | E / SSSS / SSS / SSSS | wdm.h:14242 ntddk.h:21022 | wdm.h:26595 ntddk.h:12058 |
| `IoFreeAdapterChannel` | hal.lib | 1 | E / SSSS / SSS / SSSS | wdm.h:14269 ntddk.h:21049 | wdm.h:26623 ntddk.h:12073 |
| `IoFreeController` | ntoskrnl.lib | 2 | M / SSSS / MMM / SSSS | ntddk.h:17396 | ntddk.h:10022 |
| `IoFreeMapRegisters` | hal.lib | 1 | E / SSSS / SSS / SSSS | wdm.h:14284 ntddk.h:21064 | wdm.h:26639 ntddk.h:12083 |
| `IoMapTransfer` | hal.lib | 3 | E / SSSS / SSS / SSSS | wdm.h:14304 ntddk.h:21084 | wdm.h:26660 ntddk.h:12095 |

### 7.12 Range lists

| Name | Library | Images | Baseline | XP DDK | WDK 7.1 |
|---|---|---:|---|---|---|
| `RtlAddRange` | ntoskrnl.lib | 3 | M / MMMM / MMM / SSSS | ntddk.h:4164 | - |
| `RtlCopyRangeList` | ntoskrnl.lib | 3 | M / MMMM / MMM / SSSS | ntddk.h:4153 | - |
| `RtlDeleteOwnersRanges` | ntoskrnl.lib | 3 | M / MMMM / MMM / SSSS | ntddk.h:4187 | - |
| `RtlDeleteRange` | ntoskrnl.lib | 3 | M / MMMM / MMM / SSSS | ntddk.h:4177 | - |
| `RtlFindRange` | ntoskrnl.lib | 3 | M / MMMM / MMM / SSSS | ntddk.h:4205 | - |
| `RtlFreeRangeList` | ntoskrnl.lib | 3 | M / MMMM / MMM / SSSS | ntddk.h:4146 | - |
| `RtlGetFirstRange` | ntoskrnl.lib | 3 | M / MMMM / MMM / SSSS | ntddk.h:4247 | - |
| `RtlGetNextRange` | ntoskrnl.lib | 3 | M / MMMM / MMM / SSSS | ntddk.h:4265 | - |
| `RtlInitializeRangeList` | ntoskrnl.lib | 3 | M / MMMM / MMM / SSSS | ntddk.h:4139 | - |
| `RtlInvertRangeList` | ntoskrnl.lib | 1 | M / MMMM / MMM / SSSS | ntddk.h:4286 | - |
| `RtlIsRangeAvailable` | ntoskrnl.lib | 1 | M / MMMM / MMM / SSSS | ntddk.h:4221 | - |

### 7.13 Bug checks and reason callbacks

| Name | Library | Images | Baseline | XP DDK | WDK 7.1 |
|---|---|---:|---|---|---|
| `KeBugCheck` | ntoskrnl.lib | 7 | E / SSSS / MMM / SSSS | ntddk.h:11750 | ntddk.h:8446 |
| `KeDeregisterBugCheckReasonCallback` | ntoskrnl.lib | 3 | M / MMMM / MMM / MMMM | wdm.h:7670 ntddk.h:11731 | wdm.h:15524 |
| `KeRegisterBugCheckReasonCallback` | ntoskrnl.lib | 3 | M / MMMM / MMM / MMMM | wdm.h:7676 ntddk.h:11737 | wdm.h:15533 |

### 7.14 Reinitialization, registry, timers, zones and UUIDs

| Name | Library | Images | Baseline | XP DDK | WDK 7.1 |
|---|---|---:|---|---|---|
| `ExExtendZone` | ntoskrnl.lib | 2 | E / SSSS / MMS / SSSS | ntddk.h:12901 | ntddk.h:8689 |
| `ExInitializeZone` | ntoskrnl.lib | 3 | E / SSSS / MMS / SSSS | ntddk.h:12891 | ntddk.h:8674 |
| `ExUuidCreate` | ntoskrnl.lib | 7 | M / MMMM / MMM / SSSS | ntddk.h:13466 | ntddk.h:8961 |
| `IoRegisterBootDriverReinitialization` | ntoskrnl.lib | 5 | M / MMMM / MMM / SSSS | ntddk.h:17782 | ntddk.h:10127 |
| `IoRegisterDriverReinitialization` | ntoskrnl.lib | 9 | E / EEEE / MMM / SSSS | ntddk.h:17790 | ntddk.h:10138 |
| `RtlCheckRegistryKey` | ntoskrnl.lib | 11 | E / EEEE / MMM / SSSS | ntddk.h:2289 | wdm.h:7827 |
| `RtlCreateRegistryKey` | ntoskrnl.lib | 8 | E / EEEE / MMM / SSSS | ntddk.h:2281 | wdm.h:7815 |
| `ZwCancelTimer` | ntoskrnl.lib | 1 | M / MMMM / MMM / SSSS | ntddk.h:22493 | ntddk.h:13191 |
| `ZwCreateTimer` | ntoskrnl.lib | 1 | M / MMSM / MMM / SSSS | ntddk.h:22478 | ntddk.h:13170 |
| `ZwSetTimer` | ntoskrnl.lib | 1 | M / MMSM / MMM / SSSS | ntddk.h:22499 | ntddk.h:13200 |

## 8. Drivers the answer to question 590 affects

Questions 590 and 593 cover both import surfaces. The before/after
comparison must distinguish an exact form, a safe opt-in binding and
a hold. The import evidence below measures kernel and HAL binding.
Full driver loading and device start are acceptance tests for the
implementation steps.

### 8.1 Migration note

Draft for the maintainers: "A driver that imports a partially supported
WDM service may need the approximate WDM option. On Windows 95 add
`WdmApproximate=1` to `[WINWDM]` in `SYSTEM.INI`. The option also governs
the reported WDM level. `WdmMaxLevel` can cap it at a lower level. On NT
3.1 to 4.0 run `HOSTCTL wdm120 on`, or set the REG_DWORD
`WdmApproximate` to 1 under
`HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services\WDMHOST`. Restart
after changing the setting."
The release notes carry draft wording. Update
[maximum-level.md](../using/maximum-level.md) and
[wdmhost-keys.md](../using/wdmhost-keys.md) with step 3.

### 8.2 Import comparison and step impact

Join the XP SP3 kernel and HAL imports from the task 1.7
[audit](../testing/xp-surface-audit.md) to `xp-surface.csv`,
`wdm120-state.csv`, the per-release native and host coverage, and the
actual default versus option-only resolver tables. Of the 718 distinct
x86 XP SP3 images audited, 652 import a kernel or HAL name. Compare
each backend separately. The XP baseline P marks in section 7 cover
24 names and 60 rows. Section 8.3 preserves the audit's baseline
labels. Its asterisk marks a baseline kernel/HAL bind in the original
148-pair comparison. It indicates exposure to a baseline partial row.
A **0064** marker identifies a Windows 95 baseline partial import
that now binds exactly under record 0064. Imports from other modules
and successful driver start require separate verification.

The following is a static comparison, conditional on the explicitly
sized exact work in steps 1 and 2 and record 0064. Step 3's exposure
column shows the losses that would result if it gated every remaining
partial row before the additional exact work. Count each image once
per profile. Of the three images that previously lost the report
binding, only `SP3/parport.sys` has no other remaining partial import
in the exposure scenario. `DRIVER/eqn.sys` and `SP3/rocket.sys` still
use the partial `HalTranslateBusAddress` there. Keep all default-load
losses out of the merged steps. Recompute against linked images and
default manifests at every implementation step, including new
images enabled by earlier steps.

| Backend | Steps 1 and 2, projected new losses | Step 3, exposure before further exact work | Steps 3-13, cumulative permitted losses |
|---|---:|---:|---:|
| 95 retail | 0 | 31 | 0 |
| 95 OSR2 | 0 | 31 | 0 |
| NT 3.1 | 0 | 81 | 0 |
| NT 3.50 | 0 | 82 | 0 |
| NT 3.51 | 0 | 83 | 0 |
| NT 4.0 | 0 | 82 | 0 |
| 98 FE | 0 | 37 | 0 |
| 98 SE | 0 | 36 | 0 |
| Me | 0 | 36 | 0 |
| 2000 RTM, SP1, SP3, SP4 (each, adopted drivers) | 0 | 0 | 0 |

The 98/Me exposures come from the 466-name surface. The 2000
comparison covers bindings visible through each adopted-image
profile. The 98/Me and 2000 native WDM paths outside the supplement
or adoption stub keep their own bindings. A remaining SpecifyCache limitation adds one
projected loss on each 95 edition, NT 3.1 and NT 3.50, and nine each
on NT 3.51 and 4.0 in the step 3 exposure scenario.

The [step 3 preflight](../testing/wdm-120-xp-step3.md) uses the landed
manifests in place of those targets. It compares the original and
previous default sets with a projected gate across the 148 and 466
surfaces together. Its image comparison lists each unresolved
regression by profile and module/name. Keep the earlier table as
the projection under its stated assumptions.

The [step 3 gate replay](../testing/wdm-120-xp-step3-gate.md) applies
this comparison to 662 images and both default reference sets. The
adopted Windows 2000 RTM, SP1, SP3 and SP4 profiles each project zero
losses. Their default RtlHashUnicodeString uses the running system's
RtlUpcaseUnicodeChar, as the NT host fallback now does. Move the scoped
MmAdvanceMdl override behind WdmApproximate for both static imports
and runtime lookup on those four adopted profiles. The other nine
profiles have projected losses and defer the gate. The replay records
the affected pairs, protected images and guest readings owed.

### 8.3 XP SP3 images

| XP SP3 image | Windows 95 | NT 3.1 | NT 3.50 | NT 3.51 | NT 4.0 |
|---|---|---|---|---|---|
| `DRIVER/3dfxvsm.sys` | `HalGetBusData` * | - | - | - | - |
| `DRIVER/ac97intc.sys` | `MmAllocateContiguousMemorySpecifyCache`, `MmFreeContiguousMemorySpecifyCache` * | `MmAllocateContiguousMemorySpecifyCache`, `MmFreeContiguousMemorySpecifyCache` * | `MmAllocateContiguousMemorySpecifyCache`, `MmFreeContiguousMemorySpecifyCache` * | `MmAllocateContiguousMemorySpecifyCache`, `MmFreeContiguousMemorySpecifyCache` * | `MmAllocateContiguousMemorySpecifyCache`, `MmFreeContiguousMemorySpecifyCache` * |
| `DRIVER/atimtai.sys` | `HalGetBusDataByOffset`, `HalSetBusDataByOffset` * | - | - | - | - |
| `DRIVER/cdaudio.sys` | `IoSetHardErrorOrVerifyDevice` * | - | - | - | - |
| `DRIVER/dgapci.sys` | `HalGetBusData`, `HalGetInterruptVector`, `HalSetBusDataByOffset`, `HalTranslateBusAddress` * | - | - | - | - |
| `DRIVER/dimaint.sys` | `HalTranslateBusAddress` | - | - | - | - |
| `DRIVER/diwan.sys` | `HalGetBusDataByOffset`, `HalSetBusDataByOffset`, `KeSetTargetProcessorDpc` * | - | - | - | - |
| `DRIVER/eqn.sys` | `HalTranslateBusAddress`, `IoReportResourceUsage` **0064** * | - | - | - | - |
| `DRIVER/ftdisk.sys` | `IoRaiseInformationalHardError` | - | - | - | - |
| `DRIVER/g200m.sys` | `HalGetBusDataByOffset`, `HalSetBusDataByOffset` * | - | - | - | - |
| `DRIVER/g400m.sys` | `HalGetBusDataByOffset`, `HalSetBusDataByOffset` * | - | - | - | - |
| `DRIVER/memcard.sys` | `IoSetHardErrorOrVerifyDevice` * | - | - | - | - |
| `DRIVER/mgaum.sys` | `HalGetBusDataByOffset`, `HalSetBusDataByOffset` * | - | - | - | - |
| `DRIVER/mxcard.sys` | `HalTranslateBusAddress` * | - | - | - | - |
| `DRIVER/mxport.sys` | `HalGetInterruptVector` * | - | - | - | - |
| `DRIVER/ntapm.sys` | `HalTranslateBusAddress` | - | - | - | - |
| `DRIVER/stlnata.sys` | `HalGetBusDataByOffset`, `HalSetBusDataByOffset` | - | - | - | - |
| `DRIVER/trid3dm.sys` | `HalGetBusData`, `HalGetBusDataByOffset`, `HalSetBusDataByOffset` * | - | - | - | - |
| `DRIVER/tridkbm.sys` | `HalGetBusData`, `HalGetBusDataByOffset`, `HalSetBusDataByOffset` * | - | - | - | - |
| `DRIVER/tridxpm.sys` | `HalGetBusData`, `HalGetBusDataByOffset`, `HalSetBusDataByOffset` * | - | - | - | - |
| `DRIVER/usr1801.sys` | `HalGetBusData`, `IoReportResourceUsage` **0064** | - | - | - | - |
| `DRIVER/usr1806.sys` | `HalGetBusData`, `IoReportResourceUsage` **0064** | - | - | - | - |
| `DRIVER/usr1806v.sys` | `HalGetBusData`, `IoReportResourceUsage` **0064** | - | - | - | - |
| `DRIVER/usrti.sys` | `HalGetBusData`, `IoReportResourceUsage` **0064** | - | - | - | - |
| `DRIVER/winacisa.sys` | `HalGetBusDataByOffset`, `HalGetInterruptVector`, `HalTranslateBusAddress` | - | - | - | - |
| `loose/acpi.sys` | `HalGetBusDataByOffset`, `HalSetBusDataByOffset` | `KdDisableDebugger`, `KdEnableDebugger` | `KdDisableDebugger`, `KdEnableDebugger` | `KdDisableDebugger`, `KdEnableDebugger` | `KdDisableDebugger`, `KdEnableDebugger` |
| `loose/afd.sys` | - | `KeAcquireInStackQueuedSpinLock`, `KeAcquireInStackQueuedSpinLockAtDpcLevel`, `KeReleaseInStackQueuedSpinLock`, `KeReleaseInStackQueuedSpinLockFromDpcLevel` | `KeAcquireInStackQueuedSpinLock`, `KeAcquireInStackQueuedSpinLockAtDpcLevel`, `KeReleaseInStackQueuedSpinLock`, `KeReleaseInStackQueuedSpinLockFromDpcLevel` | `KeAcquireInStackQueuedSpinLock`, `KeAcquireInStackQueuedSpinLockAtDpcLevel`, `KeReleaseInStackQueuedSpinLock`, `KeReleaseInStackQueuedSpinLockFromDpcLevel` | `KeAcquireInStackQueuedSpinLock`, `KeAcquireInStackQueuedSpinLockAtDpcLevel`, `KeReleaseInStackQueuedSpinLock`, `KeReleaseInStackQueuedSpinLockFromDpcLevel` |
| `loose/atapi.sys` | `HalGetInterruptVector`, `HalTranslateBusAddress`, `IoReportResourceForDetection` **0064** | - | - | - | - |
| `loose/cdfs.sys` | `IoSetHardErrorOrVerifyDevice` | - | - | - | - |
| `loose/cdrom.sys` | `IoSetHardErrorOrVerifyDevice` | - | - | - | - |
| `loose/classpnp.sys` | `IoSetHardErrorOrVerifyDevice` | - | - | - | - |
| `loose/disk.sys` | `IoSetHardErrorOrVerifyDevice` | - | - | - | - |
| `loose/diskdump.sys` | `HalGetBusDataByOffset`, `HalTranslateBusAddress` | - | - | - | - |
| `loose/dmio.sys` | `IoRaiseInformationalHardError` | - | - | - | - |
| `loose/dxg.sys` | `PsGetCurrentProcess` | - | - | - | - |
| `loose/fastfat.sys` | `IoRaiseInformationalHardError`, `IoSetHardErrorOrVerifyDevice` | - | - | - | - |
| `loose/fdc.sys` | `HalGetInterruptVector`, `HalTranslateBusAddress`, `IoSetHardErrorOrVerifyDevice` | - | - | - | - |
| `loose/flpydisk.sys` | `IoSetHardErrorOrVerifyDevice` | - | - | - | - |
| `loose/fltmgr.sys` | `DbgPrintEx` | `DbgPrintEx`, `KeAcquireInStackQueuedSpinLock`, `KeReleaseInStackQueuedSpinLock` | `DbgPrintEx`, `KeAcquireInStackQueuedSpinLock`, `KeReleaseInStackQueuedSpinLock` | `DbgPrintEx`, `KeAcquireInStackQueuedSpinLock`, `KeReleaseInStackQueuedSpinLock` | `DbgPrintEx`, `KeAcquireInStackQueuedSpinLock`, `KeReleaseInStackQueuedSpinLock` |
| `loose/hdaudbus.sys` | `HalGetBusData`, `MmAllocateContiguousMemorySpecifyCache`, `MmFreeContiguousMemorySpecifyCache` | `MmAllocateContiguousMemorySpecifyCache`, `MmFreeContiguousMemorySpecifyCache` | `MmAllocateContiguousMemorySpecifyCache`, `MmFreeContiguousMemorySpecifyCache` | `MmAllocateContiguousMemorySpecifyCache`, `MmFreeContiguousMemorySpecifyCache` | `MmAllocateContiguousMemorySpecifyCache`, `MmFreeContiguousMemorySpecifyCache` |
| `loose/http.sys` | `PsGetCurrentProcess` | `KeAcquireInStackQueuedSpinLock`, `KeReleaseInStackQueuedSpinLock` | `KeAcquireInStackQueuedSpinLock`, `KeReleaseInStackQueuedSpinLock` | `KeAcquireInStackQueuedSpinLock`, `KeReleaseInStackQueuedSpinLock` | `KeAcquireInStackQueuedSpinLock`, `KeReleaseInStackQueuedSpinLock` |
| `loose/i8042prt.sys` | - | `DbgBreakPointWithStatus` * | `DbgBreakPointWithStatus` * | `DbgBreakPointWithStatus` * | - |
| `loose/intelppm.sys` | `HalSetBusDataByOffset` | - | - | - | - |
| `loose/isapnp.sys` | `HalTranslateBusAddress`, `IoReportResourceForDetection` **0064** | - | - | - | - |
| `loose/kbdhid.sys` | - | `DbgBreakPointWithStatus` * | `DbgBreakPointWithStatus` * | `DbgBreakPointWithStatus` * | - |
| `loose/KSECDD.SYS` | `PsGetCurrentProcess` | - | - | - | - |
| `loose/lbrtfdc.sys` | `HalGetInterruptVector`, `IoSetHardErrorOrVerifyDevice` | - | - | - | - |
| `loose/mcd.sys` | `IoSetHardErrorOrVerifyDevice` * | - | - | - | - |
| `loose/mrxdav.sys` | `IoRaiseInformationalHardError` | - | - | - | - |
| `loose/mrxsmb.sys` | `IoRaiseInformationalHardError` | - | - | - | - |
| `loose/mwsetupk.sys` | `HalGetBusData` * | - | - | - | - |
| `loose/ndis.sys` | `HalTranslateBusAddress`, `KeSetTargetProcessorDpc` | `KeSetImportanceDpc` | `KeSetImportanceDpc` | - | - |
| `loose/netbt.sys` | `PsGetCurrentProcess` | - | - | - | - |
| `loose/NTFS.SYS` | `IoRaiseInformationalHardError` | `KeAcquireInStackQueuedSpinLock`, `KeReleaseInStackQueuedSpinLock` | `KeAcquireInStackQueuedSpinLock`, `KeReleaseInStackQueuedSpinLock` | `KeAcquireInStackQueuedSpinLock`, `KeReleaseInStackQueuedSpinLock` | `KeAcquireInStackQueuedSpinLock`, `KeReleaseInStackQueuedSpinLock` |
| `loose/nwlnknb.sys` | `PsGetCurrentProcess` | - | - | - | - |
| `loose/nwrdr.sys` | `IoRaiseInformationalHardError` | - | - | - | - |
| `loose/pci.sys` | `HalGetBusDataByOffset`, `HalTranslateBusAddress` | `KdDisableDebugger`, `KdEnableDebugger` | `KdDisableDebugger`, `KdEnableDebugger` | `KdDisableDebugger`, `KdEnableDebugger` | `KdDisableDebugger`, `KdEnableDebugger` |
| `loose/pcmcia.sys` | `HalTranslateBusAddress`, `IoRaiseInformationalHardError`, `IoReportResourceForDetection` **0064** | - | - | - | - |
| `loose/ramdisk.sys` | `PsGetCurrentProcess` | - | - | - | - |
| `loose/rdbss.sys` | `IoRaiseInformationalHardError` | - | - | - | - |
| `loose/rmcast.sys` | `PsGetCurrentProcess` | - | - | - | - |
| `loose/scsiport.sys` | `DbgPrintEx`, `HalGetBusData`, `HalGetInterruptVector`, `HalSetBusDataByOffset`, `HalTranslateBusAddress`, `MmAllocateContiguousMemorySpecifyCache`, `MmFreeContiguousMemorySpecifyCache` | `DbgPrintEx`, `MmAllocateContiguousMemorySpecifyCache`, `MmFreeContiguousMemorySpecifyCache` | `DbgPrintEx`, `MmAllocateContiguousMemorySpecifyCache`, `MmFreeContiguousMemorySpecifyCache` | `DbgPrintEx`, `MmAllocateContiguousMemorySpecifyCache`, `MmFreeContiguousMemorySpecifyCache` | `DbgPrintEx`, `MmAllocateContiguousMemorySpecifyCache`, `MmFreeContiguousMemorySpecifyCache` |
| `loose/serial.sys` | `HalGetInterruptVector`, `HalTranslateBusAddress` | - | - | - | - |
| `loose/setupdd.sys` | `PsGetCurrentProcess` | - | - | - | - |
| `loose/sffdisk.sys` | `IoSetHardErrorOrVerifyDevice` * | - | - | - | - |
| `loose/sfloppy.sys` | `IoSetHardErrorOrVerifyDevice` * | - | - | - | - |
| `loose/srv.sys` | `KeSetTargetProcessorDpc` | - | - | - | - |
| `loose/tape.sys` | `IoSetHardErrorOrVerifyDevice` * | - | - | - | - |
| `loose/tcpip.sys` | `IoRaiseInformationalHardError`, `KeSetTargetProcessorDpc`, `PsGetCurrentProcess` | - | - | - | - |
| `loose/tcpip6.sys` | `PsGetCurrentProcess` | - | - | - | - |
| `loose/tffsport.sys` | `HalTranslateBusAddress`, `IoReportResourceForDetection` **0064** | - | - | - | - |
| `loose/udfs.sys` | `IoSetHardErrorOrVerifyDevice` | - | - | - | - |
| `loose/usbport.sys` | `MmAllocateContiguousMemorySpecifyCache` | `MmAllocateContiguousMemorySpecifyCache` | `MmAllocateContiguousMemorySpecifyCache` | `MmAllocateContiguousMemorySpecifyCache` | `MmAllocateContiguousMemorySpecifyCache` |
| `loose/videoprt.sys` | `HalGetBusData`, `HalGetBusDataByOffset`, `HalGetInterruptVector`, `HalSetBusDataByOffset`, `HalTranslateBusAddress`, `IoRaiseInformationalHardError`, `IoReportResourceForDetection` **0064**, `IoReportResourceUsage` **0064**, `PsGetCurrentProcess` | `vDbgPrintEx` | `vDbgPrintEx` | `vDbgPrintEx` | `vDbgPrintEx` |
| `loose/win32k.sys` | `PsGetCurrentProcess` | - | - | - | - |
| `SP3/agp440.sys` | `HalGetBusDataByOffset`, `HalSetBusDataByOffset`, `KeSetTargetProcessorDpc`, `MmAllocateContiguousMemorySpecifyCache` * | `MmAllocateContiguousMemorySpecifyCache` | `MmAllocateContiguousMemorySpecifyCache` | `MmAllocateContiguousMemorySpecifyCache` * | `MmAllocateContiguousMemorySpecifyCache` * |
| `SP3/agpcpq.sys` | `HalGetBusDataByOffset`, `HalSetBusDataByOffset`, `KeSetTargetProcessorDpc`, `MmAllocateContiguousMemorySpecifyCache` * | `MmAllocateContiguousMemorySpecifyCache` | `MmAllocateContiguousMemorySpecifyCache` | `MmAllocateContiguousMemorySpecifyCache` * | `MmAllocateContiguousMemorySpecifyCache` * |
| `SP3/alim1541.sys` | `HalGetBusDataByOffset`, `HalSetBusDataByOffset`, `KeSetTargetProcessorDpc`, `MmAllocateContiguousMemorySpecifyCache` * | `MmAllocateContiguousMemorySpecifyCache` | `MmAllocateContiguousMemorySpecifyCache` | `MmAllocateContiguousMemorySpecifyCache` * | `MmAllocateContiguousMemorySpecifyCache` * |
| `SP3/amdagp.sys` | `HalGetBusDataByOffset`, `HalSetBusDataByOffset`, `HalTranslateBusAddress`, `KeSetTargetProcessorDpc`, `MmAllocateContiguousMemorySpecifyCache` * | `MmAllocateContiguousMemorySpecifyCache` | `MmAllocateContiguousMemorySpecifyCache` | `MmAllocateContiguousMemorySpecifyCache` * | `MmAllocateContiguousMemorySpecifyCache` * |
| `SP3/amdk6.sys` | `HalSetBusDataByOffset` | - | - | - | - |
| `SP3/amdk7.sys` | `HalSetBusDataByOffset` | - | - | - | - |
| `SP3/ati2mtaa.sys` | `HalGetBusDataByOffset`, `HalSetBusDataByOffset` | - | - | - | - |
| `SP3/ati2mtag.sys` | `HalGetBusDataByOffset`, `HalSetBusDataByOffset`, `KeSetTargetProcessorDpc` | `KeSetImportanceDpc` | `KeSetImportanceDpc` | - | - |
| `SP3/changer.sys` | `IoSetHardErrorOrVerifyDevice` * | - | - | - | - |
| `SP3/crusoe.sys` | `HalSetBusDataByOffset` | - | - | - | - |
| `SP3/gagp30kx.sys` | `HalGetBusDataByOffset`, `HalSetBusDataByOffset`, `KeSetTargetProcessorDpc`, `MmAllocateContiguousMemorySpecifyCache` * | `MmAllocateContiguousMemorySpecifyCache` | `MmAllocateContiguousMemorySpecifyCache` | `MmAllocateContiguousMemorySpecifyCache` * | `MmAllocateContiguousMemorySpecifyCache` * |
| `SP3/i81xnt5.sys` | `HalGetBusData`, `HalSetBusData`, `HalTranslateBusAddress` | - | - | - | - |
| `SP3/ks.sys` | - | `KeSetImportanceDpc` | `KeSetImportanceDpc` | - | - |
| `SP3/mtxparhm.sys` | `HalGetBusDataByOffset`, `HalSetBusDataByOffset`, `HalTranslateBusAddress` * | - | - | - | - |
| `SP3/nv4_mini.sys` | `HalGetBusData`, `HalGetBusDataByOffset`, `HalSetBusDataByOffset`, `HalTranslateBusAddress`, `MmAllocateContiguousMemorySpecifyCache`, `MmFreeContiguousMemorySpecifyCache` | `MmAllocateContiguousMemorySpecifyCache`, `MmFreeContiguousMemorySpecifyCache` | `MmAllocateContiguousMemorySpecifyCache`, `MmFreeContiguousMemorySpecifyCache` | `MmAllocateContiguousMemorySpecifyCache`, `MmFreeContiguousMemorySpecifyCache` | `MmAllocateContiguousMemorySpecifyCache`, `MmFreeContiguousMemorySpecifyCache` * |
| `SP3/p3.sys` | `HalSetBusDataByOffset` | - | - | - | - |
| `SP3/parport.sys` | `IoReportResourceUsage` **0064** * | - | - | - | - |
| `SP3/processr.sys` | `HalSetBusDataByOffset` | - | - | - | - |
| `SP3/rdpdr.sys` | `IoRaiseInformationalHardError` | - | - | - | - |
| `SP3/rocket.sys` | `HalGetBusData`, `HalTranslateBusAddress`, `IoReportResourceUsage` **0064** * | - | - | - | - |
| `SP3/s3gnbm.sys` | `HalGetBusData`, `HalGetBusDataByOffset`, `HalSetBusDataByOffset` | - | - | - | - |
| `SP3/sisagp.sys` | `HalGetBusDataByOffset`, `HalSetBusDataByOffset`, `KeSetTargetProcessorDpc`, `MmAllocateContiguousMemorySpecifyCache` * | `MmAllocateContiguousMemorySpecifyCache` | `MmAllocateContiguousMemorySpecifyCache` | `MmAllocateContiguousMemorySpecifyCache` * | `MmAllocateContiguousMemorySpecifyCache` * |
| `SP3/uagp35.sys` | `HalGetBusDataByOffset`, `HalSetBusDataByOffset`, `KeSetTargetProcessorDpc`, `MmAllocateContiguousMemorySpecifyCache` * | `MmAllocateContiguousMemorySpecifyCache` | `MmAllocateContiguousMemorySpecifyCache` | `MmAllocateContiguousMemorySpecifyCache` * | `MmAllocateContiguousMemorySpecifyCache` * |
| `SP3/viaagp.sys` | `HalGetBusDataByOffset`, `HalSetBusDataByOffset`, `KeSetTargetProcessorDpc`, `MmAllocateContiguousMemorySpecifyCache` * | `MmAllocateContiguousMemorySpecifyCache` | `MmAllocateContiguousMemorySpecifyCache` | `MmAllocateContiguousMemorySpecifyCache` * | `MmAllocateContiguousMemorySpecifyCache` * |

### 8.4 Known test drivers

Read from the images where they exist and from the import list where
they do not. The `nt-x86` and `98-me` copies of each rdc-usb driver are
one image. Hashes (SHA-256): `rdcuaud.sys`
`bb3a8f977edebf9831c300f927c5f5c4d850bb9ee917d9b1e2d73c058c8fe700` and
`rdcuvdu.sys`
`1ce12d441c4614f29779d9bd817d42247f59bebd8c2f58a97239dab07fa7babc`
(rdc-usb-function-drivers at `0d0e3351`), `rdcuhdu.imports`
`49554f1f82e8687538037865b717eaed8eb15248efe933243f5ca98f041ba699` (same
commit), `rdcuxhci.sys`
`f3c856b676dad5c5157e843b2d894409d72005e17fbb164f17bdcd6f811da785` and
`rdcuehci.sys`
`8aa15144f789af523e60393b17b991e74d70c71a64111c0d2a2eb1bd9b0b3565`
(rdc-usb-windows release 0.1.1.0 at `b22e5a7c`); XP SP3 `ks.sys`
`a8d600cd0c592dfb875de2d4f1aedb207b80a43cf724051b6552bb6e539e9afc`,
`portcls.sys`
`e142a0809525b34a376b3063b07b8822930056bbcb886b7cf1d7585bcec371a0`,
`usbvideo.sys`
`aeb89cf43376709cdd715d844e8cbb8f2be24d39795f45f7c84f21962f3a52ab`,
`stream.sys`
`4a4aac7c57bf523880959a39baa8b9bde92c5575d15be5e4931eadba5e4f1661`,
`USBSTOR.SYS`
`ed1dc52ee45f8ead3aec4b1f817bb25634141cf48295494c5947dce6cf7a9817` and
`usb8023.sys`
`eb03dab8e28bf82cd99207502fe04544587729c26a6b32a7460bc490e9c64dcb`.
This repository's own images are taken from their import lists in
`scripts/imports`, which `scripts/check-imports.py` holds each built
image to.

| Driver | Windows 95 | NT 3.1 | NT 3.50 | NT 3.51 | NT 4.0 |
|---|---|---|---|---|---|
| rdc-usb-function-drivers `rdcuaud.sys`, `releases/audio/nt-x86` and `98-me` | - | - | - | - | - |
| rdc-usb-function-drivers `rdcuvdu.sys`, `releases/video/nt-x86` and `98-me` | - | - | - | - | - |
| rdc-usb-function-drivers `rdcuhdu.sys`, its list `scripts/imports/rdcuhdu.imports` | - | - | - | - | - |
| rdc-usb-windows `rdcuxhci.sys`, `releases/0.1.1.0/nt-x86` and `98-me` | `HalGetBusData` * | `RtlQueryRegistryValues` | `RtlQueryRegistryValues` | `RtlQueryRegistryValues` | `RtlQueryRegistryValues` |
| rdc-usb-windows `rdcuehci.sys`, `releases/0.1.1.0/nt-x86` and `98-me` | `HalGetBusData`, `HalSetBusDataByOffset` * | `RtlQueryRegistryValues` | `RtlQueryRegistryValues` | `RtlQueryRegistryValues` | `RtlQueryRegistryValues` |
| XP `usbvideo.sys` | - | - | - | - | - |
| XP `ks.sys` | - | `KeSetImportanceDpc` | `KeSetImportanceDpc` | - | - |
| XP `portcls.sys` | - | `RtlQueryRegistryValues` | `RtlQueryRegistryValues` | `RtlQueryRegistryValues` | `RtlQueryRegistryValues` |
| XP `stream.sys` | - | - | - | - | - |
| XP `USBSTOR.SYS` | - | `RtlQueryRegistryValues` | `RtlQueryRegistryValues` | `RtlQueryRegistryValues` | `RtlQueryRegistryValues` |
| XP `usb8023.sys` | - | - | - | - | - |
| this repository's `STREAM.SYS` (`stream.sys.allow`) | - | - | - | - | - |
| this repository's `PORTCLS.SYS` (`portcls.sys.allow`, `win95-portcls.sys.allow`) | - | - | - | - | - |
| this repository's `KS.SYS` (`ks.sys.allow`, `win95-ks.sys.allow`) | - | - | - | - | - |
| this repository's `USBD.SYS` (`usbd.sys.allow`) | - | - | - | - | - |
| this repository's `WKNDIS.SYS` (`wkndis.sys.allow`) | - | - | - | - | - |

The table shows partial imports on the applicable NT and 95 builds.
An asterisk marks a Windows 95 controller whose PCI imports must
remain available by default at every step. The NT host's exact
`RtlQueryRegistryValues` is a prerequisite for gating. The 95
PortCls build uses the VMM's exact registry implementation.
The other WINWDM class-driver lists show no partial imports on their
applicable NT or 95 builds. XP `ks.sys` already has unresolved imports
on NT 3.1 and 3.50, including `LdrAccessResource` and
`LdrFindResource_U` on both and `IoGetFileObjectGenericMapping` on 3.1.
For task 1.8-R recheck `USBSTOR.SYS` and `usb8023.sys` on each profile.
On 98/Me, XP `USBSTOR.SYS`, `portcls.sys`, `stream.sys` and `ks.sys`
import the supplement's partial `MmMapLockedPagesSpecifyCache`.
Of those four, the baseline import comparison projects a new loss
for `stream.sys` if the binding is gated without an exact replacement.

### 8.5 Scope

Both the 148 XP-extra pairs and the partial bindings among the 466
`wdm.lib` names are covered (maintainers, question 593). Qualify exact
forms before gating the remaining partial bindings, including the
defaults identified by records 0040 and 0042. Keep the two Windows 95
PCI import names available by default. Keep the two Windows 95
resource-report names available by default through record 0064.

Three partial names are outside both sets. The NT 3.1
`_abnormal_termination` row is classified as non-WDM and imported by
ten XP SP3 images, all of which also import `_except_handler3`.
`_global_unwind2` has the same NT 3.1 audit classification and no
audited importer. Keep the loader's matched compiler unwind set
(`src/host/hload.c:982-988`, `src/host/hkernel.c:838-856`). Moving either
helper independently would split the handler and its helpers, and
withdrawing the set could affect the ten importers. The NT host's
`vDbgPrintExWithPrefix` is partial on all four versions and has no
audited importer. It remains outside this gate. Any later change to
its scope needs a separate import and debugger-contract check.

### 8.6 Leftovers for the maintainers

| Driver or measured cohort | Backend | Name | Reason the exact form is held or still needs proof |
|---|---|---|---|
| XP `ac97intc.sys` and other SpecifyCache importers, including the SP3 AGP miniports and `nv4_mini.sys` | 95, NT 3.1-4.0 and 98/Me | `MmAllocateContiguousMemorySpecifyCache`, `MmFreeContiguousMemorySpecifyCache` as imported | Exact placement, boundary, cache attributes and paired free need proof on 95 and NT. The cached-only forms cannot supply the XP cache contract. On 98/Me the pairs are missing and need verified native page ownership and cache semantics. Verify the native pairs on 2000. |
| `DRIVER/atimtai.sys`, `DRIVER/dgapci.sys`, `DRIVER/diwan.sys` and other bus or DPC importers listed in section 8.3 | 95 | `HalGetBusDataByOffset`, `HalGetInterruptVector`, `HalTranslateBusAddress`, `KeSetTargetProcessorDpc` as imported | Exact coverage depends on a verified bus owner, translated routes and DPC targeting semantics. |
| `DRIVER/cdaudio.sys`, `DRIVER/memcard.sys` and the other marked hard-error or verify importers | 95 | `IoSetHardErrorOrVerifyDevice` | The current no-op needs real per-thread verify-device state and lifetime. |
| `loose/i8042prt.sys`, `loose/kbdhid.sys` | NT 3.1-3.51 | `DbgBreakPointWithStatus` | Logging lacks the debugger break and status contract. An equivalent native debugger path needs proof. |
| `loose/ndiswan.sys` | 95 and NT 3.1-4.0 | `ExAllocatePoolWithTagPriority` | The current allocation path needs proof of XP priority and availability behaviour. |
| `DRIVER/cwcosnt5.sys` on 95 and NT 3.1; `loose/imapi.sys` on NT 3.1 | 95 and NT 3.1 as listed | `ZwSetInformationFile` | On 95, file information and timestamp/allocation semantics need a verified provider. On NT 3.1 the fallback omits the I/O manager's lock and refuses rename/link. |
| NT registry-writing importers, including `DRIVER/3cwmcru.sys` and `SP3/rocket.sys` | NT 3.1-4.0 | `RtlDeleteRegistryValue`, `RtlWriteRegistryValue` as imported | The watched path must find the proper caller's user root and honor notifications and veto results. |
| XP `portcls.sys`, `USBSTOR.SYS`, `stream.sys`, `ks.sys` and other supplement importers | 98 FE, SE and Me | `MmMapLockedPagesSpecifyCache`, `KeReadStateEvent`, `MmGetSystemRoutineAddress` as imported | Cache and mapping semantics, non-consuming event-state reads and lookup of native names beyond the supplement's own tables need proof. |
| Ten XP SP3 compiler-helper importers identified by `xp-surface.csv` | NT 3.1 | `_abnormal_termination` | A standalone default binding cannot assume the matching handler and local unwind registration. Preserve the matched set. No loss is projected under question 593. |

These rows identify proof dependencies. The import data alone
cannot establish that a replacement is impossible.
Record an unresolved case's driver, backend, exact name and reason
before a gating step removes an existing binding.

The [step 3 preflight](../testing/wdm-120-xp-step3.md) extends this
list with the importer, profile and name for each projected loss
among the two audited surfaces. Its contract review identifies
the remaining exactness and opt-in questions.
