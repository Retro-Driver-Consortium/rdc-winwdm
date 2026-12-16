# 0129 - NT-form NDIS buffers in the routed Windows 98 SE and Me stub

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (`AGENTS.md`, "How work is done"): the independent review of the merge gate agreed it. It is merged in v1.3. The folded
route passed QEMU readings for both RTL8168E packages on Windows 98 SE
and Me. The remaining qualification is listed in section 7. Replaced by record 0172: rdc-winwdm keeps only WDM and KMDF from v1.4.

**Roadmap:** tasks 6.10 and 6.10-R, the routed path of record [0044](0044-ndis-51-beside-ndis-50.md).

## 1. Scope and evidence

This record extends 0044 sections 3.2.1 and 3.8 with a buffer ABI boundary and ownership rules. An NT-form x86 connectionless miniport routed through WKN51R sees real MDLs, and the system's NDIS sees native NDIS buffers over the same bytes. The stub refuses an NT-form candidate if the required translation providers are unavailable. This is the WKN51R adoption path. The WKNDIS.SYS host and its separately specified NDIS 5 translator (record 0113 on its own lane) are outside this path.

- Source baseline is this repository at `6851c2aa5`, especially `src/ndis/wkn51.c`, `wkndisabi.h`, `ndislayout.c`, and `ndis51.c`. The Windows 2000 DDK 5.00.2195 `inc/ddk/ndis.h` (SHA-256 `085a281a519d69c4ca890b00f44379365ff15e0931a2d0a851365a19bb61f483`) and `inc/ddk/ntddk.h` (`dbe255b02daeaeb9b2b0f01186782f6eeafea62b6e37e79b4a077200e75310d4`) give the x86 declarations. Use the XP DDK 5.1.2600.1106 `inc/ddk/wxp/ndis.h` (`f85b439db1e363bdd3238b168dddaa4200e150057dd164a5a244deca24dad052`) and its `network.chm` topics on `MiniportSend`, `MiniportSendPackets`, `NdisMSendComplete`, `NdisMIndicateReceivePacket`, `MiniportReturnPacket`, `MiniportTransferData` and `NdisMTransferDataComplete` for callback contracts, ownership and execution levels. Record [0104](0104-i386-and-ndis-safe-mapping.md) gives the XP safe query and copy behavior.
- The 98 SE 4.10.2222 `NDIS.VXD` (`71c52bc6aedd76aed7b6e3d87b413689c3c711a1d896da9fa36435ba1363ff94`) allocates 14h bytes at object 1:2DC0 for an NBUF. The five dwords are Next, VA, pool, length and the NBUF signature. Its `NdisQueryBuffer` entry is 1:2F30. The matching `NTKERN.VXD` (`fc635ee394f3bde5823c6b900e5ca4739a3f326b8fa611beb9122a0fc54e672e`) maps MDLs at 1:2BB6, reading StartVa at +10h, ByteCount at +14h, ByteOffset at +18h and PFNs from +1Ch. A miniport compiling the NT macros reads or writes beyond a native buffer or treats its length as the mapped address. The SE QEMU diagnosis reported a 342-byte zero-filled outbound DHCP frame followed by a protection error. The investigated XP USB image, `rtux86xp.sys` (`7b275fcdab26749fecb10cd3cfb483585c455ca659df1627a0e93e26098e8adc`), has the NT allocation/free signature in section 2.
- The original Me stall is consistent with the buffer ABI mismatch. The later Me retail reading found the same 14h-byte NBUF layout as 98 SE, with VA at +4h and length at +Ch. Me exports `NdisQueryBufferSafe` at 1:4230h and reads those two fields. The native start callback writes are recorded below. The Me DDK `inc/win_me/ndis.h` (`59f0d3c1946ee20859624dd2fe37a8388990e80a0296a619f7b92e2596137e35`) supplies the public 9x declarations. [The system catalogs](../testing/ndis-51-catalogs.md) identify retail images and distinguish a name seen in a table from its behavior. The Windows 2000 control and the bulk-pipe and timer changes in 0044 exercise separate contracts.

## 2. Admission and the refusal switch

Use one classifier on the original PE, after the routed companion or file has supplied it and before binding or calling its entry. Enumerate validated imports by exact symbol and case-insensitive module using the binder's file import reader. `ndis.sys!NdisAllocateBuffer` with no `ndis.sys!NdisFreeBuffer` is the guard's conservative candidate predicate. `ntoskrnl.exe!IoFreeMdl` is the expected corroboration from the NT free macro. `MmMapLockedPagesSpecifyCache` and `MmMapLockedPages` may be evidence of NT-form access and may also be ordinary WDM usage. A native free import is evidence of the binary-compatible interface. With both free APIs present, the imports alone give no way to identify the form at each use. A copy-only import without a native free also needs a refusal, since it cannot select the translator. The classifier uses the following rules.

| Imports on the routed path | Disposition |
|---|---|
| AllocateBuffer with no native free and with IoFreeMdl | NT-form candidate. Admit only through the complete translator. |
| AllocateBuffer with neither free, CopyBuffer alone without a native free, or a positive mixed allocation/free signature | Ambiguous. Refuse before entry. |
| The native allocation/free pair without a mixed signature, or no candidate evidence | Existing routing. This classification makes no claim about inline access in a buffer-consuming-only image, a separate module, a dynamically resolved routine or hand-written code. |
| Malformed imports, delay imports, or NDIS ordinal imports | Refuse before entry. Names are required to enforce the boundary. Existing support for unrelated ordinals remains subject to the binder's checks. |

Define a positive mixed signature for this cut as AllocateBuffer and both free imports. This may classify an image using independent WDM MDLs as ambiguous. A DLL that consumes the translated NDIS objects behind the stub's back is outside the admitted contract. Treat any discovered unhandled native consumer listed below as unsupported, even with a positive NT signature. Do not use image name, file hash, declared NDIS minor version, a mapping import alone, or the version-reporting preference as a switch.

