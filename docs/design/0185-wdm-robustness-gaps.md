# 0185 - Five robustness gaps of the WDM 1.0 surface

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision, an independent review agreeing; its findings are answered in the text (section 8). Read in part: section 7 lists the guest runs made and those owed. Question D2 is the maintainers' (section 6); D1 was taken by the recommended option and is recorded as delegated, not as the maintainers' choice (`AGENTS.md`, "Agreement under a blanket decision"). The reuse of a view's mapping (section 5.3), profile notifications without a veto (section 4.3, question D3) and one checked `PoRequestPowerIrp` for every caller (section 1.4) are the maintainers' decisions.

Changed with this record, in the same merge, so that no earlier record says otherwise: records [0005](0005-wdm-110-surface.md) (sections 3.5 to 3.8), [0007](0007-vmm-structured-exceptions.md) (sections 4.1 and 4a) and [0022](0022-wdm-10-surface.md) (section 4.3). Section 7 says what each then says. Sources, cited by topic below:

- **The NT kernels**: each of the four releases' `NTOSKRNL.EXE` as installed, the files record 0007, section 2, lists by SHA-256, and the second build of NT 3.1, 528, that its diskettes install (record 0183 lists it by SHA-256), known here by their PE identity (section 7, table K). They are read with `pe_exports` of `src/qa/host_resolve.py` and by disassembly of the routines named; addresses are virtual addresses at the preferred base 80100000h unless "file offset" is said. These readings are evidence for those five images only.
- **The Windows 95 DDK**: `INC32/CONFIGMG.H`, `DBT.H`, `SHELL.H`, `VMM.H`; `DOCS/KERNEL/KERNEL.DOC` (its service pages, named by service); `DOCS/PROGUIDE/PNP.DOC` (its sections named below); and `DEBUG/CONFIGMG.VXD`, the debug build of the Configuration Manager that comes with it (SHA-256 6c40cead9a151ffe0fc9ff43608d5627ffc6f35fcf7b6200c1d3bdd7b0eeef6b), read by disassembly for section 4.2 only.
- **The NT 4.0 DDK**: `inc/ddk/ntddk.h`, `inc/wdm.h`, `inc/wdmguid.h`.
- **The 98 Second Edition DDK's `HELP_WIN98DDK.CHM`** (`docs/references/README.md`): the routine pages `PoRegisterDeviceForIdleDetection`, `PoSetDeviceBusy`, `PoRequestPowerIrp` and `IoRegisterPlugPlayNotification`, section 2.5.1 "Using Power Manager Routines for Idle Detection", and section 4.5.2 "Handling Hardware Profile Change Events".

## 1. Idle detection: PoRegisterDeviceForIdleDetection and PoSetDeviceBusy

### 1.1 What exists

- **VMM backend.** `src/kernel/vxd_hio.c:1264` answers NULL. Its `PoSetDeviceBusy` export (`vxd_hio.c:1271`) does nothing, not even the store. `PoSetDeviceBusyEx` (`wdm600.c:1357`) calls the base `PoSetDeviceBusy` where it resolves, so on this route it inherits that no-op.
- **Driver host.** `src/host/hkernel.c:1063` answers NULL, from the table `WhKernelFallback` (`hkernel.c:1592`), which is consulted only where the kernel does not export the name. Its `PoSetDeviceBusy` (`hkernel.c:1069`) stores 0.
- **Shared code.** `src/kernel/wdmpower.c` is already shared by both backends (`PoRegisterSystemState`), and the standalone 1.20 image builds it too (`build_msvc.py:1534`).
- **The VMM's one-second timer.** The VMM backend already runs one for `IoInitializeTimer` (`vxd_wdm.c:255-290`): `KeSetTimerEx` with period 1000, and a device-deletion hook (`WkIoDeleteTimerHook`, called at `vxd_hio.c:159` after `Deleted` is set at `vxd_hio.c:156`).
- **Power requests.** Both backends' `PoRequestPowerIrp` send from a work item to the top of the stack of the device given (`vxd_hio.c:1219`; `hkernel.c:1176`). The VMM path takes its reference on the top device only after allocating (`vxd_hio.c:1228-1236`), and none on the device given, which it hands to the requester's routine at the completion (`vxd_hio.c:1198`); the host path references both, the top in `WhReferencePowerTarget` (`hkernel.c:1186`, `hbus.c:753`). On the host a SET or QUERY request then passes the power queue (`WhPoCallDriver`, `hkernel.c:964`), which calls the driver at once, or later from `powerWork` or `powerDpc`; `WhPowerAdvance` only marks an IRP the driver already has as advanced, so that the next may go.
- **Recorded power state.** Both keep the state `PoSetPowerState` records: `WK_DEVICE_EXTRA.DevicePowerState` (`vxd_hio.c:1172`) and `WH_NODE.Power` (`hkernel.c:1049`).

### 1.2 What the DDK says

- **The counter.** `PoSetDeviceBusy` is a macro in the NT 4.0 DDK's `wdm.h` (line 11421) and in WDK 7.1's (line 26883): `*IdlePointer = 0`. The driver writes the counter itself, in non-paged memory, at any IRQL ("PoSetDeviceBusy can be called from any IRQL", its 98 SE page).
- **Registration** (98 SE pages and section 2.5.1):
  - The routine returns the idle counter; NULL when detection is disabled, when no counter could be allocated, or when a time-out is invalid. Both time-outs zero cancel detection and return NULL.
  - There is one detection per device, and a later call changes the values. Time-outs are in seconds.
  - On time-out an IRP_MN_SET_POWER of `State` goes to the top of the device stack, with no query before it.
  - -1 means the class time-outs of the policy; this is supported for `FILE_DEVICE_DISK` and `FILE_DEVICE_MASS_STORAGE`, and gives NULL on another type.
  - The caller is below DISPATCH_LEVEL. "When running with AC power, the system optimizes for performance."
- **Sending.** `PoRequestPowerIrp`'s page: callers at IRQL <= DISPATCH_LEVEL.
- **When a driver must stop it.** Section 2.5.1: "When the driver no longer requires idle detection or is not prepared to handle device power-down IRPs, it should call PoRegisterDeviceForIdleDetection again, passing zero for both time-out values." The documented contract puts on the driver the cancelling of idle detection before it is unprepared for the request (a stop, a removal); the power manager's request is not otherwise synchronized with the driver's Plug and Play state.

### 1.3 NT 3.51's own export is not usable

Record 0022 said that on NT 3.51 "the name is the system's own, so the system's behaviour applies there". That is not so:

- **The export.** In the NT 3.51 image of table K, `PoRegisterDeviceForIdleDetection` is at 80131A26h, beside `PoQueryPowerSequence` and `PoRequestPowerChange`. Its code is `C2 08 00`, `ret 8`.
- **What it does to a caller.** It pops two stack arguments, not four, and leaves EAX as it was. A WDM driver's four-argument `__stdcall` call therefore returns with ESP 8 bytes low and an arbitrary pointer, which the driver then writes through.
- **Nothing to send with.** NT 3.51 exports neither `PoRequestPowerIrp` nor `PoCallDriver`.

The host's routine is used on NT 3.51 too, in front of the kernel's export. It goes in a new table `WhNt3PowerOverride[]` (`hkernel.c`) holding `PoRegisterDeviceForIdleDetection` (and `PoSetDeviceBusy`, which no release exports), consulted in `resolveImport` (`hexport.c`, beside `nt3IrpOverride`, line 246) when `WhNtVersion < 0x0400`; a kernel of 5.0 or later keeps its own. These three names are all the `Po*` exports NT 3.51 has; no other is a WDM name.

### 1.4 The shared implementation

The implementation lives in `wdmpower.c`. It is compiled only under a new `WK_PO_IDLE`, which `wdmsvc.h` defines for the two backends (`WK_HOST`, `WK_VMM`) and not for the standalone 1.20 image, so that image needs none of the backend hooks below.

```
typedef struct WK_IDLE {
    struct WK_IDLE *Next;
    PDEVICE_OBJECT Device;          /* deleted only after the entry is gone */
    volatile ULONG Count;           /* the cell returned; the driver stores 0 */
    ULONG Seen;                     /* Count as the last tick left it */
    ULONG Timeout;                  /* seconds; 0: never expires */
    DEVICE_POWER_STATE State;
    BOOLEAN Enabled, Fresh, Requested;
} WK_IDLE;
```

**One lock, and no waiter.** The list and every entry are read and written only under `WkSvcLock`, the counter cell apart, which the driver stores to. A tick holds that lock from the look at an entry to the return of the request it makes for it. Registration, cancel and deletion take the same lock, so none of them can meet an entry in the middle of a send, and none waits on anything but the lock. There is no event in an entry, no state "sending", no device pinned across an unlock and no entry used after the lock is let go. An entry is freed by the deletion of its device alone, once it is off the list.

**The backend's hooks**, declared in `wdmsvc.h` under `WK_PO_IDLE`, each callable at DISPATCH_LEVEL under `WkSvcLock`:

