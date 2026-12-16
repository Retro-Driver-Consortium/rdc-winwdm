# 0120 - Windows 95: a chain-capable DMA provider and shared interrupts for PCI NDIS 6 miniports on route A

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed, an independent review agreeing (`AGENTS.md`, "How work is done": the blanket decision). Its questions (940 to 946) are decided by the recommended option under the maintainers' standing instruction and recorded as delegated, not as the maintainers' pick. It amends record 0112, section 5 ("Windows 95 (route A)") and section 7's fifth limit, and record 0004, sections 3.6 and 3.7, for the VMM backend; 0112 stays the design of the layer's PCI names. Replaced by record 0172: rdc-winwdm keeps only WDM and KMDF from v1.4.

**Roadmap:** tasks 6.28 and 6.28-R in `docs/roadmap.md` (question block 940 to 949, of which 940 to 946 are used).

## 1. What this record is

The maintainers decided that NDIS 6 PCI and USB miniports are hosted on every supported system except Windows 3.x (maintainers, through main). On Windows 95, retail and OSR2, route A's layer (`WKNDIS6.SYS` inside `WKNDIS.SYS`, record 0112) already serves a PCI adapter's interrupt, ports, memory space and bus data over the VMM backend, but refuses scatter-gather DMA, and with it shared memory, because the backend's DMA operations map one MDL per list and lack the version 2 operations (record 0112, section 5). A Windows 7 PCI miniport such as Intel's `E1G60I32.SYS` registers scatter-gather DMA in its initialize, so it cannot start there.

This record makes the VMM backend's DMA operations a chain-capable provider, sets the rules by which hosted interrupts share a line on Windows 95, says what differs between the retail release and OSR2, and how it is tested and read. The layer does not change: it already takes a provider that offers the version 2 operations (record 0112, section 3.6).

## 2. What it rests on