For a candidate, set the immutable per-image mode to translated only when the routed 98 SE/Me path is selected, every required operation for the detected native provider profile has bound, and every audited buffer-facing import can be intercepted or safely passed. Otherwise trace `WKN51R: buffer ABI refused c000026c` and take the load-failure cleanup path. Ambiguous candidates take that refusal even when the translator is built. On each translated adapter initialize, confirm the three callback slots and install all applicable wrappers as one admission step before the vendor can run. A failure there fails that initialize and leaves no adapter entry or modified slot. There is no retry through the native-buffer path. The routed build enables this boundary by default for both the common and native-safe-query provider profiles. Its admission decision requires the provider set described in section 8, independent of guest qualification. Successful provider binding establishes availability. Callback ABI and ownership for each profile still require the section 7 guest readings. There is no new configuration value. First Edition, shared-table consumers and the Windows 2000 stubs continue under their existing rules.

An NT-form candidate is admitted only on the routed path, so it must never be started by the system's NDIS outside it. A converted package (record 0148, rule W25) therefore binds the placeholder `RDCN51P.SYS` until adoption, and adoption, release and recovery never write the vendor image back as the device's binding (record [0161](0161-asd-skipped-tcpip-start-98se.md), section 8).

## 3. Descriptors and buffer calls

A miniport allocation uses native `NdisAllocateBuffer` with the original pool, address and length. The stub also allocates a real x86 MDL with native `IoAllocateMdl` (no IRP) and calls `MmBuildMdlForNonPagedPool`. A nonpaged record associates the MDL with the opaque native twin, base address, capacity and owner. The twin accounts against the miniport's native pool from allocation through free. The payload stays in the miniport's resident storage. Validate arithmetic, representable MDL size including PFNs, the resident-storage contract and x86 addresses before creating the pair. The MDL has the native size, flags, page base, mapped VA, offset, length and one actual PFN per spanned page. Preserve exact unaligned VA and page crossings. An empty chain is valid. A zero-length descriptor follows the DDK/native qualified empty-span behavior, with no fabricated PFN and no payload access. Never set probe/lock flags for memory that was never probe-locked.

Use registered pointer identity to dispatch. Native descriptors are opaque except for the leading Next link used by the DDK's chain macros. Use the existing `Wk51NextBuffer` contract plus a symmetric setter for the native link and verify the prefix on both systems. NDIS exports perform native allocate, free, query and length adjust. Never inspect the pool, length or tag by offset. A native query that cannot supply a usable resident VA fails the transaction.

- Route the NT candidate's `NdisAllocateBuffer`, `NdisFreeBuffer` lookup and `IoFreeMdl` through the pair registry. Publish only after both allocations and their record succeed. Failure clears the output and releases completed steps in reverse order. Free an owned MDL with native free of the twin and native `IoFreeMdl` of the MDL. Free either only after the packet has relinquished it. A borrowed send or transfer MDL is released by the transaction. Forward `IoFreeMdl` for a genuine unrelated WDM MDL to the original kernel target. Pool destruction follows the DDK requirement to free its buffers first. A loan does not authorize freeing the pair or the pool.
- The miniport's inline `NdisAdjustBufferLength` writes MDL ByteCount. Its imported equivalent updates that field on a recognized MDL. The twin is updated from ByteCount at each receive publication via native `NdisAdjustBufferLength`. Changes may shorten and then restore within the original capacity. Do not rebuild PFNs or infer capacity from the last ByteCount. Reject an out-of-span length at a boundary. The miniport must invalidate packet counts when changing chained lengths, as on XP.
- Adapt imported and dynamically requested buffer queries (normal, Safe, offset, length and VA), first-buffer and packet-copy helpers to the same registry. Known MDLs use their current ByteCount and MDL offset where requested, including when no VA output is requested. Safe copy stops on mapping failure and returns bytes already copied. Helpers that accept an ordinary native packet on the legacy path still call native queries, including Me's native Safe query and the common profile's existing query fallback. Where an export consumes a chain, route it through the MDL-aware helper or reject it at static bind and withhold it from translated routine lookup. In particular account for `NdisUnchainBufferAtFront/Back` and normal first-buffer/copy calls, and withhold unsupported native buffer copy and slave DMA helpers. The initial admitted envelope is connectionless miniport traffic, with native packet allocations and registry-owned receive MDLs. Protocol/intermediate registrations or native submission of a translated packet as a protocol, external receive MDLs, DMA helpers outside the map-register boundary below, and hidden native consumers require a separate reviewed boundary.
- The XP Safe macro gets the existing kernel alias directly via MDL flags or asks `MmMapLockedPagesSpecifyCache` with KernelMode, MmCached, NULL base and no requested bug check. Intercept named `MmMapLockedPages`, `MmMapLockedPagesSpecifyCache` and the matching unmap for the translated image. On a tracked MDL that cached kernel request returns the original VA including the offset. No mapping reference is created and unmap of that alias does no work. Distinguish an alias-only unmap from a mapping made by the fallback provider, even if the returned VA is equal. For other requests and unrelated genuine MDLs, preserve the previously bound provider and its semantics. Never return the alias for a user, different cache type or requested base. Translation requires the original provider for a static import that needs this fallback, including the existing supplement if that supplied SpecifyCache. Keep native targets separate so forwarding cannot recurse or accidentally resolve the wrapper again.

### Map-register DMA for NT-form miniports

Realtek Rtenic 5.780 and 5.836 for RTL8111E register NDIS 5.0 and import
three DMA helpers even when they use map registers. The 98 SE CD's
NDIS.VXD `NdisMInitializeScatterGatherDma` (LE object 4, offset 0) returns
`0xC00000BB`. Both vendor images fall back to `NdisMAllocateMapRegisters`
on that status. The translated route resolves the initializer locally
and returns `NDIS_STATUS_NOT_SUPPORTED` on both hosts. The native-buffer
route keeps the system's answer. The companion still binds the
miniport's native map-register allocation and shared-memory APIs.

The Windows XP DDK `ndis.h` and NDIS help entries `103ndisx_3a42.htm`
and `103ndisx_3pbm.htm` pair start and complete by adapter, descriptor and
zero-based map-register index at IRQL at most DISPATCH_LEVEL. Start uses
only a live translated MDL with a nonempty span within its recorded
capacity. Borrowed MDLs use the original NBUF for the original span and
a temporary native descriptor for a shortened span so the native packet
is untouched. Owned MDLs use their twin with the current ByteCount and
exclude a receive loan while the twin is mapped. Keep the descriptor and
record through native completion. The map-register index is reserved
until completion returns, and an unmatched completion has no effect.
FreeMapRegisters drains outstanding mappings before forwarding. Borrowed
views drain before releasing native packet ownership. This relies on the
miniport stopping device DMA before reporting packet completion or
freeing the map registers. Software completion does not stop the device.