- `WkSvcIncrement(cell)`: adds 1 and returns the exact result. The host's is `WhInterlockedAdd(cell, 1)` (`hkernel.c:195`), its own code on every release. The kernel's `InterlockedIncrement`, whose result on NT 3.1 to 3.51 has the right sign only, is not used, and is not in `scripts/imports/wdmhost.sys.allow`; `WhExactInterlocked` (`hkernel.c:1615`) binds hosted drivers' imports only and does not reach the host's own code. The VMM's reads, adds and stores with interrupts off (`WkPlatDisable`), on its one processor.
- `WkSvcDeviceRefused(device)`: no entry may be made for it. On both, its deletion has been asked for ("Deletion" below). On the host also a device whose driver is neither the host's bus driver nor a hosted one, since the deletion of such a device does not come through the host's `IoDeleteDevice`.
- `WkSvcDevicePowerState(device)`: the state `PoSetPowerState` recorded (section 1.1), or unknown (a device outside the host's tree). The host's is `WhNodePower` (`hbus.c`): a copy taken under `treeLock`, with no reference to the node taken or released, since a node's last release takes `WkSvcLock` (`WhNodeRelease`, `WkNoticeDrop`).
- `WkSvcRequestPower(device, state)`: the backend's own `PoRequestPowerIrp(device, IRP_MN_SET_POWER, state, NULL, NULL, NULL)`.
- `WkSvcIdleWake()`: sets the idle thread's event (section 1.6).

**Registration** (`WkPoRegisterDeviceForIdleDetection`, under the name in both backends' tables):

- **Refusals.** A NULL device, a `State` outside D0 to D3, or no idle thread running (section 1.6) gives NULL.
- **Time-out rules**, by the performance value P and the conservation value C (section 1.5):
  - P and C both 0: disable (Enabled FALSE) and answer NULL.
  - P or C equal to -1 (FFFFFFFFh) on a device whose `DeviceType` is not disk or mass storage: NULL, as documented.
  - P equal to -1 on those two types: enabled with Timeout 0, since no policy here sets class time-outs.
  - P equal to 0 with C nonzero: enabled with Timeout 0 (the registration holds, and never expires).
  - Otherwise: Timeout = P.
- **The entry.** Memory for one is taken first (`WkSvcAllocate`, never paged; none, and no entry there already, gives NULL). Then, in one hold of the lock: `WkSvcDeviceRefused` gives NULL; the device's single entry is found, or the new one linked; its values are set, Count and Seen set to 0, Requested cleared, Fresh set; and `&entry->Count` is returned, the same pointer on every call for that device. Memory not used is freed after the lock. A disabled entry stays until the device is deleted, so a driver storing through an old pointer writes into live memory.
- **Waking the thread.** A call that enables an entry with a nonzero Timeout wakes the idle thread after linking it (section 1.6); one that never expires gives the thread nothing to count.

**Counting** (`WkPoIdleTick`, run by each backend's idle thread once each second has passed, section 1.6). One hold of the lock covers the walk. For each enabled entry with a nonzero Timeout:

1. **Fresh** set: it is cleared and the entry is left for this tick, so a device registered just before a tick is not credited a second it has not been idle.
2. **Seen below Timeout:** Count is incremented by `WkSvcIncrement`, and the value returned is the tick's only observation of it. A value other than Seen + 1 means that the driver stored 0 since the last tick, whenever in that second it did. Seen becomes the returned value. Requested is clear here: it is set only at Timeout.
3. **Seen at Timeout:** Count is read once and never incremented. A value other than Seen is the driver's store: Seen becomes it and Requested is cleared; counting goes on from it at the next tick.
4. **Selection.** The device is asked down when Seen has reached Timeout, Requested is clear, and the recorded state is unknown or shallower than `State`. `WkSvcRequestPower` is called there and then, under the lock. If it accepts, Requested is set; if it refuses, Requested stays clear and the next tick tries again.

What follows from it:

- **No wrap.** Count stops at Timeout, whether the device was asked down, was refused, or is already at the depth asked for. Timeout is at most FFFFFFFEh, so the counter never passes it and never wraps.
- **One second a tick, never more.** A tick that comes late credits 1 all the same, which errs only towards a longer idle time: a device is never asked down before it has been idle for Timeout - 1 seconds plus the delays, the precision of a one-second scan. Crediting the elapsed time instead could charge a delay to an idle spell that began just before the tick, and was not taken.
- **Once per idle spell.** A device is asked down once, and again only after a store of 0, whether or not its power state is known. A device already deep enough is not asked; if it comes back to a shallower state without a store of 0, it is asked at the next tick, its idle time having passed.
- **The expiry point** is the value step 2 or 3 observed. A store of 0 after it is a use after the expiry decision, as it would be after the power manager's own scan.
- **At the edge.** With a one-second Timeout the request goes at the tick whose increment returns 1, and a store of 0 at any time after that increment is seen as 0 against 1 at the next.

**Sending under the lock.**

- **Why it may be.** `PoRequestPowerIrp` is documented for callers at IRQL <= DISPATCH_LEVEL (section 1.2), and both backends' routines only queue: neither calls a driver, waits, or runs the request inline.
- **The host's** (`hkernel.c:1176`) takes, one after the other, `treeLock` and within it `WhGlobalLock` (`WhReferencePowerTarget`), the pool's and the IRP lookaside's locks, and `powerRequestLock` (`queuePowerRequest`). On the refusal path the last release of a hold cannot start an unload, since the device is there and its driver so has a device.
- **The host's lock order** is `WkSvcLock`, then `treeLock`, then `WhGlobalLock`, the pool's, the IRP lookaside's and `powerRequestLock`, none of the last four held while another of them is asked for by this path. Nothing takes `WkSvcLock` while holding one of the others: the shared service files, `wdmsvc.c`, `wdmnotify.c`, `wdmpower.c` and `wdm600.c`, are its users, and the host calls into them with none of these locks held. For the same reason nothing the tick calls may let go of the last reference to a node of the tree, whose release calls `WkNoticeDrop`; so no hook takes one.
- **The VMM's** `WkSvcLock` is DISPATCH_LEVEL, at which hosted drivers call the same routine today; `WvExQueueWorkItem` (`vxd_sched.c:2023`) links and signals.
- **The hold is short:** one pool block and one IRP for each device that falls due in that tick.

**What a cancel gives a driver.** When a cancel (both time-outs zero) returns, WINWDM is making no idle request for the device and will make none until it is registered again. A request accepted before that is one of the backend's queued power requests, exactly as if the driver had called `PoRequestPowerIrp` itself.

**`PoRequestPowerIrp`: admission, and what a request holds.** This is for every caller, a driver's own request and the idle one alike.

- **Admission.** It is refused with `STATUS_DELETE_PENDING` when the deletion of the device given, or of any device from it to the top of its stack, has been asked for or, on the host, when one of those devices is in a detach (`findDetach`). The walk, the check and the reference on the top are one step:
  - **Host:** `referenceAttachedDevice` (`hbus.c:736`) already walks and references under `treeLock`; for a power target it now also checks. It reads each `AttachedDevice` once: the kernel's `IoDetachDevice`, which `WhIoDetachDevice` calls outside `treeLock`, can clear the field between the two reads the loop makes today.
  - **VMM:** the walk (`WvIoGetAttachedDevice`, `vxd_hio.c:225`), the `Deleted` checks and the references run with interrupts off. Today `poRequestPowerIrp` (`vxd_hio.c:1219`) walks, then allocates, and references the top last, after reading its `StackSize`; that is a defect of the routine found here. The memory and the IRP are now taken after the references, which are given back if there is none.
- **What it holds, to its completion.** Everything the request reads later is referenced from admission until its completion has run:
  - **VMM:** the device given and the top (`WK_POWER_REQUEST.Device` and `.Top`), both released in `powerDone` (`vxd_hio.c:1198`) after the requester's routine, which is given `Device`. Only `Top` is held today. `powerSend` uses `Top` alone and does not walk the stack again, so no link of a stack taken apart meanwhile is followed. A driver's image needs no hold: stage 2 never frees that of a driver it has started.
  - **Host:** as today. `WH_POWER_REQUEST` holds the device given, the top, the top's driver (`WhHoldDriverCallback`) and the driver of the requester's routine, all until the last of its two holders is done (`releasePowerRequest`); while the request is in the power queue, `WH_POWER_SEND` holds the device it is for until `powerComplete`. The shutdown pass does not come this way: `WhSendPowerTimed` (`hpnp.c:572`) references the top itself, and its `WH_TIMED` holds it with its driver until the last party is done.
- **After admission there is no further check, and this is a limit, stated.** A request accepted is given to the driver of the top it was admitted for, also when that stack begins to be removed, or has been detached or deleted, before the driver is called: at once (`WhPoCallDriver`), from the power queue (`powerWork`, `powerDpc`), or from the VMM's work item. The device object, with its extension, and the driver's image are there, by the references above. Whether the device may still be touched is for the driver to answer. Its remove lock does it: `IoAcquireRemoveLock` fails once the removal has begun, and the driver completes the power IRP without touching the device. That is the DDK's arrangement: the power manager's requests and a removal are not serialized by the system, and section 1.2 puts on the driver the cancelling of idle detection before it is unprepared for a request. A check just before the call would close nothing, since the removal can begin between that check and the driver's first instruction; to close it, removal would have to wait for every power request, which NT does not do. The order of a stack's power IRPs (`hpowerpure.h`) is as it was, and `WhPowerAdvance` is not changed.
- **WINWDM's own drivers keep that rule too.** The PortCls adapter of the driver host (`src/host/pcadapter.c`) did not: it detaches from `dev->Next` on a removal, and forwarded a power IRP, or another request of its own, through that pointer with nothing between the two. It now has a remove lock of its own: `enterLower` before a request is passed down or worked on with the adapter's power object, `leaveLower` after the call has returned, and `closeLower` in the removal, before `IRP_MN_REMOVE_DEVICE` is passed down and before the detach, which lets no more in and waits for those inside. `leaveLower` is in a `__finally` round the call, so that an exception that unwinds out of the driver below, or out of the adapter's power object, gives the admission back too, and a later removal does not wait for ever. The Windows 95 build of the same source (`WIN95/PORTCLS.SYS`) has it as well and so imports `_except_handler3`, as the kit's `KS.SYS` there does: where WINWDM could not make its segment for structured exceptions, and none is dispatched, both are refused by record 0007's check. A request after it is completed with `STATUS_DELETE_PENDING` and never reaches `dev->Next`. The repository's other drivers with a device below them were read for the same fault, and need nothing:
  - `stream.c`: every power request passes its gate (`enterPower`, `PowerClosed`), run down before the detach;
  - `ks_avstream_objects.c`: `passIrp` with `PassClosed`, closed and drained before the detach;
  - `ks_avstream_native.c`: its submissions counted (`Submitting`) and ended (`Final`) before its device goes;
  - `husb.c`: the host controller filter drains what it forwarded at its detach;
  - the KMDF library: its own remove locks round every I/O and power dispatch.

**Deletion** (`WkPoIdleForget(device)`): under the lock it takes the device's entry off the list, if there is one, and frees it after.

- **The order, on every path:** the deletion is on record; the lock over that record is let go; the entry is forgotten; and only then comes the point from which any thread, another one's detach included, may carry the deletion out.

- **The mark comes first.** On the VMM the call is in `WvIoDeleteDevice` next to the timer hook, after `Deleted` is set (`vxd_hio.c:156-159`). On the host `WhIoDeleteDevice` (`hbus.c:593`, the host's routine on all four releases) puts a record of its own on a list first (`WH_DELETING`, on its stack, under `treeLock`), lets `treeLock` go, forgets the entry, takes `treeLock` again, takes its record off, and only in that same hold hands the deletion on: to a detach under way (`op->Delete`), to the deferred table, or to the kernel. So a detach ending on another thread the moment `treeLock` is let go finds no deletion to carry out yet, and the device with its references is whole until the entry is gone. `WkSvcDeviceRefused` and the admission check read the four records of a deletion (that list, the detach list, the deferred table and the device's own, `WhMarkDeletePending`) in one hold of `treeLock` (`deletionBegun`). So a registration that has the lock before the forget is taken away by it, and one after it is refused.
- **A tick meanwhile** has the lock or not. If it has, the device is live and stays so until the forget, which waits for the lock. If not, the entry is gone.
- **The limit.** A driver that registers a device while another of its threads runs `IoDeleteDevice` on it to the end breaks the rule of every routine that takes a device object, that the object be live for the call. Nothing here, or on NT, makes that safe.

**`PoSetDeviceBusy`** (both export tables) becomes `*idle = 0`. The VMM's current no-op is corrected, and with it `PoSetDeviceBusyEx` on the VMM route.

### 1.5 Which time-out applies

The performance time-out, always (question D1).

- **No policy on these systems.** NT 4.0 and earlier have no power manager. Windows 95's VPOWERD gives APM's battery status but has no policy object. Nothing on these systems tells a WDM driver which policy is in force.
- **Why performance.** The DDK names performance for AC power, which is the case of the desktops these systems mostly run on.
- **What this does not mean.** Performance is not the longer of the two values (a driver may give a shorter performance time-out); it is chosen by the DDK's mapping to the power source, not by length.

Considered and not taken: on Windows 95, reading VPOWERD's AC line status and using the conservation value on battery.

### 1.6 The idle thread and its rundown on each backend

No timer, DPC or work item of this record's carries the ticks. The thread never calls a driver: it calls only `PoRequestPowerIrp`, which queues. Its waits are on its own event, so it always ends promptly when told.

- **The wait and the clock.** The thread keeps the deadline of its next tick, one second after the last. It waits on one auto-reset wake event, until that deadline while an enabled entry with a nonzero Timeout exists and with no time-out otherwise. A wake before the deadline (a registration) does not tick: the thread waits again for the rest of the time to the same deadline, so registrations neither age entries faster nor postpone a tick. When the first such entry is enabled after a time with none, the deadline is set one second from then. A registration or a stop between the thread's empty-list check and its wait ends that wait at once, the event being set after the change.
- **Running or not.** `WkPoIdleOpen` is called once the thread is made and `WkPoIdleClose` before it is stopped; between them registration is open, and outside them it gives NULL ("detection is disabled", section 1.2). A thread that cannot be made leaves today's behaviour, logged.
- **VMM.** A WINWDM thread (`WkSchedCreateThread`) made at stage 2's start, waiting with `WvKeWaitForSingleObject`. At the shutdown pass (records 0038, 0048) a stop flag is set and then the event; the thread sees the flag, returns, and so ends. The pass does not wait for it: WINWDM.386 is static and never unloads, the thread touches only WINWDM's memory, and a request it sent before is one of `PoRequestPowerIrp`'s, which runs or not as any other at that pass. Windows 3.x is the same, since WINWDM's threads run there.
- **Host.** A host thread (`PsCreateSystemThread`, kept with `WhOwnThreadTake` as the notices thread is, `hwdm.c:420`), waiting with `KeWaitForSingleObject`.
  - **Its end.** It is stopped (flag, then event) and joined with `WhOwnThreadEnd` in two places: in `shutdownEarly` (`hmain.c:729`), before `WhShutdownNonStorage`, the shutdown power pass of record 0048, so it sends nothing after that pass begins; and in `WhWdmExit` (`hwdm.c`), which `DriverEntry`'s failure paths call after `WhWdmInit` (`hmain.c`), so a failed start leaves no thread. The join waits only for the thread's own short work.
  - **Requests sent before.** A request queued by `PoRequestPowerIrp` before the stop may be dispatched afterwards from the host's power work, as a driver's own request may; that work is the host's, resident for the system's life (`WDMHOST.SYS` has no unload routine), and is already part of record 0048's order.

### 1.7 Tests

**Host.**

- `build/wdmidle_test` (`wdmpower.c` with `WK_PO_IDLE`, stand-in hooks that keep the lock's depth):
  - registration: register, change, the same pointer, cancel with zeros, each row of the time-out rules, an invalid state, a refused device, no thread running, no memory with and without an entry there;
  - counting: one second a tick also after a delayed tick, nothing on a registration's first tick, a busy store just before a tick (no expiry earlier than Timeout - 1 ticks after it), expiry sending one request with the registered state;
  - re-arming: no second request without a busy between, also for an unknown power state; a device already as deep not asked, then asked once it is shallower; a refused request tried again at the next tick;
  - the counter's end, with small Timeouts and FFFFFFFEh, on each path that sends nothing, and a store of 0 then seen; a one-second Timeout with a busy store just before, and just after, the tick's increment;
  - one lock: the request hook finds the lock held, and a cancel, a re-registration and a deletion that wait for it are followed by no request of the old entry; the deletion's freed memory is poisoned;
  - registration racing deletion, before the lock is taken and after it is let go: never an entry on a deleted device;
  - the thread's clock: repeated wakes neither add ticks nor delay the deadline; a registration between the empty check and the wait ends the wait; a stop ends the thread.
- `build/vmm_hio_test` (`vxd_hio.c`), over the test's poisoning allocator: the allocation hook detaching and deleting the top, or the device given; a request on a lower device whose upper is detached and which is then deleted before the work item runs; the same with the top deleted; the admission's refusals at each place of the stack with no memory left; an allocation refused after the references.
- `build/vmm_wdm_test` (`vxd_wdm.c`, `vxd_hio.c`, `wdmpower.c`): the VMM tables, `PoSetDeviceBusy` and `PoSetDeviceBusyEx` storing, the forget after `Deleted`, the idle request reaching a stack through the real `PoRequestPowerIrp`.
- `qa/hbus_remove_test.py` (`hbus.c`): `WhReferencePowerTarget` refusing in each record of a deletion and in a detach, at the bottom, the middle and the top; an attachment cleared between two reads never followed; `WhIoDeleteDevice` on the direct, the deferred and the detach-in-progress paths, with a detach on another thread finishing the moment `treeLock` is let go, before the forget and after it: the device is there until the entry is gone, and deleted once; `WhNodePower` answering for each device of a node's stack with the node's references as they were, and unknown once the node has left the tree (the lock holds the removal off meanwhile, so there is no third outcome).
- `qa/nt_host_services_test.py` (`hkernel.c`): the exact increment with a kernel whose `InterlockedIncrement` answers the sign only, and the two refusals of `WkSvcDeviceRefused`.
- `qa/hidle_test.py` (`hexport.c`, `hkernel.c` and `hwdm.c`, their routines taken from the source): the live resolver answering the host's routine on NT 3.51 with a kernel export present and the kernel's own from NT 5.0; the thread's start, its clock and its end, on a failed start too.
- `build/hpower_teardown_test` (`pcadapter.c` and the host's power queue): a power IRP, and each other request the adapter passes down, before, during and after a removal, on two threads; one admitted before the removal and given to the driver after it began, at once and from the queue: nothing reaches the device below after the detach, the removal waits for what is inside, and each IRP completes once; an exception out of the device below, on each of the three ways down, or out of either routine of the power object: the admission is given back, and the removal after it ends. This is the forwarding case of an idle request.

**Altered copies**, registered for `make check` as the existing ones are: `qa/wdmidle_alter.py` (11), `qa/vmm_power_alter.py` (5), `qa/hidle_test.py` (4), `qa/hpower_teardown_test.py` (8), and in `qa/hbus_remove_test.py` and `qa/nt_host_services_test.py` (20 and 24, those of this record among them):

1. the request made after the lock is let go;
2. the refusal read before the lock is taken;
3. late seconds credited;
4. Requested never cleared, and Requested set by a refused request;
5. a registration's wake taken for a tick, the thread woken before the entry is linked, a registration credited its first tick;
6. the counter incremented at Timeout, and the driver's store looked for before the increment;
7. the entry left at the deletion;
8. the NT 3.51 override removed, detection left open without a thread, the thread not told to end;
9. the kernel's `InterlockedIncrement` taken for the exact one;
10. the VMM's request without its reference on the device given, and its allocation put back between the walk and the references;
11. the admission check dropped, on each backend, for a deletion and for a detach, and a link read twice;
12. the final deletion possible before the entry is gone; the deletion not on record at the forget;
13. the node's power state read through a node reference;
14. the adapter's power IRP forwarded with no gate, the way closed only after the detach, the removal not waiting, the last call not telling it, and the admission of each way down given back only when its call returns.

**Guest legs.** Windows 95 OSR2, NT 4.0 and NT 3.51, with `WKGIDLE.SYS` (`src/qa/wkgaps_test.c`), which runs the whole reading from a thread of its own. It registers 3 s / D3 and is asked down once after about 3 s; it powers itself back to D0 (its own `PoRequestPowerIrp`, its completion waited for, 10 s at most, and judged) and stores 0; while it stores 0 every half second for 10 s it is not asked; left alone it is asked again after about 3 s; after a cancel it is not. NT 3.51 is the leg that shows the caller's stack is no longer corrupted, which the driver checks at each registration.

## 2. ExEventObjectType and ExSemaphoreObjectType on the driver host

### 2.1 What exists, and which releases export the cells

`src/host/hwdm.c:1492` keeps one `static POBJECT_TYPE anyType`, NULL, and exports its address for both names (`hwdm.c:1513-1514`, used only where the kernel lacks the name). Read with `pe_exports`:

| | ExEventObjectType | ExSemaphoreObjectType | ZwCreateEvent | NtCreateEvent | Zw/NtCreateSemaphore | ObReferenceObjectByName |
|---|---|---|---|---|---|---|
| NT 3.1 | no | no | no | yes | no | no |
| NT 3.5 | no | no | yes | yes | no | no |
| NT 3.51 | yes | no | yes | yes | no | no |
| NT 4.0 | yes | no | yes | yes | no | yes |

So the host supplies the event type on 3.1 and 3.5, and the semaphore type on all four. With a NULL type, `ObReferenceObjectByHandle` does no type check (2.2), so a driver given a handle of another type gets a body that is not the object it asked for.

### 2.2 What the kernels do with a type

`ObReferenceObjectByHandle`, read on every image of table K: a non-NULL type that differs from the object header's gives `STATUS_OBJECT_TYPE_MISMATCH` (C0000024h), in kernel mode as in user mode. For example, NT 3.1 at 801131C2h (`cmp [esi+0Ch], eax`; 801131A2h in build 528) and NT 4.0 at 80131C41h (`cmp [edx+8], eax`).

`ObReferenceObjectByPointer` gives the place of the type, from the object's body B:

| Image (table K) | The object's type |
|---|---|
| NT 3.1 | `*(*(B - 8) + 0Ch)` (8011E1DAh `mov ecx,[eax-8]`, 8011E1E1h `cmp [ecx+0Ch],eax`; 8011E1BAh and 8011E1C1h in build 528) |
| NT 3.5 | `*(*(B - 0Ch) + 0Ch)` (8010A296h, 8010A29Dh) |
| NT 3.51 | `*(B - 10h)`: header at B - 18h, type at +8 (8013068Ch) |
| NT 4.0 | the same (80131E24h) |

The object header is in no DDK; this is an internal (2.5).

### 2.3 Proposed

At the host's start, `WhObjectTypesInit()` runs in `WhWdmInit` (`hwdm.c:386`) beside the priority check, at PASSIVE_LEVEL in the system process, before any hosted image loads. It lives in a new `src/host/hobjtype.c`; its decisions are in a pure header `hobjtypepure.h` for the host test. Every check that needs no call into the kernel comes first; the two cells are decided independently.

**0. Identity and the table, before any call or header read.**

- The running kernel's PE time stamp, checksum and image size are looked up in table K. With no row both cells stay NULL as today, nothing below runs, and the log says "kernel not identified". This covers the multiprocessor images and every service pack: none of them was read. Both builds of NT 3.1 that `hntversion.h` knows, 511 and 528, have a row; they differ in the semaphore routine's place. Rows are added only with a reading of that image.
- For the semaphore, all of these are checked next, still without a call:
  1. `ZwClose`, `ZwWriteFile`, `ZwCreateSection` and `ZwCreateSymbolicLinkObject` decode in the stub form (record 0105, `nt31ZwIndex`, `hload.c:792`) with 4, 24h, 1Ch and 10h argument bytes;
  2. the row's table holds the loaded `NtClose` and `NtWriteFile`, both exported by all of them, at the indices of their stubs;
  3. the row's semaphore index is the section index plus one;
  4. the table's entry at that index is the row's routine RVA plus the loaded base.

  **What is read of the table** is three cells and nothing else: each is read by `WhKernelDataAt` (`hload.c:938`) at the row's table RVA plus four times the index, which asks that the cell lie in the image's `.data` section and be readable. All five tables are in `.data` (section 7). There is no scan: record 0105's scanner (`hload.c:841`) looks through every writable data section and gives up at one that is not resident, and these kernels have pageable ones (`PAGE`, `PAGEKD`) that say nothing about the table. The row gives the place, so uniqueness need not be searched for. Record 0105's own use of its scanner, on NT 3.1, is not changed.

  A failure here turns the semaphore part off (its cell NULL, logged) and leaves the event part to go on.

The row's routine was identified by reading it in each image (table K): it returns with `ret 14h` (five arguments) and returns C000000Dh (`STATUS_INVALID_PARAMETER`) on its parameter check. The images' service tables are in name order, and the only service between `CreateSection` and `CreateSymbolicLinkObject` is `CreateSemaphore`.

**1. Event** (identified image only).

- Create an unnamed notification event, with `ZwCreateEvent` or, on NT 3.1, `NtCreateEvent`. The thread is the system's, so the previous mode is kernel, as `createNotificationEvent` already relies on (`hkernel2.c:1136`).
- Reference it with `ObReferenceObjectByHandle(h, 0, NULL, KernelMode, &body, NULL)`.
- Read the type by the row's form. The intermediate pointer on 3.1 and 3.5 belongs to an object the host has just created and holds referenced, in an identified image whose form it is. That, not an address-validity check, is the evidence that it is the header's.

**2. Semaphore** (identified image, step 0's table checks passed). The stub (`mov eax, index / lea edx,[esp+4] / int 2Eh / ret 14h`, `nt31WriteZwStub` generalised) goes into executable non-paged pool, is used only during this step and is freed before `WhObjectTypesInit` returns. Then, in order:

1. Call it with initial count 2 and maximum 1: it must answer `STATUS_INVALID_PARAMETER` and give no handle.
2. Call it with 0 and 1: it must succeed.
3. Reference the handle: `KeReadStateSemaphore` must be 0; `KeReleaseSemaphore(obj, 0, 1, FALSE)` must answer 0, and the state then be 1.
4. Read the type by the row's form.

**3. Verification of each cell on its own**, by documented behaviour. `ObReferenceObjectByHandle` compares the type it is given with the object's by pointer and refuses another with `STATUS_OBJECT_TYPE_MISMATCH` (2.2), so a reference that succeeds with a non-NULL candidate proves the candidate is the object's type.

- The candidate is non-NULL, and `ObReferenceObjectByHandle(handle, 0, candidate, KernelMode)` succeeds.
- The same handle with `*IoFileObjectType` (exported by all four) gives `STATUS_OBJECT_TYPE_MISMATCH`: the kernel checks.
- Where both candidates exist: they differ, and each handle refuses the other's type.
- On 3.51 and 4.0 the event type equals `*ExEventObjectType`, the kernel's own cell.

A verified event cell is published even when the semaphore part failed, and the reverse.

Every reference a successful `ObReferenceObjectByHandle` takes, in steps 1 to 3, the checks included, is released with `ObDereferenceObject` at once; both handles are closed with `ZwClose`; the stub is freed. Error paths do the same for what they took.

**4. Cells.**

- `static POBJECT_TYPE eventType, semaphoreType` replace `anyType`. Each is set only after its verification; a failed step leaves that cell NULL, today's behaviour, and the log names the step.
- `createNotificationEvent` (`hkernel2.c:1129`) takes the host's cell where the kernel has none, so `IoCreateNotificationEvent`'s `OBJ_OPENIF` on a name of another type is refused on 3.1 and 3.5 too.

NT 3.1 takes the other create path for the event because it exports `NtCreateEvent` only. For the semaphore every release takes the stub.

### 2.4 Tests

**Host.** A new `build/hobjtype_test`, over `hobjtypepure.h`:

- **Identity.** An unidentified identity reaches no create, no stub and no header read: the test's stand-ins for each fail the case if called.
- **Table and index.** Each refused input reaches neither the stub nor the semaphore's header read, and leaves the event part running: a table cell not readable, or outside `.data`; `NtClose` or `NtWriteFile` not at its index; neighbours not two apart; a different stub form; argument bytes other than 1Ch and 10h; an entry other than the row's routine.
- **Pageable sections.** An image with `PAGE` and `PAGEKD` data sections before and after `.data`, none of their pages present: the semaphore part goes on and verifies, and the test's memory fails the case if a cell outside the three is read.
- **The calls.** The first call answering anything but `STATUS_INVALID_PARAMETER`, and a semaphore state not as expected, both leave the semaphore cell NULL and the event cell as verified.
- **Independence.** An event verified with the semaphore part off is published; a semaphore verified with the event part failed is published.
- **Cleanup.** Every taken reference, handle and the stub are released on every path; a counting stand-in checks it.

`qa/hobjtype_test.py` builds it, runs its altered copies, and has table K as a fixture: with `--kernels DIR` (one folder per release, as `host_resolve.py --exports` takes, and `nt31rtm` for build 528) it verifies each row against the file (identity, table RVA, the three indices, the routine's RVA, its `ret 14h` and C000000Dh, the header form from `ObReferenceObjectByPointer`). Without the folder that case reports itself as not run and is listed in the readings as owed, not passed. All five rows were verified so.

**Altered copies** (9, `qa/hobjtype_test.py`): the identity check dropped; the routine's cell, or `NtClose`'s, not compared; a type given out before it is verified; a check's reference kept; the event withheld with the semaphore; the table looked for in every data section; the stub kept; build 528's row with build 511's routine.

**Guest legs.** NT 3.1 (either build), 3.5, 3.51 and 4.0, on the table K images. The host's log shows both types verified. `WKGHAND.EXE` makes an event and a semaphore and gives their handles to `WKGTYPE.SYS` (`src/qa/wkgaps_client.c`, `wkgaps_test.c`), which asks for each as both types: the wrong ones give `STATUS_OBJECT_TYPE_MISMATCH`, and the right ones work. The driver clears its device's `DO_DEVICE_INITIALIZING` itself, as record 0183's does: `WDMHOST.SYS` calls `DriverEntry`, so no I/O manager clears it, and NT 3.1 refuses an open until then with `STATUS_NO_SUCH_DEVICE` (build 528, 801440C5h), error 2 to the program. The driver counts these; the program judges its own calls and exits with 1 when one failed.

### 2.5 Undocumented internals, and why there is no other way

The internals are the object header's place of the type (2.2) and the service table's order with the semaphore routine's identity (2.3, step 2). There is no other way to the types:

- they are kernel data that 3.1 and 3.5 (event) and all four (semaphore) do not export;
- no exported routine returns a type;
- `ObReferenceObjectByName` on `\ObjectTypes\...`, which would avoid the header, exists only on 4.0.

Each internal holds only for an image it was read in (table K), is confirmed again at run time by documented behaviour, and falls back to today's NULL cell.

## 3. RtlRaiseException on NT 3.1 and 3.5

### 3.1 What exists

`hwdm.c:469` calls `ExRaiseException(record)` where exported (3.51; 4.0 exports `RtlRaiseException` itself). Elsewhere it calls `ExRaiseStatus(record->ExceptionCode)`, which loses the flags, the parameters and the chained record, and raises a noncontinuable record, so a handler that continues cannot (record 0005, section 3.5).

### 3.2 Sharing wkseh_disp.c into the host

The file can be shared:

- **Its terms.** `src/kernel/wkseh_disp.c` is the project's own (GPL-2.0-or-later), written from the interface ReactOS documents with no body taken (record 0007, section 2; `docs/legal-provenance.md`).
- **Precedent.** `WDMHOST.SYS` already links its sibling `wkseh.c` and `wkseh.asm` (`build_msvc.py:633-634`, `WK_SEH_IMPORT`).
- **The rule.** "One source, two backends" (`AGENTS.md`) asks for this rather than a second dispatcher.

It works on NT because FS:[0] in kernel mode is `KPCR.NtTib.ExceptionList`, and FS:[4] and FS:[8] are `NtTib.StackBase` and `StackLimit` (NT 4.0 DDK `ntddk.h`, line 4978: the architecturally defined part of the PCR "will not change from version to version of NT", `NT_TIB NtTib` first). A hosted driver's compiled `__try` already pushes its registrations at FS:[0].

### 3.3 The NT contract, and what changes

**Assembly.** A new define `WK_SEH_HOST_RAISE`, used with `WK_SEH_IMPORT` for `WDMHOST.SYS`, makes `wkseh.asm` assemble the dispatcher's raise part (`WkSehBase`, `WkSehCallHandler`, `WkRtlRaiseException@4`, `continue_context`) with an entry of the host's in front of it, `WkHostRaiseException@4`, but not `WkRtlUnwind@16` or `WkSehContinue`.

**The exported entry is the assembly's.** On NT 3.1 and 3.5 the import `RtlRaiseException` is bound to `WkHostRaiseException@4` itself, a `__stdcall` routine of one argument as the DDK declares `RtlRaiseException` (`ntddk.h`), with no C routine of the host's between the driver and it. It goes into `WkRtlRaiseException@4` with the stack and the registers as it got them, so the latter's `CAPTURE` (`wkseh.asm:149`) takes the driver's own return EIP, its ESP after the call and its registers: the exception's address is the driver's call site, and a continuation resumes there. The host's C `rtlRaiseException` (`hwdm.c:469`) stays for NT 3.51 only, where it calls `ExRaiseException`; NT 4.0 keeps its own export. The choice is made when the image's imports are bound (`WhRaiseRoutine`, `hwdm.c`, asked by `hexport.c` after the kernel's own export), not at each call.

**Unwinding** stays the kernel's `RtlUnwind`. All four export it; record 0007, section 4a, reads it, and `_global_unwind2` already imports it.

- The kernel calls each handler with the four documented arguments and puts ESP back after it. `WkSehCallHandler` does the same, so cdecl and stdcall handlers both work (record 0007, section 4.1).
- The dispatcher's own wrapper registration (`dispatchWrap`, `wkseh_disp.c:38`), met by the kernel's `RtlUnwind`, answers `ExceptionContinueSearch` on the unwinding flags and is taken off as any other.
- The kernel's unwind ends at the target with `ZwContinue` from the context it captured. The dispatcher's frames below the target are abandoned, as NT's own dispatcher's are; they hold no lock.

**Nested exceptions.** A fault inside a filter that this dispatcher called is dispatched by the system's own dispatcher. It meets `dispatchWrap`, which answers `ExceptionNestedException` with the establisher in the dispatcher context: the protocol NT's own nested registration uses. A raise from inside such a filter comes back here and meets the same wrapper (`wkseh_disp.c:95-117`).

**Contexts: narrowed to below DISPATCH_LEVEL, checked by the prologue.** The record supports one entry context on NT 3.1 and 3.5: IRQL below DISPATCH_LEVEL (PASSIVE_LEVEL or APC_LEVEL), on a thread's kernel stack with room. That is the context of today's `ExRaiseStatus` path as drivers use it with `__try`, in which a handler's unwind through the kernel's `RtlUnwind` is the ordinary case; a handled unwind at DISPATCH_LEVEL or above on these kernels is not read, and is not supported here.

`WkHostRaiseException@4`, under `WK_SEH_HOST_RAISE`, runs before `CAPTURE`:

1. **Its first writes** are `pushfd` and the pushes of EAX, ECX and EDX: 16 bytes below the caller's ESP, next to the 8 the caller's own `call` and argument wrote. Nothing is written before them. A stack without 16 bytes beyond what the caller's call itself used is not provided for, as NT's own `RtlRaiseException` (4.0) also writes its frame on entry.
2. With those saved, it compares ESP with FS:[8] and FS:[4] (room of at least 1000h bytes above FS:[8] for the capture, 2CCh bytes, and the dispatch frames), checks FS:[0] (-1 or inside the same range), reads the start-time check's flag, and calls `KeGetCurrentIrql()` (`hal.dll`, on the host's list), which may change only EAX, ECX, EDX and the flags, the registers just saved.
3. It then pops EDX, ECX and EAX and does `popfd`, so the caller's registers, flags and ESP are as they were at the call.
4. If every check passed, it continues into `CAPTURE` as today's routine begins, so the dispatched context is the caller's. If any failed, it jumps to the fallback (`WkHostRaiseFallback@4`, `hwdm.c`), which calls `ExRaiseStatus(record->ExceptionCode)`: today's behaviour, in every context it has today.

**The dispatcher's own raises go by the same entry.** A handler that continues a noncontinuable exception makes the dispatcher raise C0000025h, and one that answers with no disposition C0000026h (`WkSehRaiseRecord`). Each is a raise inside the dispatch of another, which has used some of the room the first check found, and a handler that gives the same answer each time makes one inside another. On the host they are therefore made through `WkHostRaiseException@4`: with room, the record is dispatched with the first one chained to it; with less than 1000h bytes left, `ExRaiseStatus` raises its code alone, and what follows is the system's own.

The record makes no claim about which stack an interrupt or DPC routine runs on in these kernels. The dispatcher takes no lock and touches only its stack, FS and the chain.

**Continuation.**

- `WkSehDispatchContinue` takes its EFLAGS mask from `wkseh_disp.h`, by backend (`WK_SEH_FLAGS_MASK`). The VMM keeps 003E0FD7h.
- The host gives 00060FD7h on both 3.1 and 3.5. NT 3.1's own mask is that immediate (the image of table K, file offset 138C9h, the reading `wkseh_disp.c:139` records). For 3.5 the immediate 001E0FD7h occurs at file offsets 1959Dh and A4F4Fh, but that it is `KeContextToTrapFrame`'s is not read, so 3.5 takes the 3.1 mask, which allows a subset of its flags.
- A continued ESP must be at least the raiser's (lowering it is refused, as now) and at most StackBase - 20h, StackBase read at that raise. `continue_context` writes its 20-byte IRETD frame just below the continued ESP (`wkseh.asm:241-267`), and that frame must lie in the same stack above the dispatcher's own frame.
- A context that breaks either rule calls the backend's `WkSehInvalidContext`. The host gives `KeBugCheckEx(30h, esp, previous, context, 0)`, `SET_OF_INVALID_CONTEXT` in `bugcodes.h`, as the VMM does (`vxd_sehx.c:126`).

**The other backend hooks.**

- `WkSehActive()` answers whether the start-time check passed. It runs at `WhWdmInit` on 3.1 and 3.5, in the init thread and in a second thread, made by the host for it (`raiseInit`, `hwdm.c`): a local must lie inside [FS:[8], FS:[4]) with FS:[4] minus it under `KERNEL_STACK_SIZE` (`ntddk.h`), and FS:[0] must be -1 or a registration inside those bounds. It shows only that the PCR fields follow the current thread on that kernel; each later raise is guarded by its own check above. The start waits for the second thread to end, with no time-out, before it goes on (`WhOwnThreadEnd`, as the host's other threads are waited for), so a start that fails afterwards, at any step, leaves nothing that has an address in the image it gives back. A system work item is not used: it can still be queued, or its routine still be returning, when the image goes.
- `WkSehUnhandled(record)` calls `ExRaiseStatus(record->Code)` (question D2).

**`wkseh_disp.c`.** The probes, `WkExRaise*` and `WkSehUnwindCore` go under `#ifndef WK_HOST`. The host keeps the kernel's `ProbeForRead`, `ProbeForWrite` and `ExRaiseStatus`, and assembles no unwinding entry.

**What `ExRaiseStatus` after an unhandled raise means** (question D2):

- It starts a second dispatch with a different record: the code only, noncontinuable, no parameters.
- Every filter on the chain has then run once for the original and runs again for the replacement. A filter with side effects has them twice, and a filter that changed state during the first pass sees the replacement in that changed state; a filter may take the replacement that it declined in its original form, and execution then goes on in that handler.
- If none takes it either, the system's dispatcher gives the kernel debugger its chance and ends in bug check 1Eh with the replacement's code.

This differs from today, where only the replacement is ever dispatched and each filter runs once: a raise that a handler takes in its original form is now right; one that no handler takes runs every filter twice before the same end as today.

### 3.4 Tests

**Host.**

- `qa/host_raise_test.py` builds `wkseh_disp_test.c` a second time as the host's (`-DWK_HOST`, no probes, the stand-in's unwinding). It checks a full record reaching a handler with its parameters; a continuable record continued; a noncontinuable one continued, raising C0000025h; a continued ESP lowered, and one above StackBase - 20h, each calling `WkSehInvalidContext`; flags outside 00060FD7h dropped; a nested raise inside a filter; the start's check failed, reaching the fallback; each of the dispatcher's own raises made by the host's entry. It also takes `WhRaiseRoutine` and its place in the resolver from the source: the binding on 0310h and 0350h is to the assembly entry itself, on 0351h to the C routine, on 0400h to the kernel's. And it runs `raiseInit` from the source with a second thread that is late: the thread has ended before `raiseInit` returns, so that a start that fails after it finds it gone, also when the thread's object could not be referenced; no thread, or a check that fails in either, leaves the status alone. What the check reads (`raiseFollows`, `hwdm.c`) is the running system's FS and has no host test; the guest legs read its line in the log.
- The build host's Win32 test (`src/qa/sehw32.c`) is built a third time, `sehhost.exe`, with `WK_HOST` for it and for `wkseh_disp.c`, and `WkSehUnwindRoutine` left at kernel32's `RtlUnwind`. This is the host's combination: this dispatcher, the system's unwind meeting `dispatchWrap`, `__finally` on an unwind, and a nested exception. The real `WkHostRaiseException@4` is assembled into it too, with `KeGetCurrentIrql` a stand-in answering a chosen level: called with known values in the registers and the flags, the dispatched context holds them all with the caller's call site; at DISPATCH_LEVEL, on a small stack with less than the room asked for, and with FS:[0] outside the stack, it reaches the fallback stand-in with the caller's registers, and on the small stack nothing below ESP - 16 is written (a guard pattern checked after). A handler on a stack of the test's own continues a noncontinuable record, and answers with no disposition: with room the raise that follows is dispatched with the first record chained, and with room for the first raise alone it reaches the fallback with its code, the handler not called again. The assembly's decisions are so read in the assembly itself; there is no copy of them in C.

- `qa/wkgaps_judge_test.py` takes the judging of the guest drivers and of `WKGBCAST.EXE` from their source, with the drivers' own output, each line one call of `DbgPrint`, which both backends write whole: a run that did not go as promised closes with failures. It loses each of the program's broadcasts in turn, through `WkNotifyProfile` itself, and has a DPC accepted and never run.

**Altered copies:** `qa/host_raise_test.py` has 11: the mask 001E0FD7h; the bound above dropped; `dispatchWrap` answering an unwind as a nested raise; the dispatcher going on whatever the start's check said; the dispatcher's own raises past the entry; the start not waiting for its thread, or not looking at its answer; the import not bound to the entry, bound through a C routine, and the release test wrong for NT 3.5 or for 3.51. `qa/sehw32_alter.py`, run by hand on the build host since it builds with MSVC 6.0, has 8: the caller's EDX, or its flags, lost; the level, or the room, not looked at; a frame made before the checks; a routine between the driver and the entry; the unwind answered as a nested raise; the dispatcher's own raises past the entry. `qa/wkgaps_judge_test.py` has 20: an unfinished step's answers, or what it told, taken, and the program asked for beside it; a second query straight after the cancellation; the change judged as the call returns; the control's answers printed alone; a late DPC's outcome taken, a second power request made over one that has not ended; a line to the port with interrupts on, a number's line in two; the DPC's wait without a bound, its storage on the thread's stack, one that did not run passed over; a count that nobody filled in taken; equal counts taken for the order, CONFIGMG's answers printed alone, a step left out in silence; the record's flags not looked at, any second code taken; the program's exit status always 0.

**Guest legs.** NT 3.1 and NT 3.5, with `WKGRAISE.SYS`, `WKGRIRQL.SYS` and `WKGRDPC.SYS` (`src/qa/wkgaps_test.c`), each a run of its own, beside the `__try` driver of record 0007, section 4a (`WKSEHC.SYS`), as it is. Every result is one check, told apart in the log and counted in the closing lines (`checks`, `failed`); one that could not be made, such as the raise through the I/O manager with no IRP, has failed. `WKGRAISE.SYS`, below DISPATCH_LEVEL:

- `RtlRaiseException` of a record with two parameters, whose filter reads them and the exception address (the driver's call site), taken by an `__except` (an unwind through `__finally` blocks, `_abnormal_termination` nonzero in them);
- a continuable record continued by `EXCEPTION_CONTINUE_EXECUTION`, with a changed EAX and a raised ESP, both seen at the driver's call site, its filter asked once;
- a raise through a frame of the system's (a driver routine called by the I/O manager) handled in the driver;
- an original declined by every filter whose replacement a filter then takes. The outermost registration of a system thread is the system's own, whose filter may stop the system the first time it is asked, so for this case the driver ends the chain with its own registration;
- three exceptions inside a filter: a raise and a fault that go out of it, for which the filter is asked again and searches on, and a handler outside takes them, and a fault that the filter's own `__try` takes;
- **APC_LEVEL:** a raise after `KeRaiseIrql(APC_LEVEL)`: expected dispatched here, as at PASSIVE_LEVEL.

**The fallback, read apart,** one raise a run, since the system may end there: `WKGRIRQL.SYS` raises at DISPATCH_LEVEL after `KeRaiseIrql`, `WKGRDPC.SYS` from its DPC routine. Each first makes the ordinary raise at PASSIVE_LEVEL and writes its closing lines, then says that the raise at DISPATCH_LEVEL follows. Two things are read separately: the prologue's choice (the host's log line "raise at IRQL 2: fallback", expected in both), and what the system's `ExRaiseStatus` then does at that IRQL on each build, which is today's behaviour and is recorded as read, not as expected by this record: a bug check, or a raise that comes back, which the driver then judges (handled, with the status alone) and closes again, the last closing lines being the run's. `WKGRDPC.SYS` waits 10 s for its DPC; one that has not run by then has failed, and its storage stays for it.

Expected outcome of each case of `WKGRAISE.SYS`, and judged: the filter sees the original record's code, flags and parameters, and the address of the driver's call, each exactly; the `__except` block runs; the continued case resumes at the instruction after the call with the changed EAX and ESP; the declined original's replacement is taken with the original's code, noncontinuable and with no parameters; each exception inside a filter is taken where the list says, with its own code.

## 4. Hardware profile changes

### 4.1 What exists

`IoRegisterPlugPlayNotification` with `EventCategoryHardwareProfileChange` is taken (`vxd_pnp.c:6078`, `hkernel2.c:2110`, `WkNotifyAdd`, `WK_NOTIFY_PROFILE`, `wdmnotify.h:12`) and never called, on either backend.

### 4.2 What Windows 95 gives a VxD

**No config handler message.** No CONFIGMG config handler function carries a profile change: the `CONFIG_*` functions are FILTER to PRESHUTDOWN (`CONFIGMG.H:1243-1261`).

**Broadcasts.** CONFIGMG announces profile changes by system broadcast (`PNP.DOC`, the service pages):

- `CONFIGMG_Set_HW_Prof` "updates the HKEY_CURRENT_CONFIG predefined key in the registry, broadcasts a DBT_CONFIGCHANGED message, and reenumerates the Root devnode";
- `CONFIGMG_Query_Change_HW_Prof` asks first (`PNP.DOC` has it as `CONFIGMG_Query_Change_Config`: "This function should only be called by a Plug and Play BIOS Enumerator");
- `CONFIGMG_Fail_Change_HW_Prof` cancels.

**What `CONFIGMG_Query_Change_HW_Prof` does besides**, read in the DDK's `CONFIGMG.VXD`:

- With flags 0, `CM_HW_PROF_UNDOCK`, it sends the query broadcast. If a recipient refuses, it asks the user in a box whether to go on. If none does, it goes on to prepare an undocking: where the registry has one hardware profile only it asks "Windows does not have a hardware profile created for your undocked configuration [...] Do you want to continue without restarting?", and then it disables devnodes by their profile flags.
- With any other of its flags, a docking, it sends no query broadcast.
- `CONFIGMG_Fail_Change_HW_Prof` sends the cancellation, and with a devnode other than FFFFFFFFh, 0 included, then shows a box saying that the undocking failed.
- `CONFIGMG_Set_HW_Prof` queues its broadcast for an appy time after the call.
- Each box is made at appy time and waited for there, so nothing else that needs the desktop goes on until it is answered.

`CONFIGMG_Broadcast_Device_Change_Message` (service 0058h; `CONFIGMG.H`, with `CM_BROADCAST_SEND` 0 and `CM_BROADCAST_QUERY` 1) makes one broadcast of `WM_DEVICECHANGE` by the routine the others use, and nothing more. `KERNEL.DOC` and `PNP.DOC` allow a broadcast at appy time, which all of these are called at.

`DBT.H` gives `WM_DEVICECHANGE` 0219h with `DBT_QUERYCHANGECONFIG` 17h ("sent to ask if a config change is allowed"), `DBT_CONFIGCHANGED` 18h and `DBT_CONFIGCHANGECANCELED` 19h.

**How a VxD receives them.** `PNP.DOC`, "Processing System Broadcasts from a VxD": "To receive system broadcast messages, VxDs must call the SHELL_HookSystemBroadcast function"; between `Sys_Critical_Init` and `WM_STARTSESSION` broadcasts go only to VxDs, and otherwise `SHELL_BroadcastSystemMessage` is called at application time.

`KERNEL.DOC`, `_SHELL_HookSystemBroadcast`:

- **The callback.** It is `__cdecl (uMsg, wParam, lParam, dwRef)`, the low 16 bits of uMsg and wParam meaningful.
- **Answers.** For a `BSF_QUERY` broadcast it "should return a nonzero value to allow the broadcast to continue, or zero to fail the message"; it should "return 1 for any messages it does not understand".
- **Scope.** The chain monitors `_SHELL_BroadcastSystemMessage` and Windows' `BroadcastSystemMessage`.

`_SHELL_UnhookSystemBroadcast(handle)` removes the hook. The SHELL services are device 0017h: `SHELL_Get_Version` 0000h, `_SHELL_HookSystemBroadcast` 0011h, `_SHELL_UnhookSystemBroadcast` 0012h (`SHELL.H`'s table, lines 46-67).

### 4.3 Proposed, VMM backend, Windows 95

**Narrowed: a registrant is told, and cannot veto.** Letting a registrant's refusal of `GUID_HWPROFILE_QUERY_CHANGE` veto the broadcast would need the SHELL callback to wait for the routines, and the context the callback runs in is not documented as one where WINWDM may wait (drive its dispatch pass) or block in the VMM. The promise made here is therefore this and no more: **a registrant is told each event, in the order the broadcasts came, and never from inside the callback.** `KERNEL.DOC` gives the callback's arguments and answer only. The callback does not wait: every broadcast is queued and told on the PnP thread, and the callback answers 1 (allow) at once. The telling may come while an outer broadcast is still going to other recipients: one of them may call CONFIGMG, whose synchronous request into WINWDM drives dispatch passes (`runSync`), and the PnP thread then runs. A registrant's refusal of a query is logged, not passed on. The 98 SE DDK's own guidance is that a driver's routine "typically just returns STATUS_SUCCESS" for a query (section 4.5.2), so a driver that relies on vetoing a dock change does not have it on Windows 95; this is recorded as a limit. A veto would need a reading of the callback's context on Windows 95's CONFIGMG and SHELL first; it is not part of this record.

**Wrappers.** A new `src/kernel/vxd_shell.asm`, with the segment macros of `vxd_seh.inc`, holds `VXDCALL` wrappers for `vxd-0017!0000`, `vxd-0017!0011` and `vxd-0017!0012`, and the callback's entry. The rows go into the `.386.allow` list of every image that links it (`winwdm`, the `w1xx`, and the test images'). They are VxD services, held by `check-imports.py`'s LE rule (`scripts/imports/README.md`), not PE imports.

**Installation, gated on the selected platform.** `WkTree` points at `WkTreeCm95` until `WkTree31Start` changes it at `Init_Complete` (`vxd_plat.c:984`), after stage 2's `WkPnpInitialize` (`vxd_plat.c:940`). The tree's members therefore cannot select this.

- The hook is installed at the end of `WkPnpInitComplete` (`vxd_pnp.c:5475`, `hookProfiles`), after the platform is chosen.
- It requires all of: `WkPlat31IsWindows95()`; the SHELL device's DDB found (`WkVxdLoaded`); `SHELL_Get_Version` at least 0400h; the PnP thread made.
- Any of the last three missing, on Windows 95, or a zero handle is logged, and registrations stay uncalled, as today.
- Windows 3.x is not touched: its SHELL has neither service (`SHELL.H` keeps them out under `WIN31COMPAT`), and record 0009, section 3.3, already leaves profiles out there.

**Removal.** The hook is removed as the shutdown begins (`beginShutdown`, records 0038, 0048); events still in the ring then are dropped and logged. The callback enters through an entry in `vxd_shell.asm` (`_WkSehBroadcastThunk`, 4 arguments) of the form of `CMTHUNK` (`vxd_plat.asm:589`), as CONFIGMG's handlers do, so WINWDM's FS segment is in place (record 0007).

**The callback** (`WkPnpBroadcast`) never waits, never drives a pass and never allocates:

- Any message other than `WM_DEVICECHANGE` with `DBT_QUERYCHANGECONFIG`, `DBT_CONFIGCHANGED` or `DBT_CONFIGCHANGECANCELED`, and any call after shutdown has begun, answers 1 at once.
- One of the three is appended, with interrupts off (`WkPlatDisable`, as `queueRequest` links its requests, `vxd_pnp.c:597-607`), to a static ring of 16 events in arrival order, and the PnP thread is woken (`WvKeSetEvent(&requestEvent)`, as `wakePnpForFileWorker` does from a DPC, `vxd_pnp.c:633`). If the flag ProfileOwned is clear, it sets it and links one request `REQUEST_PROFILE` kept in static memory (as `REQUEST_STATE` is embedded in its node, `vxd_pnp.c:621`), so nothing is refused for memory; if it is set, the event is only appended, since the request is queued or being served and its drain will come to it. A ring with one slot left takes a Lost marker in that slot instead of the event, and further events while it is full are dropped; each event lost is counted, and the PnP thread logs the count.
- The answer is 1. A broadcast made on the PnP thread itself (from a routine's own call) is queued the same way, never served inline, so it cannot overtake events already queued.

**Serving** (`REQUEST_PROFILE` on the PnP thread, `WkNotifyProfile` new in `wdmnotify.c`, modelled on `WkNotifyTarget`). The ring is drained in order, at most the events present when serving began; if more arrived meanwhile the PnP thread links the request again at the end of the queue, so other queued requests (a removal) are served between, and a broadcast that each delivery causes cannot hold the PnP thread. `shutdownBegun` is checked before each event is told, and once set the rest is dropped; the shutdown waits for a routine that is running as it does for a notice's (`telling`). The query told whose outcome has not been, or none, is kept by `wdmnotify.c` by its number, the sequence number its walk began with, and only the PnP thread reads or changes it. So the state is idle or queried:

- **Query.** If the state is queried, those asked in that transaction are first told `GUID_HWPROFILE_CHANGE_CANCELLED`. Then a new transaction number is taken, every registration is told `GUID_HWPROFILE_QUERY_CHANGE` and records the number (`AskedIn`); a refusal is logged with the registration's driver and does not stop the walk. The state becomes queried.
- **Changed.** Every registration is told `GUID_HWPROFILE_CHANGE_COMPLETE`, whether a query came before or not (`CONFIGMG_Set_HW_Prof` may change the profile directly); the state becomes idle.
- **Cancelled.** In the queried state, the registrations asked in that transaction (`AskedIn` equal to it) are told `GUID_HWPROFILE_CHANGE_CANCELLED` and the state becomes idle. In the idle state nothing is told: a cancellation with no query told before it, or a second one.
- **Lost events.** At a Lost marker, an open transaction is closed: those asked are told `GUID_HWPROFILE_CHANGE_CANCELLED` and the state becomes idle. The events after the marker start from idle, so a later changed event is told to all and a later cancellation is suppressed; a terminal event can never end a query older than a loss.
- **The embedded request** has one owner flag, ProfileOwned, covering both queued and running. The callback sets it, only from clear, as it links the request. It stays set while the request waits, while it is served and while a routine it calls runs, whether or not the ring is empty then. Only the drain clears it, in one stretch with interrupts off at its end: if the ring is empty it clears the flag; if not it links the request again and leaves the flag set. So the list entry is linked at most once at a time, and no event is left in the ring without an owner. `releaseRequest` returns at once for this kind, as for `REQUEST_STATE`, touching neither the request nor the heap, since the request may be linked again by then. At shutdown a linked one is dropped with the flag left set, and the callback queues nothing more.
- **Which query an untagged event ends.** The three broadcasts carry no identity, so a changed or cancelled event ends the latest query told. Every sequence is handled by these rules (each event is told or, for a cancellation, suppressed as above); none is lost by coalescing. The reading of the native producer (4.5) records the sequences CONFIGMG actually makes.
- **Structures.** `HWPROFILE_CHANGE_NOTIFICATION { Version 1, Size, Event }` (`wdm.h:11270`), with `GUID_HWPROFILE_QUERY_CHANGE` cb3a4001-46f0-11d0-b08f-00609713053f, `CHANGE_CANCELLED` cb3a4002-... and `CHANGE_COMPLETE` cb3a4003-... (`wdmguid.h:29-31`).
- **Re-entry.** A routine that registers or unregisters during the walk is handled as for the other categories (record 0005, section 3.7); one registered during a query's walk is not in that transaction.

**What is not promised.** The order against user-mode programs is SHELL's chain order, which WINWDM does not choose, and the routines are told apart from it, usually after it has returned but perhaps while it is still going to others; the 98 SE DDK's "user-mode callback routines and then kernel-mode" for a query (section 4.5.2) is not promised, nor a veto.

### 4.4 Not possible on the driver host, NT 3.1 to 4.0

NT 3.1, 3.5 and 3.51 have no hardware profiles. NT 4.0 has them, but chooses one at boot (the profile menu, `CurrentControlSet\Hardware Profiles\Current`) and keeps it until the next start. NT 4.0 has no Plug and Play manager, no docking event, and no service or notification by which a running system changes profile or tells a driver it did; the host's own tree has no dock. With no change while the system runs, a registration that is never called is the correct behaviour there.

### 4.5 Tests

**Host.**

- `build/wdmsvc_test` (`wdmnotify.c`) covers `WkNotifyProfile`:
  - the walk order, and a refusal logged without stopping the walk;
  - complete told to all;
  - cancel told only to those asked in the transaction, and at a loss or a second query too;
  - a routine unregistering itself, its driver still held when its refusal is named, and one registering, during the walk.
- `build/vmm_pnplife_test` (`vxd_pnp.c`, `vxd_cm95.c`, `wdmnotify.c`) covers the callback and the ring:
  - **Answers.** 1 for every message, at once, with no wait and no allocation (the test's allocator fails the case if called).
  - **Sequences**, each told exactly as section 4.3's rules say: query, changed; query, cancelled; cancelled alone; changed alone; query, query, changed; changed, cancelled, changed (both completions told); query, cancelled, cancelled.
  - **Re-entry.** A broadcast queued from inside a routine is told after the events already queued. One event alone in the ring, whose routine broadcasts a second one (the ring then being empty and the request running): the request is linked once, by the drain; the request list, walked forward and back inside the routine and after the drain, is whole; both events are told, in order; and the flag is clear after the last.
  - **Bounded drain.** A routine that causes one new broadcast at each delivery, with another request (the children's relations) queued behind: that request is served after the first drain, and the ring keeps draining after it; shutdown set during a drain stops further deliveries.
  - **Overflow and shutdown.** Events past the ring's room become one Lost marker and a count; a loss across a query boundary (query told, a second query lost, then changed) closes the first transaction with CANCELLED at the marker and tells the changed event to all; an event arriving at each point from the routine's return on where interrupts come on, the drain's end among them, is told in every case (the drain links the request again, or the callback does); shutdown with the request linked drops it and never frees it to the pool.
  - **An outer broadcast still running.** After the callback has queued an event, a later recipient of the same broadcast makes a synchronous CONFIGMG request, whose passes let the PnP thread run: the event is told then, before the broadcast ends, in order with those before and after it, and never while the callback is on the stack.
  - **When it is installed.** On a 3.x platform, the tree still the 95 one, no SHELL wrapper is called; on 95 without the SHELL DDB none either; below version 0400h no hook is asked for; a refused hook is logged and never removed; a second `Init_Complete` installs no second one.

**Altered copies** (13, `qa/vmm_profile_alter.py`): the callback telling on the PnP thread; events joined by kind; a cancellation told with no query; a second query leaving the first open; the platform, or SHELL's version, not looked at; no mark where events were lost; the request linked whenever the ring was empty; the end of a drain in two stretches; a drain with no bound; told on after the shutdown began; the static request given to the pool; the hook left in place.

**Guest legs, Windows 95 OSR2 in QEMU.**

- **The native producer.** `WKGPROF.SYS` (`src/qa/wkgaps_test.c`) registers for profile changes and logs each event with its order number. It is the producer too: at application time (`_CONFIGMG_Call_At_Appy_Time`) it calls CONFIGMG's own services, first `Broadcast_Device_Change_Message` with the query and with its cancellation, the registration refusing the query so that the log shows the refusal and that it was not passed on, then `Set_HW_Prof` to the current profile. `Query_Change_HW_Prof` is not called: an earlier form of the driver did, and the reading of it stopped at the box of section 4.2, which no one answered. The hook had answered and the query had been allowed, since that box comes only after an allowed query. What was not explained is that the driver's own thread wrote nothing more, though its wait for the producer is bounded: it now says every 10 s how long it has waited. So CONFIGMG itself makes the broadcasts, and no separate test VxD is needed. Each of CONFIGMG's answers is to be CR_SUCCESS, the query's although the registration refused it. What was told is judged by its order: a query and its cancellation, alone or as such pairs repeated, for the first step, and completions alone for the second. Without the current profile's number the second step is not made, and its results have failed.
- **The control.** `WKGPCTL.SYS` makes the same calls with nothing registered, judges CONFIGMG's answers and closes. It is for a run in which `WKGPROF.SYS` does not close: if the control does, what WINWDM tells a registration is in question, if not, the calls themselves or the hook. WINWDM's hook is in SHELL's chain in both runs, since `Init_Complete` puts it there and not a registration.
- **The message bridge.** `WKGBCAST.EXE` (`src/qa/wkgaps_client.c`) calls `BroadcastSystemMessage` to the VxDs with a query, a cancellation, a change, a query and a change, the driver still registered; this checks the bridge alone. A second query straight after the cancellation would not do: section 4.3 closes an open query with a cancellation of WINWDM's own before a second one is told, so a lost cancellation would not be seen. After a query and a change that is not made up, and each of the five, lost alone, changes what is told. It is run when `WKGPROF.SYS` says "ready for WKGBCAST.EXE", within ten minutes; the driver judges that it was told those five, in that order and no more, and then writes its closing lines. The program exits with 1 when a broadcast was not made or was refused.
- **A real dock.** If a dockable machine with Windows 95 is at hand, its "Eject PC" is read too; until then the reading says the producer was the test driver.

## 5. ZwUnmapViewOfSection on Windows 95

### 5.1 What exists

`vxd_wdm.c:912-1006` maps a view of `\Device\PhysicalMemory` as follows:

- **Rounding.** The physical start is rounded down to 64 KB and the length, with what was below, up to 4 KB (`vxd_wdm.c:968-973`).
- **Mapping.** The range is mapped with `_MapPhysToLinear` (`WkPlatMapPhysical`, `vxd_plat.c:447`), whose address "remains valid until the system is shut down" (`KERNEL.DOC`, `_MapPhysToLinear`, which also warns against wasting linear space with it). Nothing there says that two calls give two addresses.
- **Reuse.** A view let go stays in the list `views` (Open FALSE) and is reused only for the next view of exactly the same start and length. A driver mapping varying ranges of one device therefore takes new linear space each time.
- **No serialization.** Map and unmap walk `views` with no lock (`vxd_wdm.c:974-1003`).

### 5.2 A real unmap is not possible with the effective memory type kept

The task asked that a view really be unmapped, by `_PageReserve` and `_PageCommitPhys` at the map and `_PageDecommit` and `_PageFree` at the unmap. That is not done:

- **No unmap of today's mapping.** Windows 95 has no service that removes a `_MapPhysToLinear` mapping (`KERNEL.DOC`, as quoted).
- **No cache control on the other path.** `_PageCommitPhys` on Windows 95 has no flag that sets a page's caching: `PC_CACHEDIS` and `PC_CACHEWT` appear first in the 98 DDK's `VMM.H` (lines 2670-2671, "new for WDM"), not in the 95 DDK's (lines 2369-2377). A committed page's type is then what its PTE bits and the MTRRs give, which need not be the type of the range under `_MapPhysToLinear`, nor that of another alias of the same range. Mixing two types for one physical range is what the Intel SDM, Vol. 3A (memory type aliasing, in "Memory Cache Control"), tells software to avoid. A check of the PTE could only show the bits are clear, not that the effective type equals the other mappings'.
- **Ownership.** `_PageCommitPhys` takes pages "outside the control of the memory manager" or the caller's own (`KERNEL.DOC`). Telling those apart for any physical range a driver names would need a classifier that is hard to make complete (the existing RAM count stops at 2000h pages, `vxd_plat.c:986`).

- **Shared addresses.** A reading on Windows 95 OSR2 of three overlapping views open at once found that at least two had one address. It suggests that the VMM gives a range that lies in one it has mapped before the address it has there; the driver did not print the addresses, and the next reading does. Section 5.3 holds whether it does or not.

So the views stay `_MapPhysToLinear` mappings, as today, and section 5.3 bounds the waste instead.

### 5.3 Proposed: reuse closed mappings that contain the range

- **Mappings, not views, are kept.** A new list holds each `_MapPhysToLinear` mapping made: its physical start, length, linear base and whether an open view is on it. A view is a mapping, an offset into it and the view's own rounded length, the one given back to the caller in `*size`.
- **One open view a mapping.** A view is given a mapping with no open view on it that contains its whole rounded range, at the offset of its start; only when none does is a new mapping made, and kept. Of several that contain it the smallest is taken, so that a short view does not hold the mapping a long one will want. A mapping is used by at most one open view at a time, so open views have distinct mappings; but two mappings can have addresses in common (section 5.2), and so can two open views. Today's reuse was of a closed view of exactly the same start and length; this reuses any closed mapping that contains the range.
- **Unmap.** Of the open views whose own extent, [base, base + its rounded length), contains the address, one that begins at it is taken before any other, and of the rest, or of several that begin there, the smallest. So a driver that lets each view go by its base, as it was given, succeeds in any order, whatever addresses they share, and a further call when none is open answers `STATUS_NOT_MAPPED_VIEW`. An address in the rest of a larger backing mapping, beyond the view's length, belongs to no view and answers `STATUS_NOT_MAPPED_VIEW`. The view found has its mapping marked free and is freed; a second unmap of the address answers `STATUS_NOT_MAPPED_VIEW`, unless another open view has it. The mapping stays for later views.
- **A limit.** Of views that share addresses, one let go by an address inside it, not its base, cannot be told from another that has the address too, and neither can a second unmap of one while another that holds its base is open: the view taken then may not be the one meant, and a later unmap of that one can answer `STATUS_NOT_MAPPED_VIEW`. On NT views do not share addresses, so this cannot come up there. It does no harm to memory: nothing is really unmapped (section 5.2), so every address of every view goes on reading its bytes; what is wrong is WINWDM's record of which mapping is free, and a mapping taken for free gives a later view the same physical range at an address where it is mapped.
- **The lock.** The lists are changed with interrupts off (`WkPlatDisable`), as other short lists of the backend are (`vxd_pnp.c:597-607`); `_MapPhysToLinear` is called with the lock dropped, and the new mapping is linked, already marked used by the view, when the lock is taken again. No VMM service is called with interrupts off.
- **What this bounds.** Linear space grows by the views open at once and by ranges no closed mapping contains, not by each map: a driver that maps a whole BAR once, lets it go and then maps parts of it one at a time takes no more.
- **What stays.** The rounding, the current-process check and the refusals; Windows 3.x is the same backend code and gets the same reuse.

### 5.4 Tests

**Host.** `build/vmm_wdm_test` (`vxd_wdm.c`, its `WkPlatMapPhysical` stand-in at `vmm_wdm_test.c:888` counting calls):

- a view inside a closed mapping makes no new mapping and gets the right offset;
- a view inside a mapping that has an open view makes a new one (two open views, distinct addresses), also for two views of the same base and unequal lengths;
- overlapping open views unmapped in both orders, by interior addresses, each closing its own, where the stand-in gives each mapping addresses of its own;
- the stand-in giving a range within one mapped before its address there, as Windows 95 seems to: three overlapping views let go by their bases in all six orders, and then none left at any of the addresses; a view that begins at the address taken before a smaller one that holds it; the smallest taken for an address inside several, the larger ones still let go by their base;
- a second unmap answers `STATUS_NOT_MAPPED_VIEW`;
- a view given a larger closed mapping: an unmap by an address past the view's length but inside the mapping answers `STATUS_NOT_MAPPED_VIEW`, and the view then still unmaps by an address inside it;
- a mapping made while the lock was dropped (a test hook mapping meanwhile from another view) is linked used, and both views keep distinct mappings.

**Altered copies** (9, `qa/vmm_view_alter.py`): reuse by the exact range only; a mapping with an open view reused; the mapping not freed at the unmap; the whole mapping taken for the view; the new mapping linked free while its maker uses it; the first mapping that will do taken, not the smallest; at the unmap a view that begins at the address not taken first, and the first view there, or the larger of two, taken, not the smallest.

**Guest leg, Windows 95 OSR2.** `WKGVIEW.SYS` (`src/qa/wkgaps_test.c`) maps a 1 MB view of a PCI BAR (QEMU's VGA framebuffer BAR) and lets it go, then maps and unmaps 2,000 views of varying sizes inside it one at a time: `_GetDemandPageInfo`'s free linear count after them equals its count after the first view, neither being 0 (not filled in) nor FFFFFFFFh; reading the BIOS data area through a view still gives its bytes. A second case opens at once a view of the BAR's first 1 MB, one of its first 128 KB (the same base, an unequal length) and one from 64 KB to 256 KB, overlapping both, prints the three addresses, checks that each reads the BAR's bytes at its offset, unmaps them by their bases, in that order and in reverse, and then once more, which is to answer `STATUS_NOT_MAPPED_VIEW`. A view open alone is let go by an address inside it.

## 6. Questions

- **D1** (section 1.5). Taken by the recommended option, delegated: the performance time-out always. The alternative was, on Windows 95, the conservation time-out while VPOWERD reports battery power.
- **D2** (section 3.3). The maintainers' instruction for this work: "ExRaiseStatus only when no handler takes it". Its consequences (a second dispatch of a replacement record, each filter run twice when none takes the original) are stated in section 3.3. The alternative, `KeBugCheckEx(1Eh, code, address, parameter 0, parameter 1)`, is not taken.
- **D3** (section 4.3). The maintainers' decision: profile notifications carry no veto. On Windows 95 every query is allowed: the hook's callback queues the event and answers at once, the routines are told apart from it on the PnP thread, never from inside the callback and in the order the broadcasts came, usually after the broadcast has ended but perhaps while it is still going to other recipients, and a refusal is logged, not passed on (section 4.3 says why).

## 7. Evidence, what changes, what stays

**Table K**, the kernel images read (identity from the PE headers; RVAs from the preferred base 80100000h; each service table is in the section `.data`):

| Release | Time stamp | Checksum | Image size | Service table RVA | ZwCreateSection | Semaphore index | NtCreateSemaphore RVA | Header form (2.2) |
|---|---|---|---|---|---|---|---|---|
| NT 3.1 (511) | 2C51C0E8h | 000C967Ah | 000C2000h | B1850h | 1Ch | 1Dh | 70980h | `*(*(B-8)+0Ch)` |
| NT 3.1 (528) | 2C921D20h | 000C519Ch | 000C2000h | B1850h | 1Ch | 1Dh | 70990h | `*(*(B-8)+0Ch)` |
| NT 3.5 (807) | 2E6A07F7h | 000BCFCEh | 000BE000h | 9DCE8h | 1Eh | 1Fh | 6056Eh | `*(*(B-0Ch)+0Ch)` |
| NT 3.51 (1057) | 2FC653BCh | 000CEC3Eh | 000BBB80h | 40898h | 20h | 21h | 4C1D6h | `*(B-10h)` |
| NT 4.0 (1381) | 3255A915h | 000D90D0h | 000D3FC0h | 47AB8h | 21h | 22h | 581E6h | `*(B-10h)` |

In each image `ZwCreateSymbolicLinkObject` is the section index plus two. Each semaphore routine ends `ret 14h` and returns C000000Dh on its parameter check: NT 3.1 at 80170A70h (511) and 80170A80h (528), 3.5 at 8016065Ah, 3.51 at 8014C2C2h, 4.0 at 801582BCh. The NT 3.1 table and wait slot agree with record 0105's. `docs/legal-provenance.md` gains these readings as interface evidence.

**Changes:**

- `src/kernel`: `wdmpower.c`, `wdmsvc.h`, `wdmsvc.c` (comment), `vxd_hio.c` (`PoRequestPowerIrp`'s admission and its two references, the forget in `IoDeleteDevice`, `PoSetDeviceBusy`), `vxd_wdm.c`, new `vxd_shell.asm`, `vxd_pnp.c`, `wdmnotify.c`, `wdmnotify.h`, `vxd_vmm.h`, `vxd.lnk`, `wkseh_disp.c`, `wkseh_disp.h` (`WK_SEH_FLAGS_MASK`), `wkseh.asm`.
- `src/host`: `hkernel.c` (the tables of section 1.3 and the idle hooks; `PoRequestPowerIrp`, the power queue and `hpowerpure.h` as they are), `hkernel2.c`, `hexport.c`, `hbus.c` (the admission check in `referenceAttachedDevice`, the forget in `WhIoDeleteDevice` with its record, `WhNodePower`), `pcadapter.c` and `pcint.h` (the adapter's remove lock, given back in a `__finally`), `hio120.c` and `hdevqueue.h` (a read of the delete-pending record), `hwdm.c` (the idle thread, the type cells, the bind of `RtlRaiseException` by version), `hmain.c` (the idle thread's end in `shutdownEarly`), `hload.c` (the stub reader and writer shared), `host.h`, new `hobjtype.c` and `hobjtypepure.h`.
- Build: `src/installer/build_msvc.py` (`WK_SEH_HOST_RAISE`, `wkseh_disp.c` and `hobjtype.c` into `WDMHOST.SYS`, `sehhost.exe` in the selftest, `vxd_shell.asm` into the VMM images), and its full build of every affected group (`WINWDM.386`, the `W1xx.386` targets, `WDMHOST.SYS`, the standalone 1.20 image) as the compile and link gate.
- `src/mk/nt.mk` and `v95.mk`: the new tests and altered copies registered in `make check`.
- `src/qa`: the tests and altered copies each section names; the guest drivers and programs `WKGIDLE.SYS`, `WKGTYPE.SYS`, `WKGRAISE.SYS`, `WKGRIRQL.SYS`, `WKGRDPC.SYS`, `WKGPROF.SYS`, `WKGPCTL.SYS`, `WKGVIEW.SYS`, `WKGHAND.EXE` and `WKGBCAST.EXE` (`wkgaps_test.c`, `wkgtype.h`, `wkgaps_client.c`).
- `scripts/imports`: the SHELL rows of section 4.3 for every LE image that links `vxd_shell.asm`. `WDMHOST.SYS`'s list (`scripts/imports/wdmhost.sys.allow`) gains `ntoskrnl.exe!KeReadStateSemaphore`, read as exported by every kernel of table K; `KeReleaseSemaphore`, `ObDereferenceObject`, `IoFileObjectType`, `PsCreateSystemThread` and `KeWaitForSingleObject` are already on it. `WIN95/PORTCLS.SYS`'s (`win95-portcls.sys.allow`) gains `ntoskrnl.exe!_except_handler3`, which WINWDM.386 supplies (`WkSehExports`, `vxd_sehx.c`). check-imports is run on each built image.
- Records changed with this one, in the same merge:
  - 0005: section 3.5's bullets of `RtlRaiseException` and of the two object types; section 3.6's rows of hardware profiles and of idle detection; section 3.7's bullet of sections; section 3.8's "Left".
  - 0007: sections 4.1 and 4a, the dispatcher and the raise now in `WDMHOST.SYS` too, for NT 3.1 and 3.5.
  - 0022: section 4.3's rows of idle detection and of notification, and its lines on sections, `RtlRaiseException` and the object types.
- Docs: `docs/legal-provenance.md`, and the `docs/testing` pages of the guest legs.

**Stays:**

- Windows 3.x keeps today's behaviour for section 4, and gets section 5.3's reuse of mappings as Windows 95 does.
- No view of `\Device\PhysicalMemory` is ever unmapped on Windows 95 or 3.x (section 5.2).
- NT 3.51 keeps `ExRaiseException`, and NT 4.0 its own `RtlRaiseException`.
- Hardware profile registrations on the driver host stay uncalled, which is correct there (section 4.4).
- An unidentified NT kernel keeps today's NULL type cells.

**Guest runs so far**, each one run in QEMU:

| System | Driver | Reading |
|---|---|---|
| Windows 95 OSR2 | `WKGIDLE.SYS` | 26 of 26 checks |
| NT 3.51 | `WKGIDLE.SYS` | 29 of 29 |
| NT 3.1 build 528 | `WKGRAISE.SYS` | 29 of 29 |
| NT 3.1 build 528 | `WKGRIRQL.SYS` | 17 of 17 |
| NT 3.1 build 528 | `WKGRDPC.SYS` | 18 of 18; the raise in a DPC came back handled |
| Windows 95 OSR2 | `WKGVIEW.SYS`, first form | the free linear count the same (0007FC00h) through the 2,000 views; the check that three open views have three addresses failed, since the VMM shares addresses (section 5.3 now closes them by their bases) |
| NT 3.1 build 528 | `WKGTYPE.SYS`, first form | the host's log shows both types verified; the program's open was refused with error 2 (section 2.4's flag), so no handle was asked for |
| Windows 95 OSR2 | `WKGPROF.SYS`, first form | the query told and refused; then the box of section 4.2 |
| Windows 95 OSR2 | `WKGVIEW.SYS`, as it is | 12 of 12; 0007FC00h before and after the 2,000 views; the three views at C541E000h, C541E000h and C542E000h, closed by their bases, a second close of each refused |
| Windows 95 OSR2 | `WKGPROF.SYS`, with the revised producer | 9 of 9; the query (refused, not passed on) and its cancellation, the change, then the five of `WKGBCAST.EXE`, in order |
| Windows 95 OSR2 | `WKGPCTL.SYS`, the control | 6 of 6 |
| NT 3.1 build 528 | `WKGTYPE.SYS` with `WKGHAND.EXE` | passed: the right types taken, the wrong ones refused |
| NT 4.0 build 1381, on NTFS | `WKGIDLE.SYS` | 17 of 17; asked down after 3.7 and 2.3 s, told D3, D0, D3, D0 and nothing more |
| NT 4.0 build 1381, on NTFS | `WKGTYPE.SYS` with `WKGHAND.EXE` | 6 of 6 and 4 of 4: both types verified by the host, the right ones taken, the wrong ones refused |

`WKGPROF.SYS` and `WKGPCTL.SYS` ran before they were made to count nothing of a step that has not ended; every step ended in both runs.

Still to be read in a guest:

- NT 3.5: `WKGTYPE.SYS` with `WKGHAND.EXE`; `WKGRAISE.SYS`, `WKGRIRQL.SYS` and `WKGRDPC.SYS`.
- NT 3.1 and 3.5: record 0007's `WKSEHC.SYS` beside those three (section 3.4).
- NT 3.51: `WKGTYPE.SYS` with `WKGHAND.EXE`.

## 8. What independent review asked, and where it is answered

**Idle detection.**

- **A request against a removal.** Section 1.4, "`PoRequestPowerIrp`": one admission check, taken with the reference; everything read later held to the completion; no check after admission, stated as a limit, since NT does not serialize the power manager's requests with a removal and the driver's remove lock answers it. Earlier forms of this record (a dispatch under the backend's Plug and Play serialization, a check as the power queue hands an IRP on) are withdrawn: neither could close the interval before the driver's first instruction.
- **The device given to `PoRequestPowerIrp`** on the VMM: held to the completion beside the top, and the stack not walked again.
- **Cancel, re-registration and deletion against a send.** Section 1.4, "One lock, and no waiter": the send is made under the entry's lock, so there is no event, no waiter and no entry used after its unlock.
- **The counter.** It stops at the time-out on every path (section 1.4, "Counting"), its increment is exact on every release by the host's own `WhInterlockedAdd`, and one second is credited a tick.
- **A deletion finished by another thread's detach.** Section 1.4, "Deletion": the deletion is on a record of its own while the entry is forgotten, and is handed on only after.
- **Forwarding after a detach.** Section 1.4: the limit is the driver's remove lock's to answer, and WINWDM's own PortCls adapter now has one, given back also when an exception unwinds through it; the other drivers read are listed there.
- **The power state under the lock.** Section 1.4: a copy under `treeLock`, no reference, and the lock order written down.
- **Rundown.** No timer, DPC, work item or completion routine of this record's; one thread that never calls a driver, joined on the host before the shutdown power pass and on a failed start (section 1.6).
- **Registration wakes** keep the deadline (section 1.6). **NT 3.51's own export** is replaced (section 1.3).

**Object types.** Section 2.3: identity and table evidence before any call or header read; the table read at its known place in `.data`, cell by cell, with no scan of other sections; each cell verified alone and published alone; every reference released and the stub freed with the step.

**`RtlRaiseException`.** Section 3.3: the assembly entry bound as the import, its first writes, the saved registers and flags; support below DISPATCH_LEVEL only, and today's fallback elsewhere; the dispatcher's own raises behind the same checks; the start's check on a thread that has ended before the start goes on; the continuation's mask, bounds and frame; the consequences of `ExRaiseStatus` after an unhandled raise. Section 3.4 reads the real prologue, the short stack and the host's combination of dispatcher and unwind.

**Hardware profiles.** Section 4.3: installation at `Init_Complete` by the platform found; no wait in the callback and so no veto; events in arrival order, none coalesced, a loss closing an open transaction; the drain bounded; one flag owning the static request from its queueing to the end of its drain; the promise narrowed to the order and to never telling from inside the callback, an outer broadcast still running being allowed.

**Physical views.** Section 5.2: no real unmap, and why; section 5.3: one open view a mapping, the view's own length at unmap, and views that share addresses let go by their bases.

**The earlier records.** Records 0005, 0007 and 0022 are changed with this one (the header and section 7).
