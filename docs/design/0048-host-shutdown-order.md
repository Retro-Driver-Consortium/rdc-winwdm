# 0048 - Keep hosted storage live and notify other stacks early

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"; (maintainers: "Yes, covers rdc-winwdm (Recommended)"), roadmap question 11), an independent review agreeing with it and with questions 541 to 543 and 550 to 551 (`docs/roadmap.md`, "Open questions"). The recommended options are decided under the maintainers' standing instruction and recorded as delegated.

**Changes:** record 0003 section 3.6 (the NT shutdown walk), record 0038 section 4 (the NT shutdown sentence), and record 0043 section 3.2 (which NT stacks receive shutdown power).

## 1. Diagnosis

In the single NT 4.0 UHCI emulator reading `bm2-sys-nt40-uhci-r2`, both starts booted from USB, but the file written before restart was absent on the second start. The UHCI trace shows shutdown power dispatched to the hosted mass-storage device and root hub, then the controller stopping and removing the USB device, then failed SCSI WRITE(10) requests. The traces support early teardown as the cause. A reading with the fix is owed.

`hmain.c` registers the control device with `IoRegisterShutdownNotification`. Its original `IRP_MJ_SHUTDOWN` dispatch signaled shutdown events, powered down the hosted stacks and saved the log. The first proposal added a separate controller pass that no supported NT host could call. `hbus.c` already used post-order within each tree. That ordered hosted devices without establishing when the native file systems would finish. Shutdown is independent of driver unload. The host has no unload callback and its fabricated driver objects start with a null unload callback.

The boot-start path in record 0035 brings up the hosted USB mass-storage function before NT's own disk class looks for its SCSI port. The file system's final writes and flush reach NT's disk class and the hosted storage function's SCSI port. The hosted port acknowledges `SRB_FUNCTION_FLUSH` and `SRB_FUNCTION_SHUTDOWN` without issuing a media command (`rdc-usb-class-drivers` at `efa37e9a170d756a91887a9a85b3355e33e59335`, `src/basic/storage/rdcumsnp.c`). Neither acknowledgement establishes a post-flush phase for the host. The host's synthetic power IRP is a separate path. Inserting a delay, changing registration order or trying to flush the disk from the host's early callback gives no guarantee that the native file system and class have finished.

## 2. Native shutdown ordering

The NT 3.1, 3.5, 3.51 and 4.0 kernel images identified in [the test record](../testing/host-shutdown-order.md) insert ordinary registrations at the head of one list. The shutdown routine drains that same end, newest registration first, sending `IRP_MJ_SHUTDOWN` and waiting for pending requests. This is phase 0. The system caller then invokes phase 1, which sends and waits for shutdown on the separate file-system list. A second ordinary registration changes order only within phase 0. Forwarding shutdown to a hosted disk and waiting in phase 0 would still leave the file systems' final writes ahead.

The same kernel export directories, including NT 4.0 SP6a UP and MP, carry `IoRegisterShutdownNotification` and `IoUnregisterShutdownNotification`. None carry `IoRegisterLastChanceShutdownNotification`. The ordinary registration is in `scripts/imports/wdmhost.sys.allow`. Neither registration is an override or fallback in the host's resolution tables. The last-chance name appears in `scripts/imports/systems/w2k-rtm/ntoskrnl.exp`. Microsoft's [last-chance notification reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-ioregisterlastchanceshutdownnotification) gives Windows 2000 as its floor and places the notice after file-system flush.

## 3. Caller and rule

The ordinary WDMHOST control-device notice claims its work atomically before
queueing the worker. The worker signals shutdown events, runs a targeted power
pass and saves the log. The caller waits at most 120 seconds. The pass can
continue into phase 1 after that wait expires. A second notice cannot queue
another worker.

A node is a storage node if either ID list contains `USB\Class_08` with
an optional subclass and protocol suffix, matched without regard to case.
The host supplies these compatible IDs for WINUSB PDOs in `hpnp.c` and
queries both lists on hosted bus children. A composite interface can carry
the class ID on a child node.

