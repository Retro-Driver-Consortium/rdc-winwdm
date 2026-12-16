# 0149 - NdisMAllocateSharedMemoryAsync for NDIS 6 miniports on routes A, B and C

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed; agreed once an independent review agrees it. Replaced by record 0172: rdc-winwdm keeps only WDM and KMDF from v1.4.

## 1. What needs it

Broadcom's Windows 7 PCIe Wi-Fi driver for the BCM43142 family, `bcmwl6.sys` 6.223.215.21 (SHA-256 `dd441c81a1b75b112b1e4c23b8a0eef3b46fd16782db8f3c72fcc544adb62dc2`) and its x64 twin `bcmwl664.sys` (SHA-256 `86c0285e09a408e68b01489d013d50d630573395ed589409e3095aebfc8c50ee`), imports `NdisMAllocateSharedMemoryAsync` from `NDIS.SYS`. No route of the NDIS 6.20 layer (record [0085](0085-ndis-620-miniports.md)) resolved it, so the image did not load on routes A, B or C. The vendor files stay outside the repository.

What the images do with it, read statically (disassembled, never run):

- **One call site** (x86 RVA `0x18cad`, x64 RVA `0x1d3ce`), in the routine that grows a shared-memory buffer pool when its free count falls to its low mark: the pool's chunk size (a multiple of 2 KB), `Cached` TRUE, the pool record as context, and as handle the out-handle of `NdisMRegisterScatterGatherDma`: the **scatter-gather DMA handle**, not the miniport adapter handle. With no registration the pool uses `NdisMAllocateSharedMemory` instead.
- **The answer.** Only `NDIS_STATUS_FAILURE` (`0xC0000001`) is read as refused. Any other status raises the pool's count of requests in flight, which one completion must lower; the pool issues no new request while that count is not zero.
- **The completion** is the `SharedMemAllocateCompleteHandler` of its `NDIS_SG_DMA_DESCRIPTION`. It takes the adapter's spin lock, lowers the count, returns at once on a NULL virtual address without reading the physical address, and otherwise may call `NdisMFreeSharedMemory` with the adapter handle inside the lock (at `DISPATCH_LEVEL`) when the block's physical address does not suit it.

## 2. Interface

WDK 7.1 `ndis.h` declares `NDIS_STATUS NdisMAllocateSharedMemoryAsync(NDIS_HANDLE MiniportAdapterHandle, ULONG Length, BOOLEAN Cached, PVOID Context)` at or below `DISPATCH_LEVEL`, and under `NDIS_SUPPORT_NDIS6` defines `NdisMAllocateSharedMemoryAsyncEx(MiniportDmaHandle, ...)` as a macro for that name: an NDIS 6 miniport built with that kit imports the unsuffixed name and passes its DMA handle, as Broadcom's does. Later kits (WDK 10 `ndis.h`) declare `NdisMAllocateSharedMemoryAsyncEx` as an export of its own. `MINIPORT_ALLOCATE_SHARED_MEM_COMPLETE(MiniportAdapterContext, VirtualAddress, PhysicalAddress, Length, Context)` is the completion; WDK 10 marks it `_IRQL_requires_(PASSIVE_LEVEL)`. `NDIS_SG_DMA_DESCRIPTION` revision 1 carries it after `ProcessSGListHandler`.

## 3. What changes

