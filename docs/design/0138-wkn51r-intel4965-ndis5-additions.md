# 0138 - WKN51R additions for the Intel 4965AGN NDIS 5 miniport

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (`AGENTS.md`,
"How work is done"): the independent design review agreed this record. Replaced by record 0172: rdc-winwdm keeps only WDM and KMDF from v1.4.

**Roadmap:** task 6.10 and its readings, extending records
[0044](0044-ndis-51-beside-ndis-50.md) and [0129](0129-wkn51r-mdl-buffers.md).

## 1. What changes

The Dell A12 Windows 2000 `NETw4k32.sys` 11.1.1.22 (SHA-256
`7130926a03d6da5f16bab4643abddfd51eea13e808b83521ed4f1fa126de7331`)
registers NDIS 5.0 with a 60h-byte characteristics block and uses the NT
buffer allocation/free signature of record 0129. Two NDIS names are missing
on 98 SE. Both systems need the cache-map provider described below, and the
miniport requires a working scatter/gather DMA initializer. Its request
uses 32-bit addresses, with 1000h as the maximum mapping size. It fails
initialization when the initializer refuses the request.

### 1.1 Send per-packet information and string allocation

The routed stub resolves the two NDIS names itself. The default companion
omits them so its PE loader can bind on 98 SE. A Me companion made with
`--me` retains the native imports. The stub samples those bound cells before calling the
miniport entry, and uses the native providers when present and applicable.
Older Me companions with those cells keep their binding. Neither name is
a static WKN51R import.

The XP DDK `network.chm` topic for `NdisIMCopySendPerPacketInfo` gives a
destination and a source, and allows calls at any IRQL. The XP DDK
`inc/ddk/wxp/ndis.h` locates the extension immediately after the OOB
data. In the retail Me `NDIS.VXD` (SHA-256
`9e0f9ada90bdc93985858d14a451ab706584ffc4e6f49ba69f48c00c7a332db2`),
object 1:2960h copies only slots 0, 1, 2, 3 and 6 at OOB + 20h.
These are checksum, IPsec, large send, classification and 802.1Q.
It leaves the NDIS-private, scatter/gather, original-packet and cancel
slots alone. The same copy is valid for a stock native allocated packet
and a route-owned XP shadow. The 98 SE image identified in 0129, object
1:2BC0h, and Me object 1:3C00h set the allocated-by-NDIS flag and put the
OOB offset 48h bytes before the end of the descriptor, including overflow
allocations. This leaves a 28h-byte extension after the 20h-byte OOB on
both systems. Use the documented allocated-packet flag and check the OOB
offset for the common allocated layout. Route shadows inherit the flag
and have a compile-time checked OOB and extension layout. Refuse a copy
whose source or destination lacks a supported layout. Copy neither the
buffer chain nor other OOB fields. Initialize the translated send shadow's
send information from its native original before delivery, keeping the
shadow's own cancel token. Each descriptor keeps ownership of its own
slots. Callers keep their packets resident throughout the copy, which
allocates no memory and waits for nothing.

`NdisInitializeString` returns a counted Unicode string with a terminator.
The XP DDK topic requires PASSIVE_LEVEL. The fallback matches the Me
routine's byte-wise unsigned widening (object 4:AEE0h). Measure the
bounded source before allocating. With a null source, a count
that cannot fit in the USHORT byte fields including the terminator, or an
allocation failure, leave the result empty. Allocate via native
`NdisAllocateMemoryWithTag`: the XP DDK and Me DDK `ndis.h` define
`NdisFreeString` as `NdisFreeMemory(Buffer, MaximumLength, 0)`.

### 1.2 Scatter/gather DMA

The retail 98 SE and Me `NDIS.VXD` images identified in record 0129
both export `NdisMInitializeScatterGatherDma` at object 4:0000h.
Both clear bit 40h at adapter offset 3Ch and return C00000BBh. Use
the same routed provider for NT-MDL miniports on both hosts.

The XP DDK `network.chm` topic `NdisMInitializeScatterGatherDma`
requires PASSIVE_LEVEL during MiniportInitialize, after setting the
bus-master attribute and before allocating shared memory. Accept
32-bit DMA and a nonzero mapping maximum up to 1000h. The Dell image
pushes 28h (bus master and deserialized) for NdisMSetAttributesEx at
VA 10993h and requests 32-bit DMA with a 1000h maximum at VA 123B1h.
As in record 0119, section 4.10, take one native 32-bit map register to establish
the native shared-memory path. WKN51R takes up to 32 native blocks of
the requested mapping size through `Wk51MdlAllocateShared`, which uses
`allocateShared` in `src/ndis/wkn51.c` and the same below-1 MB hold as the
miniport's own shared allocations. With the hold active, each pool slot
starts at or above 1 MB. Every slot has a DMA extent wholly below 4 GiB.
Held low blocks go back to native NDIS when MiniportInitialize returns.
Initialization requires at least one pool slot. Failure and halt release
the reserve before the map registers. This NDIS 5 API has no separate
deregistration import.