- **Record 0112.** `NdisMRegisterScatterGatherDma` gets a DMA adapter from the PDO with `IoGetDmaAdapter` and keeps it only if its operations carry `GetScatterGatherList`, `PutScatterGatherList` and, covered by the table's `Size`, `CalculateScatterGatherList` and `BuildScatterGatherList` (`src/ndis/wkn6hw.c`, `haveVersion2`). `NdisMAllocateNetBufferSGList` asks for a list from the start of the `NET_BUFFER`'s current MDL for `CurrentMdlOffset` plus `DataLength` bytes, the MDL chain followed, building into the miniport's buffer when `CalculateScatterGatherList` says it is large enough, and frees every list with `PutScatterGatherList`. At registration it asks `CalculateScatterGatherList` with no MDL for the maximum mapping at the worst page offset. On route A the send MDL is the layer's own copy, one nonpaged MDL (`src/ndis/wkn6routea.c`, `CopySendMdls`), but a miniport may hand any `NET_BUFFER` it holds, a chain included.
- **The VMM backend's DMA adapter** (`src/kernel/vxd_dma.c`, record 0004, section 3.7). Bus addresses are physical addresses; a page above the adapter's limit (a 24-bit master given a page above 16 MB) is bounced through a page taken below the limit. Its `GetScatterGatherList` walks only the MDL it is given: past that MDL's end it reads the next frame of the same MDL's array, and a length longer than the MDL is mapped from memory that is not the caller's. The operations table has the twelve version 1 routines of the Windows 2000 DDK's `DMA_OPERATIONS` (`inc/ddk/ntddk.h`).
- **The version 2 operations' layout and contracts:** Windows Driver Kit 7.1 `inc/ddk/wdm.h`, `DMA_OPERATIONS` (the layout `src/host/hdma.c` already declares for the NT host), and Microsoft's pages [PCALCULATE_SCATTER_GATHER_LIST_SIZE](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nc-wdm-pcalculate_scatter_gather_list_size) (the size of the list, `NumberOfMapRegisters` optional, a virtual range when no MDL is given) and [PBUILD_SCATTER_GATHER_LIST](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nc-wdm-pbuild_scatter_gather_list) (the list built into the caller's buffer, `STATUS_BUFFER_TOO_SMALL` when it is too small, the execution routine called at `DISPATCH_LEVEL`, and `PutScatterGatherList` called for it as for a list the system allocated).
- **The NT host's list operations** after record 0112 (question 845): a chain shorter than the length asked is refused with `STATUS_BUFFER_TOO_SMALL`; a list built into the caller's buffer is not freed by the put; sizes are formed in 64-bit arithmetic.
- **The VMM backend's interrupts** (`src/kernel/vxd_irq.c`, record 0004, section 3.6). One VPICD virtualization per IRQ, with `VPICD_OPT_CAN_SHARE`; the hosted interrupt routines of the line are called in order from VPICD's handler until one claims; the line is EOIed only when one claims, so an interrupt no hosted routine claims passes to the next owner VPICD knows (a Windows 95 VxD on the same IRQ). A connection joins a line only when it and the line's first connection are both shared; the mode is not compared.
- **The interrupt attributes** come from CONFIGMG's allocated logical configuration: `fIRQD_Share` and the level bit, which the backend reads as `WK_FIRQD_SHARE` and `WK_FIRQD_LEVEL` (`src/kernel/vxd_vmm.h`) and turns into the descriptor's share disposition and `CM_RESOURCE_INTERRUPT_LEVEL_SENSITIVE` or `CM_RESOURCE_INTERRUPT_LATCHED` (`src/kernel/vxd_pnpid.c`). The layer and `WKNDIS.SYS` connect with the mode and sharing the descriptor gives (record 0112, section 3.5; `src/ndis/wkndishw.c`).
- **Shared interrupt dispatch on NT.** On a shared vector the system calls the interrupt service routines in turn; for a level-sensitive interrupt it stops at the first that returns TRUE, since the line stays asserted while another device still needs service and the interrupt comes again; for a latched interrupt every routine is called, since an edge that is not serviced now is lost (Microsoft's WDK documentation, [Writing an ISR](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/writing-an-isr) and [IoConnectInterrupt](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-ioconnectinterrupt), whose `ShareVector` and `InterruptMode` every driver of a shared vector gives alike).
- **Record 0110.** The NDIS 5 host's PCI path is read on NT 4.0 only; its Windows 95 retail and OSR2 readings are owed, and record 0069 section 6 notes that level-triggered shared interrupts on Windows 95 were not measured for a NIC.
- **xHCI98.** xHCI98 has no NDIS layer and no hosted DMA provider: not affected.

## 3. The design

### 3.1 The shape

The chain-capable provider is the VMM backend's own DMA adapter: `vxd_dma.c`'s list operations walk MDL chains, and its table gains the three routines that follow `PutScatterGatherList` in Windows XP's `DMA_OPERATIONS`, with `Size` covering them. Every hosted driver that asks `IoGetDmaAdapter` on Windows 95 gets the same operations; the layer finds them by its existing check and serves scatter-gather DMA and shared memory as on NT. Question 940.

### 3.2 Walking a chain

One walk serves the count, the calculation and the list. It starts at `CurrentVa`, which lies in the first MDL as the DDK requires, and covers `Length` bytes. Within an MDL it takes the page frames of the MDL's own array only up to the MDL's byte count; at the MDL's end it continues at the start of the next MDL of the chain (`Next`), whose virtual address is its own start. Each element is a run of physically consecutive bytes within the adapter's reach; a run continues across a page boundary and across an MDL boundary when the next frame follows the last one, as the NT host merges (`src/host/hdma.c`, `walk`). A page beyond the adapter's limit is one element of its own and is bounced (section 3.3). Every MDL the walk enters must have usable frames (locked pages or nonpaged pool, its locking not failed, the backend's existing rule); one that has not refuses the whole request with `STATUS_INVALID_PARAMETER`. A chain whose MDLs together hold fewer bytes than `Length` from `CurrentVa` is refused with `STATUS_BUFFER_TOO_SMALL`, the NT host's answer (record 0112, question 845), before anything is allocated or mapped. Question 943.

The walk reads no frame past an MDL's last page: the run test compares the next frame only while the run stays inside the MDL's byte count. `MapTransfer` takes the same bound: its run ends at the MDL's last byte and its frame test stops at the MDL's last page.

### 3.3 Map registers and bounce pages below 4 GB

Windows 95's VMM manages physical memory below 4 GB only (its page frames are 20 bits), so a 32-bit master never needs a bounce page and gets the identity mapping, frame by frame, with no map register reserved, as on the NT host. A 24-bit master (an adapter with neither `Dma32BitAddresses` nor `Dma64BitAddresses`) keeps the existing bounce: each page above 16 MB is copied to a page taken below the limit, copied in for a write when the list is made and back at the put for a read, and given back at the put. The map register count `IoGetDmaAdapter` returns stays as it is (the pages of the maximum length plus one, at most 256) and limits only `AllocateAdapterChannel`; a list needs none, as record 0112 section 3.6 already says for its providers. Question 941.

A list's bounce pages are held in a tail behind its elements: for a list the backend allocates, in the same allocation; for a list built into the caller's buffer, in that buffer, which `CalculateScatterGatherList` sizes to hold them (section 3.4).

### 3.4 The version 2 operations

- **`CalculateScatterGatherList(adapter, mdl, va, length, &size, &registers)`** answers the bytes a list for the range needs: the list header, one element per run the walk finds, and the tail with one bounce slot per bounced page. With an MDL the walk counts them (a short or unusable chain is refused as in section 3.2). With no MDL it answers for the virtual range, the worst case: one element per page the range touches, and for an adapter whose limit is below 4 GB one bounce slot per page; the page count and the size in 64-bit arithmetic, `STATUS_INSUFFICIENT_RESOURCES` where the size passes `0xFFFFFFFF` bytes, as the NT host. `registers`, when given, gets the map registers the transfer would need, one per page: with an MDL chain the pages of each MDL the walk touches, so two MDLs in one page count two; with none the pages the range spans.
- **`BuildScatterGatherList(..., buffer, bufferLength)`** checks the size as `CalculateScatterGatherList` does and answers `STATUS_BUFFER_TOO_SMALL` with nothing mapped when the buffer is shorter; otherwise it forms the list and its tail in the buffer, marks it built, and calls the execution routine at `DISPATCH_LEVEL`, as `GetScatterGatherList` does.
- **`GetScatterGatherList`** forms the list in one pool allocation, marks it allocated, and calls the execution routine.
- **`PutScatterGatherList`** copies each bounced page back for a read and gives it back, for every list; it frees the list only when the backend allocated it. A list it does not recognize (neither mark) is not freed: the caller's buffer belongs to the caller. Question 942.
- **`BuildMdlFromScatterGatherList`** answers `STATUS_NOT_SUPPORTED`, as on the NT host; nothing on route A calls it.

The marks live in the tail's signature, two values, and the list's `Reserved` field is left zero for the miniport.

On the bounce path a page is taken at `DISPATCH_LEVEL` by the backend's contiguous allocator, as the existing `GetScatterGatherList` already does; only a 24-bit master reaches it.

### 3.5 Shared memory

Shared memory needs no change: once the layer has a scatter-gather registration it forwards `NdisMAllocateSharedMemory` to `WKNDIS.SYS`, which allocates a common buffer over the PDO's DMA adapter, on Windows 95 the backend's contiguous allocation below the adapter's limit (record 0069; `vxd_dma.c`, `allocateCommonBuffer`). Its cache flag is ignored on Windows 95, as record 0112 section 3.10 already names.

### 3.6 Interrupt sharing on Windows 95

The VMM backend follows NT's rules for a shared line (question 944):

- **Joining.** A connection joins a line already connected only when it and every connection of the line say shared and give the same mode; otherwise `IoConnectInterrupt` answers `STATUS_INVALID_PARAMETER`, as before for sharing. The first connection of a line sets its mode.
- **Dispatch.** On a level-sensitive line the routines are called in order until one claims, as today. On a latched line every routine is called once per interrupt, whatever the earlier ones answered. The line is EOIed once when any routine claimed; when none did, the backend returns not-claimed and VPICD offers the interrupt to the line's next owner, a Windows 95 VxD that shares the IRQ.
- **Attributes.** The mode and sharing are those CONFIGMG gives the devnode's allocated configuration (section 2), not assumed from the bus (question 945). A PCI interrupt that CONFIGMG reports without the level bit is connected latched, and every routine of the line is called; that serves a level-triggered line too, at the cost of calling the routines that do not claim. Two hosted functions can share a line only where CONFIGMG gave both the shared attribute; where it did not, it does not assign them one IRQ, and no second connection is made.
- **The layer.** Record 0112's interrupt (section 3.5) is unchanged: its service routine returns FALSE without calling the miniport while closing, and its DPC queue and rundown are the kernel's. On Windows 95 `KeNumberProcessors` is 1 and `MmGetSystemRoutineAddress` finds neither `KeSetTargetProcessorDpc` nor the affinity routines, so `NdisMQueueDpcEx` queues on the current processor and the processor information has one entry, the fallbacks record 0112 names.

### 3.7 Retail and OSR2

What the two releases differ in, for this path:

- **The same code.** The backend's DMA and interrupt code takes no version branch: VMM 4.00, VPICD and the contiguous page allocator are used the same way on both, as the existing readings of hosted USB controllers on both show (`src/qa/RESULTS.md`; `docs/testing`).
- **The IRQ a PCI function gets.** OSR2's PCI bus enumerator can route a function's interrupt pin to an IRQ itself; the retail release keeps the IRQ the BIOS wrote into the function's Interrupt Line register. The backend reads the IRQ and its attributes from CONFIGMG either way, so no code differs; the readings record the IRQ and the attributes each release gives the same QEMU configuration (section 6), and whether either sets the level bit for a PCI function.
- **Windows 95's NDIS.** The retail release and OSR2 carry different builds of `NDIS.VXD`; `WKNDIS95.SYS` presents the adapter to each, read on both with a USB adapter (record 0091). Nothing of this record touches it.
- **The vendor image's other names.** Besides the NDIS names the layer gives, `E1G60I32.SYS` imports `ZwOpenFile`, which `WINWDM.386` gives on Windows 95 only with the WDM 1.20 option (`WdmApproximate=1` in `SYSTEM.INI`'s `[WINWDM]` section, `docs/using/install.md`); without it the image does not load (`missing import ntoskrnl.exe!ZwOpenFile`, read on OSR2 with the parent images). That is the same on both releases and is the user's Setup choice; the readings set it.
- **The rig.** The retail release asks its own New Hardware dialogs and imports the rig's registry from the disk's DOS; that is the rig's, not the driver's.

