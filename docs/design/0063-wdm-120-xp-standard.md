# 0063 - WDM 1.20 to the XP standard

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"; (maintainers: "Yes, covers rdc-winwdm (Recommended)"), roadmap question 11), an independent review agreeing. Its questions 590 and 591 are answered by the maintainers (section 6): 590 by (b), not the recommended (c), and 591 by (a). The amendment for the answers to questions 590 and 591, in sections 3, 4, 5 and 6 and the new section 8, with step 2 added and the later steps renumbered, is agreed once its own independent review agrees it (`AGENTS.md`, "How work is done").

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
the corresponding native service is absent. Question 590 governs bindings
with unsupported operations. Under the maintainers' answer, (b), every
partial row, the 60 existing baseline partial rows of section 7 and every
new one, is supplied only with the `WdmApproximate` option: with the
option off an image importing one does not bind on that backend and is
refused naming it (step 2). Wherever a group below keeps a row partial,
that row is supplied only with the option. Question 316(b)'s rule holds
with the option on: a partial row never returns a false success, and a
name whose result could be mistaken for a security grant, a usable
address, a real resource claim or a notification that cannot occur stays
unsupplied even with the option on. A documented failure for an invalid
input is part of an exact implementation. Failure on valid inputs that XP can handle is a
limitation, even when the failure is safe.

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
  only. Route by type/bus to validated CONFIGMG or PCI services, with
  serialized access and correct absent-slot, offset and short-transfer
  results. Keep unsupported bus types partial. For the two partial
  translations (`vxd_irq.c:234-261`), use the assigned resource,
  bridge window and IRQ routing for the device's bus; identity and a
  PIC IRQ mapping suffice only for the verified subset. Refuse unknown
  routes and unrepresentable physical addresses. For the two partial
  `IoReportResource*` calls (`vxd_hio.c:1072-1089`), replace
  success-without-arbitration with transactional claims, owner removal,
  conflict reporting and override semantics against the system's
  arbiter. Supply description, configuration and detected-device
  queries over CONFIGMG and the hosted tree; supply assignment through
  the same arbiter. Host-local claims cannot see all legacy system
  owners, so the report and assignment APIs stay partial or held when
  native arbitration cannot be reached. Their present success without
  arbitration could be mistaken for a real resource claim, so under
  590(b) they are held even with the option until a truthful form lands
  (step 2).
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
capability detection and factual version reporting. Its x86 HCD gate
does not use the other identity APIs.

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
  Exact NT identity and IDs require a native source. Read system
  version facts from the running system and use the same version
  library as 95.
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
  allocation. The partial target setter in `vxd_sched.c:287` can
  target the sole supported processor and reject invalid indices
  according to the verified XP contract. Qualify the UP contract
  independently and report it partial until the setter gives the XP
  result on every valid input for that backend. Give flush a scheduler barrier for queued
  callbacks, including the running callback and correct IRQL. Review
  low/medium/high importance, pulse, priorities, mutex reads,
  affinity masks and processor count against the scheduler, rather
  than crediting a field store alone.
- **NT.** All four editions' four partial in-stack calls
  (`hkernel.c:204-235`) use plain locks. Replace them as a family with
  an XP-shaped queued protocol for hosted-owned locks. Keep partial or
  hold where the same lock can pass to a native user with an
  incompatible protocol. Use the native target setter on 3.51/4.0
  and native importance on 3.51/4.0. On 3.1/3.50 the target setter
  needs processor-targeted queue primitives and the partial
  `hkernel2.c:544` importance no-op needs native queue ordering.
  A host-owned queue can give those semantics for its DPCs alone.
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
its 466-name meaning of tasks 1.5 and 1.6 through step 11, the XP
readiness of the 148 pairs reported separately; from step 12 it also
requires all 148 pairs bound in the opted-in set. Under 590(b) a partial
row of the 148 pairs is bound only with the option, so it can count toward
the opted-in answer from step 12 and never toward the default.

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