Record 0119's guest probes did not qualify a 9x direct DMA provider
for a chain. In addition, the routed surprise-removal path lets native
NDIS retire a packet while the miniport can still access its DMA data.
Copy each send's borrowed NT-MDL spans into one reserved block. Split
the logical addresses at source and DMA page boundaries and at MDL
boundaries. Check the total mapping size and release partial
acquisitions on failure. The XP DDK `inc/ddk/wxp/ndis.h` places
`ScatterGatherListPacketInfo` at extension slot 5, and
`inc/ddk/wdm/wxp/wdm.h` gives the scatter/gather list layout.
Publish the completed list in that slot of the miniport shadow.

Inline, synchronous and pending completion and resource retry clear
the slot and release the list and bounce slot before native packet
completion. For serialized packet batches, dispatch in order one at a
time so a synchronous send can return a slot to the next packet.
Run SG send dispatch at DISPATCH_LEVEL, the level of MiniportReset on
the two uniprocessor hosts. As described by the XP
DDK `MiniportReset` topic, the reset boundary is synchronous return
or NdisMResetComplete, and NDIS completes sends left by a serialized
miniport. For a deserialized miniport the route completes any sends
left at that boundary. Halt retains outstanding lists until the
miniport has stopped using them and the callbacks have drained.
The send-information helper leaves the scatter/gather slot alone.

### 1.3 Cached MDL map

The stock 98 SE and Me loader catalogs lack
`ntoskrnl.exe!MmMapLockedPagesSpecifyCache`. The WDM 1.20 supplement
generates that name from `docs/testing/wdm-120-surface/native.csv` and
registers its existing default cached-map form from `WKW120.SYS`.
The generated row is detector 36 with flags 0 (default publication).
`WKW120.VXD` runs its Device_Init at 16210000h, after NTKERN's
16200000h and ahead of CONFIGMG's 16400000h. `WKN51.VXD` can publish
its lookup earlier through the Register_DevLoader hook, with
Device_Init at 54002001h as the fallback. Archived QEMU startup logs
for 98 SE and Me (`t2ub98b-l-se-r2` and `t2ub98b-l-me-r4`, open leg,
`debugcon-b3.log`) show WKW120 Device_Init before Register_DevLoader
publication and companion load. The cold provider detector in each
boot also leased this exact name through VXDLDR. Those logs cover an
earlier fixture. The Intel NDIS 5 companion has yet to be read in a guest.

The companion loads through VXDLDR from WKN51R's DriverEntry. Leave the
mapping name in the companion's PE imports. VXDLDR binds it to the supplement, then WKN51R
takes the bound cell as the backing mapper for record 0129's
origin-aware wrapper. The route needs the installed WDM 1.20 supplement
and a boot that publishes its table before companion load. No additional
kernel provider is required by this path.

### 1.4 Intel property-page files in INF conversion

On Windows 98 SE and Me, the converter's `intel_page_files` quirk in
`src/qa/infconv/infconv_core.c` omits the Intel Windows 2000 property-page
copy list after matching both DLL entries and both registration sections.

### 1.5 Integer reads of four-byte configuration values on 9x

A Windows Me emulator reading, traced through QEMU's gdbstub, records
`NETw4k32.sys` failing Calibration Service event 17h at 676A0h, then
tearing down to CARD_STATE HALT and returning C000009Ah from Initialize.
A static reading of the image ties that failure to slot 1, the
periodic TX-power calibration object enabled by bit 1 of
`CalibrationActive`. Rule W10 of record 0111 installs 197Fh as binary
bytes 7F 19 00 00. Record 0119 explains why an integer request on that
value gives 4 from NDIS.VXD, leaving bit 1 clear. The value follows
from the installed bytes and the native reader's behavior. No guest
reading yet confirms Initialize past the calibration objects. The MAC
address fault at OID_802_3_CURRENT_ADDRESS is open and is not covered by this record.