Question 946.

## 4. What changes, what stays

- **Code.** `src/kernel/vxd_dma.c`: the chain walk, the version 2 operations, the table and its `Size`, the put's marks. `src/kernel/vxd_irq.c`: the mode check at join and the latched dispatch. Nothing in `src/ndis` changes; the layer's refusal of a provider without the version 2 operations stays for any other provider.
- **Records.** Record 0112 section 5's Windows 95 paragraph and section 7's fifth limit now point here; record 0004 sections 3.6 and 3.7 are amended by sections 3.4 and 3.6 here.
- **Imports.** `WINWDM.386` and the `W1xx.386` targets call no new VxD service; their allow lists do not change.
- **Docs.** `docs/testing/ndis6-pci.md` gains the Windows 95 readings.

## 5. The other routes

Windows 98 first edition, second edition and Me carry NTKERN's own `IoGetDmaAdapter`; their PCI path is record 0119's (route B). Windows 3.x is outside the maintainers' decision.

## 6. How it is tested

**Host tests** (`src/qa`, `make check`), each failing on the parent commit:

- `vmm_dma_test`: the table's `Size` covers the version 2 routines; a list over a chain of three MDLs (page offsets, physically adjacent frames merged across an MDL boundary, a separate frame not merged); a list starting inside the first MDL at an offset; a chain shorter than the length refused with nothing allocated or called; a later MDL of the chain unusable; no frame read past an MDL's end (a poisoned frame after the last page is not used); `CalculateScatterGatherList` with an MDL chain and with none, the size and the page count, for a 32-bit and a 24-bit adapter, and the largest length at the worst page offset; `BuildScatterGatherList` into an exact buffer, a buffer one byte short (`STATUS_BUFFER_TOO_SMALL`, nothing called), and a bounced page in a built list copied back at the put with the buffer left alone; the put of an allocated list freeing it; every block and contiguous page given back.
- `vmm_irq_test`: a join with a different mode refused; on a latched line every routine called after the first claims, one EOI; on a level-sensitive line the first claim ends the walk, as before; nobody claiming, no EOI.
- The layer's own cases (`wkn6pci_test`) stand unchanged: a provider with the version 2 routines is accepted and one without them refused.

