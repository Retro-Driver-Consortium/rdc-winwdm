# 0048 - Flush hosted storage before stopping its controller

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed; an independent review is to agree it under the maintainers' blanket decision. Roadmap questions 541 to 543 are open.

## 1. Diagnosis

In the single NT 4.0 UHCI emulator reading `bm2-sys-nt40-uhci-r2`, both starts booted from USB, but the file written before restart was absent on the second start. The UHCI trace shows shutdown power dispatched to the hosted mass-storage device and root hub, then the controller stopping and removing the USB device, then failed SCSI WRITE(10) requests. The traces support early teardown as the cause. A reading with the fix is owed.

`hmain.c` registers the control device with `IoRegisterShutdownNotification`. Before this change, its `IRP_MJ_SHUTDOWN` dispatch signaled shutdown events, powered down the hosted stacks and saved the log. `hbus.c` already used post-order within each tree. That ordered hosted devices without establishing when the native file systems would finish. Shutdown is independent of driver unload. The host has no unload callback and its fabricated driver objects start with a null unload callback.

The boot-start path in record 0035 brings up the hosted USB mass-storage function before NT's own disk class looks for its SCSI port. The file system's final writes and flush reach NT's disk class and the hosted storage function's SCSI port. The hosted port acknowledges `SRB_FUNCTION_FLUSH` and `SRB_FUNCTION_SHUTDOWN` without issuing a media command (`rdc-usb-class-drivers` at `efa37e9a170d756a91887a9a85b3355e33e59335`, `src/basic/storage/rdcumsnp.c`). Neither acknowledgement establishes a post-flush phase for the host. The host's synthetic power IRP is a separate path. Inserting a delay, changing registration order or trying to flush the disk from the host's early callback gives no guarantee that the native file system and class have finished.

## 2. Rule and fallback

The file systems and disk class finish their native shutdown and flush with the hosted disk, hubs and controller available. Only a verified post-flush phase permits host-generated shutdown power. Within that pass, send power to started stacks in dependency order, descendants before ancestors, with all hosted hardware roots last. A controller published below a bridge still follows its own descendants and precedes its parent. If a child gives no timely answer or the request cannot safely proceed, leave its remaining subtree teardown and the root pass out. Continue the child pass for independent trees. A power request already issued retains its existing lifetime and timeout.

The PE export directories of NT 3.1, 3.5, 3.51, 4.0 and 4.0 SP6a export `IoRegisterShutdownNotification` and `IoUnregisterShutdownNotification` but lack `IoRegisterLastChanceShutdownNotification`. Windows 2000 RTM's export catalog has the last name. The first registration is in `scripts/imports/wdmhost.sys.allow`. The host tables provide neither registration as an override or fallback. Microsoft documents the regular notice before the file systems flush and the [last-chance notice](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-ioregisterlastchanceshutdownnotification) after that flush.

Keep the regular registration for shutdown event signaling and saving the log. On NT 3.1 to 4.0, native shutdown and reset handle storage and the machine. The regular callback passes the pre-flush phase to the host; it sends no synthetic shutdown power and does no firmware hand-back. No imports change.

The ordered power pass requires explicit confirmation of a post-flush phase. No supported NT version has a callback that gives that confirmation. Use `WhSystemRoutine` if a later host adopts the last-chance registration. That callback cannot access pageable code or data or perform file I/O, including via hosted dispatch. Its file-system ordering covers disk-class work performed during file-system flush; a separate late class callback would need its own ordering proof. Enabling that callback is outside this change.

## 3. Tests

Exercise pre-flush suppression, the post-order and root pass from a native host test with a disk and controller, nested hubs, multiple children, more than one root, and an unanswered request. Check the source import list and the system export directories. For the guest reading, repeat the two-start write on an NT 4.0 UHCI USB system disk and verify the file contents after reboot. Read the shutdown trace for native disk-class flush and any controller stop. Repeat on NT 3.1, 3.5 and 3.51 and exercise restart with firmware hand-back omitted.
