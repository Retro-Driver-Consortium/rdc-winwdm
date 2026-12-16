# 0110 - PCI NIC hosting in WKNDIS.SYS as built: what was served and what the NT 4.0 readings show

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** as built, for the NT 4.0 readings. Windows 95 retail and OSR2 and NT 3.1, 3.50 and 3.51 readings are owed (section 6). It amends record 0069, which stays the design. Replaced by record 0172: rdc-winwdm keeps only WDM and KMDF from v1.4.

## 1. What this record is

Record 0069 designed the hardware names a PCI network adapter's miniport calls. This record says what `src/ndis` now does for them, one defect the first guest reading found and its repair, the trace build that found it, and the readings so far.

## 2. What is served

`src/ndis/wkndishw.c` and `wkndisdma.c` hold the PCI group of record 0069 section 3.1, in four steps, each host-tested over the fake provider of `src/qa/wkndis_kern.c`:

- Resources: the start request's raw and translated lists are kept in the adapter and given back by `NdisMQueryAdapterResources`, `NdisMPciAssignResources` and `NdisMGetDeviceProperty`; slot data, port ranges (claimed inside an assigned BAR) and memory mapping.
- Interrupt: `NdisMRegisterInterrupt`, `NdisMDeregisterInterrupt` and `NdisMSynchronizeWithInterrupt` over `IoConnectInterrupt`, `IoDisconnectInterrupt` and `KeSynchronizeExecution`; the deferred work runs in the adapter's work loop (record 0069, question 632); the interrupt stays connected through the miniport's halt, which may mask the device through `NdisMSynchronizeWithInterrupt` and deregister it (NDIS 5.1 MiniportHalt), and the host disconnects it after the halt returns if the miniport did not: first, with the interrupt lock held, the interrupt routine stops entering the miniport, and the disconnect then touches only the host's own state. The miniport must quiesce its NIC and deregister before it releases storage its ISR uses (NDIS 5.1 MiniportHalt); the host's fallback is for a device already quiesced, and it calls no `DisableInterruptHandler` after the halt. A `HandleInterrupt` already running finishes before the halt starts, and none is started beside it (section 3.1).
- Shared memory, map registers, buffer mapping, scatter-gather and, on NT, slave DMA channels; what a miniport did not free is released after its halt.
- The other buses (EISA, MCA, PCMCIA) answer as absent.

The allow-list `scripts/imports/wkndis.sys.allow` gains the 15 provider names these calls use; the XP gate receipts (`docs/testing/wdm-120-surface`) follow it.

The new imports come from this work, not from a later change. The Windows 95 provider binds `HalGetBusDataByOffset` and `HalSetBusDataByOffset` (`src/kernel/vxd_pci.c`, record 0065), so a hosted miniport's slot reads and writes resolve on 95 retail and OSR2. The XP readiness manifests (`xp-step13-full.csv`) still class `HalGetBusDataByOffset` as legacy-partial on 95 retail and OSR2, pending the exact PCI transfer behaviour of record 0063, so `wkndis.sys` shows one projected readiness loss there (default 1, projected 0); it is the provider's partial state, shared with the controller drivers, not a WKNDIS defect, and no default binding is lost. It closes when the 95 provider becomes exact for the name.

## 3. The reset defect

A miniport's passive reset worker may deregister its interrupt and register a new one before it completes the reset (the vendor RTL8139 miniport does). The host accepted a registration only while the adapter was initializing, so the second one was refused and the adapter reset about every 4 to 5 seconds and no unicast packet left the guest: on NT 4.0 the first reading passed DHCP and one ARP exchange and no ping (0 echo requests on the wire). The host now accepts a registration made while a reset is running on a started adapter, using the resource assignment already in force; interrupt work signalled while it connects waits until the new interrupt object is published and is then queued in the adapter's loop. The first reading is the only one that ran without the repair.