- **Names.** `NdisMAllocateSharedMemoryAsync` and `NdisMAllocateSharedMemoryAsyncEx`, one entry point, in route A's lookup and `WKNDIS6.SYS`'s exports (`src/ndis/wkndis6.c`, `wkndis6.def`) and in routes B and C's resolver (`WkN6Exports`, `src/ndis/wkn6sys.c`), each in a block of its own. The NDIS 5 entry of `WKNDIS.SYS` and the system's own NDIS 5 entry are unchanged: NDIS 5 miniports keep them. A build with no PCI hardware code answers `NDIS_STATUS_FAILURE` (`src/ndis/wkn6nbl.c`).
- **Registration.** `NdisMRegisterScatterGatherDma` keeps the adapter and the description's `SharedMemAllocateCompleteHandler` in the DMA record.
- **Admission** (`src/ndis/wkn6hw.c`), at or below `DISPATCH_LEVEL`: the handle must be a live registration, not ended, of a live adapter that is not stopping or halting, with a completion handler, and the length not zero; a nonpaged request and its work item are taken before the answer. Otherwise `NDIS_STATUS_FAILURE` and no completion, traced at or below `DISPATCH_LEVEL` (silent above it). Admitted: `NDIS_STATUS_PENDING`, the request listed on the adapter's hardware state under the core lock and queued.
- **The run**, at `PASSIVE_LEVEL` on a worker: the route's own work item where it has one (route B and C's loader device, which keeps an unloadable image loaded while queued), else an executive work item (route A, resident). Under the core lock it takes the request off the list and is admitted while the adapter is live and its halt has not closed callbacks; it then counts a call into the image and an adapter reference, allocates through the route's own synchronous allocator (`NdisMAllocateSharedMemory` of record 0112 on route A, record 0118's common buffer on route C, record 0119's native or contiguous provider on route B), and calls the completion outside every lock with the miniport's context first. A failed allocation completes with a NULL virtual address and a pointer to a zero physical address, as `WKNDIS.SYS` completes its NDIS 5 requests. The buffer is listed by the allocator before the call, so the miniport's free inside the completion finds it. A request not admitted is freed without a call.
- **The halt.** The core's halt (`haltAdapter`, `src/ndis/wkn6core.c`) sets halting (new requests refused), and, after the packets are withdrawn and before it closes callbacks and calls `MiniportHaltEx`, calls the route's new `HaltSharedAsync` hook: every request still queued is taken off the list and completed there, on the halting thread at `PASSIVE_LEVEL`, with the failure form. A request whose run has begun is the run's: the halt already waits for its counted call before `MiniportHaltEx`. Its item, when it later runs, finds the request orphaned and only frees it. So each admitted request is completed exactly once, and none after the image's halt has begun. A request admitted just as the halt begins can be completed by the halt before the submitting call has returned `NDIS_STATUS_PENDING`; the miniport's completion runs on another thread, as a completion on another processor can on Windows (Broadcom's count goes to -1 and back to 0).
- **Why the halt does not wait for queued items.** A halt or start can itself run on a worker ahead of the queued item (the core's hang and OID items allow for this, `wkn6core.c`); waiting there for the item could never end. The queued request therefore holds no adapter reference; the release of the hardware state orphans any still listed (a failed initialize, which has no halt and no completion owed to an image whose initialize failed).

What stays: the synchronous allocator and free, their IRQL rules and their per-route providers; the NDIS 5 paths; route D (Vista) binds the native export.

## 4. What is less than Windows

Windows' own behaviour for a request still queued when the halt begins has not been read. Completing it with the failure form before `MiniportHaltEx` is this layer's choice, the same that record [0113](0113-nt-only-ndis-miniports-on-98.md) makes for NDIS 5 allocations on the 98 family (its allocation settle). The rows are `L` in [Approximate WDM and NDIS names](../using/approximate-apis.md). As with the image's timers and work items, a run admitted in the moment between a failed `MiniportInitializeEx` and the core's rundown of the adapter can still call the completion.

## 5. Tests

Host tests, in `make check`:

- `src/qa/wkn6pci_test.c` (route A, and route C as `wkn6pcic_test`): refusals with no completion (a NULL or foreign handle, a registration without a completion handler, a zero length, above `DISPATCH_LEVEL` with nothing printed); two requests from `DISPATCH_LEVEL` answered `PENDING` with no completion inline, each completed once at `PASSIVE_LEVEL` with no lock held and the miniport's context; a refused allocation completed with a NULL address and a zero physical address; a free at `DISPATCH_LEVEL` and a new request inside the completion; a registration ended before the request runs (completed with the failure form); a request held queued across the halt, completed by the halt before `MiniportHaltEx` and not again by its item; a completion running when the halt begins, holding the halt until it returns.
- `src/qa/wkn6pci9x_test.c` (route B): a request from `DISPATCH_LEVEL` served by the layer's contiguous memory below 4 GB, the provider's refusal, a free inside the completion, and a request queued across the halt.

Routes B and C queue the request on the loader device's work item (sysAllocateCoreWork), which no host test runs; the exerciser's readings cover it.

A guest reading with a test miniport is specified for the exerciser lane; no vendor image is loaded for this record.
