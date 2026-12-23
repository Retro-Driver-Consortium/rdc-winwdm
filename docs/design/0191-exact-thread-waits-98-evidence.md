# 0191 - What exact system-thread waits on Windows 98 First Edition, Second Edition and Me still need

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed. An independent review read the design once, and its findings are answered in the text. No code is written for it and no guest was run for it. Its code is planned for the version after 1.7 (maintainers).

**Roadmap:** task 1.16, with task 1.17 as its companion in the RDC USB repositories.

This record is where the next work on task 1.16 starts. Record [0137](0137-exact-system-thread-waits-98.md) holds the design of the private wait target, and record [0150](0150-route-b-vendor-thread-joins-98.md) the one driver that used it, which record [0172](0172-wdm-and-kmdf-only.md) removed. Their wrappers, their registry and their host tests are in the tree. This record says what those two leave open, decides how each gap would be closed, and names, for each system, the evidence without which the waits are not called exact there. Where it differs from record 0137, section 7 says so.

## 1. What is so today

- **The native wait.** On all three systems a wait on a referenced system thread stalls or faults (record 0137, section 2). `ZwWaitForSingleObject` is the address of `KeWaitForSingleObject`: it takes five arguments and returns with `ret 0x14`, where its callers pass three.
- **The reported level.** `WKW120.VXD` leaves `IoIsWdmVersionAvailable` to the system on the three systems (record 0042, section 4.2), so a driver that asks for WDM 1.10 gets FALSE and does not choose a join by that answer.
- **The wrappers.** `src/kernel/wkw120thread.c` holds the ten of record 0137, section 3.1. Nothing registers them for drivers: `WK_W120_THREAD_PROFILES` is 0 in the general build, and the candidate and route builds hand them out only privately.
- **The shipped build.** `build_msvc.py` still builds the pair in the mode of record 0150 by default. On Second Edition and Me, with option 1 or 2, the private provider is therefore prepared and activated at each start. Since record 0172 took `WKN6R.SYS` out, no image in this tree asks for its table. The next work either makes this provider the one it publishes or takes the route mode out; it does not add a second one beside it.
- **The RDC USB drivers.** They do not wait for a thread object on these systems whatever level is reported (section 6).

### 1.1 Readings that record 0137 does not list

Isolated legs of the stock probe `WKTHWAIT.SYS`, each a single QEMU emulator reading, with no part of the supplement's thread code in use:

| Leg | Second Edition | Me |
|---|---|---|
| Timed wait on a thread that has already exited | `thw2-98se-only-exited`: the wait does not return | `thw2-me-only-exited`: the same |
| Wait with no timeout on a thread told to end | `thw2-98se-only-object-no-timeout`: does not return | `thw2-me-only-object-no-timeout`: the same |
| `KeWaitForMultipleObjects`, a running thread and a set event | `thw2-98se-only-multi`: `WaitAny` returns 1, the event's index; `WaitAll` with a timeout does not return | `thw2-me-only-multi`: the same |
| Handle wait | `thw3-98se-only-handle`: not called, the target being the five-argument wait | `thw3-me-only-handle`: the same |

A thread that has already exited is no safer to wait for than a running one, and a timeout does not bound either wait.

The candidate's trace (`thw4-98se-cand-on`, `thw4-me-cand-on`, `thw5-98se-cand-on`, `thw5-me-cand-on`) recorded, over a whole start and 90 seconds after it, 31 `Create_Thread` and 31 `Thread_Init` messages on Second Edition and 50 of each on Me, and no `Terminate_Thread`, `THREAD_Not_Executeable` or `Destroy_Thread` for **any** thread, though several thread handles were given out again. So these traces show that no end message was seen. They do not show that the trace would have seen one: no thread known to deliver end messages ended under it. Record 0137, section 3.4, takes them as proof that NTKERN's workers deliver none; section 3.1 asks for the missing control before that is relied on.

## 2. What "exact" has to mean

After a routed wait on a thread returns `STATUS_SUCCESS`, all of these hold:

- **X1.** The thread executes no further instruction of the image that created it, and reads and writes nothing of that image or of the start context.
- **X2.** The wait succeeds only for that thread's own end, never for another thread that got the same handle, body address or VMM thread handle.
- **X3.** A timed wait, an alertable wait, a zero timeout, `WaitAny` and `WaitAll` return what the DDK gives, `WaitAll` consuming nothing until every object is signalled.
- **X4.** A wait begun after the end returns at once. The signal is never lost and never withdrawn.
- **X5.** Every thread that ends signals, however it ends, or the system is not qualified. A missed end leaves an untimed waiter waiting for ever, which is a hang in place of a fault.

## 3. The gaps and how each would be closed

### 3.1 The end of the thread

Task 1.16 asks for a signal "only at a verified VMM transition after which the thread cannot execute". No such transition has been seen on Second Edition or Me (section 1.1), and none was looked for on First Edition. What works in the emulator is the resident continuation (record 0137, section 3.4): the worker comes back to resident code in `WKW120.SYS`, by return or by `PsTerminateSystemThread`, and that code signals and then ends the thread natively.

The continuation gives X1 by construction, since no path leads from the signal back into the owner. It does not give the task's words: when the event is set the thread still executes, in `WKW120.SYS`. The difference is visible to a driver only through the thread itself, for example a priority set on a body whose thread has not finished ending. This is a decision for the maintainers (question 1). It is not made here, and the work does not go past its first stage until it is made.

The first stage reads the VMM transition again, this time with a control:

1. **A control that must deliver.** Under the same trace, end a thread the probe makes itself with `VMMCreateThread` and one of a Win32 process that closes. The control has to show `0x20` and `0x21`, each by itself; one that shows only `0x1F` validates neither. Without it the trace proves nothing about NTKERN and is mended first.
2. **NTKERN's workers.** With a control that delivers, repeat return and `PsTerminateSystemThread`, and compare each worker's VMM thread handle and native body before its end and at the next creation. That tells a thread that is destroyed from one that NTKERN keeps and uses again.
3. **If NTKERN delivers `0x20`,** the VMM witness signals and the continuation only records the exit status. The task's words are met, provided the three points below hold.
4. **If it does not,** the continuation is the only witness, and question 1 decides whether it is enough.

A VMM witness is used only when these are shown, since a raw message names a VMM thread handle and no generation (`threadControl`, `src/kernel/wkw120thread.c`):

- **Order across reuse.** The end messages of a handle all arrive before its next `Create_Thread`. A late `0x20` would otherwise complete the join of the new thread that got the handle, while that one runs. The code then closes the old generation at `Create_Thread`, a message it does not take today.
- **`0x21` alone.** Today `0x21` with no `0x20` before it ends the record's execution and marks ownership uncertain, and signals nothing, so an untimed waiter hangs. The next work makes `0x21` signal a record that has not signalled.
- **Delivery.** A waiter already blocked is woken when `Schedule_Global_Event` is refused and when the retry timer is refused too. Today a double refusal leaves the signal pending until some later control message or wait. If no wake that cannot fail is found, the VMM path is not a witness that X5 can rest on.

`Call_When_Thread_Switched` (Windows 98 DDK, `VMM.H`) is not used as a witness. It says that a thread was switched away, not that it will not run again.

### 3.2 Ends that reach no witness

The continuation is not reached by a worker that is ended inside its owner's routine. Three cases are read, each with a timed wait as the observer:

- A worker ended by `VMMTerminateThread` from another thread.
- A worker whose routine faults, with the user continuing from the blue screen.
- A worker that dies after a creation that succeeded and before its first instruction.

Each reading has to show that the intended worker reached that end, by its handle and body, before its result counts. A VxD that fails `Create_Thread` with carry set is a fourth, separate case: there the creation fails and must leave no record, no handle and no waiter.

If a case delivers `0x20` or `0x21`, the VMM path as mended in section 3.1 signals. If it delivers nothing and can happen without a fault already reported to the user, the system is not qualified (X5). If only the faulting worker is left without a witness, the record of the reading says so and the limit goes to the maintainers (question 2): today the same join stalls too, so the result is not worse, but it is not exact.

### 3.3 Objects that are not tracked threads

