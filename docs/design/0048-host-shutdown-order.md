# 0048 - Flush hosted storage before stopping its controller

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed by independent design review under the maintainers' blanket decision. Roadmap questions 541 to 543 and 550 to 551 are open.

## 1. Diagnosis

In the single NT 4.0 UHCI emulator reading `bm2-sys-nt40-uhci-r2`, both starts booted from USB, but the file written before restart was absent on the second start. The UHCI trace shows shutdown power dispatched to the hosted mass-storage device and root hub, then the controller stopping and removing the USB device, then failed SCSI WRITE(10) requests. The traces support early teardown as the cause. A reading with the fix is owed.

`hmain.c` registers the control device with `IoRegisterShutdownNotification`. Its original `IRP_MJ_SHUTDOWN` dispatch signaled shutdown events, powered down the hosted stacks and saved the log. The first proposal added a separate controller pass that no supported NT host could call. `hbus.c` already used post-order within each tree. That ordered hosted devices without establishing when the native file systems would finish. Shutdown is independent of driver unload. The host has no unload callback and its fabricated driver objects start with a null unload callback.

The boot-start path in record 0035 brings up the hosted USB mass-storage function before NT's own disk class looks for its SCSI port. The file system's final writes and flush reach NT's disk class and the hosted storage function's SCSI port. The hosted port acknowledges `SRB_FUNCTION_FLUSH` and `SRB_FUNCTION_SHUTDOWN` without issuing a media command (`rdc-usb-class-drivers` at `efa37e9a170d756a91887a9a85b3355e33e59335`, `src/basic/storage/rdcumsnp.c`). Neither acknowledgement establishes a post-flush phase for the host. The host's synthetic power IRP is a separate path. Inserting a delay, changing registration order or trying to flush the disk from the host's early callback gives no guarantee that the native file system and class have finished.

## 2. Native shutdown ordering

The NT 3.1, 3.5, 3.51 and 4.0 kernel images identified in [the test record](../testing/host-shutdown-order.md) insert ordinary registrations at the head of one list. The shutdown routine drains that same end, newest registration first, sending `IRP_MJ_SHUTDOWN` and waiting for pending requests. This is phase 0. The system caller then invokes phase 1, which sends and waits for shutdown on the separate file-system list. A second ordinary registration changes order only within phase 0. Forwarding shutdown to a hosted disk and waiting in phase 0 would still leave the file systems' final writes ahead.

The same kernel export directories, including NT 4.0 SP6a UP and MP, carry `IoRegisterShutdownNotification` and `IoUnregisterShutdownNotification`. None carry `IoRegisterLastChanceShutdownNotification`. The ordinary registration is in `scripts/imports/wdmhost.sys.allow`. Neither registration is an override or fallback in the host's resolution tables. The last-chance name appears in `scripts/imports/systems/w2k-rtm/ntoskrnl.exp`. Microsoft's [last-chance notification reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-ioregisterlastchanceshutdownnotification) gives Windows 2000 as its floor and places the notice after file-system flush.

## 3. Caller and rule

On NT 3.1 to 4.0 there is no verified caller for a separate hosted controller power pass. Leave the hosted transport available through native storage shutdown and platform reset. The ordinary WDMHOST control-device dispatch still schedules the existing shutdown event signaling and saved log, once. Claim that work atomically before scheduling it, so a duplicate notice cannot queue a second worker even when the first is still running or its caller has timed out.

The native shutdown and flush path stays in charge of storage I/O. WDMHOST sends no synthetic shutdown or shutdown power IRPs to the hosted stacks and does no controller firmware hand-back on this path. Remove the orphaned power pass. A disk that stops answering can leave I/O outstanding, so a timeout supplies no permission to stop its transport. No import or fallback resolver is added.

Any future host-generated controller power pass requires independent evidence of a post-flush caller and a dispatch path safe at that point. Firmware hand-back on restart remains a guest reading.

## 4. Tests

Run the host test for the ordinary notice's one-shot decision, including a repeated notice while work is outstanding and after the first caller has timed out. Verify the legacy notification path has no controller stop after either completed or unanswered storage work. The once-only late-power cases require a post-flush caller and do not apply to the legacy fallback.

For the guest reading, repeat the two-start write on an NT 4.0 UHCI USB system disk and verify the file contents after reboot. Read the shutdown trace for native disk-class flush and continued controller service. Repeat on NT 3.1, 3.5 and 3.51 and exercise restart with firmware hand-back omitted.
