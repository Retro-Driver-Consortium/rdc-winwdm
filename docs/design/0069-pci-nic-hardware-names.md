# 0069 - Hardware names of NDIS 5.1 miniports for PCI network adapters

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed. Its questions are decided by the recommended option under the maintainers' standing instruction and recorded as delegated, not as the maintainers' pick (`AGENTS.md`, "How work is done"); the blanket decision covers the record once an independent review agrees. The record is design only: its code waits for the providers of record 0063, steps 2, 4 and 5 (section 6).

**Roadmap:** 6.14 and 6.14-R (question 588, maintainers: "(b), with a design record first and QEMU's emulated adapters with their XP-era drivers, where the licences allow, and a probe of this project's own as test subjects").

## 1. What this record is

Today `WKNDIS.SYS` answers the 42 hardware names of the NDIS 5.1 inventory (`docs/testing/ndis-51-level/inventory.csv`, class `hardware`, host `failing`) with a failure (`src/ndis/wkndis.c`, near lines 1370 to 1401 and 4005 to 4085), so only a miniport with a WDM lower edge, a USB adapter's, runs on Windows 95 and NT 3.1 to 4.0. Question 588 asks for the XP-era drivers of PCI network adapters to run there too. This record says what each name does on each host, which part belongs to `src/ndis` and which to the providers other lanes own, how the interrupt, the DMA and the lifetime rules fit the host's existing ordering (records 0030, section 3.9, and 0043), what is served and what is refused, and how it is tested.

## 2. What it rests on

- The hosted stack is the same on every path: the loader supplies `WKNDIS.SYS` for a hosted image's `NDIS.SYS` imports; the miniport's entry registers its characteristics; `WKNDIS`'s own AddDevice receives the bus PDO and creates the adapter's function device; the start request is forwarded and waited for, and only then is the miniport's initialize called, synchronously (`src/ndis/wkndis.c`, near lines 2384 to 2624). `NdisMGetDeviceProperty` already gives the physical, function and next device objects and today gives NULL for both resource outputs; the start passes neither resource list on.
- For a PCI device the hosts already create the PDO and the resource lists for the xHCI controllers: on Windows 95 the devnode bound to `*WDMKIT` gets a PDO from `src/kernel/vxd_pnp.c`, with raw and translated lists built from CONFIGMG's allocated configuration (`vxd_pnpid.c`) and configuration access from `vxd_pci.c` (record 0065); on NT, `WDMHOST` walks PCI, picks the driver by identifiers and gives the same lists (`src/host/hpnp.c`, `htree.c`, `hbus.c`), with firmware BARs and ISA translation on NT 3.1. The PCI NIC's lower edge is that PCI stack, as the xHCI's is.
- The native side of the translators does not change: on Windows 95 the `WKNDIS\ADAPTER` child keyed by the adapter's address faces the native NDIS; on NT 3.5 to 4.0 `WKNDIS3.SYS` and on NT 3.1 `WKNDIS31.SYS` register with the system's NDIS. They register no interrupt and leave the interrupt handlers NULL, which record 0030 keeps (a non-NULL enable or disable handler without an interrupt object stopped NT 4.0).
- The facts of the 42 names, their backends and their owners were gathered read-only from the source at the commit this record starts from; the Windows 95 resource reports are record 0064 and the PCI bus data record 0065.

## 3. The names

Each entry point stays in `src/ndis`; the primitive it calls is a provider's. Groups, with the provider on each host (95 = `src/kernel`, NT = `src/host`):