2. **Existing partial rows behind the option** (0 new pairs; the 60
   partial rows of 24 names in section 7, 213 image imports). Under
   590(b) move every row section 7 marks P, on exactly the backends where
   it is P, out of the default binding into the option's table: on
   Windows 95 from the VMM tables into `WkApproximateExports`
   (`src/kernel/vxd_approx.c`; record 0042, section 3.4), on NT 3.1,
   3.50, 3.51 and 4.0 from the host's default tables into
   `WhApproximateExports` (`src/host/hwdm.c`), which the resolver in
   `src/host/hexport.c` reads only with `WdmApproximate` in force. Where
   a name is native on an NT release (S in section 7, as
   `KeSetImportanceDpc` on 3.51 and 4.0 and `DbgBreakPointWithStatus` on
   4.0) the native binding stays the default there. First check each row
   against question 316(b) from its code: a row whose present result is a
   false success is held in both modes until its exact or truthful form
   lands. Windows 95's `IoReportResourceUsage` and
   `IoReportResourceForDetection` report success without arbitration
   (section 3.1) and are held; check `IoRaiseInformationalHardError`'s
   delivery result, the fixed results of `KdEnableDebugger` and
   `KdDisableDebugger` and the cache attribute the SpecifyCache pair
   returns the same way. The rows:
   - **Windows 95 (15):** `DbgPrintEx`, `HalGetBusData`,
     `HalGetBusDataByOffset`, `HalGetInterruptVector`, `HalSetBusData`,
     `HalSetBusDataByOffset`, `HalTranslateBusAddress`,
     `IoRaiseInformationalHardError`, `IoReportResourceForDetection`,
     `IoReportResourceUsage`, `IoSetHardErrorOrVerifyDevice`,
     `KeSetTargetProcessorDpc`, `MmAllocateContiguousMemorySpecifyCache`,
     `MmFreeContiguousMemorySpecifyCache`, `PsGetCurrentProcess`.
   - **NT 4.0 (10):** `DbgPrintEx`, `KdDisableDebugger`,
     `KdEnableDebugger`, `KeAcquireInStackQueuedSpinLock`,
     `KeAcquireInStackQueuedSpinLockAtDpcLevel`,
     `KeReleaseInStackQueuedSpinLock`,
     `KeReleaseInStackQueuedSpinLockFromDpcLevel`,
     `MmAllocateContiguousMemorySpecifyCache`,
     `MmFreeContiguousMemorySpecifyCache`, `vDbgPrintEx`.
   - **NT 3.51 (11):** NT 4.0's ten and `DbgBreakPointWithStatus`.
   - **NT 3.1 and NT 3.50 (12 each):** NT 3.51's eleven and
     `KeSetImportanceDpc`.

   Host tests, in the VMM resolver's suite and the host's: for each of
   the 60 rows, a test image importing that one name, on that backend
   and, on NT, with that release's version, is refused with the option
   off, the image not bound and the name logged, and is bound to the
   partial entry with the option on; a held row is refused in both modes;
   a name native on that release binds natively in both modes. Alter in
   copies: a moved row put back in the default table, a row dropped from
   the option's table (refused with the option on), a held row bound with
   the option, the option's table read without the option, a native NT
   binding replaced by the partial entry, and the 466-name opted-in answer
   changed by the move (591(a)).

3. **Bus data, address translation and resource ownership** (13 pairs, 179
   image imports). Add the remaining names in section 3.1. Exercise bridge
   and arbiter tests. Alter a non-PCI request to succeed and remove one
   HAL-module entry.

4. **Memory and mappings** (19 pairs, 124 image imports). Add the remaining
   names in sections 3.4. Exercise page ownership, placement and cache
   tests. Alter the cache mode and free a foreign mapping.

5. **DPCs, dispatcher and locks** (14 pairs, 62 image imports). Add the
   remaining callable names in section 3.3. Exercise dispatcher and
   interlocked tests. Alter affinity, DPC importance and the observed
   old value.

6. **Process, thread and version** (8 pairs, 85 image imports). Add the
   remaining names in section 3.2. Exercise process identity and
   version-condition tests. Alter an NT version/capability pairing and an
   attached process ID.

7. **Strings, arithmetic and bitmaps** (12 pairs, 66 image imports). Add the
   remaining names in section 3.10. Exercise counted strings, arithmetic
   and bitmap tests. Alter a case table, length update and carry.

8. **Reinitialization, registry, timers, zones and UUIDs** (10 pairs, 48
   image imports). Add the remaining names in section 3.14. Exercise
   startup, object handle, zone and UUID tests. Alter the boot order, close
   path and restart sequence.

9. **Security descriptors and access, Hard errors and verification, Data
   exports** (16 pairs, 146 image imports). Add the remaining names in
   sections 3.6, 3.7 and 3.5, and bind `KeNumberProcessors` from section
   3.3 with the typed data-cell binder. Exercise security, verify and
   data tests. Alter a deny result, device reference and an IAT data
   address, and restore NT's wrong `MmUserProbeAddress` boundary of
   `0x7ffeffff` in an altered copy.