Record 0137 refuses an unknown object in the private candidate. A registered wrapper cannot: it is given every event, mutex, semaphore and timer that a driver waits on. A thread that the registry does not know, for example one made before the table was in place, must still not reach the native wait unannounced.

- **A classifier that only reads.** The DDK publishes `DISPATCHER_HEADER` (Windows 2000 DDK, `ntddk.h`), whose first byte is the object's type. A caller-owned event has no object header, so `ObReferenceObjectByPointer` with a type cannot be used to ask: it would read memory in front of the event. The probe dumps the first 16 bytes of the body of a running, an ended and a current thread, and of an initialized event of each kind, mutex, semaphore and timer. The classifier is accepted for a build only if one byte value marks every thread body and none of the others, in every state read.
- **With a classifier,** a tracked thread waits on its event, an untracked thread is refused with `STATUS_NOT_SUPPORTED` and one log line, and everything else goes to the native wait unchanged.
- **Without one,** the wrappers are not registered on that build and the level stays native. Passing unknown objects through in the hope that none is a thread is not an answer.

A refusal can itself mislead a driver that ignores the status of an untimed wait. The refused case is therefore counted, and any such count in the readings of section 5 for a driver that is to be served fails that reading.

### 3.4 The handle wait

The wrapper has the three-argument form, so it is right for the stack where the native name is wrong for every caller. Record 0137, section 3.3, asks for a verified target for each kind of handle a driver may wait on, and that stands. The target of a kind is a fact to be read on each system, not taken from the DDK's declarations:

| Handle | Candidate target | To be shown on the system |
|---|---|---|
| A tracked thread | its event | the handle's body, namespace and generation match the record |
| Event, semaphore, mutex, timer | the body | the native wait on the body follows the object's state, by handle and by pointer alike |
| File | the file object's `Event` member, or `Lock` | which member, if either, NTKERN signals at the end of a request, and that it is initialized |
| An untracked thread, or any kind not shown | none | `STATUS_NOT_SUPPORTED`, logged |

The kind is asked by making the reference with a type (`*ExEventObjectType`, `*IoFileObjectType`). If NTKERN does not compare the type, that question has no answer, and the class of section 3.3 cannot replace it: it tells a thread from the rest, not a file from an event, and an offset for a file applied to an event is a wait on foreign memory. A system where the kind cannot be told is not qualified.

Also read: a handle of another process's table, a closed handle and a handle opened without `SYNCHRONIZE`. The native error comes back unchanged. If the right is not checked natively, the wrapper reads the granted access as the candidate does. The services this adds, the two type objects among them, join the fingerprint of record 0150, section 4.8.

### 3.5 Lifetimes and memory

Record 0137, section 3.2, keeps a record, its events and one native reference until the next start for every thread whose body was given out, because a release can come by a path the wrappers do not see. This stands, and it is what makes X2 true: a body that is still referenced cannot be given to another thread. The three workers of one stock run (`thw2-98se-only-exited`) had the same body address one after another, so the hazard is real.

Its cost is a leak in proportion to the number of threads joined. A driver that makes a thread for each device start is served well; one that makes a thread for each request is not. The reading makes and joins 10,000 threads and records the nonpaged memory used and the time of the last join against the first. The registry is a linear list walked with interrupts masked, so the next work replaces it by a hash of the body and of the VMM thread handle before that reading. That mends the time, not the memory. A bound on the number of records is not a remedy either: refusing a creation at the bound would break the driver it serves.

The pass rule, proposed and to be set against the size of one native body as stage 1 measures it: at most 512 bytes of nonpaged memory for each thread joined, NTKERN's own anchored body included, so 5 MB for the 10,000; the last join within twice the time of the first; no creation refused. A system that misses it needs a way to give records back, which is then designed first. The supported scope, stated in the user documents, is drivers that make threads for devices and not for requests.

### 3.6 Which drivers get the wrappers

A table entered by `WKW120.VXD` at `Device_Init` serves a driver whose imports are bound after it. Each other way of binding is read before the level is raised.