| Group | Names (inventory) | Backend | Owner of the backend |
|---|---|---|---|
| Resources | `NdisMQueryAdapterResources`, `NdisMPciAssignResources`, `NdisOverrideBusNumber` | the start request's lists | `src/ndis` (forms the list) |
| Ports and memory space | `NdisMRegisterIoPortRange`, `NdisMDeregisterIoPortRange`, `NdisMMapIoSpace`, `NdisMUnmapIoSpace`, the six `NdisImmediate*Port*` names, `NdisImmediateRead/WriteSharedMemory` | bus address translation, `MmMapIoSpace`, port access | providers exist; 95 maps only below 4 GiB, ignores the cache type and has no real unmap |
| Interrupt | `NdisMRegisterInterrupt`, `NdisMDeregisterInterrupt`, `NdisMSynchronizeWithInterrupt` | `HalGetInterruptVector`, `IoConnectInterrupt`, `KeSynchronizeExecution` | providers exist (95: VPICD in `vxd_irq.c`; NT: the native kernel through `hio120.c`); the NDIS side is `src/ndis` |
| Shared memory and DMA | `NdisMAllocateSharedMemory`, `...Async`, `NdisMFreeSharedMemory`, `NdisUpdateSharedMemory`, `NdisMAllocateMapRegisters`, `NdisMFreeMapRegisters`, `NdisQueryMapRegisterCount`, `NdisMStartBufferPhysicalMapping`, `NdisMCompleteBufferPhysicalMapping`, `NdisMInitializeScatterGatherDma` | the DMA adapter, common buffer, map registers, scatter-gather lists | providers exist (`vxd_dma.c`, `hdma.c`); 95 ignores the cache flag and has no 8237 slave adapter |
| PCI slot data | `NdisReadPciSlotInformation`, `NdisWritePciSlotInformation`, `NdisImmediateRead/WritePciSlotInformation` | bus data by offset (95: record 0065; NT: the host's overrides) | providers exist |
| ISA DMA channels | `NdisMRegisterDmaChannel`, `NdisMDeregisterDmaChannel`, `NdisSetupDmaTransfer`, `NdisCompleteDmaTransfer`, `NdisMReadDmaCounter` | slave adapter, absent on 95 | NT has it through `hdma.c`; 95 has none |
| Other buses | `NdisReadEisaSlotInformation`, `...Ex`, `NdisReadMcaPosInformation`, `NdisReadPcmciaAttributeMemory`, `NdisWritePcmciaAttributeMemory` | none | no provider on any host |

### 3.1 What is served

Served in this release: resources, ports and memory space, interrupt, shared memory and DMA with scatter-gather, PCI slot data, and the immediate names of those groups (the PCI NIC group, 32 of the 42). The ISA DMA channel group is served on NT where the provider exists, after the PCI group is read; on Windows 95 it stays refused. The other-bus group (EISA, MCA, PCMCIA, five names) is a third class, answered as absent: the read names return `NDIS_STATUS_NOT_SUPPORTED` with no data, the attribute-memory names return zero bytes moved, each logged once per name; the host tests fix both answers. They are not counted among the refused names. A hosted miniport is classified by what it imports: one importing a refused name still loads, and its failure is then its own.

**Recommended (question 631): the PCI group served, the ISA DMA channel group on NT only, the other buses answered as absent.** The test subjects of question 588 import only PCI-group names (section 7); no provider exists for the other buses.

### 3.2 Resources

At start, the PDO's raw (bus-relative) and translated lists are kept in the adapter. `NdisMQueryAdapterResources` copies a bus-relative partial list into the miniport's buffer in the `NDIS_RESOURCE_LIST` shape with the size-probe convention; `NdisMRegisterInterrupt` and the map and port calls take bus-relative values and are translated through the translated list the host already holds. The lists are owned by the adapter from start to stop, released at halt, and rebuilt at a restart; a failed start releases them. `NdisMGetDeviceProperty` gives pointers to the adapter's own lists for its two outputs, valid until the host's release, which comes after `HaltHandler` returns (section 3.5), so a pointer a miniport kept is not used after its halt. `NdisMPciAssignResources` answers with the list the host already assigned, never a new assignment.

### 3.3 Interrupt

`NdisMRegisterInterrupt` (passive level, from the miniport's initialize) connects the hosted interrupt routine through the provider's `IoConnectInterrupt` at the translated vector, level and sharing mode. The shared and request-ISR rules are the NDIS 5 contract: a shared interrupt requires the shared flag and an ISR that says whether the source was its own; a private interrupt without the ISR request uses the miniport's disable handler. The service routine called at device level runs the miniport's ISR; when the ISR asks for deferred work, a per-adapter DPC is queued, and the DPC calls the miniport's `HandleInterrupt` at dispatch level under the adapter's serialization, inside the adapter's existing work loop, so a miniport that is serialized sees no concurrent entry (record 0030, section 3.9). `NdisMSynchronizeWithInterrupt` is `KeSynchronizeExecution` on the connected object and fails when none is connected. `NdisMDeregisterInterrupt` disconnects first (the provider's disconnect returns only when no ISR is running and none can start), marks the adapter's interrupt state closed so that no later request queues a DPC, then drains the queued and in-flight DPC, and only then returns. It is idempotent: a second call, from the miniport's own halt after the host's, finds the state closed and returns. Halt calls it for a miniport that did not, before `HaltHandler`, and a surprise removal does the same before the halt. During initialize the ISR may run (the NDIS contract permits it); a request for deferred work made then is latched in the adapter and the DPC is queued once when initialize returns; if initialize fails after the interrupt was connected, the host disconnects and drains as above before it releases anything. The translators' interrupt handlers stay NULL.

### 3.4 Memory and DMA

`NdisMMapIoSpace` and `NdisMUnmapIoSpace` call the providers' map and unmap, the unmap being a no-op the miniport may call on Windows 95 where the provider has no real one (the limit is stated here, not hidden). Shared memory is the provider's common buffer (cached or not as the miniport asked; on 95 the cache flag is ignored and that is recorded); the async form queues a work item and completes through the miniport's allocate-complete handler. Map registers are the DMA adapter's; `NdisMInitializeScatterGatherDma` obtains the scatter-gather path and the send path uses it for packets with more than one fragment where the miniport asked. The addressing width follows the miniport's declaration: 32 bits for a 32-bit master, 24 for one that declares none, as the providers already do.

### 3.5 Ordering and lifetime

- All entry points above run in the adapter's start and stop paths at passive level, except the ISR, the synchronize callback and the DPC, whose levels are the interrupt's and dispatch.
- Halt order (extending record 0043, section 5): the translator withdraws sends and receives; the interrupt is disconnected and the DPC drained; the miniport's halt is called; then shared memory, map registers, port ranges and mappings the miniport did not free are released by the host, logged by name, in the reverse order of their creation.
- A miniport's use of a name after halt is not possible: the adapter's tables are cleared before the release.

## 4. What changes, what stays

Changes (all in `src/ndis`): the 32 entry points of the PCI group of section 3.1 (and, on NT, the 5 channel names), the adapter's resource lists and its interrupt, DPC and registration state, the halt extension of section 3.5, `NdisMGetDeviceProperty`'s outputs, and the host tests. Stays: the USB path unchanged (a miniport that registers no hardware resources never meets this code), the translators, and the import allow lists (`scripts/imports/wkn*.allow`) as `WKNDIS.SYS` is held to the lists of each system's own kernel; a provider that needs a new kernel name there is raised in its owner's record.

## 5. Native drivers and the readings' subjects

For a hosted reading the native NDIS binding of the PCI function must be absent: on Windows 95 the devnode is bound to `*WDMKIT` by the rig's registry import, as the xHCI controllers' are, and PCnet's in-box driver on Windows 95 and NT 3.51 and 4.0 is thereby not installed; on NT the host matches by identifiers and no native service is installed for the function. Neither is a generic exclusion in the host; it is the rig's.

## 6. What waits for whom

The code of this record needs lane A's providers from record 0063, steps 2, 4 and 5: the real unmap and the cache type of the 95 memory provider, level-triggered shared interrupt behaviour on 95 (stated in `vxd_irq.c` and unmeasured for a NIC), and, outside this record's scope, a 95 slave DMA adapter, which is not asked for. The request goes to main with the section 3.4 limits; `src/ndis` starts with the parts that need none (resources, PCI slot data, ports, the interrupt entry points over a fake provider in host tests).

## 7. How it is tested

- **Host** (`src/qa`, the existing `wkndis_kern.c` kernel with a fake provider): each name's argument and status rules; the resource lists through start, failed start, stop and restart; the interrupt through connect, a shared and a private ISR, the DPC ordering, synchronize with and without a connected object, deregistration with a DPC in flight, halt of a miniport that registered and did not deregister; the release order of section 3.5; every refusal of section 3.1. Altered copies of each rule are caught (the pattern of `docs/testing/ndis-host.md`).
- **Guest** (task 6.14-R), the test subjects of question 588. QEMU's `e1000`, `rtl8139` and `pcnet` with XP-era drivers: Intel's `E1000325.sys` 8.10.3.0 (SHA-256 `b920d54e087c821f03db1f6c65f0ef2eca8b95a67cd881d49651056c1020ceae`), the Windows XP SP3 `RTL8139.SYS` (`dd0bdb2ab39a8a0a300b6d60fb6a7f5ba08c4db8f59e0a784fb763ea8ad72ab2`) and `PCNTPCI5.sys` (`3ccc2417bdc8072576a7d29c8762ebb86125786430bcdbbce825e3fa6442808d`), and the GPL-2.0 RLTKLAN 1.1 `2KXP` image (`i386/RLTKLAN.SYS`, `4c34f55823c54d5ae444c8ba7b59c62667c0a014fc692feedb3d8d37b46789a6`, from a local copy outside the repository). The Microsoft and Intel drivers are not redistributable here: they stay outside the tree, cited by hash, and are taken from the systems' media or the update catalog by the reader. Their hardware imports: the e1000 14 of the PCI group, the rtl8139 14, the pcnet 12 and RLTKLAN 11, all in section 3.1's served set. A probe miniport of this project's own (`WKHWTEST`, a test build only) calls every served name against QEMU's `edu` (interrupt, memory space, DMA in both directions) and `pci-testdev` (the I/O BAR) and logs each result, so that a name no subject driver calls is still read.
- Each reading: the guest's TCP/IP traffic through the system's own protocols (pings of 32, 982, 1472 and 8000 bytes), the interrupt count rising with traffic, an orderly shutdown with the halt called, and a removal where the host has one; on Windows 95 retail and OSR2 and NT 3.1, 3.50, 3.51 and 4.0. The package and driver SHA-256s are in every result.

## 8. Questions

631. **What is served** (task 6.14; section 3.1). (a) The PCI group, the ISA DMA channel group on NT only, and the other buses answered as absent; (b) all 42 names served, the other buses by new providers; (c) the PCI group alone. **Recommended: (a)**: it covers every subject, serves the one group with a provider on a single host, and invents no provider for buses no test machine has. **Decided** by the maintainers: (a) (maintainers: "Confirm all (Recommended)"), first taken under their standing instruction.
632. **Where the interrupt's deferred work runs** (section 3.3). (a) In a per-adapter DPC feeding the adapter's existing work loop, under its serialization; (b) from the ISR path directly at dispatch level in the provider; (c) in a thread. **Recommended: (a)**: it is the NDIS contract's model and reuses the loop whose ordering records 0030 and 0043 already fix. **Decided** by the maintainers: (a) (maintainers: "Confirm all (Recommended)"), first taken under their standing instruction.
633. **The test subjects and licences** (section 7). (a) The three XP-era drivers kept outside the repository and cited by hash, RLTKLAN and a probe miniport of this project's own beside them; (b) a probe miniport alone; (c) ship the XP drivers. **Recommended: (a)**: question 588 names them as subjects "where the licences allow", and their licences do not allow redistribution. **Decided** by the maintainers: (a) (maintainers: "Confirm all (Recommended)"), first taken under their standing instruction.

## 9. Open points

How a shared level-triggered NIC interrupt behaves on the two Windows 95 editions is not measured; it is the first guest reading after the code. The NDIS per-packet scatter-gather metadata and the legacy map register lifecycle are designed here only to the level of section 3.4 and are settled when the first miniport that uses them runs. The registered level (5.0 or 5.1) of each subject driver is read when it is loaded; import names alone do not give it.

## 10. NetCfgInstanceId (task 6.14)

An XP-era NDIS miniport reads the string value `NetCfgInstanceId` from its configuration at `MiniportInitialize` and fails if it is absent: the vendor `rtux86xp.sys` (RTL8157, `docs/testing/ndis-lan-readings.md` section 5) returned c0000001 from `InitializeHandler` until the INF wrote that value, then passed 10 of 10 on NT 4.0 with the real device. The system's network class installer writes it on Windows 2000 and XP; the host's own INF handling does not. The host supplies it: when a Net-class device's key lacks `NetCfgInstanceId` the host writes a GUID of the instance (a name made from the instance, stable across restarts, in the braces form NetCfg uses) into the device's configuration key before the miniport's `AddDevice`, and `NdisReadConfiguration` returns it as `NdisParameterString`. A value the INF already wrote is kept. WINUSB devices with a readable serial use the serial-derived key. When the serial key is unavailable, the PDO instance ID provides the per-attachment device key for INF settings and NDIS configuration, and the host skips GUID synthesis. The same applies to the other values NetCfg writes that XP-era drivers read; `NetCfgInstanceId` is the only one found so far, by reading, not by a list. The guest proof is the same real-device reading with the INF's added line removed.

The PCI configuration key uses the bus, device and function in the published
PCI key format. Earlier numeric discovery keys cannot be associated with a
specific function and are not reused. The host and the miniport open the same
configuration key, and the host derives the GUID from that key.

For WINUSB, the host reads the USB serial string through the attachment's
client interface and scopes it by vendor and product ID and, for composite
functions, by first interface number. A device without a readable serial
needs the controller and physical port path for its attachment. The WINUSB
client interface supplies an opaque attachment token. The separate topology
control request in WINUSB's NT source (winusbioc.h and ntinput.c) reports
device-table indices. The token-to-index mapping stays inside ntcli.c.
Until the provider exposes topology by attachment, the host leaves the
configuration key unavailable for these WINUSB devices.