10. **Files, disks and volume names, Exceptions, stack inspection and
   debugger** (23 pairs, 72 image imports). Add the remaining names in
   sections 3.8, 3.9. Exercise file, disk, unwind and debugger tests. Alter
   a CRC, open disposition, exception status and debugger filter.

11. **Range lists, DMA, controllers and beep, Bug checks and reason
   callbacks** (27 pairs, 70 image imports). Add the remaining names in
   sections 3.12, 3.11, 3.13. Exercise range iteration, adapter ownership
   and crash dispatch. Alter an endpoint, a DMA address and a callback
   order.

12. **Reporting and final probe** (0 new pairs). Check all 148 bindings with
   their generated declarations, then apply the gates in section 4.
   Under 591(a), switch the opted-in 1.20 answer here to require complete
   opted-in sets for both the 466 names and the 148 XP pairs. Exercise
   the fully exact default on 98/Me and 2000 through static binding
   and lookup with the option off, and the fallback when either gate
   fails or publication fails. Alter a partial row, an unverified data
   export and a failed registration into a falsely complete profile.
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
  option on. Applied in sections 3, 4 and 5 (step 2); section 8 lists the
  drivers it affects.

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
  1.20 answer holds through the last implementation step, step 11 of
  record 0063 since its amendment added step 2 (step 10 when the question
  was put), and XP readiness is reported separately. From the reporting
  step, step 12 (then 11), the opted-in 1.20 answer also requires all 148
  pairs. Applied in sections 4 and 5.

## 7. Demanded names and baseline bindings

The order in each status vector is Windows 95 (WINWDM.386),
NT 3.1 / 3.50 / 3.51 / 4.0, 98 FE / SE / Me, and 2000
RTM / SP1 / SP3 / SP4. Each letter is the task 1.7 observation:
S is system, E is exact in the audit, P is partial and M is missing.
Under 590(b) a P row is bound only with the option (step 2).
E reflects the audit's source classification. The contract review in
section 3 can downgrade it. The status vector is evidence for selecting
each group's proposed path. It is not a new compatibility result.
XP references use the two XP headers above; WDK references use
`inc/ddk`. A dash means no direct declaration was indexed in the
checked WDK headers. A macro or alternate architecture reference is
a lead to the x86 declaration and import library, never an ABI choice
by itself.

### 7.1 Bus data, address translation and resource ownership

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

The answer to question 590, (b), takes the 60 partial rows of section 7
out of the default binding (step 2). An image that imports one of them,
on a backend where it is partial, does not bind there with the option
off. The partial rows are on Windows 95 (`WINWDM.386`) and NT 3.1, 3.50,
3.51 and 4.0 only. Windows 98 FE and SE, Me and 2000 have none, so their
default binding does not change.

### 8.1 Migration note

A draft for the maintainers, for the release notes and the user
documents: "A driver that loaded before may now need the approximate WDM
option. The services beyond `wdm.lib` that WINWDM supplies only in part,
among them `HalGetBusData`, `HalSetBusDataByOffset` and
`HalTranslateBusAddress` on Windows 95 and the in-stack queued spin locks
on NT, are given to a driver only with the option on. Without it a
driver that imports one is not loaded. On Windows 95 put
`WdmApproximate=1` in the `[WINWDM]` section of `SYSTEM.INI`
(`docs/using/maximum-level.md`). On NT 3.1 to 4.0 run `HOSTCTL wdm120 on`,
or set the REG_DWORD `WdmApproximate` to 1 under
`HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services\WDMHOST`
(`docs/using/wdmhost-keys.md`). Then restart. Setup's choice of
approximate WDM sets the same option, which also governs the WDM 1.20
answer. A service whose result could be taken for a security grant, a
usable address, a real resource claim or a notification that cannot
occur is not given even with the option." The user-facing line itself is
drafted in `docs/using/release-notes.md`, "Limits of the code", marked
there as a draft for the maintainers' approval. `maximum-level.md` and
`wdmhost-keys.md` change with step 2's code, not before.

### 8.2 How the list was made

The partial rows are section 7's P marks, from
`docs/testing/wdm-120-surface/xp-surface.csv`: 24 names, 60
backend rows. The images are the 718 distinct x86 XP SP3 driver images
the task 1.7 audit read ([audit](../testing/xp-surface-audit.md)), with
their import tables as the audit read them by
`check_nt_imports.imports` (`src/qa/xp_surface.py`, `driver_demand`);
654 of them import a kernel, HAL or NDIS name, and the
labels below are the audit's (the `drivers` column of
`xp-surface.csv`). 99 distinct images import a name that is partial on
at least one backend:

| Backend | Images importing a partial name | Of which bind today (`*`) |
|---|---:|---:|
| Windows 95 | 95 | 33 |
| NT 3.1 | 25 | 3 |
| NT 3.50 | 25 | 3 |
| NT 3.51 | 22 | 11 |
| NT 4.0 | 20 | 10 |

A `*` marks a cell where every kernel and HAL import of the image binds
by default on that backend today, by section 7 for the names beyond
`wdm.lib` and by `wdm120-state.csv` (its VMM column for Windows 95, its
host column for NT) for the 466 names. Such an image loads by default
today as far as its kernel and HAL names go and stops loading by default
at step 2: it is a real loss. A cell without `*` names an image that
already fails by default on that backend for another kernel or HAL name,
or imports one neither list classes; it is listed so that the move is
seen whole. Imports from other modules (`ndis.sys`, `ks.sys`, `usbd.sys`
and the like) are not judged here. A row step 2 holds in both modes
under question 316(b), as Windows 95's `IoReportResourceUsage` and
`IoReportResourceForDetection`, keeps its importers from loading even
with the option.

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
| `DRIVER/eqn.sys` | `HalTranslateBusAddress`, `IoReportResourceUsage` * | - | - | - | - |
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
| `DRIVER/usr1801.sys` | `HalGetBusData`, `IoReportResourceUsage` | - | - | - | - |
| `DRIVER/usr1806.sys` | `HalGetBusData`, `IoReportResourceUsage` | - | - | - | - |
| `DRIVER/usr1806v.sys` | `HalGetBusData`, `IoReportResourceUsage` | - | - | - | - |
| `DRIVER/usrti.sys` | `HalGetBusData`, `IoReportResourceUsage` | - | - | - | - |
| `DRIVER/winacisa.sys` | `HalGetBusDataByOffset`, `HalGetInterruptVector`, `HalTranslateBusAddress` | - | - | - | - |
| `loose/acpi.sys` | `HalGetBusDataByOffset`, `HalSetBusDataByOffset` | `KdDisableDebugger`, `KdEnableDebugger` | `KdDisableDebugger`, `KdEnableDebugger` | `KdDisableDebugger`, `KdEnableDebugger` | `KdDisableDebugger`, `KdEnableDebugger` |
| `loose/afd.sys` | - | `KeAcquireInStackQueuedSpinLock`, `KeAcquireInStackQueuedSpinLockAtDpcLevel`, `KeReleaseInStackQueuedSpinLock`, `KeReleaseInStackQueuedSpinLockFromDpcLevel` | `KeAcquireInStackQueuedSpinLock`, `KeAcquireInStackQueuedSpinLockAtDpcLevel`, `KeReleaseInStackQueuedSpinLock`, `KeReleaseInStackQueuedSpinLockFromDpcLevel` | `KeAcquireInStackQueuedSpinLock`, `KeAcquireInStackQueuedSpinLockAtDpcLevel`, `KeReleaseInStackQueuedSpinLock`, `KeReleaseInStackQueuedSpinLockFromDpcLevel` | `KeAcquireInStackQueuedSpinLock`, `KeAcquireInStackQueuedSpinLockAtDpcLevel`, `KeReleaseInStackQueuedSpinLock`, `KeReleaseInStackQueuedSpinLockFromDpcLevel` |
| `loose/atapi.sys` | `HalGetInterruptVector`, `HalTranslateBusAddress`, `IoReportResourceForDetection` | - | - | - | - |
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
| `loose/isapnp.sys` | `HalTranslateBusAddress`, `IoReportResourceForDetection` | - | - | - | - |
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
| `loose/pcmcia.sys` | `HalTranslateBusAddress`, `IoRaiseInformationalHardError`, `IoReportResourceForDetection` | - | - | - | - |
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
| `loose/tffsport.sys` | `HalTranslateBusAddress`, `IoReportResourceForDetection` | - | - | - | - |
| `loose/udfs.sys` | `IoSetHardErrorOrVerifyDevice` | - | - | - | - |
| `loose/usbport.sys` | `MmAllocateContiguousMemorySpecifyCache` | `MmAllocateContiguousMemorySpecifyCache` | `MmAllocateContiguousMemorySpecifyCache` | `MmAllocateContiguousMemorySpecifyCache` | `MmAllocateContiguousMemorySpecifyCache` |
| `loose/videoprt.sys` | `HalGetBusData`, `HalGetBusDataByOffset`, `HalGetInterruptVector`, `HalSetBusDataByOffset`, `HalTranslateBusAddress`, `IoRaiseInformationalHardError`, `IoReportResourceForDetection`, `IoReportResourceUsage`, `PsGetCurrentProcess` | `vDbgPrintEx` | `vDbgPrintEx` | `vDbgPrintEx` | `vDbgPrintEx` |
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
| `SP3/parport.sys` | `IoReportResourceUsage` * | - | - | - | - |
| `SP3/processr.sys` | `HalSetBusDataByOffset` | - | - | - | - |
| `SP3/rdpdr.sys` | `IoRaiseInformationalHardError` | - | - | - | - |
| `SP3/rocket.sys` | `HalGetBusData`, `HalTranslateBusAddress`, `IoReportResourceUsage` * | - | - | - | - |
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
| rdc-usb-windows `rdcuxhci.sys`, `releases/0.1.1.0/nt-x86` and `98-me` | `HalGetBusData` * | - | - | - | - |
| rdc-usb-windows `rdcuehci.sys`, `releases/0.1.1.0/nt-x86` and `98-me` | `HalGetBusData`, `HalSetBusDataByOffset` * | - | - | - | - |
| XP `usbvideo.sys` | - | - | - | - | - |
| XP `ks.sys` | - | `KeSetImportanceDpc` | `KeSetImportanceDpc` | - | - |
| XP `portcls.sys` | - | - | - | - | - |
| XP `stream.sys` | - | - | - | - | - |
| XP `USBSTOR.SYS` | - | - | - | - | - |
| XP `usb8023.sys` | - | - | - | - | - |
| this repository's `STREAM.SYS` (`stream.sys.allow`) | - | - | - | - | - |
| this repository's `PORTCLS.SYS` (`portcls.sys.allow`, `win95-portcls.sys.allow`) | - | - | - | - | - |
| this repository's `KS.SYS` (`ks.sys.allow`, `win95-ks.sys.allow`) | - | - | - | - | - |
| this repository's `USBD.SYS` (`usbd.sys.allow`) | - | - | - | - | - |
| this repository's `WKNDIS.SYS` (`wkndis.sys.allow`) | - | - | - | - | - |