WKN51R follows record 0119's native probe. For integer and hex-integer
requests other than `NdisVersion`, it first asks NDIS for binary data
and decodes a binary answer with exactly four bytes and a buffer as a
little-endian integer of the requested type. The conversion applies to
every image WKN51R routes on 98 SE and Me, not only the Intel 4965. An
integer read of a four-byte binary value now returns its value instead
of the byte count. WKN51R keeps no per-adapter
driver key. The loader closes its Net class key after choosing the
companion, and the vendor uses native NDIS configuration handles.
The configuration owns each converted answer through
`NdisCloseConfiguration`. WKN51R keeps its own records by native handle
and frees them at close. A handle the vendor never closes keeps its
converted records until unload. The binary buffer pointer shares the native
parameter union, and retagging that parameter would change the record
NDIS.VXD sees when cleaning up its binary allocation.

A refused probe, a missing buffer, or an answer of another type or
length leaves the original request to NDIS. Explicit binary requests
keep their bytes. If allocating an integer answer fails, the read returns
NDIS_STATUS_RESOURCES. Failures leave the parameter pointer untouched.
The reserved `NdisVersion` handling and the NT routes keep their
existing behavior.

The routed host fixture models the NDIS.VXD byte-count answer and checks
both integer types, FFFFFFFFh, a short binary value, decimal text, an
explicit binary read, the version keyword, and native and allocation
failures without a changed output pointer. It checks that native binary
records retain their type and buffer and that converted records live
until their own handle closes. The companion test checks that both
configuration overrides retain their native import cells.

### 1.6 Native allocation reserve for the ALIVE event

In the Me b4 trace, NETw4k32 11.1.1.22 polls its receive ring from
Initialize at DISPATCH_LEVEL (saved IRQL 2). The ALIVE post at 17B50h
(event 49h) reaches the arena allocator at 18BE0h and then 10D60h.
All seven native NdisAllocateMemoryWithTag attempts for 2000h bytes
with tag Int2 fail. The earlier tagged allocations at PASSIVE_LEVEL,
from 10h through 162C00h bytes, succeed. The failed post leaves the ALIVE
handler at 293B0h and the MAC publisher at 27D20h uncalled. The current
address query returns C0000001h and NDIS halts the adapter.

Route B overrides NdisAllocateMemoryWithTag, NdisAllocateMemory and
NdisFreeMemory. The override applies to every image WKN51R hosts on
98 SE and Me. For other images, the reserve comes into play only on
native allocation failure and in the PASSIVE_LEVEL prefill of up to
64 KiB. The WDK 7.1 ndis.h declarations give the calling signatures and DISPATCH_LEVEL ceiling. The Windows 2000 DDK
MiniportInitialize and MiniportHalt topics put both callbacks at
PASSIVE_LEVEL. Before the vendor Initialize, the wrapper fills up to
eight 2000h-byte blocks (64 KiB total) through native tagged NDIS.
The NDIS imports have no adapter argument, so adapters in the same
loaded image share the cap. The wrapper restores missing blocks at
PASSIVE_LEVEL as adapters start. Each adapter holds at most one
reserve reference, even if it opens the reserve twice. After vendor and callback rundown, the last
Halt or failed Initialize frees the idle blocks. Unload and a failed
vendor DriverEntry use the same drain before releasing the companion.
In normal unload every adapter has already halted and returned its
blocks, so unload leaves no reserve allocations outstanding.
These cleanup paths run at PASSIVE_LEVEL. Wk51Start initializes the
reserve gate before DriverEntry attempts to load the vendor image.

The 98 SE behavior of native tagged allocation at DISPATCH_LEVEL is
yet to be observed. The route applies the same reserve there. The
reserve also serves DISPATCH_LEVEL arena requests from the interrupt
DPC for the adapter's lifetime. The wrapper refills it only at
Initialize.

Ordinary requests try the native allocator through DISPATCH_LEVEL.
After a native failure, or directly above DISPATCH_LEVEL, a request
for exactly 2000h bytes may take an available block. Smaller requests
leave the blocks available for the arena. For NdisAllocateMemory the
fallback additionally requires zero flags and an unconstrained highest
acceptable address (all bits set). Contiguous or noncached allocations
use the native provider only at PASSIVE_LEVEL. The NETw4k32 11.1.1.22
import table names NdisAllocateMemoryWithTag only, and the arena call
at 10D7Ch uses that import, which takes no physical address limit.
At DISPATCH_LEVEL or below, the slot lock takes the spin lock before
masking interrupts and restores interrupts before releasing the spin
lock. On these uniprocessor hosts, callers above DISPATCH_LEVEL mask
interrupts and skip the spin lock.