Host cases bind the imports through the real resolver and exercise both
native descriptor fixtures, the SG fallback status, shortened and
unaligned spans, argument forwarding, lifetime through miniport buffer
and pool release, duplicate or mismatched completion, and teardown.
The Windows 98 SE and Me guest readings still need to establish native
DMA and callback behavior with both unmodified Rtenic revisions.

## 4. Send and TransferData

Use a new view for every submission attempt. Walk the native chain through the DDK link, obtain VA and length with native NDIS, and create nonpaged borrowed MDLs over the same bytes. Prepare the whole chain before publishing a change. Keep native links, packet head/tail and counts intact in the native packet. Put the MDL view on a miniport packet shadow with XP-compatible private fields, OOB and supported per-packet information. Reuse the existing miniport shadow for a prepared send, preserving its cancel token. The miniport receives the same descriptor from entry through its completion, including an inline completion. Initialize miniport-reserved storage for the attempt and preserve it while pending. Never read native extension slots beyond the validated layout. Carry documented send metadata and completion results across that layout, keeping protocol-reserved storage and the native packet with native NDIS. Reject packet metadata facilities outside that ABI. Clear the shadow's cached counts on install and detach since NT and native physical counts may differ.

- Wrap the miniport block's `SendCompleteHandler`, the import of `NdisMSendComplete` and the routed routine-lookup answer with the same completion dispatcher. Identify a transaction by adapter handle, operation and miniport packet. Save the real native callbacks per adapter. Forward with the original native packet to the saved target after detaching the MDL chain and transferring ownership. Synchronous single sends use their return status. Serialized batches use each packet's OOB status. All nonpending paths release the view before NDIS regains ownership. A serialized `NDIS_STATUS_RESOURCES` is a retry, using a new view on the next dispatch. A deserialized submission that fails preparation completes once with resources (and returns pending for single-send). An existing cancellation still yields request aborted. Partition batches into prepared and failed entries without passing an untranslated chain or allocating an unbounded stack array.
- A pending send retains the transaction and borrowed MDLs across return. A completion arriving while dispatch is still active claims the result once. Serialized inline completion is converted to the synchronous status by the dispatch unwind, as on the existing shadow path. Deserialized inline completion uses the native completion path once. Protect the shadow's storage until the dispatch frame leaves, and never access the caller's native packet after forwarding. Duplicate/late completion of a recognizable retired shadow is consumed. Preserve the existing resource backpressure and cancel semantics, including reentrant completion during cancellation. A native packet kept for a pending transaction may be reclaimed by the protocol only once the vendor has stopped using its pages. A shadow by itself keeps no payload resident.
- `MiniportTransferData` gets a separate transaction with a writable MDL view over the protocol packet. Pass ReceiveContext, offset and requested byte count unchanged. Its writes go directly to the destination pages. On synchronous return detach before returning status and the actual byte count. On failure to prepare, return resources with zero bytes. For pending use the saved `TDCompleteHandler` target, wrapping both the macro slot and `NdisMTransferDataComplete` lookup/import. An inline completion while still in the handler is delivered as the synchronous result exactly once. A later completion forwards the original native packet, status and byte count. Validate the count against the request and destination span before reporting it. Leave the Ethernet lookahead/complete calls that carry raw addresses on their existing path.

### Media-sense gate for translated sends

Windows 98 SE TCP/IP has no media sense. After re-enable it binds while
the PHY can still be down and sends within 1 to 10 ms of the bind's
packet-filter request. Realtek Rtenic 5.780 returns not-mine from its
interrupt handler without reading IntrStatus while its media state is
disconnected. A send in that state leaves the transmit event unserviced
and the asserted interrupt storms. Rtenic 5.836 masks hardware interrupts
before returning from the corresponding disconnected branch.

Commit `90853280d` arms the gate at Initialize for each translated
adapter. Before each single send or send batch while armed, WKN51R asks
`OID_GEN_MEDIA_CONNECT_STATUS` directly through the miniport's own query
handler. While a successful answer reports disconnected, WKN51R refuses
the send with `NDIS_STATUS_FAILURE`. A serialized single send returns the
failure and a serialized batch marks each packet failed. The deserialized
path completes each refused packet through the native send-completion
handler. The first successful answer other than disconnected disarms
the gate. A failed query also disarms it and lets traffic proceed
(fail open).

The gate covers only startup through the first connected answer,
subject to the fail-open behavior. Covering a later disconnect would
require a wrapper of `NdisMIndicateStatus` that re-arms the gate on
`NDIS_STATUS_MEDIA_DISCONNECT`. The query runs at the send path's IRQL.
The two Realtek handlers just read a field without side effects. A
miniport that pends this OID would later complete a request NDIS.VXD
never issued. This behavior has only been checked against these Realtek
NT-form miniports.

## 5. Receive packets

Associate a nonpaged receive record with every native packet allocated through the translated miniport's packet allocation APIs, including any Dpr variants it uses. Free the packet through the paired native API and drop the record after its last loan. Allocate the record with the packet so the receive path can track a loan or a dropped packet even when memory is exhausted at indication time.

Wrap the block's `PacketIndicateHandler` and intercept the named `NdisMIndicateReceivePacket` path. For each packet, find the record, validate the entire chain of owned MDLs and its lengths, and claim their twins exclusively for that packet. An MDL can be chained in only one outstanding receive. Save the MDL head/tail and leave its links intact. Set each twin's length from ByteCount and chain the twins in the same order. Switch the packet head/tail to the native chain and invalidate cached counts before calling the saved native packet-indication target. Protocols see the original packet and native descriptors over the same payload, with its OOB metadata. Process bounded groups, or a single packet per native indication, in order with per-packet status. No allocation or payload copy takes place at indication time. A validation failure drops that packet before native indication. A serialized drop leaves the packet immediately reusable with its original chain and appropriate success/reclaim status. For an originally returnable deserialized packet, arrange one vendor return through its preallocated record at the return callback's level. An original resources packet is already reclaimed inline by its producer. Indication of an untracked packet or a duplicate indication while it is on loan violates the admitted packet-ownership contract. Do not publish it or issue a second return.

