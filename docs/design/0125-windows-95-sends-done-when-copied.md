# 0125 - Windows 95: each send completed to the system once the host holds its copy

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed, an independent review agreeing (`AGENTS.md`, "How work is done": the blanket decision). Its question (995) is decided by the recommended option under the maintainers' standing instruction and recorded as delegated, not as the maintainers' pick. It amends record 0030, section 3.7 ("`WKNDIS95.SYS`, the Windows 95 build": the sends, the halt and the count of imports), and leaves record 0061's receive batches as they are. Replaced by record 0172: rdc-winwdm keeps only WDM and KMDF from v1.4.

**Roadmap:** tasks 6.33 and 6.33-R in `docs/roadmap.md` (question block 995 to 999, of which 995 is used).

## 1. What this record is

On Windows 95, retail and OSR2, route A with an NDIS 6 PCI driver (`E1G60I32.SYS` through `WKNDIS6.SYS`, `WKNDIS.SYS` and `WKNDIS95.SYS`, record 0120) answered every ping of 32, 982 and 1472 bytes and none of 8000 bytes; the NDIS 5 control on the same QEMU `e1000` answered all of them (`docs/testing/ndis6-pci.md`, "Windows 95 OSR2 and retail"). Record 0120 left the cause open. This record gives the cause, from emulator traces, and changes how `WKNDIS95.SYS` completes the system's sends so that the order in which a hosted miniport completes its sends and indicates its receives no longer decides when the system gets its packets back.

## 2. What was read

Emulator readings, each single, on the second machine, by the PCI rig of record 0120 with a diagnostic copy of `WKNDIS95.SYS` that writes a line to QEMU's debug port (`0E9h`) at each send it is given, each host `SendDone`, each `NdisMSendComplete`, each frame received and indicated, each receive completion and each pass of its timer; never built for a release. The images otherwise are v1.3's (`b22fc4c7`).

- **The wire.** QEMU's capture of the guest's NIC (`filter-dump`), compared by IP identification and offset: every 8000-byte echo request leaves as six fragments with a good ICMP checksum when reassembled, and every reply comes back as six fragments with a good checksum. The translator received and indicated all six of every reply, each byte-identical to the wire (job `wkn95pick-rxtrace-w95osr2-basic-1`, 30 replies, none differing, none dropped). So the loss is inside the guest, above the translator's indication, and not QEMU's: the `usb-rtl8157` model's cut of long EHCI transfers (record of `wt/n6bigping`, `docs/testing/ndis6-big-ping.md` there) is another device on another route and does not touch a PCI `e1000` or transfers of this size.
- **The order of sends and receives** (jobs `w95big-tr-w95osr2-basic-1` and `w95big-tr-w95osr2-ctl-1`, OSR2). With the NDIS 5 control, the six request fragments are sent, the host's six `SendDone`s come, the six reply fragments arrive, and the next pass gives the system its six send completions and then indicates the six fragments. With the NDIS 6 driver, the six reply fragments arrive before the host's six `SendDone`s: the driver indicates the receives of an interrupt before it completes its sends. The translator's queue is in arrival order, so the six reply fragments were indicated to the system while all six request fragments were still the translator's, and only then were the sends completed. Single-frame pings show the same order with one send held, and pass.
- **What the system does with that.** With the six request fragments not yet given back, no 8000-byte reply was answered: 0 of 30 in the traced NDIS 6 leg, as in record 0120's untraced readings; in all 30 of its exchanges the count of sends the translator held was 6 at each reply fragment's indication, and 0 in all 30 of the control's. Why Windows 95's IP (`VIP.386`) then drops the reply was not read on this route. On the USB route, issue 0002 read `VIP.386` discarding reply fragments after its net heap gave it no block (`IFSMgr_GetHeap` returning zero), the reason for those zero returns left inferred there.

So the cause is the translator's send model: it held each of the system's packets until the hosted miniport completed the host's copy, although the host copies the frame before its `Send` returns (`src/ndis/wkndisif.h`: "One frame, copied before the call returns"). Which order a miniport chooses between its receives and its send completions is its own; NDIS 6 allows either.

## 3. The design