An ordinary tracked free returns its block for reuse. A drain retires
checked-out blocks because the vendor still owns them. A retired block
stays tracked and unavailable for checkout until the vendor frees it at
DISPATCH_LEVEL or below, when the wrapper clears its slot and passes the
original reserve size and flags to native NDIS. Reopen counts a
still-checked-out retired slot as filled. A later vendor free leaves
its slot empty until the next Initialize, so usable capacity can stay
below eight until the next start. Above DISPATCH_LEVEL,
freeing a retired block leaves it tracked and a free of a non-reserve
pointer is dropped (fail-closed). Other native frees keep their original
arguments. A null free returns immediately.

Wrapper Halt and unload each report one WKN51R reserve line on the
debug console. The cumulative hexadecimal counters cover successful
prefills, checkouts, returns (including retired frees), peak blocks in
use, actual native failures at 2000h and at 1000h or larger, requests
at DISPATCH_LEVEL, and blocks marked retired.

On 98 SE the join of NETw4k32 11.1.1.22 stalled before authentication.
A gdbstub trace of the vendor image shows why. During initialization
its connection store copies two 219Ch-byte objects (slots 7 and 8)
into buffers from NdisAllocateMemoryWithTag of 21A0h bytes, through
the store at 19510h and the allocation at 19584h. On 98 SE all seven
native attempts for the slot-8 copy fail. The slot stays empty and is
never written again, so the vendor join handler at 2F9B0h (event 87h)
returns C0000001h at its slot-8 lookup on every attempt, before RXON.
WKWPA's authentication deadline then ends each attempt. Me stores both
slots and joins.

The reserve therefore also holds two 4000h-byte blocks, on 98 SE and Me,
filled in the same PASSIVE_LEVEL prefill after the eight 2000h blocks.
Each loaded image thus holds an extra 32 KB of nonpaged memory. A large
block is never needed for the adapter to start, so a failed large
prefill leaves its slot empty without stopping the prefill. A request
for more than 2000h and at most 4000h bytes takes an available large
block only after native NDIS has refused it. For NdisAllocateMemory
the same flags and highest-address conditions apply. Above
DISPATCH_LEVEL, where the route does not call native NDIS, a large
block is not taken. Requests of 2000h bytes and below keep the rules
above. Large blocks are freed, retired and drained like the 2000h
blocks, each with its own size. Halt and unload report them on a
second debug-console line, `WKN51R: reserve-large`, with prefills,
checkouts and returns.

Record 0134 describes how NTKERN's large ExAllocatePoolWithTag on
98 SE can invoke _PageCommitContig and move a fixed OpenHCI transfer
descriptor page. Its WKN6R sys9xPages provider can serve page-sized
and larger nonpaged requests on 98 SE at PASSIVE_LEVEL using fixed VMM
pages. Its VMM bindings, page records and deferred frees belong to
WKN6R. WKN51R uses native NDIS for the reserve on both hosts and adds
no NTKERN pool or VMM page allocation path.

## 2. What stays

The vendor image stays byte-identical. The system keeps its NDIS and
handles native traffic. The classifier, version reporting, other
miniport paths, installer configuration and other INF conversion follow
records 0044 and 0129. The existing WDM provider's mapping contract stays
as in record 0041. Scatter/gather guest qualification follows separately.

## 3. How it is tested

Host-test the send-information copy across native and shadow layouts,
check the five exact slots and unchanged ownership slots, and check the
Me native dispatch. Test counted lengths, unsigned widening, failure
and native free of the string buffer. Remove each new resolver entry in
turn and require the corresponding host test to fail. Check companion
imports for both profiles and keep the cache-map cell in both. Check the
supplement publication table and the translated binder's use of a
present provider and refusal when the provider is absent.

The scatter/gather work tests multi-buffer and page-crossing sends,
address and size limits, failed mappings, inline and pending completion,
retry and teardown. Guest readings on 98 SE and Me record boot
registration, companion binding, initialization, DMA and completion,
halt, open association, and WPA2-CCMP traffic.

The routed allocation host case checks prefill before vendor Initialize,
native success and failure through DISPATCH_LEVEL, exact reserve size,
exhaustion, rejection of a constrained physical address, and native
bypass above DISPATCH_LEVEL. It also checks tracked and native frees,
two opens on one adapter, repeated release with another adapter
open, and idle and retired block cleanup after Halt, failed Initialize
and unload. A second case covers the large blocks: native success
first, a refused 21A0h request at DISPATCH_LEVEL, exhaustion, the
4000h limit, unchanged rules at 1000h and 2000h, a constrained
physical address, no checkout above DISPATCH_LEVEL, reuse after a
free, and a retired large block freed natively with its own size.