**Builds:** the `vmm` group (`WINWDM.386` and the targets) and the `ndis6` group with MSVC 6.0, `scripts/check-imports.py` on the built images.

**Readings** (task 6.28-R), on an emulator, through the shared guest queue: QEMU `-device e1000` with Windows 7 x86's `E1G60I32.SYS` 8.4.1.1 (SHA-256 `677f7b32c7a45c26f2f0db67ffb526e9742e4b3a8beaea7b814cbca2f56d6d5a`, record 0112's subject) hosted through `WKNDIS6.SYS`, `WKNDIS.SYS` and `WKNDIS95.SYS` on Windows 95 OSR2, then retail: the adapter starts (no refusal line from the layer), DHCP from QEMU's user network, pings of 32, 982, 1472 and 8000 bytes (the 8000-byte loss of issue 0002 recorded, not failed), the interrupt claimed, a disable and an enable of the adapter with DHCP and pings after it, and an orderly shutdown; the IRQ and its attributes as each release gives them. A second leg on each adds a second `e1000` whose interrupt pin routes to the same IRQ and reads both adapters, the level-triggered shared line record 0069 section 6 left unmeasured. A baseline on the parent images was meant to show the refusal this record removes (`wkndis6: NdisMRegisterScatterGatherDma refused (c00000bb): the DMA provider walks no MDL chain`); the one run stopped earlier, at the missing `ZwOpenFile` of section 3.7, so that refusal is shown by the host tests of record 0112 only. Record 0110's owed Windows 95 readings are the same rig with the NDIS 5 miniport `LWINTEL.SYS` on the same model. Every result names the SHA-256 of the package, the base and QEMU. Vendor files stay outside the repository.