The reset may also be the address read's time-out, while the adapter is still initializing (the permanent-address read that follows InitializeHandler, question 261). What decides the path is whether InitializeHandler has returned, not the adapter's phase: once it has, a registration made while a reset runs takes the reset path above and makes its own handoff, so interrupt work signalled during that connect reaches HandleInterrupt before the start completes; a registration outside a running reset is refused. Host case `pci-reset-in-address-read`.

### 3.1 Surprise removal

At a surprise removal the interrupt stays connected through the 5.1 miniport's notification and the drain of its operations, unless the miniport deregisters it earlier, so a completion its ISR latched or its HandleInterrupt has queued still arrives. The device is gone, so a send the miniport still holds may never complete: once nothing but such sends is outstanding and no interrupt work is queued, latched or running, for one hang period with no send completing, the host retires them as a reset abandons sends. When the loop takes the retirement it holds the adapter's lock and then the interrupt lock (that order everywhere; no interrupt-side path takes the adapter's lock, and a miniport's synchronize function runs at device IRQL, where no spin lock of the host may be taken), and inside that synchronized step decides and detaches the miniport's whole send list in constant time: no interrupt routine is then between its entry and the publication of its deferred work, and none starts before the sends have left the miniport's list. After the step, still under the adapter's lock, the detached list is partitioned: completed sends go back, in order, the others to the abandoned list. If interrupt work is pending (a DPC reference, a latched request, the interrupt item queued or running) or the connection is closing, nothing is retired and the hang period starts again. The detach and the partition happen under one hold of the adapter's lock, so the miniport's completion, which takes that lock, always finds each send in one of the two lists; it is told aborted to its instance, and a completion that arrives meanwhile only marks the record, which is freed once that callback returns; otherwise the record and packet are kept until the halt, so that nothing the miniport may still touch is freed before it is halted. Then the halt, with the interrupt connected as above. Host cases `pci-surprise-drain`, `pci-retire-interrupt`, `pci-retire-callback`, `pci-retire-isr`, `pci-retire-after-quiet`, `pci-retire-deregistered`, `pci-deregister-twice`, `pci-halt-after-handle` and `pci-halt-frees-context`.

## 4. The trace build

Building with `WK_PCI_TRACE=1` (`src/installer/build_msvc.py`, `WKN_PCI_TRACE`) logs each interrupt service routine and deferred call, each hang check and its result, each reset's cause, start, return and end, each set request and timer run, and each send given and finished. The default build has none of it.

The lines go to a ring of the last 256 records, printed when the miniport's hang check answers TRUE. A record keeps its format and exactly the arguments that format names, at most six, each read as its conversion reads it, and is published by a commit marker written last; the dump prints only committed records, formats each one itself and prints it whole, and counts records still being written or already overwritten. A writer held between reserving its index and taking its slot, while the ring goes round, finds a newer record committed there and drops its own; records are ordered by their index modulo 2^32, with a separate committed flag, so this holds across the rollover of the index. A line with more arguments (the interrupt connect line) is printed at once and never kept in the ring. The hang dump reads device registers only of an RTL8139 (PCI 10EC:8139) whose ID, I/O decode and BAR 0, read again from its configuration space at the dump, name a port range of the start assignment of at least its 256 register ports, through that range's translated counterpart, with no hosted configuration write between that check and the last register read (a write waits for them; the lines are printed after), and reads ring words only inside the shared memory that holds the device's ring base (RBSTART) and the whole ring its receive configuration names (RCR); it reads no vendor context. Host cases `pci-trace-record`, `pci-trace-long`, `pci-trace-commit`, `pci-trace-stale`, `pci-trace-rollover` and `pci-trace-device` run in the trace build of the host test.

The trace readings of section 5 ran on earlier trace builds, before the ring and the dump took this form; each is named there by its hash.

## 5. Readings