An object in the attached stack, including the PDO, also identifies storage
if it has type `FILE_DEVICE_MASS_STORAGE`, `FILE_DEVICE_DISK`,
`FILE_DEVICE_CD_ROM` or `FILE_DEVICE_TAPE` (Windows 2000 DDK
`inc/ddk/ntddk.h`, DeviceType declaration and type definitions). A hosted
driver that successfully creates a `FILE_DEVICE_CONTROLLER` named
`\Device\ScsiPort*` or the record 0035 provider device
`\Device\WdmHostImages` records a storage role for the rest of that
system start. Protect nodes using that driver as a function driver or
filter, including drivers found on the attached stack above the PDO.
This driver-wide rule covers a shared port created before any node exists
and keeps protection if a boot device object is later deleted. For example,
`rdcumsnp.c` at the commit in section 1 makes a shared SCSI port in
DriverEntry, outside the PDO's attached chain.

The native `rdcuboot.sys` image provider
(`rdc-usb-windows`, commit `94023517290cdbd407939fa3df7c2811776a11fe`,
`src/ntboot/rdcuboot.c`, SHA-256
`e15efe9ee462ca8952c6af59b3eb3d8579314d957a94e8095d539ba6da83cdd7`)
offers images and arranges for NT's disk class to scan. Record 0035
passes image names and a request to start drivers. It carries no disk
node identity. The hosted boot disk's USB class, SCSI port or attached
device type identifies its storage path.

Protect each storage node, every ancestor on which it depends, and every
descendant below the storage node. A storage node's siblings are eligible.
In particular, a NIC sharing a controller with a disk is told and their
controller stays live. A NIC and controller in a storage-free tree are both
told, NIC first.

For each eligible started node, send a system `IRP_MJ_POWER` /
`IRP_MN_SET_POWER` for `PowerSystemShutdown` with `PowerActionShutdown`,
children first, with the existing 10-second per-request bound. WKNDIS
uses it to call the miniport shutdown handler as in record 0043 section 3.2.
If a request fails or goes unanswered, keep its ancestors available and
continue through independent branches. A driver with no power handler
counts as finished. The pass is skipped if it cannot take the PnP lock in
10 seconds. The native file system and disk class retain their own shutdown
and flush path. The NT host adds no synthetic storage shutdown, controller
firmware hand-back, import or fallback resolver.

No supported NT 3.1 to 4.0 host exposes a reachable post-phase-1 caller, so
there is no cheap point after the flush to stop the controller schedule,
disable bus mastering or mask its interrupts. Keeping the storage transport
live through the HAL reset on restart can leave in-flight bus-master DMA
writing memory across reset and BIOS POST, and interrupts can arrive after
the HAL resets. This record accepts that exposure pending a real-machine
restart reading. It relies on successful native flush leaving the storage
work quiescent and on restart firmware retaking the controller. Neither
guarantees containment of outstanding DMA or interrupts. Record 0038's
containment at the reachable Windows 95 exit is unaffected.

## 4. Tests

The host test exercises the one-shot claim and storage predicates. It
supplies IDs and flags for attached storage types and driver storage roles
directly to the storage predicate. It runs the production shutdown walk
with a fake dispatch and checks which nodes are told and in what order.
The cases cover a composite parent with a mass-storage child and a CDC-ECM
sibling, storage-free controllers, nested hubs, descendants of a storage
node, and ancestor protection after an unanswered request. The host test
does not exercise fact gathering in `shutdownStorage` or the
`IoCreateDevice` role hook. The source entry check verifies that the ordinary
dispatch claims the work before queueing it and that the worker calls the
shutdown pass.

For the guest reading, repeat the two-start write on an NT 4.0 UHCI USB
system disk and verify the file contents after reboot. Read the shutdown
trace for native disk-class flush and continued controller service. Repeat on
NT 3.1, 3.5 and 3.51. Task 6.10-R owes a reading of the miniport shutdown
handler, including a NIC on a controller shared with storage. A real-machine
warm restart from hosted USB storage is also owed. Check firmware retake
without host hand-back through HAL reset and BIOS POST, including residual
DMA or interrupts and the contents of the rebooted disk.

For the xHCI reading, start with a rebuilt WDMHOST and capture its
installed hash. The historical all-stack image in the topology package
halted the controller during the ordinary notice. Read a disk behind
each of the high-speed and SuperSpeed hubs and a disk on the root port
during one shutdown. Check the native writes and downstream flush,
and compare all three backing images after exit. See the
[xHCI package and topology record](../testing/host-shutdown-order.md#nt-40-xhci-package-and-topology).