- An indicated `NDIS_STATUS_RESOURCES` packet cannot be retained by the protocol. Restore the MDL chain and its resource status before returning from the indication. Native NDIS must never issue a later return for that loan.
- For an ordinary serialized indication, observe the native status. Restore inline if NDIS kept no reference. If native leaves it pending, retain the native chain until return. For ordinary deserialized indications, keep the loan until native calls ReturnPacket, even if that happens during indication. If a miniport supplies no ReturnPacket handler, its admitted packet indications must use resources.
- The existing `returns` wrapper claims a loan once, detaches/tidies the native links, restores the MDL head/tail and invalidates counts before calling the vendor's ReturnPacket. If a native return arrives inside the native indication call, record it and finish processing it once that call is off the stack. Keep storage referenced by the indication call until it exits. Deliver a deferred or synthetic vendor return at DISPATCH_LEVEL, with the same serialization constraints as native ReturnPacket and without reentering the indicating miniport under its locks. Use the preallocated receive record to queue that work. Use the qualified indication/return scheduling rules to exclude overlap with the indicating vendor code. A DPC queued from a lower execution level alone gives no such guarantee. Synchronize return, packet free and teardown so a packet may be reused immediately after ownership has been handed back.

## 6. Callback ABI, levels and rundown

The DDK's x86 macros call the miniport block slots at offsets E8h (packet indication), ECh (send completion) and 184h (transfer completion), represented by `WKN_MINIPORT_BLOCK`. These slots are required because an inline macro has no import to intercept. Qualify their callback signatures, exact calling convention, residency and stability on both native profiles, including on reset. Save each target once before publishing the wrappers. Recheck after vendor initialize and before enabling traffic. If the system does not populate them before vendor initialization or rewrites them while vendor calls are possible, keep that profile refused until the initialization/hook ordering is established. Restore the latest verified native targets on failure or halt after callbacks have drained.

On the Windows 98 SE provider, `NdisMSetAttributesEx` (LE object 4 +
`DEA0h`) can replace the send completion slot during Initialize. The
deserialized path stores the object 1 + `5870h` callback at object 4 +
`DFF5h`. The legacy `NdisMSetAttributes` (object 4 + `DE70h`) calls the
same implementation. Check wrapper ownership before either call. If the
call replaces send completion with a non-null native target, save it and
reinstall the wrapper before returning to the vendor. A repeat with the
wrapper still installed retains the saved target. A replacement outside
these calls, a null or wrapper target in place of the native callback, or
a change to another wrapped slot at either call fails admission. Keep
the final check after vendor Initialize. The routed host fixture emulates
the provider write and verifies forwarding, Halt and failed Initialize.

The provider read is from the CD copy of `NDIS.VXD`, SHA-256
`71c52bc6aedd76aed7b6e3d87b413689c3c711a1d896da9fa36435ba1363ff94`.
Neither attributes entry writes packet indication, transfer completion or
reset completion. The native miniport registration takes the wrapper and
characteristics table, before a miniport block exists. Adapter shutdown
registration and deregistration (object 4 + `7BB0h` and `7BD0h`) update
the separate per-adapter shutdown record. The device, DMA channel, I/O
port and interrupt registration paths do not store to these slots. The
native startup routine seeds
all four slots at object 4 + `BDD0h` through `BE45h`. It also writes
packet indication separately in its medium setup at `C2B3h`, `C5D8h`,
`C719h`, `C923h` and `CCB7h`. These writes are outside the registration
and attributes calls.

Change only the routed adapter's live callback pointers. The native registration, handles, protocols, system binaries, and shared supplement export tables stay as in 0044.

File checks, binding, initialization, adapter setup, waits, halt and unload run at PASSIVE_LEVEL. Send, transfer, buffer calls and completion can run at DISPATCH_LEVEL. Indication and return follow the NDIS DPC/serialization contracts. Keep these paths and their data nonpageable, use nonpaged pool only, and never wait, open a file or call vendor or native NDIS while holding the bookkeeping spin lock. ISR and interrupt-synchronization callbacks at DIRQL cannot use these translation paths. Capture, under lock, an operation reference and each state transition. Release the lock before calling a provider, mapping or freeing. Completion and return references protect the active callback. An outstanding loan is accounted separately from active calls and cannot make halt wait for work that only vendor halt or native rundown can perform.

Stop admission on removal. Continue to service already owed completions and returns through the wrappers. Do not release borrowed MDLs while the vendor can still access their pages. Keep callback targets, the image and companion resident until callbacks, queued returns and transactions have drained. The native side owns completion and cancellation at retirement as in 0044. When ownership has been terminally revoked by native NDIS, suppress late vendor completions without touching the native packet. Retain any needed shadow and its identification until the vendor has quiesced. Native receive loans must be returned or explicitly released by the native teardown contract before their twins or vendor storage can be freed. Verify the order at halt on both profiles, including link loss and surprise removal with outstanding loans. An incompatible drain order requires the profile to be refused. The native ordering still requires readings on both systems. Never synthesize native success/completion merely to make a drain finish.

## 7. Verification and remaining readings

Host tests use independent native buffer mocks with distinct layouts and canaries, both query profiles, and real x86 layout assertions for MDL, packet and callback fields. Prove the following under `make check`.

- One guard/translation decision. Feed native, NT, ambiguous, mixed, malformed, ordinal and missing-provider imports with both qualification settings and with both version-report settings. Prove refusal happens before vendor entry on failure and per-adapter slot failure happens before vendor initialization. Check that true native providers and dynamic lookups are selected without recursive forwarding. Preserve unchanged results for the shared and Windows 2000 builds.
- Descriptor correctness and rollback. Check unaligned, empty, multi-page and noncontiguous spans and real PFNs, length shrink/restore, bounds and integer overflow, use of native operations and twin pool accounting. Fault every allocation step, verify no publication on partial failure, test tracked versus genuine MDLs for free, mapping and unmap, and test mapping failure/NULL outputs and partial copy.
- Send and transfer. Exercise single and mixed batches, serialized sync/OOB success, failure and resources/retry, pending, inline, duplicate and late completions, prepared cancel shadows, deserialized resource completion and reentrant protocol callbacks. Verify originals and metadata at the saved targets, unchanged native links, byte-exact writes and TD count/status, and balanced references even when the callback frees or reuses the native packet.
- Receive and rundown. Exercise multi-buffer lengths and reuse, serialized immediate and pending receives, deserialized ordinary and resources receives, inline and delayed return, drop without allocation, duplicate indication, DPC deferral, failed initialization, halt, removal and unload. Put the fake return callback inside the native indication and make callbacks free or reuse packets. Assert one owner at every transition, exact restored MDL links and that no provider or vendor callback runs under the bookkeeping lock. Change representative gate, length and ownership rules in negative controls and show the corresponding cases fail.