- **A send is done for the system when the host has its copy** (question 995). `WKNDIS95.SYS`'s send handler gives the frame to the host and, when the host answers it pending, returns `NDIS_STATUS_SUCCESS`: the system's NDIS completes the packet to the protocol at once and its buffers go back before anything else happens. This is the NT translators' rule (record 0030, section 3.7a, question 275), and the host's contract allows it.
- **The bound stays.** The translator counts the sends the host holds, under its lock, from before the call into the host until the host's `SendDone`, which takes one off the count at once (also when it comes before the host's `Send` has returned; the host gives one `SendDone` for each send it answered pending and none for one it answered with a final status, `src/ndis/wkndisif.h`) and queues nothing. At 64 held, the next send is answered `NDIS_STATUS_RESOURCES`; a `SendDone` after it sets the timer if it is not set and no pass is running (a running pass sets it again itself, since the refusal with room is pending work), and the pass tells the system by `NdisMSendResourcesAvailable`, as before. With no send event left, the event queue holds frames, statuses, request and reset completions only, and is sized for those (32 entries). A send the host refuses at once is failed, its place given back, as before. The host keeps its own queue of sends with no fixed bound; it refuses a send at once only when it cannot allocate its copy, when the frame is empty or longer than it takes, or when the adapter is not ready or is withdrawn (`hostSendBound`, `src/ndis/wkndis.c`), so the translator's 64 is the bound a running adapter's system meets.
- **What a late failure means.** A send the miniport fails after the host took it is not reported to the system, which counted it sent; this is the NT translators' rule too, and what an adapter that has taken a frame into its own buffer does.
- **The halt.** The host may still hold copies of sends at the halt, but no send of the system is left to complete, so the halt no longer completes failed sends (question 270's answer has nothing left to act on) and releases the claim with `Release`, after which the host gives no `SendDone` (`src/ndis/wkndisif.h`); the queued completions, frames and statuses are given as before.
- **Unchanged:** the receive path and its batches of two (record 0061), the timer rules and the rest of the halt's (records 0061 and 0091, question 285), the requests and resets, the host and every other translator. `NdisMSendComplete` is no longer called, and leaves the image's imports (22 names of `NDIS.SYS`).

## 4. How it is tested

**Host tests** (`src/qa/wkn95_test.c`, both builds of it), failing on the parent commit:

- `sendsDoneBeforeReplies`: six sends, six frames arriving, then the host's six `SendDone`s, the order the NDIS 6 driver gives; every send is answered with success and the system is given no completion at all, its first event the first frame.
- `sends`: success at once; the host's completions, out of order and one failed, give the system nothing and set no timer; 64 held, the next refused for resources, `NdisMSendResourcesAvailable` once one is done, and again after the place is used and freed; a send the host refuses at once (resources, adapter removed, failure) failed, its place given back (64 accepted afterwards); a host whose `SendDone` comes before its `Send` returns never runs short of room (100 sends); two bursts of 64 completions after refusals, with no pass between, leave the event queue free for a frame that follows (this fails on an earlier form of the branch that queued a wake per completion); a `SendDone` inside the host's `Send` while a refusal is pending sets the timer no second time, and the system is told of room once.
- `receiveBatches` and `halting`: the same orders as before without the send completions; the halt gives no send completion, only what is queued, and does not use the release that returns a status for sends; a send refused for room and a place freed just before the halt: the halt tells the system nothing more.

**Builds:** the `ndis` group with MSVC 6.0; `scripts/check-imports.py` on `WKNDIS95.SYS` against its list, `NdisMSendComplete` removed from it.

**Readings** (task 6.33-R), emulator readings on the second machine:

- route A PCI, record 0120's rig and steps, the 8000-byte pings judged like the others (every reply): `E1G60I32.SYS` on OSR2 and on retail, two adapters on one IRQ on OSR2, and the NDIS 5 control on OSR2;
- route A USB, the rig of issue 0002 (`usb-net` with the hosted CDC-ECM miniport `rdcutnet.sys`): OSR2 and retail with this change, and OSR2 with v1.3's translator as the baseline.

The results are in `docs/testing/ndis6-pci.md` and issue 0002.

## 5. Limits

- The traces show the order of events and the pings' result; what inside `VIP.386` drops the reply while the six request fragments are held was not read on the PCI route (issue 0002 read zero heap returns on the USB route, their reason inferred).
- A real Windows 95 machine was not read.

## 6. Questions

995. **When the Windows 95 translator completes a send to the system** (this record, section 3). (a) Once the host holds its copy, the send answered with success at once, a count of 64 held bounding them; (b) as before, when the miniport completes the copy, with the drain giving queued send completions before queued frames; (c) as before. **Recommended: (a)**: the host copies every frame before `Send` returns, the NT translators already answer so (question 275), and it holds whatever order a miniport completes in, where (b) helps only when the miniport's completions come before the drain runs. **Decided** under the maintainers' standing instruction: (a); delegated.