**The rule: an image has all ten names from the wrappers or none.** A thread made natively and waited for through the wrapper is refused, and a caller like `FxSystemThread` checks that status only by an assertion, then lets the object go and moves on towards its unload. A thread made through the wrapper and waited for natively meets the native hang. Each image that is to be served is therefore checked at all the names it imports or looks up, addresses it has saved included, on both paths. One with a mixture fails its system. A body that one image makes and another waits for is mixed in the same way; the counts of refusals (section 3.3) show it.

The ways of binding:

- **Drivers that NTKERN binds itself**, by static import and by `MmGetSystemRoutineAddress`, the two giving the same address.
- **Images already bound**, listed for each system by the probe. They keep the native names, and also keep their earlier answer about the level where they asked before the table was in place.
- **The KMDF pairs.** `FxSystemThread` in this repository's framework source waits on the thread object with no timeout (`src/kmdf/upstream/src/framework/kmdf/src/core/fxsystemthread.cpp`). Which address the framework's import gets on Second Edition and Me, for the own pair and for Microsoft's, is read from the bound image, on each system that is to qualify, First Edition included where a pair runs there. Both pairs meeting the rule above is a pass condition. A framework left on the native wait is a caller of the fault whatever the level.
- **`KeWaitForMutexObject`,** which record 0109 binds to the native wait's address. It is given mutexes, so it stays native. A thread passed to it is outside its contract.

### 3.7 Publication and the level

Today `wkRegisterThreadGroup`'s order in `src/kernel/wkw120vxd.c` is prepare, `AddTable`, activate. Between the last two a caller could bind a create wrapper that refuses, or make a thread that is not tracked, and wait for it through the wrapper afterwards. The next work activates first, so that a name is right from the moment it can be bound. The order at `Device_Init`, at option 1 and at option 2 alike, each step only if the one before it succeeded:

1. Check the fingerprint of the native entries for the running system.
2. Prepare the registry, the classifier, the handle targets and all ten wrappers.
3. Activate, and check that the provider says it is ready.
4. Enter the ten names by one `AddTable` call. Only a success with a table handle that is not zero counts.
5. Publish the same ten to the run-time lookup.
6. Raise the level.

**Exclusion.** Between steps 4 and 5 a static import and a lookup differ, so record 0137's requirement stands: that no consumer binds or looks up during `Device_Init` is proven, reentry from inside `AddTable` included, or the loader is serialized. A test tries to bind and to call between every two steps.

**Failure.** A failure in steps 1 to 5 leaves the native level. If `AddTable` or its removal ends in doubt, the table's storage, the wrappers, the control callback and the native entries stay resident, and any thread made through a wrapper goes on being served. Nothing is taken back once a driver can have bound it.

**The level needs more than the group.** Step 6 keeps every condition of records 0042 and 0083: the option's ordinary binding set complete, the further 6.00 names at option 2, and the reservation generation checked again at each refresh. It is also more than entering a name. `W120_IoIsWdmVersionAvailable` raises its answer only on Windows 2000 today, and `W120_MmGetSystemRoutineAddress` always gives the system's own for this name on the 98 family (`src/kernel/wkw120.c`); both change together. The static answer and the looked-up answer are tested side by side at each option, after each failure above and after a refresh.

`IoIsWdmVersionAvailable` then answers on that system alone as record 0042, section 4.2, had it before the interim.

## 4. Which systems could qualify

| | Second Edition (4.10.2222) | Me (4.90.3000) | First Edition (4.10.1998) |
|---|---|---|---|
| Native wait read | stalls; a fault at teardown | stalls; a fault at teardown | stalls, one timed wait on a running thread (`thw-base-s1`); no teardown fault read |
| Native entries fingerprinted | yes (17) | yes (17) | no |
| Private waits passing | `thw5-98se-cand-on`, first start only; round 4 had four failures | `thw5-me-cand-on`, first start only; round 4 had four failures | not read |
| A real driver's joins read | yes, `RTWLANU.SYS`, by a route since removed | yes, the same | no |
| End message for NTKERN's workers | none seen, without a control | none seen, without a control | not read |
| Could qualify | by the task's own words only if section 3.1 finds the transition; by the continuation only if question 1 allows it and the task's text is changed to say so | the same | not on present evidence; its own full set of readings first |