Build WKN51R with MSVC 6.0, validate its imports against both system catalogs, and rebuild/check the existing stub and supplement controls. Run the same QEMU qualification on 98 SE and Me independently. Read the slots before/after initialize and reset, native and MDL view changes including the shared Next prefix, every completion/return order and teardown with outstanding work. Exercise NT-form and BINARY_COMPATIBLE fixtures, synchronous and delayed send/TD, retained and resources receive, and nonpaged allocation failure injection at the DPC level. Use the investigated USB image for cold boot, DHCP with nonzero byte-correct frames, bidirectional pings, a checked TFTP transfer, disable/re-enable and same-port unplug/replug with traffic after restart. Use Windows 2000 as a control. Record image hashes, emulator, results and limits in testing records.

### Windows 98 SE re-enable and shutdown diagnosis

The earlier attribution of the 5.780 re-enable fault to the timer
admission guard was wrong. The guard is correct in its own host rundown
case. The guest fault came from the first send before link-up.
`wkn51xlat-98se-rtenic5780-r6m` reproduced the fault on the same WKN51R
image as `wkn51xlat-98se-rtenic5780-r6`. In the repeat, the first send
came 0.05 s after the PHY restart with the link still down. The trace
ended in an interrupt storm before recording link-up. In the earlier
run, the link was already up at the first send and re-enable and pings
succeeded.

That earlier run had a single shutdown hang. The processor was in VMM's
idle loop with every thread blocked, the adapter was still LIVE, and
Halt was never entered. It had the same shutdown signature as the later 5.836 r8 stop. Later 5.780
re-enable runs did not reproduce the shutdown hang.
`wkn51xlat-98se-rtenic5780-r7` completed the re-enable leg and powered
off. The rig now saves guest physical memory when power-off stalls
so a recurrence can be investigated.

The `mdlMediaSenseCase` host fixture checks refusal for single sends
and batches in both serialized and deserialized modes, then verifies
that the first connected answer allows sends and ends the queries.
The r6, r6m and r7 guest readings above preceded the gate.

### Post-gate QEMU readings

The guests ran on QEMU 11.1.2 with TCG and an emulated RTL8168E
(PCI 10ec:8168, revision 06). The packages were Realtek 5.780.1228.2010
and 5.836.0125.2018. Every job in the tables got DHCP address 10.0.2.15
from 10.0.2.2 and received 8/8, 20/20 and 4/4 ping replies at 32, 1400
and 8000 bytes. Each 4 MiB TCP download matched the staged payload in
the guest, and each 4 MiB upload matched it on the host. The hashes
identify that payload. Config Manager returned CR 0 for disable,
enable and parent re-enumeration, with 4/4 pings after enable.

The pre-fold WKN51R.SYS SHA-256 was
`c40c2b7d20590b426f98bfd1cfc63b63c959363cf86ab4d6c779d9fff4c35a1f`.
The 5.780 r8s job used `an-delay-ms=3000`.

| Job ID | TCP payload SHA-256 | Power-off |
| --- | --- | --- |
| `wkn51xlat-98se-rtenic5780-r8` | `096efbd3463cc423b5468338dbfe75733b1554c91d668dfc0ffe2f076e430f11` | Orderly, QEMU exit 0 |
| `wkn51xlat-98se-rtenic5780-r8s` | `94357185e0f7e9a9e3b8914a438031744543076587b2dcab5de0b7493cce2017` | Orderly, QEMU exit 0 |
| `wkn51xlat-98se-rtenic5836-r8` | `9e2d351efabdac5f35430180156c8bc87894cbd8b050263263a7adae824f86c1` | Hung after request |

The 5.836 r8 memory capture found Windows still in the rig's
`command.com /k` proof box. The prompt stayed open into shutdown
and System_Exit and miniport Halt had yet to begin. A native NE2000
control on stock QEMU, with the DOS box left open and no RDC files on
the guest, was still running at the 60 s checkpoint in one of five
cycles; the symptom was intermittent. The exact 16-bit WINOLDAP wait remains
unread. The rig now closes its proof windows before requesting
shutdown. Every completed folded reading below powered off orderly.

The v1.3 fold at `39a4986d5` produced WKN51R.SYS with SHA-256
`ca7c3b6eb650eabec0385634b9e16e9081f0ec51080a6aefda976807d460e6d8`.
Each completed job had a matching mounted-medium receipt. The release
gate passed in QEMU for both packages on Windows 98 SE (r16b) and
Windows Me (r11b) on the RTL8168E emulated profile (RTL8111E family), no
real silicon read; the 5.714 pass is on the 8168c profile only. The kit7 build's Realtek 5.780 and 5.836 rereads passed in QEMU:
Windows 98 SE `wkn51xlat-98se-rtenic5780-k10-alloc` and `wkn51xlat-98se-rtenic5836-k10-alloc` exited 0, and Windows Me
`wkn51xlat-me-rtenic5780-k10-alloc-b` and `wkn51xlat-me-rtenic5836-k10-alloc-b` exited 0, each with a 4 MiB TCP upload whose payload
hash equals the source (equal: true). The earlier Me `-k10-alloc` runs exited 4. All four runs used
WKN51R.SYS with SHA-256 `176fa64a64d9f6ebbea501648f9b307b51177e6cc5d84c43271bb4686aaaafff`, built from `wt/iwl51alloc` `b12ab547` plus a working tree diff.
The kit15 build from v1.3 `0225136ef` produced the same WKN51R.SYS hash, so the v1.3 image equals the image read.
The RTL8157 USB runs
(`n6g2-98se-rtl1`, `n6g2-me-rtl1`) are not RTL8111E evidence.