NT 4.0 (QEMU, one NIC per boot, the vendor miniport hosted by WDMHOST, the network card WKNDIS3, DHCP, then pings of 32, 982, 1472 and 8000 bytes, 900 in all, through the system's own TCP/IP), each against the QEMU user network. "Stock" is the maintainers' QEMU 11.1.2 build without the branch of section 5.1; "repaired" is that branch. Echo counts are the wire captures' ICMP echo requests and replies.

| Run | NIC, miniport, QEMU | WKNDIS.SYS: build, commit | Result |
|---|---|---|---|
| nt4-pci-rtl8139-1 | rtl8139 (10EC:8139), LWRTL.SYS, stock | default, 0803a87d (before the reset repair) | 11 of 15; 0 echo requests on the wire |
| nt4-pci-rtl8139-k1 | rtl8139, LWRTL.SYS, stock | default, 1191711f | 11 of 15; 0 echo requests; the adapter re-initialised about 300 times |
| nt4-pci-rtl8139-trace-k1 | rtl8139, LWRTL.SYS, stock | trace, 1191711f | 14 of 15; 899 of 900 (the first of the 32-byte series never on the wire) |
| nt4-pci-rtl8139-trace-k5c | rtl8139, LWRTL.SYS, stock | trace, 99e6e875 | 14 of 15; 899 of 900 |
| nt4-pci-rtl8139-qrcr-q4 | rtl8139, LWRTL.SYS, repaired | default, 1191711f | 15 of 15; 900 of 900; no reset in the log |
| nt4-pci-rtl8139-trace-qrcr-q4 | rtl8139, LWRTL.SYS, repaired | trace, 99e6e875 | 15 of 15; 900 of 900; no reset line |
| nt4-pci-pcnet-k1 | pcnet (1022:2000), LWAMD.SYS, stock | default, 1191711f | 15 of 15; 900 of 900 |
| nt4-pci-e1000-k1 | e1000 (8086:100E), LWINTEL.SYS, stock | default, 1191711f | 15 of 15; 900 of 900 |
| nt4-pci-ne2k_pci-k1 | ne2k_pci (10EC:8029), LWRTL.SYS, stock | the kit of 1191711f, as the two above | 15 of 15; 900 of 900, from the runner's log: its result file stayed on the runner, so its package hashes are not in the kept evidence |

SHA-256 of what the archived result files name (every run in the table except nt4-pci-ne2k_pci-k1):

- WKNDIS.SYS: 0803a87d default c73e56cda87b2509dbd40a127d5188a720da1be20d962591613230b1e4ac20fc; 1191711f default 4acd78d3e1d0730015386ed77ae8880873d5882d021e3defd57bd4775056662e; 1191711f trace ebaa56e1e5c460bf823d22588f8a1c673b6155fdc145d7afc14b061bd112119d; 99e6e875 trace 042df4638251ccd355274d7d52dfd992aeab925afccfefaeeb122560c1c305a2.
- WKNDIS3.SYS and WKNDIS31.SYS: run nt4-pci-rtl8139-1 69495bd56bd0e46abd214f094148784ac8191e1b515f1bd1f2cb2f1b12828064 and 7f6b551033a06ff140f31b5913efe7b00eec7fb74199ce92f0f8801bfdc9eb22; the other archived runs 4cf600282690e3829ab2ca7ac70c1b259715e40de60b4e69fc163f640705f67b and bebc909993a5a86794a1b39d333d2e21a49d96cdf6259b78539840bf45912a5d.
- Every archived run: WDMHOST.SYS 198d10ee22caceed2adad8db553c3821abc9ed8b317053e72b9aaacd98e87ba8, HOSTCTL.EXE 56dbf1c65a43bfd68a87498e50013894739ca5e388e7e29272813efe1da5274e, OEMSETUP.INF b48940cf2762492166b5d609225e0ce141843e2f722c8f71fca2d6ba6872b7f0.
- Vendor miniports: LWRTL.SYS e3cabfc159228c4e3a504b0e55e0b33b1301cc89ebd01c387b5e92dd08ab1c1d (LWRTL.INF 015e4accafc2de04495efae88e28d05f48069c5249d2d2a166ce96f5d62b0d5c); LWAMD.SYS 88ac9c169d6f4646b93f1d15851035738387b433478e93ff678062b4a79519d4; LWINTEL.SYS e568c44f3fc32ac1638c8b09bd4236a796696704b9ae2fb141915358cace88ba. The vendor drivers are kept outside the repository (record 0069, question 633).
- The repaired QEMU (section 5.1): `qemu-system-i386.exe` d0705c25a8d6e5d1a257d72e40f4748291a7ef8749383b53674f0a6a88183dbf.

Earlier trace readings of pcnet, e1000 and ne2k_pci, on a trace build of 91644e15, are not used: their package hashes were not kept. For a PCI NIC the rig's unplug step is a pause; it shows no halt and no release of resources.

### 5.1 The RTL8139 stall: consistent with a QEMU model deviation

On stock QEMU the RTL8139 leg stalls: a send returns RESOURCES with no interrupt, the hang check fires and the miniport is reset. In run nt4-pci-rtl8139-trace-k5c the log shows the interrupt service routine, the deferred call and HandleInterrupt before the hang, and no set request in between; the hang dump of that earlier trace build (CR=0c, CAPR=fff0, CBR=0048, IMR=0, ISR=0, RCR=f78e) shows the receive ring's first header, at offset zero, valid (ROK, receive length 0x44, which counts the frame with its 4-byte CRC: a 64-byte ARP reply; the RTL8139 stores its 4-byte receive header, status and length, ahead of the frame, outside that count) and unconsumed.

QEMU's `rtl8139_RxConfig_write` resets the ring pointers (`rtl8139_reset_rxring`) on every write to RCR. Linux's 8139too driver rewrites RxConfig at run time from `__set_rx_mode` ("We can safely update without stopping the chip"), which supports a real RTL8139 keeping its ring pointers across such a write. The vendor miniport (LANWIN `backend_rtl8139.c`) writes RCR from its own receive-mode routine. The leading explanation is that such a write, after a frame was consumed, restarted the model's ring at 0 while the miniport's read offset stayed where it was, and the miniport refused the next header. The readings do not establish it: no capture shows an RCR write after receiving began, or the miniport's offset against the ring. A write or recovery path inside the miniport remains possible, and the host case `pci-interrupt-during` (an interrupt raised inside a send or inside HandleInterrupt, masked or open, which passes on its parent commit too) covers that host path with a fake device, not the host's timing or DMA on QEMU. The trigger is not isolated. No host change was made for it.

The repaired model is a QEMU branch `rtl8139-rcr` (commit f7c1de2, from the maintainers' models branch) of the QEMU build kept by the maintainers: an RCR write keeps the ring pointers unless the ring length changes, and the device property `x-rcr-resets-ring=on` restores the old behaviour. The build used is QEMU 11.1.2 with commit f7c1de2 (and an install-script change that does not touch the model), `qemu-system-i386.exe` SHA-256 d0705c25a8d6e5d1a257d72e40f4748291a7ef8749383b53674f0a6a88183dbf. The branch is not pushed. On that build the two recorded rtl8139 runs, nt4-pci-rtl8139-qrcr-q4 and nt4-pci-rtl8139-trace-qrcr-q4, each passed 15 of 15 with 900 echo requests and 900 replies and showed no stall: consistent with the model deviation.

To make the cause definitive: both settings of `x-rcr-resets-ring` on the same exe and the same kit, with each RCR write logged together with CAPR and CBR before and after, the miniport's offset and the header it refused.

## 6. What is owed

The RTL8139 legs on the default build of the last commit and on its trace build, on the repaired model, and the pcnet and e1000 legs on the default build of the last commit; the comparison of section 5.1 if the cause is to be stated as definitive. Windows 95 retail and OSR2 readings (the devnode bound to `*WDMKIT`, record 0069 section 5), NT 3.1, 3.50 and 3.51 readings, an orderly shutdown and a removal reading that shows the halt and the release of resources.