## 7. Limits

- Physical memory above 4 GB does not exist for Windows 95; no element is ever past 4 GB there.
- A 24-bit master's bounce page is taken at `DISPATCH_LEVEL` (section 3.4), as before.
- `BuildMdlFromScatterGatherList` is not supported (no route A caller).
- A line CONFIGMG reports latched calls every hosted routine on each interrupt (section 3.6).

## 8. Questions

| Question | Options | Recommended option and reason |
|---|---|---|
| 940. Where Windows 95's chain-capable DMA provider lives | (a) The VMM backend's own DMA operations, walking chains and carrying the version 2 routines; (b) a provider private to `WKNDIS6.SYS` on Windows 95 | (a): one source, two backends; every hosted driver gets the same provider and the layer needs no change |
| 941. Map registers or bounce pages for lists on Windows 95 | (a) The identity mapping for pages within the adapter's reach, a bounce page below the limit for each page beyond it, no map register reserved for a list; (b) map registers reserved per list as NT's HAL | (a): Windows 95 has no memory above 4 GB, so a 32-bit master never bounces; the 24-bit bounce exists and stays |
| 942. A list built into the caller's buffer, at the put | (a) Bounce pages copied back and given back, the buffer not freed, told apart from an allocated list by a mark in the list's tail; (b) the put frees every list | (a): the DDK calls the put for every list and the buffer is the caller's |
| 943. A chain shorter than the length asked | (a) Refused with `STATUS_BUFFER_TOO_SMALL`, nothing mapped; (b) a short list | (a): the NT host's answer (question 845); a short list sends memory that is not the caller's |
| 944. Interrupt sharing rules of the VMM backend | (a) NT's: join only with the same sharing and mode; a level-sensitive line ends at the first claim, a latched line calls every routine; one EOI when any claimed; (b) the first claim ends every line's walk, the mode not compared | (a): an edge that a later routine needed is otherwise lost; a mixed-mode line has no correct walk |
| 945. The mode and sharing of a Windows 95 PCI interrupt | (a) As CONFIGMG reports them; (b) promoted to level-sensitive and shared for every PCI function | (a): detect, do not assume; the latched walk is correct for a level line too, and CONFIGMG decides who gets one IRQ |
| 946. Retail and OSR2 | (a) One code path, both read, the IRQ and attributes each gives recorded; (b) a version branch | (a): nothing of the path differs by release in the backend's services; the readings show what CONFIGMG gives each |