| Job ID | TCP payload SHA-256 | Power-off |
| --- | --- | --- |
| `wkn51xlat-98se-rtenic5780-r13` | `3441dacd1e82e7a56848746d898822398a0755da49dd73e0408156a9c007701d` | Orderly, QEMU exit 0 |
| `wkn51xlat-98se-rtenic5780-r14` | `d295b99464886ac34f0c44f57834ab1341f1d9faa4d934267cb9cae3d53a4e68` | Orderly, QEMU exit 0 |
| `wkn51xlat-98se-rtenic5780-r15` | `3bec79dd2ea30f7b9ed54589618be7b262baf344149427390836b077274b424b` | Orderly, QEMU exit 0 |
| `wkn51xlat-98se-rtenic5780-r16b` | `c5d85ec9387fe38d8c98b0ad75e5998726ebde49d04bb7145554f0a86af9a2e1` | Orderly, QEMU exit 0 |
| `wkn51xlat-98se-rtenic5836-r13` | `44aa6f5f5fa4917ed74ece7b6fcc6b8bb24ede61a75a1942531e7dc643d1977a` | Orderly, QEMU exit 0 |
| `wkn51xlat-98se-rtenic5836-r15` | `6f671c1bba8ae14a1ab474c6c766b757f77a11c1f1854075717ed64a5542e97b` | Orderly, QEMU exit 0 |
| `wkn51xlat-98se-rtenic5836-r16b` | `1d8c2bd8ecaf4777bb36970c7929f36557ca35c7e5bebe02c60686ec84c4236b` | Orderly, QEMU exit 0 |
| `wkn51xlat-me-rtenic5780-r10` | `17105be477a49a542299228f86bfaf6725a6a9f0d6d3120f185790f3039078a6` | Orderly, QEMU exit 0 |
| `wkn51xlat-me-rtenic5780-r11b` | `d1181004e14771baa0ab703a74980e2136de944f45c23541d685b8326cd56b97` | Orderly, QEMU exit 0 |
| `wkn51xlat-me-rtenic5836-r10` | `1d273eb8d744bf457d8186ba603494ab965cfed5dca0881cf6aa2d1e01d1f84e` | Orderly, QEMU exit 0 |
| `wkn51xlat-me-rtenic5836-r11b` | `1dde0fe66c2c54eeda9b53729cbabcf117c5507f9da4310e54df887cb232a6cf` | Orderly, QEMU exit 0 |

The seven completed 98 SE jobs and Me 5.780 r10 had nonzero rig exits
from screenshot checks. The saved 98 SE r16b frames show both vendor
Version tabs despite matcher failures. Me 5.836 r10 and both Me r11b
jobs exited zero. The cancelled 98 SE 5.836 r14 and the interrupted
98 SE r16 and Me r11 jobs do not supply completed readings.

Proof screenshots are archived for both packages on both systems.
On 98 SE, Driver File Details lists the route `WK51RTL.SYS`;
`Rtenic.sys` is absent from the visible list, and the Driver tab shows
the install date. Separate Version frames and a
guest byte comparison with the mounted vendor files document the
installed payloads. In each 98 SE r16b job an earlier raw Device Manager frame also showed
a red X on Realtek; the later proof frame shows no mark. The Me r11b Device Manager frames show a red X
on Realtek despite Config Manager reporting Problem=0 and successful
traffic. The reason for the displayed mark is unread. Me has install,
filtered IP/ping and pre-shutdown frames. It has no vendor Version or
transfer frames, and the installed vendor file was not byte-verified
in the guest.

These readings cover the emulated PCI device with default link timing
on the folded image. Slow autonegotiation was read on the pre-fold
98 SE 5.780 job. Physical hardware, the translated `rtux86xp.sys`
USB path and its same-port replug, and the broader callback and
ownership qualification above remain open.

## 8. Implementation choices

WKN51R alone compiles the translator and defaults WK51_ENABLE_MDL to
one. DriverEntry classifies the original PE before binding it. For an
NT-form candidate it prepares the native operation table from the stub's
NDIS and NTKERN imports, detects the optional native Safe query, and reads
the companion's previously bound SpecifyCache cell. A missing required
provider takes the refusal path before the vendor entry. SpecifyCache is
required if the PE imports it. The companion generator leaves the
original kernel import cells in place, so SpecifyCache can resolve
through an installed WDM supplement. Its conditional NDIS exclusions
apply only to the positive NT allocation/free signature. There is no
new configuration value.

The send shadow copies the native private fields and OOB block. The
miniport shadow begins each attempt with zeroed reserved storage and
invalidated counts. The stub supplies its own cancel token. Completion
brings the send-time fields back through OOB before native ownership
resumes. Native extension slots are outside the copied extent.
TransferData uses an independent writable shadow and completion lookup.
An inline TD completion becomes the synchronous return. A byte count
beyond the smaller of the request and destination span fails with zero
bytes reported. Retired shadows can be reused once their callbacks have
left. Before reuse, duplicate completions are consumed. A packet pointer
carries no generation, so the miniport must complete each submission once.

One preallocated record accompanies each translated NDIS packet. Receive
indication claims and validates every MDL in the chain before publishing
one native packet at a time. Each twin's native length is reset from the
current ByteCount. The original MDL Next links stay intact. Recorded
native returns take priority over the serialized status on indication
unwind. Resources packets are restored inline. Inline native returns
and dropped deserialized loans queue through the packet's record and
the adapter's DPC. At DISPATCH_LEVEL on the native uniprocessor hosts the
DPC runs after the indicating callback has left. For lower-IRQL calls
entered through this shim's miniport callbacks, the active call count
holds deferred returns until the outer callback leaves. Lower-IRQL
indications from independently entered vendor callbacks still need a
guest reading of their return ordering. The XP DDK topics
`103ndisx_5uuq.htm` and `101mini_81ki.htm` specify the indication and
return levels and the resources ownership rule.

Packet and buffer pool records retain their native pools through the
last child descriptor, including a deferred free. A deferred packet
free uses the interlocked native free because the original caller's
Dpr synchronization may have ended. Native and vendor callbacks run
outside both bookkeeping locks. The wrapper makes no allocation to
publish, drop, or queue the return of a tracked receive packet.