First Edition shares the VMM version `0x040A` with Second Edition, so the VMM version alone must never select a profile. It stays native until every row of section 5 has been read on it. Whether the other two may be released before it is question 3. Other builds of `NTKERN.VXD`, updated ones included, fail the fingerprint and stay native.

Windows 95 is outside this record: its threads are `WINWDM.386`'s own and their waits pass (record 0137, section 2). So are NT 3.1 to 4.0 and Windows 2000.

## 5. The evidence each system needs

All of it on each system by itself. An emulator reading counts (`AGENTS.md`, "How work is done"). "Stage" is the order of the work; a stage that fails on a system ends the work on that system. Each job's record names the images by SHA-256, the option, and the expected answer of each leg written before the run.

| Stage | Reading | It answers | If it fails |
|---|---|---|---|
| 1 | End messages with a delivering control (3.1) | is there a VMM transition | question 1 decides |
| 1 | Dispatcher headers of all object kinds and states (3.3) | is there a classifier | native |
| 1 | Kinds, targets, rights and errors of handles (3.4) | can the handle wait be served | native |
| 1 | First Edition alone: the 17 entries on two starts, and creation, reference and close | can it be fingerprinted | native |
| 2 | `WKTHCAND.SYS`, extended to import the ordinary names, at options 1 and 2, on the first start and on the second with drivers installed: every wait of X3 on a running, an ending and an ended thread, handle waits, the vendor mask, a mixed `WaitAll`. Expected: no stall, no refusal but the ones asked for | X1 to X4, publication | native |
| 2 | `WKTHWAIT.SYS`, its address leg only, at option 0. Expected: the native addresses of the fingerprint. Its wait legs stall by design there and are not run | no change by default | not released |
| 2 | The three forced ends and the refused creation (3.2) | X5 | native, or question 2 |
| 2 | Context freed at once after the join, then the owner's image unloaded and loaded again, 1,000 times. The image prints from its `DriverUnload`, and its freed pages are filled, so that an unload that did not happen or a late access shows. A removal is not enough: NTKERN did not call `DriverUnload` in record 0150's removals | X1 | native |
| 2 | 10,000 threads made and joined, against the pass rule of 3.5 | memory and time | records are given back by a new design, or native |
| 3 | The waiter behind the teardown fault of record 0042 named, by the caller's address at the wait or the first faulting frame, with the level raised in a test build and the wrappers left out | is this the fault being mended | the level stays native until it is explained. On First Edition no such fault has been read: the same leg is run there, and if nothing faults, its record says so and the stall of `thw-base-s1` is the baseline |
| 3 | Controller disable, enable, removal and rescan at options 1 and 2, on the xHCI rig of record 0042's jobs `w120td2-*` with its USB disk idle, and on an EHCI and a UHCI controller. Worker paths: `rdcumsc.sys`, `rdcuas.sys`, `rdcuvdu.sys` and `rdcunet.sys`. Twice: with guarded releases and with unguarded ones (section 6), whose joins go through the wrappers. Expected: the exit codes of the option 0 control | teardown under a raised level | native |
| 3 | Each KMDF pair that runs on the system, a client that makes the framework start its thread, start to unload, bindings listed (3.6) | the framework's join | native |
| 3 | The controller legs with option 0 and with the group withheld | no change by default | not released |

Stage 1 needs only probes, no change of the product. It is the cheapest part and can end the work, so it comes first.

**Host tests**, each with an altered copy that makes it fail: a creation, reservation, reference or activation that fails at each step of 3.7, with the level then native; an end before creation returns; an end before the wait, during it and after its timeout; the last close racing the signal; the same body, handle and VMM handle given out again; an untracked thread, alone and in a multiple wait, refused with every other object's state untouched; `WaitAll` with one thread not ended consuming nothing; each row of the table in 3.4; the stack balance of the three-argument call on the linked image; an unknown build and First Edition staying native.

## 6. The RDC USB repositories (task 1.17)

The order between the tasks is the reverse of what a dependency on 1.16 would say: the guard in the drivers is right by itself, and it is 1.16 that relies on it.