- **The streaming hosts.** No driver the audio host (`rdcuaud.sys`,
  PortCls and KS) or the video host (`rdcuvdu.sys`, `STREAM.SYS`,
  `usbvideo.sys` and KS) depends on imports a partial name on Windows 95
  or NT 3.51 or 4.0. XP's own `ks.sys` imports `KeSetImportanceDpc`,
  partial on NT 3.1 and 3.50; it does not bind by default there today
  either (`LdrAccessResource` and `LdrFindResource_U` are missing on
  both, `IoGetFileObjectGenericMapping` also on 3.1), so nothing that
  loads there now is lost. This repository's own `KS.SYS` imports no
  partial name.
- **The controllers under them on Windows 95.** rdc-usb-windows'
  `rdcuxhci.sys` imports `HalGetBusData` and `rdcuehci.sys` imports
  `HalGetBusData` and `HalSetBusDataByOffset`, all partial on Windows 95,
  and both bind there by default today. From step 2 neither loads on
  Windows 95 retail or OSR2 without `WdmApproximate=1`, and so neither
  does a USB audio or video device behind them. On NT 3.1 to 4.0 the
  host forwards those names to the HAL and nothing changes.
- **Audio drivers of the PortCls host.** XP's `ac97intc.sys` imports the
  SpecifyCache pair, partial on every one of these backends, and binds
  by default on each today; from step 2 it needs the option on Windows
  95 and on NT 3.1 to 4.0.
- **Task 1.8-R.** XP's `USBSTOR.SYS` and `usb8023.sys` import no partial
  name, so the readings of section 5.1 are not changed by the move.

### 8.5 Scope

The move covers the 148 pairs of this record. The partial names among
the 466 of `wdm.lib` (record 0040, section 5.1, answer 2; record 0042,
section 3.4, where they are supplied with or without the option) are
task 1.5's, and question 590 as put left them to their own decisions.
Whether the maintainers' answer, "every approximate (partial) name",
also reaches them is not settled by this amendment. If it does, the
host's partial `RtlQueryRegistryValues` (an `option` row of
`wdm120-state.csv`) would also keep XP's `portcls.sys` and
`USBSTOR.SYS` and rdc-usb-windows' `rdcuxhci.sys` and `rdcuehci.sys`
from loading by default on NT 3.1 to 4.0; none of the test drivers of
section 8.4 imports one of the Windows 95 partial names among the 466.