The adapter installs the packet-indication, send-completion and
TD-completion slots together before initialize. It checks those slots
after initialize and around reset. If the vendor succeeds but the slot
recheck fails, drain deferred returns before calling vendor Halt. If
vendor Initialize fails, restore deferred receives without calling into
its potentially released context. An available native reset-completion
slot is wrapped for pending reset. New packet traffic stays closed
during a pending reset while owed returns and completions can still
finish. Surprise removal withdraws native send and TD completion
ownership at the existing retirement point, keeping their MDL views
until vendor completion or quiescence. Halt leaves those callbacks and
native receive returns in place while the vendor runs. The XP DDK
`101mini_6stu.htm` requires the vendor to receive all its returned packets
before Halt ends. If a native loan outlives Halt, the stub holds its
record and twins until the late return or the native unload fence.
The late return restores the descriptor without calling the halted
vendor. The stub restores the saved targets for slots it still owns.
System unload runs before the final packet, pool, image and companion
cleanup. Confirm the native teardown and payload lifetime, including
surprise removal, on both profiles before relying on the route.

Tracked cached kernel mappings use the resident alias. Forwarded maps
have a record keyed by MDL and returned address, including when the
provider returns the alias value. An alias-only unmap has no provider
record. The unmap ABI carries no mapping handle. A provider record at an
overlapping address is consumed first. Qualification must cover whether
callers rely on a different ordering. Neither profile has a guest
qualification reading for this boundary yet.


### Native 98 SE and Me start and callback slots

The retail 98 SE provider identified in section 1 initializes the block's
packet indication, send completion, TD completion and reset completion
slots (+E8h, +ECh, +184h and +F4h) at object 4 offsets BDD0h, BE2Bh,
BE38h and BE45h. The targets are object 1:1280h, 1:57B0h, 1:44D0h
and 4:DB70h. The native attributes path sets deserialized send completion
at 4:DFF5h to 1:5870h. Ethernet packet start writes 1:78B0h at
4:C5D8h or 4:CCB7h, after the Initialize call at 4:C0DFh.
The other media branches write 1:93F0h, 1:8330h or 1:8D80h. The
98 SE audit found no corresponding late TD or reset completion write.

Retail Me 4.90.3000 NDIS.VXD has SHA-256
`9e0f9ada90bdc93985858d14a451ab706584ffc4e6f49ba69f48c00c7a332db2`.
The same four slots take 1:11F0h, 1:1EA0h, 1:57C0h and 4:D180h
at 4:BBDBh, 4:BC1Ch, 4:BC29h and 4:BC36h, respectively. The
deserialized send write at 4:D5EDh sets 1:1F40h. Ethernet packet
start at 4:C512h sets 1:6B80h after Initialize at 4:BEC8h.
Other medium branches set 1:7B50h and 1:75C0h at 4:BFE8h and
4:C3B7h. The Me audit found no later TD or reset target change.

Recognize either provider on each Initialize by the relative addresses of
its TD, packet indication and send completion slots in the same LE
object. Retain the profile and object base for exact matching. Match the
original and Ethernet indication targets and the two send targets for
each profile, plus the two observed additional Me indication targets. Before
calling the vendor from the interrupt DPC, miniport timer, or other
wrapped dispatch paths, reconcile under the adapter lock. Save each
recognized native target before reinstalling the wrapper. An unchanged
saved TD or reset target may be reinstalled. An unknown replacement
closes translated packet dispatch. Retain the attributes call's existing
send-completion handling and the reset checks. A timer can deliver an
owed completion during pending reset with the slots intact while the
adapter is initializing or live. Removing and halting close timer
admission before waiting for outstanding callbacks. Otherwise a timer
can enter the vendor after the halt wait and overlap context teardown.
The packet dispatchers keep their existing admission rules. Close restores the
latest native target only where its wrapper still owns the slot.

The vendor's inline indication bypasses named import resolution. Realtek
5.780 uses +E8h at RVAs DF77h and 157DEh, both reached from the
registered interrupt handler at 10D9Ah. The corresponding 5.836 sites
are at 15548h and 1DC93h, reached from its handler at 18A6Ah. As
described in section 5, the shim lends native buffer twins
over the same bytes and gives the vendor back its MDLs. The host case
writes the native Ethernet target after Initialize, then calls the
vendor through the interrupt and timer paths. It checks the twin payload
and length, one vendor return, another provider write, teardown slot
ownership and rejection of unknown completion targets. The Me cases also exercise
profile recognition, deserialized send replacement and a pending reset
completed from the wrapped timer. The Halt fixture fires a timer after
the idle wait while the slots are intact and checks that vendor dispatch
stays closed. Read both revisions in each emulator
with the original vendor files and record the results.

### Shared memory below 1 MB during Initialize

On Windows Me, the Intel 4965AGN driver blue-screened during startup, after its MiniportInitialize. The QEMU interrupt log and the RAM dump at the blue screen give the chain. The native `NDIS.VXD` serves `NdisMAllocateSharedMemory` from the VMM's contiguous locked low memory (record 0119: `HeapAllocateEx` with `HEAPCONTIG` and `HEAPLOCKEDLOW`, Windows 98 DDK `vmm.h`). The Me dump does not show which VMM call NDIS made. It shows the outcome: each 8 KB block was page-aligned and physically contiguous, mapped in the system arena with no header in its pages, and the blocks took ascending physical frames from the lowest free one. The vendor's 8 KB receive buffers took physical frames 0Ch to 8Bh and 92h to 9Fh, almost every free conventional page. While the system initializes, the VMM serves `_Allocate_Temp_V86_Data_Area` (VMM service A9h) from those pages. When IOS then started the IDE channels, `ESDI_506.PDR` asked for a one-page temporary area and got none. Its failure path pops five dwords where four were pushed, frees the area it does not hold and returns through a stack slot that is off by four. Control lands in low memory and the VMM's fault handler halts the system. The unbalanced path is a defect in Microsoft's port driver. The routed stub avoids reaching it. The 98 SE reset at the same stage of startup is not yet tied to this cause by a reading.