The references are to commits of those repositories, by which a clone can check them.

- **rdc-usb-function-drivers** (`254e12b4` is 0.1.6.0, `128bd260` is 0.2.0.0; read for 0.2.1.0 at `fe22b2bc`). The four selectors are `RdcuPlatIsNt() && IoIsWdmVersionAvailable(1, 0x10)`. On these systems the first half is FALSE, so the storage, UAS and video drivers and every image on the shared WDM host (`src/adapt/rdcuclwh.c`) wait for an event of their own and not on a thread's object or handle, at the native level as at a raised one. `tests/host/test-join-platform.py` gave 16 checks and 9 image build scripts with no failure at `fe22b2bc`. The video driver's handle is closed at its start there (`VsBootBody`, `src/class/video/rdcuvdsm.c`). Its releases 0.1.6.0 and later have the guard; 0.1.1.0 to 0.1.5.0 do not.
- **rdc-usb-windows** (`08b7866e` is 0.1.7.0, `06b49104` is 0.2.0.0; read for 0.2.1.0 at `7334e404`). The NDIS 5 miniport has the guard at its worker's end, at its worker's start and at its choice of deferred calls. Its releases 0.1.7.0 and later have it in all three places; 0.1.1.0 to 0.1.6.0 do not.
- **What this means for 1.16.** With the wrappers in place an unguarded release would make a routed join, which stage 3 reads. Without them a raised level would bring back the fault of record 0042 for those releases.

## 7. Differences from record 0137

- Section 3.4's "This closes question 1 for SE and Me" is reopened: the traces had no control (3.1).
- The header byte is named as the candidate for the positive classifier (3.3).
- The provider is activated before `AddTable`, not after (3.7).
- `0x21` with no `0x20` before it signals, and `Create_Thread` closes an old generation (3.1).
- The kinds of handle and what must be shown of each are listed (3.4).
- First Edition comes into scope as a third profile with its own readings, as the task has it (question 6 of record 0137).
- The registry's search is no longer linear before the general use (3.5).
- The network legs are gone (record 0172). The RTWLANU readings stay as evidence for the provider.

## 8. Size and risk

About 700 to 900 lines of driver code, mostly the classifier, the handle targets, the registry's index, the end messages and the third profile; 200 lines of fingerprints for First Edition; 800 to 1,000 lines of host tests; and 15 to 20 guest legs for each system, those of stage 1 being four or five.

The risk is in registering `KeWaitForSingleObject`, `KeWaitForMultipleObjects`, `ObfDereferenceObject` and `ZwClose` for every driver bound afterwards. A wrong class or a lost signal hangs or stops a system that works today, in drivers that never join a thread. That is why the group stays behind option 1 and 2, behind the fingerprint and behind every row of section 5, and why "it cannot be proven here" is an acceptable end of this task for a system.

## 9. Questions for the maintainers

1. If no VMM transition exists for NTKERN's workers, is the resident continuation (X1 to X4 met, the thread still ending inside `WKW120.SYS`) enough to call the wait exact and to restore the level? Task 1.16 as written says no. (a) Yes, the task's text changed to say so and the difference stated in the user documents; (b) no, the system then keeps its native level. **Recommended: (a)**: a driver's own use of a join, freeing what the thread used and unloading, is then safe, and that is what the DDK's callers rely on.
2. If a worker that faults and is continued from the blue screen leaves no witness, does that keep the system native? It breaks X5. (a) No: X5 is then restated to leave out that one end, and the limit is stated to users; (b) yes. **Recommended: (a)**, but only if that is the sole case left.
3. May Second Edition and Me be released before First Edition? (a) Yes, each system by its own evidence; (b) only all three together. **Recommended: (a)**.

Sources: the job records and logs named above; the Windows 98 DDK's `VMM.H` (`inc/win98`, the thread messages and thread services); the Windows 2000 DDK's `ntddk.h`; this tree's `src/kernel/wkw120thread.c`, `src/kernel/wkw120vxd_plat.c`, `src/kernel/wkw120.c` and `src/installer/build_msvc.py`.