A first guest reading of the hold alone (Windows Me, open network) showed that holding NDIS's blocks is not enough. WKN51R held 43 blocks and gave 28. The same blue screen followed, and the RAM dump showed the same 142 low frames mapped, 43 plus 28 blocks of 8 KB. NDIS's heap keeps its pages when a block is freed, so no page went back to the VMM. Its pool also ran out after a single block above 1 MB, so the held blocks went to the miniport. WKN51R therefore serves the miniport's `NdisMAllocateSharedMemory` itself. Each block comes from NTKERN's `MmAllocateContiguousMemory` (below 4 GB), with the address from `MmGetPhysicalAddress`. These names are looked up in the running system's `ntoskrnl.exe`. WKW120's `MmAllocateContiguousMemorySpecifyCache`, which Me's WKW120 refuses, is not used. `MmFreeContiguousMemory` gives the pages back to the VMM. A second hold covers these blocks. The stub lists the blocks it gives, and its `NdisMFreeSharedMemory` returns a listed block to NTKERN and passes any other address to the native free. Where the NTKERN names are missing, or NTKERN refuses a block, the native NDIS allocation serves through the first hold. WKN51R then also writes `WKN51R: contiguous blocks below 1 MB held back N`, `... given N` and `first contiguous block at or above 1 MB A`.

A later Windows Me reading (guest job i51j-me-open-r9b, with the QEMU model's mailbox registers) showed that one NTKERN block per request does not scale. On 98 SE and Me, `MmAllocateContiguousMemory` is the VMM's `_HeapAllocateEx` with a 64 KB alignment (VMM service 1A7h, flags C1000h; bits 16 to 19 of the flags give the alignment). Each block starts on its own 64 KB boundary, however small it is. The Intel 4965 driver asks for one block per receive buffer and one per command buffer of each transmit queue, about 3,600 small blocks. In the RAM dump they sat 64 KB apart, from 0FA00000h downward through most of the 256 MB guest. Then NTKERN refused, NDIS's heap served (its first block at 00FDD000h), and eight blocks below 1 MB went to the miniport (`contiguous blocks below 1 MB given 00000008`). The miniport then sent its card-state halt command, reset the device and freed every block, so its Initialize failed. About five seconds later the first Win32 thread after KERNEL32's initialization faulted on its stack (blue screen `0E : 016F : BFF62170`). The reading does not show how the failed Initialize leads to that fault.

So WKN51R carves each request of at most 32 KB from a 64 KB chunk that it takes from NTKERN. A chunk fills exactly one aligned slot, and its pages are physically contiguous. Each slice starts on a page boundary within the chunk and spans whole pages. Its physical address is the chunk's address plus the slice's offset. A new chunk is taken only when no listed chunk has a free run of enough pages. The chunk goes back to NTKERN through `MmFreeContiguousMemory` when its last slice is freed. Requests above 32 KB keep a block of their own, as before. The second hold applies to the chunks, so the two trace lines count chunks. The scatter-gather bounce slots of the map-register path (one page each) come from the same chunks. `build/wkn51route_test` covers slicing, the switch to a new chunk, reuse of freed pages, the large request, the chunk's return on its last free, held low chunks during a successful and a failed Initialize, and the 32 bounce slots in two chunks.

`src/ndis/wknlowhold.h` holds the rules, shared by two routes. In WKN51R, `allocateShared` in `src/ndis/wkn51.c` stands in for the miniport's `NdisMAllocateSharedMemory`, and the hold spans the miniport's Initialize. In WKN6R, the 98 family's hardware layer (`src/ndis/wkn6hw9x.c`) goes through the hold for the miniport's blocks and for its scatter-gather bounce pages (64 to 512 pages, taken during the first registration inside MiniportInitializeEx). Where NDIS refuses a block, WKN6R uses the same slicer as WKN51R (`src/ndis/wknchunk.h`). Requests up to 32 KB get page-aligned slices from per-adapter 64 KB chunks. Larger requests keep a block of their own. Fresh chunks and large blocks go through a second hold, and held allocations go back through `MmFreeContiguousMemory`. For sliced requests, the own-hold trace counts chunks. `build/wkn51route_test` and `build/wkn6pci9x_test` cover slicing and the return of an unlisted chunk when another caller makes room during allocation. `build/wkn6pci9x_test` also covers returning outstanding slices at halt and on a physical range rejection. Both holds open in `prepareHardware` and close through the route's `InitializeReturned` hook, called as soon as MiniportInitializeEx returns. They close again, without effect, when the hardware state is released. These are the rules:

- While the adapter's Initialize runs, a block whose physical start is below 1 MB is held back and the request is made again. NDIS's allocator then moves past the held pages.
- Every held block goes back through the native `NdisMFreeSharedMemory` as soon as Initialize returns, on every path, before any halt on failure. No further block is held for that adapter.
- The miniport only receives blocks the native allocator gave, with the length and cache type it asked for. Contiguity and alignment are NDIS's own, and the miniport's frees stay native.
- At most 256 blocks are held for one Initialize, whatever the request size. For page-multiple requests, as the 4965's are, each held block covers at least one of the 256 pages below 1 MB. The held blocks are then disjoint, so together they hold at most 1 MB plus one request. A heap that packed several smaller blocks into one page would still stop at the 256-block bound.
- Each held low block is taken alongside its replacement, so a limited native pool can run out sooner during Initialize than it did before. In that case the miniport gets a held block (below). The route B e1000 readings on 98 SE and Me should be repeated on a WKN6R with this hold.
- The low block goes to the miniport, instead of failing it, past that bound or when the stub has no memory for the list. If NDIS runs out while blocks are held, the miniport gets a held block of the same length and cache type. If the native free cannot be found, nothing is held.
- `NdisMAllocateSharedMemoryAsync` stays native. It is the miniport's running-time path, and its completion could not be retried without delaying it.

After Initialize WKN51R writes three lines to the debug port, with hexadecimal values. WKN6R writes the same three lines through DbgPrint, prefixed `wkndis6:`, with the counts in decimal:

- `WKN51R: shared blocks below 1 MB held back N`
- `WKN51R: shared blocks below 1 MB given N`
- `WKN51R: first shared block at or above 1 MB A`, written once a block above 1 MB was seen

`build/wkn6pci9x_test` covers WKN6R: 70 low blocks held during MiniportInitializeEx, the bounce pages and the miniport's block taken from above 1 MB, the held blocks freed on return, and the halt's frees unchanged. It also covers a failing MiniportInitializeEx, whose 40 held blocks go back as it returns with the line written once, and 3 low NTKERN contiguous blocks held and freed while NDIS refuses. WKN6R adds a fourth line, `wkndis6: contiguous blocks below 1 MB held back N`. `build/wkn51route_test` covers each of these paths: success, a failed Initialize, the bound, no list, no native free, exhaustion while blocks are held, a native failure, and a request outside Initialize.
