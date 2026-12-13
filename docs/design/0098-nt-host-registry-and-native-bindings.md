# 0098. NT host registry operations and native bindings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision after independent
agreement on registry ownership, query access and native binding. The
integration with record 0086 (the System-thread helper, the delete
identity checks, paged pool, the callback visibility below and the
version section's offering rule) is proposed until an independent review
agrees it.

Hosted registry writes and deletions on NT 3.1 to 4.0 keep every handle
they open themselves out of the caller's process, because these kernels
have no OBJ_KERNEL_HANDLE and a handle opened in a program's thread is in
that program's handle table until it is closed. A write or deletion
resolves the full key path in the caller's context (a user-relative path
from the caller's token), copies the path, value name and data into one
block (paged pool, since the Rtl registry routines run at PASSIVE_LEVEL;
nonpaged only if called above it), and opens, changes and closes the key
with KEY_SET_VALUE in the System process. A caller already in the System
process does this directly. Any other caller has it done on a system
thread made for that one call and waits for it (record 0086, section
3.7, the host's one System-process helper); no system worker queue is
used, because critical workers can be waiting in hosted dispatch for a
lock the caller holds. Both operate directly on a supplied handle and
leave it open; that handle is the caller's own.

The System-process helper has this shape, shared with record 0092's
conversion steps. The host makes one persistent system thread at its
start, while it runs in the System process and after the last point
where its load can fail, so the handle PsCreateSystemThread returns is
opened and closed in System's handle table; the thread never ends. A
poster links its request on the helper's list (a spin lock guards only
the list edit), wakes the thread and waits for its own request. The
helper takes no kernel mutex on the caller's thread: NT 3.1 enforces
mutex levels and stops the system (bug check 0Dh) when a thread that
owns a mutex acquires another of the same level, and a caller may own
any mutex when it calls a registry routine (a guest reading of the
first form of this helper, which took a mutex, stopped so on NT 3.1;
the native registry takes none). Short steps run
on that thread directly (record 0092). For a call made through the
helper here, the posted routine only creates the call's own system
thread and closes that thread's handle, still in System's table; the
call's work then runs on its own thread, never on the persistent one.
This keeps three things from deadlocking on one execution slot: a
registry filter that makes its own registry write from its callback, a
node request (HOSTCTL remove, restart, rescan) whose hosted driver waits
for a program thread that is itself inside a registry write, and a
shutdown handler that runs past its bound. Neither KeAttachProcess
(an already attached caller stops the system with bug check 5) nor
OBJ_KERNEL_HANDLE (unknown before Windows 2000) is used. When the host
could not make the persistent thread, a call from outside System fails
with STATUS_INSUFFICIENT_RESOURCES and one log line, and nothing is done
in the caller's process. A caller at APC_LEVEL (for example holding a
fast mutex) is served: it only posts and waits, non-alertable in kernel
mode, and the thread is created at PASSIVE_LEVEL on the persistent
thread. This holds for a caller in the System process too: only a System
caller at PASSIVE_LEVEL runs the work directly, so no registry or token
handle is opened or closed at APC_LEVEL (ZwClose and the registry
services need PASSIVE_LEVEL). Above APC_LEVEL the helper runs nothing and returns
STATUS_INVALID_DEVICE_STATE with one log line; the Windows XP routines
are not callable there (their registry paths are pageable), so no XP
status exists to copy.

At 6.00 the host binds ZwLoadDriver and ZwUnloadDriver when imported
from ntoskrnl.exe or found by a runtime lookup. Both ways give the
same routine, as on native NT. An import of either name from hal.dll
fails, as on native NT, where hal.dll exports neither.

Every handle the host opens for its own use on these paths is opened,
used and closed in System: the call threads, the keys of named writes,
deletions and checks, the saved-log key read by HOSTCTL, the registry
and image-file handles of boot-provider and KMDF loads, the KMDF
Versions keys read to route a KMDF load or unload, and the
temporary event handle behind IoCreateNotificationEvent. At 6.00, a
rules for taking loader admission and the PnP lock are in
[Host lock waits and callbacks](#host-lock-waits-and-callbacks).
Once admitted or already owning admission, a caller holding PnP can
load a hosted KMDF library only at PASSIVE_LEVEL in the System process,
where the load runs inline. A hosted load that would need another
thread returns STATUS_DEVICE_BUSY. A hosted KMDF unload under PnP
returns STATUS_ACCESS_DENIED even when it could run inline.

At 6.00 a call at APC_LEVEL takes the PASSIVE_LEVEL route. The System
helper runs the key lookup, any hosted load or unload, and any call
to the system's routine for a captured path. It gives the system's
routine the host's copy of the caller's string and passes its status
back unchanged. If the System helper cannot be started, the call
returns STATUS_INSUFFICIENT_RESOURCES without reaching the system.
After releasing any admission it took, clearing the native call marks
and freeing the captured path, the host replays the helper's exception
code on the caller's thread. The exception record and context are lost.
Above APC_LEVEL a call is refused with
one log line. Load returns STATUS_INVALID_DEVICE_STATE and unload
returns STATUS_ACCESS_DENIED.

Admission covers the Versions lookup and a hosted load or unload.
A call releases any admission it took before calling the system's
routine. A nested call on the thread that owns admission keeps it.
This lets a framework client's DriverEntry bind its library and lets
the library run down if DriverEntry fails. Native calls made with outer admission or the PnP lock held follow
[Host lock waits and callbacks](#host-lock-waits-and-callbacks).

After a lookup selects the system's routine, the host marks the call
in flight before releasing any admission it took and clears the mark
when the system's call ends. During that interval a request for
HOSTCTL's registry hold returns STATUS_DEVICE_BUSY before HOSTCTL
touches the registry. This keeps a library from being registered
between the lookup and the system's open of the key. A retry can take
the hold once the native calls finish. A boot provider's request can
still take admission during a native call made with neither outer
admission nor the host's PnP lock held.

An argument that is NULL, has a NULL buffer, an empty or odd length, or
faults while it is copied goes unchanged to the system on the calling
thread, without a registry lookup or a System helper call. The system's
open reads only the length and buffer of a kernel caller's string, so a
maximum length below the length is routed by the key like any other.
Every other call is routed by the key it opens, the way the system
derives the driver: established by disassembly of the NT 3.1, 3.50,
3.51, 4.0 and 4.0 Service Pack 3 kernels, the load (its worker in
System) and the unload (in the caller's context) open the service key
with the caller's counted string as given, OBJ_CASE_INSENSITIVE and no
root, following registry links. A failure of that open is the call's
result. The system uses the key's ObjectName value for the driver
object name when present and otherwise derives the name from the key's
own name. It uses ImagePath when present and derives the default image
path from the key's own name. DriverEntry receives the key's object
name as reported by the object manager. The host copies the caller's
counted string whole (no length limit of its own) and, in one System
call, opens it the same way. An open that fails as the system's would
(name or path not found, an invalid name or path, a wrong object type,
an invalid parameter; an empty component inside the registry part, two
separators together or two or more after the name, fails in the Key
parse routine with STATUS_INVALID_PARAMETER, and an empty first
component, as in \\Registry, in the object manager with
STATUS_OBJECT_NAME_INVALID) goes to the system with the
host's copy of the caller's string, where it fails the same way; any other open
failure is refused with one log line. The host then reads the opened
key's object name (ObQueryNameString) and its own name (KeyBasicInformation),
and walks the registered libraries: for each Service value under
CurrentControlSet\Control\Wdf\Kmdf\KmdfLibrary\Versions (read at its
full size and cut at its first NUL, as a C-string reader takes it) it opens \Registry\Machine\System\CurrentControlSet\Services\
followed by that value, the key the framework's loader names, and
reads that key's object name. Each open key has one key control block
per hive cell on these kernels, shared by every open of it, and the
object name reported is that block's full name, so the two handles name
the same key exactly when the two object names are equal; the host
compares them code unit by code unit. Case, a single trailing
separator, an alias through a registry link (inside or outside
Services), a numbered control set that is the live one, a slash or a
NUL: each opens what it opens on the system, and the comparison sees the
key, not the spelling. No cache of recently opened keys is consulted on
these versions. A key that is the library's service key takes the
host's loader or rundown. The hosted load uses the opened key's object
name as the registry path and names the driver object \Driver\ followed
by the key's own name. Native NT uses the key's ObjectName value when
present. When ImagePath is absent, the hosted load uses the
key's own name with a .sys suffix under \SystemRoot\System32\Drivers.
A load returns STATUS_NAME_TOO_LONG if the key's own name has 64 or
more characters. This refusal writes no log line. A key that is not, but
whose own name is a registered library's service name (the library's
key in an inactive control set, in Clone, or a copy) is refused with
STATUS_ACCESS_DENIED and one log line, load and unload alike: native NT
would load that key's image as the library (or answer
STATUS_IMAGE_ALREADY_LOADED), so this is a documented departure, listed
on the approximate-names page; the refusal never maps a second copy of
the library and never hands it to the system's loader. A library whose
service name has 64 or more characters, more than the host's driver
record keeps, is refused the same way with its own log line. Only a
completed walk decides that a key is no library's (the Versions key
absent, or every Service value read without a match). When the
caller's key cannot be opened and the failure is outside the native
fallback set above, the host refuses the call. For a library-key open,
a not-found status still permits a match by the caller key's own name.
Other statuses in the native fallback set skip that Service value. An
unexpected library-key open failure, a Service value too long to form
a counted path (every 6.00 load and unload whose walk reaches it is
refused until it is fixed), or a failure in the name queries, the walk
or the System call also refuses the call. On refusal for any of these
failures, the load returns that
status, or STATUS_UNSUCCESSFUL for a status of the success class other
than STATUS_SUCCESS, and the unload STATUS_ACCESS_DENIED, with one log
line naming the status. None of these refusals goes to the system's own
ZwLoadDriver or ZwUnloadDriver. A reload keeps the registry path of the
first load (the same service key), so the counted string the library's
DriverEntry sees stays consistent. The key-control-block facts: the
Key object type's open routine looks the block up by hive and cell
before making one (NT 3.1 8016e260, 3.50 80151a32, 3.51 801904c8,
4.0 801a6b7a), and the type's query-name routine returns the block's
full name or STATUS_KEY_DELETED (NT 3.1 8017f940, 4.0 801a7cb2); the
load reads the key's object name for DriverEntry (NT 3.1 80188c70, 4.0
8016a4f5) and the unload derives the driver from the opened key (NT 3.1
8015d6bc, 4.0 801af8ff). The routing therefore needs no control-set
reading: an earlier form of this record read Select and opened
CurrentControlSet as a link (OBJ_OPENLINK) to prove a numbered set live,
but only NT 4.0 honours OBJ_OPENLINK on a key open (its open routine
tests the attribute: 4.0 801a8078, Service Pack 3 801abdc2); NT 3.1,
3.50 and 3.51 return STATUS_REPARSE for a link key whatever the
attributes (8016e524, 8015417d, 80191a9d) and follow it, so that form
refused every numbered-set path at 6.00 there. The NT 3.1 reading below
shows both. Handles the host returns to a driver
are the driver's. The event handle IoCreateNotificationEvent returns on
NT 3.1, 3.50 and 3.51 (the host's form; NT 4.0 has its own) is valid
only in the process that called: Windows XP returns a kernel handle,
valid in every process, and these systems have no kernel handle table.
The name is class B there (a kernel-handle broker integrated with close
and reference would be needed), in the binding inventory, the
approximate-names page and README.

The shutdown notice runs its work under a 120-second bound on every
path. At its start, right after the persistent thread, the host makes
one more system thread in System, reserved for the shutdown work: it
waits for the notice, runs the work once and ends. The notice, from any
process at PASSIVE_LEVEL or APC_LEVEL, only signals that thread and
waits for it, so nothing is allocated and no thread is created at
shutdown. The budget is measured in clock ticks and every wait is given
the remaining time as a relative timeout; when it runs out the notice
logs a line and goes on, and the work finishes on its own thread. If the
reserved thread could not be made at the start, the notice makes a call
thread through the helper inside the same budget. If no thread can be
started at all, the hosted shutdown handlers are not called, with a log
line saying so: the work never runs inline, unbounded, on the notice's
thread.

A table query from a program thread walks its table on a call thread in
System (a caller already in System at PASSIVE_LEVEL walks directly). The
walk opens its base and subkeys there, with KEY_READ when the table
deletes, so these are host handles in System's table. The table's
routines are handed back to the caller's thread, as filter notifications
are (below), and so are reads and deletions through a base handle the
caller supplied (RTL_REGISTRY_HANDLE), which only the caller can use.
The call thread reads the caller's path, table and value names and
writes RTL_QUERY_REGISTRY_DIRECT targets in place while the caller waits
in kernel mode, non-alertable, so the caller's kernel stack and pool stay
addressable. An address valid only in the caller's process (a user-space
buffer, for example one passed through a METHOD_NEITHER request) is not
addressable from System: a program-thread caller must pass kernel
addresses in these places, where the native routine, running in the
caller's process, would also take a user-space one. Every hosted caller
known passes kernel addresses.
Right after each of these host opens of a walk that deletes, the walk
references the key object (with the key object type
where the kernel exports CmKeyObjectType) and keeps that pointer with the
handle until the handle is closed. A deletion references the object
through the handle again and requires it to be the kept one: a table
routine may have closed the handle and the number may now name another
object, and then the deletion is refused with STATUS_INVALID_HANDLE and
a log line, nothing deleted. On NT 3.5 to 4.0 the deletion then opens the
kept object by pointer with KEY_SET_VALUE in the System process (on the
call's system thread), deletes the value and closes that handle there.
NT 3.1 is the exception to the open by pointer: its ObOpenObjectByPointer
asks the key type for security while it holds the object-type mutex, and
the registry path then fails the kernel's mutex level check (bug check
0Dh, read in the guest with the first build of this design). On NT 3.1
the deletion takes the key's full name with ObQueryNameString on the kept
object, whose key path takes only a shared executive resource, and opens
that name with KEY_SET_VALUE, both on the call thread in the System
process. This leaves a race on NT 3.1 only: between the name capture and
that open another thread can delete the key and create a new one of the
same name, and the deletion then removes the value of that new key. It
cannot be closed by comparing objects, because each open by name makes a
new key object (a guest reading on NT 3.1 with such a comparison refused
every walk deletion), and NT 3.1 offers no safe open of the kept object
(above). A deletion on a supplied base handle uses that
handle, in the caller's thread. The lazy version lookup reads the Software
hive in the System process the same way.

The registry callback wrappers (record 0066) see the operations they
wrap. When an operation runs on a call thread for a waiting caller,
each notification the wrappers raise there is handed back to the
caller's thread: the call thread waits, the caller runs the callback
chain in its own thread and returns the status, and the call thread
goes on. A filter therefore runs in the caller's thread and process, as
natively, and a lock the caller holds can be taken again by the filter
(a guest reading takes a mutex the caller holds from the filter). The
call thread holds no host lock while it waits, and a filter's own
registry calls make their own call threads. What remains visible to a
filter: the key object in a notification was opened in System (handles
are not passed), and the previous mode it reads is the caller thread's
own, where the native callback runs inside the kernel's Nt service with
the previous mode the Zw call set. When no filter is registered the
wrappers make the raw call. In detail: a named write or deletion's open (or create), change and
close are all seen, on all four systems. The walk's KEY_READ opens and
closes of its base and subkeys are seen in the caller's thread. A walk
deletion's value deletion is seen on all four. On NT 3.1 its by-name
open and close are seen as well; on NT 3.5 to 4.0 the open by pointer
and the close of that handle are not (the kernel's ObOpenObjectByPointer
and ZwClose are called directly), so a filter sees a value deletion on a
handle it saw no open for. A deletion on a supplied handle is seen in
the caller's thread. The query ignores STATUS_BUFFER_TOO_SMALL at each
callback site, including each element of an expanded multi-string. Keep
direct-buffer errors and other callback errors. Use the host walk for
delete-flag queries so native read-only opens cannot defeat the flag.

The host resolves user-relative mutations through the impersonation token,
falling back to the primary token only on STATUS_NO_TOKEN. On that same
no-token path the system process uses .Default. This follows the token
selection in NT 3.51 and NT 4.0 RtlFormatCurrentUserKeyPath, at RVAs
2ef12h and 3023eh on the reference UP kernels. NT 3.1 and 3.5 export the
underlying Zw token calls. Without SeQueryInformationToken the token is
read with no handle in the caller's process: the caller references its
thread and process objects, and a System step opens them by pointer,
opens the thread's token (as self) or, on STATUS_NO_TOKEN, the
process's, queries the user and closes every handle there. Where
SeQueryInformationToken is exported it is used on referenced token
objects. Propagate other token or SID conversion failures.
Keep the existing search behavior for read-only registry operations.
The VMM registry code stays as it is.

Initialize a GUID string's output length and capacity before allocating the
buffer. Publish the allocation result even on failure. Prefer the native
Rtlx sizing exports and then the native Rtl sizing names. The NT 3.1 UP
reference exports both older names, which use its own ANSI conversion tables.
Withhold these bindings if neither native name is available.

Keep native thread priority and time routines first. Gate the fallback
priority by the existing live verification and the fallback runtime by the
existing per-image offset, with a log on refusal. NT 3.1 already pairs its
verified APC query with the hosted enter and native leave.

Use [Microsoft's registry query contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-rtlqueryregistryvalues)
and the local x86 DDK declarations. Host tests exercise access decisions,
borrowed handle ownership, query continuation and GUID allocation failure.
The guest probe exercises the exported calls against a disposable registry
key, once from its DriverEntry (a System thread) and once from a
program's thread (KE2CALL.EXE sends WKKE2 a control request, and WKKE2
runs the writes, deletions, a delete walk and a subkey delete walk in
that thread), checks GUID output and compares the RTL size aliases to native
conversion. It also checks thread priority against a live priority change
where the resolve path supplies it.

## Host lock waits and callbacks

Loader admission serializes initially hosting drivers, boot-provider loads,
reloads, KMDF lookup and hosted load/unload, and the HOSTCTL registry hold.
The PnP event serializes tree changes and snapshots. Both events have thread
ownership for host work. The HOSTCTL registry hold reserves admission on behalf
of a file, with no owning thread. Event waits use the Windows 2000 DDK
`KeWaitForSingleObject` convention for relative and zero-time waits.

`WhHostOutsideBegin` raises one counter under `WhGlobalLock` only when the
calling thread owns admission or PnP. A thread owning both raises it once per
scope. Every marked scope drops its count in a finally block. Nested scopes
keep the guard raised until the last one ends, including when a caller
delegates admission ownership to a System helper. The registry hold's native
call count independently excludes updates between lookup and the system's open.

| Interval | Lock ownership and marking site |
| --- | --- |
| Native `ZwLoadDriver` and `ZwUnloadDriver` | Outer admission, PnP, or both. `kmdfDriverService` marks the inline call after releasing any admission it acquired. The APC-level route is marked on the caller across the System helper. |
| Synchronous IRP dispatch and completion | PnP, with admission also held on initial and boot-provider starts. `callSync` in `hpnp.c` covers dispatch and the pending completion wait for START, STOP, REMOVE, other PnP minors, power, and synchronous USB requests. `sendTimed` marks the bounded worker wait. `WhCallDriver` and `WhCompleteIrp` mark the synchronous dispatch and completion calls made through them. The NT 3.x IRP bindings can also be called by a hosted driver inside an already marked callback. The nonpaged wait block holds the target reference and request storage until the sender and completion routine have both released it. The last release frees a host-allocated IRP. A forwarded caller-owned IRP remains the caller's responsibility. If wait-block allocation fails, the host returns `STATUS_INSUFFICIENT_RESOURCES` before calling the lower driver. The request storage holds a capabilities query's structure, both START_DEVICE resource lists, and a composite USB request's URB and buffer; the sender copies results back only from a request that completed before it left, and the last release frees pool a completed PnP query returned that the sender did not take. A START_DEVICE dispatch's storage-inventory attribution ends when the dispatch returns or unwinds. |
| Hosted entry points | `WhXpRunDriverEntry` and `WhXpFlushReinit` in `hkernel.c` mark admission, and PnP when a permitted inline load is nested under PnP. `callDllInit` and the NDIS binding, lookup and entry-result calls in `hload.c` cover the same owners. `addOne` in `hbus.c` marks AddDevice under PnP, with admission on initial and boot-provider starts. `callUnload` marks DriverUnload under admission for an explicit hosted unload. The PnP worker releases its event before calling DriverUnload. |
| Hosted notifications | `invoke` in `kernel/wdmnotify.c` marks delivery of interface, removal and custom notifications. `WhPnpRun` marks the asynchronous target-change completion when it invokes it under PnP. A call under outer admission keeps that admission marked as well. The interface-notice worker holds neither event when delivering its notices. |
| Image input and WINUSB | `WhReadFile` marks synchronous disk open, query, read and close and the boot image provider's device open, dispatch and pending reply. `WhWinUsbRead` marks its presence probe from before `IoGetDeviceObjectPointer` through release of the file reference, including a pending create. Under a boot provider's request deadline the probe runs on a work item, and the requester's bounded wait for it is marked. `WhUsbBridgeStart` marks the WINUSB open and registration calls. These run under admission when loading or starting the host. USB operations called from a hosted stack inside synchronous PnP dispatch are covered by that dispatch scope. |
| System helpers and registry conversion | `runInSystem` marks the handoff through posting, thread creation and final reply, including a multi-object wait that can relay a callback to the caller. `WhPostInSystem` marks its short-step wait or its inline callback. `WhCallOnSystemCaller` also marks its inline callback. It also marks the wait for a relayed reply. `convertedAcquire` and `convertedPost` mark the conversion gate and dedicated registry worker wait. Either host lock can be held through these paths. |
| Other host waits | `WhWaitForSingleObject` marks blocking waits reached under either lock. These include admission-to-PnP acquisition, USB registration and transfers, composite selection, registry retry and interface, property and activity serialization, notification deregistration, DPC flush, resource and mutex acquisition, interrupt serialization, pending file/registry I/O and the file and buffer gates in the audio helpers. It also covers the controller inventory's bounded scan wait when the caller still holds admission and the join on a host-owned verification thread. `WhWaitForHandle` marks the verification fallback join and the join on the `WhIo120Init` APC probe during startup, before the control device is published. The boot disk and quiet polls wait on local, unsignaled events and depend only on timer expiry. Zero-time tests and idle waits on workers that hold neither event need no mark. |
| Interrupt drain and affinity delays | `irqWait` marks the delay while `WhIrqDisconnect` drains the interrupt generation. `arriveWait` marks the processor-arrival delay from `keSetSystemAffinityThread` and `finishAffinityBind`. These local scopes also cover calls under admission or PnP outside an already marked callback. |

Spinning under the host's spin locks is separate from these dispatcher waits.
The ordinary NT object, registry and HAL calls used for bookkeeping run in
the caller's context. Operations that enter a driver stack, open its device
or run an external entry point are covered by the scopes above.

| Entry | Admission or PnP rule |
| --- | --- |
| Bound `ZwLoadDriver` / `ZwUnloadDriver` | The admission owner re-enters directly, including nested library binding and failed-client rundown. A PnP owner tries admission without waiting. During a marked interval another thread also tries once with zero timeout. Free admission still works, including during a PnP-only interval. Contention gives `STATUS_DEVICE_BUSY` (load) or `STATUS_ACCESS_DENIED` (unload), with a log line when the guard is active. Hosted unload tries the PnP event with zero timeout and keeps its existing PnP-owner refusal. |
| `WK_BOOT_IOCTL_HOST` | Refuses either current owner immediately and silently. The System worker, or the caller already in the System process, rechecks the mark and admission at intervals of up to 10 ms. Once the mark clears and admission is free, the request proceeds. The admission wait expires after 120 seconds and logs one refusal. Both refusals give `STATUS_INVALID_DEVICE_STATE` and zero loaded. The same 120 seconds are a deadline for every wait after admission: the USB match refresh, the WINUSB presence probe (made on a work item the request waits for) and each PnP lock the request takes (a PnP owner can enter a callback that waits for the requesting driver after the request's last check of the mark). Each wait is recomputed from the deadline just before it, work found past the deadline is not begun even when its lock is free, and a PnP lock acquired after the deadline is given back. If the deadline expires before the PnP lock is acquired, the host reports the number of drivers loaded and skips the tree wait. It returns `STATUS_INVALID_DEVICE_STATE` unless the request already recorded an earlier failure. The drivers stay loaded and the host queues the unfinished device-start work. The PnP worker runs that work under admission and the PnP lock, trying each without waiting and keeping what it could not do for the next wake, and a later request runs it too, even one that loads no driver. |
| Kernel `WH_IOCTL_TREE`, `WH_IOCTL_REMOVE`, `WH_IOCTL_RESTART`, `WH_IOCTL_RESCAN` | Refuse the PnP owner silently and refuse requests during a marked interval with a log line. The status is `STATUS_INVALID_DEVICE_STATE` and the byte count is zero. Node requests check both before dispatching a System helper and at the PnP event. A node action's own result is still returned in the status word after the action has been entered. |
| Controller inventory, both IOCTL versions | Refuses the PnP owner, callers above PASSIVE_LEVEL, and a marked interval with `STATUS_INVALID_DEVICE_STATE` and zero bytes. Ordinary PnP acquisition has a one-second bound. The disk scan drops PnP before dispatching disk I/O and rechecks before reacquiring it. |
| Control-device shutdown | Refuses either current owner with `STATUS_INVALID_DEVICE_STATE` and zero bytes. Other callers claim shutdown once and signal the System worker; before the System worker exists a marked caller queues the work on an executive critical worker. If neither System thread is available to a marked caller, the host skips the hosted shutdown handlers, logs the failure, and completes the shutdown IRP successfully. An unmarked caller joins for up to 120 seconds. A marked caller logs that it is starting shutdown work without waiting and returns after the signal. The worker gives the PnP event up to ten seconds and logs a skipped stack phase if that wait expires. |
| HOSTCTL and other control requests | The registry hold is user-only, checks for both owners, and uses a five-second admission bound. Cleanup, status, log, levels, USB listing, storage-unit publication and saved-log requests acquire neither event. User-mode tree and node requests keep their ordinary PnP wait. |
| `WH_IOCTL_SELFTEST` | Runs synchronously. The compatibility probes may wait on their own events or worker completion and acquire neither host event. |
| MSI and RDC helper devices | Validate and answer the helper query synchronously. Neither host event is acquired. |
| Hosted PDO dispatch | Acquires neither host event. USB and composite requests can wait for a transfer, interface selection or completion. Publication and invalidation queue tree work. Other PnP, power and control replies are synchronous. |
| Internal workers | The PnP work item and reload both try their events with zero timeout. The unlock path kicks pending PnP work and releasing admission wakes pending reloads. WINUSB publication and retirement acquire PnP on the asynchronous enumeration worker. Notifications queue that work and return. Transfer completion is separate from tree publication, and the shutdown drain is entered without either event. The System factory and conversion worker do not acquire admission or PnP themselves. Work delegated to a System thread uses the same request rules above. |

The kernel-facing admission and PnP waits use short relative waits and
recheck the counter between them. A request already waiting when an owner
enters a marked interval therefore follows the same refusal rule. With
ordinary contention the waiter can acquire the event when it is released.
Internal admission-to-PnP acquisitions follow that lock order. A PnP owner
can only try admission. Native NT has neither of these host events.

A lock owner can wait on a callback or worker that sends a boot request.
That dependency can hold up the owner until the request's 120-second
admission deadline breaks the cycle. The bound covers admission. Once
admitted, the request uses the ordinary hosted start path.

Event acquisitions put the release in a finally block. Nested finally
scopes unwind marks, owner fields, and in-progress add, remove, IRP and
reload accounting before the corresponding event is signaled.

The host harness extracts production request handlers, lock waits,
the WINUSB probe, DriverEntry and reinitialization wrappers, the System
helper and synchronous PnP dispatch. It checks arrival and expiry of a
boot request during startup, a pending WINUSB create, reacquisition after
a callback raises, and shutdown with a free or busy PnP event. The same
fixture can read the earlier source with `git show` or omit selected guards
from the current extraction to check that the cases detect regressions.

## Active processor affinity and NT 3.1 MP

**Status:** agreed under the maintainers' blanket decision after independent
verification of the masks and x86 MP layout.

Use an exported KeActiveProcessors data symbol where present. Otherwise,
use the running kernel's identity to locate the ULONG copied by its native
SystemBasicInformation handler to the x86 active affinity field at offset
24h. Resolve the pointer at startup and read the live mask without consulting
the loader at elevated IRQL. An unknown image without an export leaves the
binding unavailable. KeNumberProcessors remains a processor count for
its existing callers. This is the host's one active-mask provider: record
0086's 6.00 processor names and its KMDF KeSetTargetProcessorDpc
admission read the mask through it (record 0086, section 3.7). Test a sparse mask, failed identity, and native
data precedence on the host. The guest compares mask population to the
exported count.

The matching x86 NT 3.1 MP image has stamp 2c51c08a and checksum ca3d3.
Its KeLeaveCriticalRegion at RVA 175f6 reads and increments the dword at
KTHREAD offset 194h. The previously listed 2c51c0ca/105832 image is
machine 0166h, so it cannot identify an x86 layout. Use the x86 identity
and keep the dynamic verification of the native leave and hosted enter
pair. On the same image KeSetPriorityThread at RVA 361b6 returns the
byte at thread offset 1cdh. Add that image to the live verification
table. The guest tests changes to the APC disabled state against the
entry state of the same thread.

The installed NT 3.1 UP kernel in the probe base has stamp 2c921d20
and checksum c519c. Its KeLeaveCriticalRegion at RVA 16d56 likewise
changes [KTHREAD+194h], so it uses the same verification.

| Image | Case RVA | Mask RVA | SHA-256 |
| --- | --- | --- | --- |
| NT 3.1 UP | 1ec86 | a9430 | 3a73765d37b3254ae711a9043cdcd03ba1d22a3ca6b12737775224dbc99a305f |
| NT 3.1 installed UP | 1ec66 | a9430 | fa93543f775ef08be70e8d07b5b4ee6317d66a46074e7984e1c6324796833ef0 |
| NT 3.1 x86 MP | 1f766 | ab920 | 7848c8e6dc7348ff1cb121b9f638fd9d0a5b5b0bc19c94ad618d9d6cd766dbaf |
| NT 3.5 UP | 4b246 | 9da70 | 53fbab64fc65db823540bb6987ffeac0b869b09744739c94eb5cdd1ecf3eea58 |
| NT 3.5 MP | 4ab3a | 9f440 | 7f14444861ff70d7998b351d3f570889d8b1425997398871a785e2b3a6c7a0be |
| NT 3.51 UP | 99b9a | 4032c | 16a0f9e28f3e8fba93ff5383cb477667a0dc11b5726ca36805c5545836f20fe1 |
| NT 3.51 MP | 9c2b2 | 42ae4 | 4e8a5b5e3c61bf6cd04cf31a6b0df3a2da784bcaeaa2cfafc7aa72718c9bc4dd |
| NT 4.0 UP | 53a67 | 47570 | 50732823246e25e6165cc309aeb6291b062e3c7f2c5cffeb6ee7c21d3b5869af |
| NT 4.0 MP | 57598 | 4aeb0 | 5b68d9e7810d531a43b93af66729f7ff5abd19e0b1ae83fea5da353a440c9ca1 |
| NT 4.0 SP3 UP | 55996 | 48e50 | 7987c15f22b7ec180887472a47069589cda3560039f65d6990d13b4ea0c7d20c |
| NT 4.0 SP3 MP | 594d6 | 4c750 | f0976363584633423904459695276900049359b2ff915d975a7a4b9d228f61f5 |
| NT 4.0 SP6a UP | 57c45 | 4a6f0 | a019784c86f2c8490961e492c6ec888b59a83eb484b53d825b0b5603f6992d12 |
| NT 4.0 SP6a MP | 5b987 | 4e1e0 | 5013668d9d887f1a723f4bb5adc6e7187eca36ecb428358e4bd16f49709f3b62 |

Disassemble from each case RVA above. The initial count load references
the KeNumberProcessors export, then stores at result offset 28h. The next
load references active affinity and stores at result offset 24h.

## NT 3.1 tick data

**Status:** agreed under the maintainers' blanket decision after independent
verification of the query ABI, timer rearm and wrap publication.

NT 3.1 UP and x86 MP KeQueryTickCount, at RVAs 5b90h and 5c40h,
zero the upper word and load the kernel's single live dword from
RVA 97088h and 99088h respectively. This single word cannot back the
DDK's three-word KSYSTEM_TIME inline reader. Keep native data export
precedence where available. For the shadow, have the sampling DPC rearm
with a relative due time of -1 (one 100 ns unit), so the
next eligible timer tick can run it even when the clock period differs
from the previous fixed 10 ms interval. A DPC can be delayed by IRQL
or other queued work. Publish the tracked high word on wrap, with the
existing High2, LowPart, High1 store order. Mask local interrupts across
the wrap stores so an interrupt reader cannot preempt the publisher and
spin waiting for its two high words to match. A host test crosses a wrap
and a guest probe compares the shadow with the native query.

## Thread runtime counters

**Status:** agreed under the maintainers' blanket decision after independent
verification of the runtime offsets, scaling and output order.

Supply existing WhRuntimeRead on the additional identified kernels below.
Their native ThreadTimes case loads two consecutive dword counters, scales
each by the same increment returned by KeQueryTimeIncrement, and copies
them into the result at +10h (kernel time) and +18h (user time). Return
the underlying tick counts. Keep native export precedence and refuse
unverified variants. The installed NT 3.1 case at RVA 716c0 copies two
64-bit values directly from offsets 38h and 40h into those time fields.
It does not provide the raw dword tick counters required by this adapter.
Leave NT 3.1 unresolved with a log until the updater and its time units
and synchronization are verified.

Read NtQueryInformationThread's service number from matching NTDLL.
Identify the native service table by matching neighboring exported Nt
entry addresses to their NTDLL service numbers. Follow the ThreadTimes
case (information class 1, size 20h). Hashes are listed above.

| Image | Service number | Service table RVA | Entry RVA | Counter loads | Kernel and user offsets |
| --- | --- | --- | --- | --- | --- |
| NT 3.5 UP | 99 | 9dce8 | 57cd4 | 57eaf, 57ec5 | 30, 34 |
| NT 3.5 MP | 99 | 9f6c4 | 58096 | 58271, 58287 | 30, 34 |
| NT 3.51 UP | 104 | 40898 | 7b6d2 | 7b8b0, 7b8c9 | 138, 13c |
| NT 3.51 MP | 104 | 43058 | 7ddf2 | 7dfd0, 7dfe9 | 138, 13c |
| NT 4.0 UP | 110 | 47ab8 | 8fb3e | 8fd16, 8fd2e | 138, 13c |

Check known and unknown identities and adjacent counter reads on the host.
The probe verifies that a bounded kernel-mode workload advances only the
kernel counter on the current thread.

## Version reporting, queued locks and legacy facilities

**Status:** agreed under the maintainers' blanket decision after independent
verification of the export matrix and x86 queued-lock ABI.

Read version facts at host startup. Prefer PsGetVersion and native
NtBuildNumber, then query CurrentBuildNumber or CurrentBuild under
Windows NT\CurrentVersion when no native build is available. Read
ProductOptions\ProductType and decode WinNT, LanmanNT and ServerNT,
with RtlGetNtProductType where the value is missing. Use the cached
NT 4.0 suite mask from the existing executive startup together with
the suites named in ProductOptions\ProductSuite (record 0086 read the
same values for its 6.00 answer).
Read the CSD text from PsGetVersion or CurrentVersion\CSDVersion, and
decode the Control\Windows DWORD when present. Parse a numbered Service
Pack string when no usable DWORD exists. The inspected NT 3.x kernel
resources do not identify a service pack directly. A file revision is
not a service-pack number. Use zero when no source identifies the pack.

Keep native RtlGetVersion and RtlVerifyVersionInfo first. On the four
legacy hosts provide the cached facts in either version buffer shape.
Which names are offered at which level and option is record 0086's
(section 3.7): RtlGetVersion at 6.00 and under WdmApproximate, not
by default; RtlVerifyVersionInfo under WdmApproximate (and at 6.00),
not by default, on all four; VerSetConditionMask by default. Under the
option RtlGetVersion and RtlVerifyVersionInfo are offered on NT 3.1, 3.5
and 3.51 as well as 4.0, because this record's cached facts supply the
version there.
This record supplies the one implementation behind all of them on NT
3.1 to 4.0, the 6.00 provider included, which answers from the same
cached facts.
RtlVerifyVersionInfo and VerSetConditionMask follow the Windows XP
kernel (ntoskrnl.exe SHA-256
e4efb6a6eb681d07c0ffff1ea60cfd9da92506ab2472fa1f5a91932c0a6c9ef2,
disassembled with Capstone: RtlVerifyVersionInfo at 432788h, its
comparison helper at 43a7afh, its condition extractor at 432833h,
VerSetConditionMask at 432751h). The Windows 2000 kernel exports
neither. VerSetConditionMask places the condition (low three bits) at
three times the index of the type's highest bit, sign-extends that
32-bit word, sets bit 63 and returns 0 for a type of 0. Verification
fails only an empty type mask as an invalid parameter and does not
check the structure size. A suite mask of zero is skipped; otherwise
each requested suite bit takes VER_AND (all present) or VER_OR (one
present), and any other condition is an invalid parameter. Major,
minor, service-pack major and service-pack minor form the hierarchy:
the first selected field's condition (the next one's while it is
VER_EQUAL) applies down the chain, a differing field settles it, an
equal one passes on to the next, and an equal service-pack minor must
satisfy the condition itself. Minor and service-pack minor compare as
signed decimal text, the others as signed numbers. Build, platform
and product type are then checked each with its own condition, outside
the hierarchy. A mask without bit 63 takes the earlier packing at the
offsets the kernel reads. The guest probe checks a major-then-build
mixture, an equal major under VER_GREATER, a minor whose text order
differs from its numeric order, the mask bits and a basic-size
structure on all four hosts.

Use the existing WkXpAcquireQueuedLock and WkXpReleaseQueuedLock MCS
implementation on NT. The caller's KSPIN_LOCK holds the tail, and each
stack handle holds its successor link and wait/owner state. The normal
operations raise to DISPATCH_LEVEL and restore the saved IRQL. The DPC
forms leave IRQL and OldIrql alone. The x86 entry points use the XP DDK
fastcall ABI. Drivers must never use a mixture of queued and ordinary
spin-lock operations on one KSPIN_LOCK.

The reference NT 3.1 kernel exports neither bug-check callback routine
nor the dispatcher callback list. NT 3.5, 3.51 and 4.0 export both
routines, and the resolver already selects them before host fallbacks.
None of the four exports either debugger enable/disable routine. Keep
the legacy fallback bindings for callers that handle failure. Return
FALSE for callback operations without a dispatcher, and
STATUS_NOT_SUPPORTED for debugger controls without a native provider.

The reference NT 3.5, 3.51 and 4.0 HALs export HalSetTimeIncrement,
but the kernels do not export ExSetTimerResolution. The kernels
already call the HAL and store the resulting interval in their own
resolution path. The import call sites are 52e74h/52ed5h, 4a71bh/4a77ch,
and 561f0h respectively on the stock UP kernels. A host lock and
counter would neither serialize with this path nor preserve its
accounting. Retain the existing clock-period approximation until a
shared native resolution entry point can be verified.

ExUuidCreate is absent on the four hosts. The later NtAllocateUuids
entry point does not establish an all-host node seed or a safe kernel
allocation contract. Leave the import unresolved until there is a
verified MAC provider or a host-local seed and clock sequence that
preserve node and time uniqueness across host reload and clock rollback.
NT 3.51 ExRaiseException at RVA 3cabch dispatches locally first and
captures a different caller stack position from NT 4.0's
RtlRaiseException at RVA 311a4h. A wrapper also changes the captured
caller. Leave the existing approximate raise pending a verified NT
3.51 first-chance dispatch entry point and continuation ABI.

Use the Windows 2000 and XP DDK layouts and the WDK contracts for
[version verification](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-rtlverifyversioninfo),
[queued locks](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/queued-spin-locks),
[timer resolution](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-exsettimerresolution)
and [UUID creation](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddk/nf-ntddk-exuuidcreate).
ReactOS 0.4.16, commit 822e8647792a2c43f033e3e00ed273d59f163c7b,
sdk/lib/rtl/version.c and ntoskrnl/ex/uuid.c are behavioral references.

Exercise version facts, parsing, selector errors and ordered comparisons
on the host. Use the GCC thread tests for FIFO and the tail/link race, and
check the NT adapter's IRQL transitions with the queue in its caller's
word. WKKE2 reads the version data, safely registers and deregisters a
callback where native, queries unsupported debugger control, and runs
two workers through both queued-lock pairs.

The integrated host was read in the guest (WDMHOST SHA-256
076a826ae6b77c4e887bd2c414e4ccbe34a68837eb21b3a8ea33dac68a39c7a0,
HOSTCTL
7fb446095c66b463303a5a74a39c8d9747edf0b6633ae4167c7d53d305b48da1, WKKE2
44df99b1ddbbd6f054b9a964b1f0ac7d3f87b910da2bd6231334d3276fd037ff,
KE2CALL
36d17a6d269d17dad4b7151d1c7b3faa185adf95cecbbc2e714807df9a870574): WKKE2
jobs wwxntke-nt31-k2-15 (NT 3.1 build 528), wwxntke-nt35b-k2-15 (NT 3.5
build 807), wwxntke-nt351-k2-15 (NT 3.51 build 1057), wwxntke-nt40-k2-15
(NT 4.0 build 1381) and wwxntke-nt40mp2-k2-15 (NT 4.0 on two processors,
mask 3) passed every check, none failed. They cover the version data and
the XP version rules, the callback registration, the debugger control
query, both queued-lock pairs with two workers (on separate processors
in the two-processor guest), and the registry write, the named and the
borrowed deletion, the query table with a deletion, the subkey delete
walk and the cleanup, each once from the test driver's own System thread
and once from a program's thread (KE2CALL.EXE sends a control request
whose handler runs the same sequence in the caller's thread; the report
reads that thread as not System). On NT 3.1 the walk deletions used the
open by name above, without an object comparison. The host's own
self-test releases an executive resource by its owning thread, as the
kernel's routine requires. xHCI98: nothing to take; it deletes registry
values only on a handle it opened itself (ZwDeleteValueKey, found at run
time on x86, and on Windows 98 it writes the value empty instead), has
no delete walk and no NT 3.1 path, and uses no executive resources.

The host with the System-process helper of this record's first section
(one persistent thread, per-call threads made there, notifications
handed to the caller's thread, no kernel mutex on the caller's thread)
was read in the guest (WDMHOST SHA-256
41aeb82aeb432a1df30c0f73425a5b56aedf2f66ad8434247c16fcfecef1116c,
HOSTCTL
7fb446095c66b463303a5a74a39c8d9747edf0b6633ae4167c7d53d305b48da1, WKKE2
7c3c06c6f1a5109350e71b37e4e75f7010fb4f4330f946a081164b8ace2495f9,
KE2CALL
5f82ee8f3f4fce7bf23274b84577eb333379c425bff966167b4507c99ae2186c): WKKE2
jobs wwxntke-nt31-k2-20, wwxntke-nt35b-k2-20, wwxntke-nt351-k2-20,
wwxntke-nt40-k2-20 and wwxntke-nt40mp2-k2-20 (two processors, mask 3)
passed every check, none failed. Besides the sequence above, three
checks run in the program's thread: a registered filter whose
set-value callback takes a mutex the calling thread already owns, with
a five-second limit, which succeeds only when the callback runs in that
thread and sees its process (it is called once); a write and deletion
while the caller holds a fast mutex (APC_LEVEL); and a write and
deletion relative to the user's key (RTL_REGISTRY_USER, the token read
in System). The first form of the helper, which took a kernel mutex on
the caller's thread, stopped NT 3.1 with bug check 0Dh in a registry
write from the program's thread and in a shutdown (jobs
wwxntke-nt31-k2-16 and wwxntke-nt31-ref-7, WDMHOST 503e716b); the
probe's own mutex has level 1 for the same NT 3.1 rule
(docs/testing/wdm-600-nt-readings.md, section 4). These readings
supersede the hashes above. xHCI98: nothing to take; it creates its
threads at its own start and closes each handle there, and has no
registry filters or program-thread registry path.

The host with the reserved shutdown thread, the KMDF Versions walk in
System and the PASSIVE_LEVEL-only direct path (WDMHOST SHA-256
61cea67faefbb5fa6ac646ae3d4d12f8e53ddc7d7a7727a0a57b555c555dfad8,
WKKE2 b5e2b66713820a1db6d95c062ba927ee5611803e28bcd0bc0b02da48dc9a15a9,
KE2CALL
93e704f389ec8c7023be6ddaf7f4d94117956d0e76ab891e90d7b6a653ab6c01,
HOSTCTL
7fb446095c66b463303a5a74a39c8d9747edf0b6633ae4167c7d53d305b48da1) was
read again: WKKE2 jobs wwxntke-nt31-k2-21, wwxntke-nt35b-k2-21,
wwxntke-nt351-k2-21, wwxntke-nt40-k2-21 and wwxntke-nt40mp2-k2-21 (two
processors) passed every check. Two checks are new. In the program's
thread, IoCreateNotificationEvent returns a signalled event whose handle
in the program's table names the same object; on NT 3.1 this is the
first reading of an open by pointer of an event object, and it passed
without a stop (unlike a key, above). A System thread holding a fast
mutex (APC_LEVEL) writes and deletes a value relative to the user's
key, which now runs on a call thread. Every one of these jobs, and the
WKKEX jobs wwxntke-<nt31|nt35b|nt351|nt40>-ref-9, ended with the guest
restarting from the safe-to-turn-off box (the test rig presses its
Restart button and requires the restart), so the shutdown notice
completed on every system. These supersede the hashes above. xHCI98:
it met the same shutdown hazard on Windows 98 SE, where a system thread
created during the S5 transition never returned, and also provisions
its threads at start instead (hcd_susp.c, the completion workers).

The host whose KMDF lookup failure refuses the load or unload and whose
reload keeps the first registry path (WDMHOST SHA-256
873f4ba12cc89bb6cb52a2d2a1be482ba2d5a1ab12092216325c6e3bbf5b8237,
WKKE2 b5e2b66713820a1db6d95c062ba927ee5611803e28bcd0bc0b02da48dc9a15a9,
KE2CALL
e0f3fb8bee9bf10f981460338f35e72aa8e5f74c355616f085c322093ea5abb9,
HOSTCTL
7fb446095c66b463303a5a74a39c8d9747edf0b6633ae4167c7d53d305b48da1) was
read again: WKKE2 jobs wwxntke-nt31-k2-22, wwxntke-nt35b-k2-22,
wwxntke-nt351-k2-22, wwxntke-nt40-k2-22, wwxntke-nt40mp2-k2-22 (two
processors) and wwxntke-nt40-k2-24 passed every check, and the WKKEX
jobs wwxntke-<nt31|nt35b|nt351|nt40>-ref-11 and wwxntke-nt31-ref-13
gave the expected bindings. The shutdown proof is now stricter: the
rig presses Restart only after a screen shows the safe-to-turn-off box
(exact pixels of its icon and message), so a reset during the shutdown
cannot pass for a finished one. Every job above ended that way, in two
forms of the rig: in the first
(wwxntke-<nt31|nt35b|nt351|nt40|nt40mp2>-k2-22 and
wwxntke-<nt31|nt35b>-ref-11) the box was matched on a fresh screendump
before Enter; the second (wwxntke-nt40-k2-23 and -24,
wwxntke-<nt351|nt40>-ref-11, wwxntke-nt31-ref-12 and -13,
wwxntke-nt31-res-5) also required the guest to be running before and
after that screendump. Neither form tells a guest reset that arrives
between the screendump and Enter from the Restart; the readings of the
next host, below, use a rig that does. The failure paths of the lookup
are host tests only (no guest can make the System call thread fail on
demand). xHCI98: its test rig proves the end of an NT shutdown by every
processor halted with interrupts off; the box on screen is the same end
state seen from the display.

The host that routes a KMDF library named through the active numbered
control set like CurrentControlSet, refuses one named through any other
set, and maps a lookup status of the success class other than
STATUS_SUCCESS to STATUS_UNSUCCESSFUL (WDMHOST SHA-256
c83cf3a75bd2ff4a75a9e2913cbef4ca6a13737467e79227bd84123c4256bb4f,
WKKE2 b5e2b66713820a1db6d95c062ba927ee5611803e28bcd0bc0b02da48dc9a15a9,
KE2CALL
e0f3fb8bee9bf10f981460338f35e72aa8e5f74c355616f085c322093ea5abb9,
WKKEX b3db78ca20bb0f1ba8adba2ca68e947136093115cebd413fa725f6fdbdfd41c9,
WKRES 0101d332d626e1002778238f8d8c7ebab9d757b721a6e5c819c363184c9b2a3e,
HOSTCTL
7fb446095c66b463303a5a74a39c8d9747edf0b6633ae4167c7d53d305b48da1, and
for the WKRES job
f9df05d14e7a9aad2b5113cf3ebfbdaa78423d176ec26f748453ab270b78fcb7) was
read again: WKKE2 jobs wwxntke-<nt31|nt35b|nt351|nt40>-k2-25-r6 and
wwxntke-nt40mp2-k2-25-r6 (two processors, cpus=2/2) passed every check,
the WKKEX jobs wwxntke-<nt31|nt35b|nt351|nt40>-ref-14-r6 gave the
expected bindings (c000007a with the expected missing names on NT 3.1,
3.50 and 3.51; NT 4.0 loads), and WKRES job wwxntke-nt31-res-6-r6 passed
195 checks with both grant-order checks. The control-set routing and
the status mapping are host tests only: a guest load of a registered
KMDF library is not part of these probes. All these jobs ran on the
rig that tells a reset from the Restart. QEMU stops the guest instead
of resetting it, keeps the QMP events in order and logs every key code
put into the PS/2 keyboard, every byte the guest reads from the
keyboard controller, every controller command and a triple fault. The
rig takes its marks right before the first Enter and requires, after
them: exactly one SHUTDOWN event, reason guest-reset, and none before;
Enter put into the keyboard, taken off its queue by the guest's next
read, which returns the Enter make code; then the controller reset
pulse (command 0xfe, the reset the NT HAL's reboot routine uses); no
triple fault; and the stopped frame the size of the frame the box was
seen in (a stop screen is a text mode). So a reset before the guest
read the Enter fails, and so does a stop screen with automatic
restart. What the rig cannot see is an unrelated reboot by the HAL
after the guest read the Enter; telling that apart needs a view of the
guest's own code path. xHCI98: its rigs also stop QEMU at a guest
reset (-action reboot=shutdown) and do not tell its cause apart.

The host that reads the service path the way the system does (case, a
single trailing separator, empty components, a NUL, a slash) and proves
a numbered set live by the CurrentControlSet link as well as Select
(WDMHOST SHA-256
6697637873c8d66a11922382a8cbc0bc1b7fcc7dfbd274ac1844556d9a86b85e,
WKW600T 8b4b61554d6e4aa82ebaa27c642f5cf8c7573738d589531aebdea1f2ae844045
on the WDM 6.00 rig, the other images as above) was read again on the
same rig: WKKE2 jobs wwxntke-<nt31|nt35b|nt351|nt40>-k2-25-r9 and
wwxntke-nt40mp2-k2-25-r9 (cpus=2/2) passed every check, the WKKEX jobs
wwxntke-<nt31|nt35b|nt351|nt40>-ref-14-r9 gave the same bindings
(c000007a with the expected missing names on NT 3.1, 3.50 and 3.51; NT
4.0 loads), WKRES job wwxntke-nt31-res-6-r9 passed 195 checks with both
grant-order checks, and the WDM 6.00 jobs wwxntke-w6-nt40-default-7-r9
(1.10, c000007a, 33 ok) and wwxntke-w6-nt40-600-7-r9 (6.00, 63 checks, 0
failed, 51 ok) matched the earlier counts; every job ended with the
restart proof above. The spelling and link checks are host tests only,
like the routing they guard.

The host that routes ZwLoadDriver and ZwUnloadDriver by the key the
path opens (WDMHOST SHA-256
f0ebeda9741b71f8a8b1a817b0a1037af5e28e256541ee2e1c96b00904ca4a7d,
WKW600T 6f5a3567edbfedd9cbd8535adee68956ea52412e8f6fd88dd6333c7d232e2652
on the WDM 6.00 rig, the other images as above) was read again on the
same rig: WKKE2 jobs wwxntke-<nt31|nt35b|nt351|nt40>-k2-25-r10 and
wwxntke-nt40mp2-k2-25-r10 (cpus=2/2) passed every check, the WKKEX jobs
wwxntke-<nt31|nt35b|nt351|nt40>-ref-14-r10 gave the same bindings
(c000007a with the expected missing names on NT 3.1, 3.50 and 3.51; NT
4.0 loads), WKRES job wwxntke-nt31-res-6-r10 passed 195 checks, and the
WDM 6.00 jobs wwxntke-w6-nt40-default-7-r10 (1.10, c000007a, 33 ok),
wwxntke-w6-nt40-600-7-r10 and wwxntke-w6-nt31-600-1-r10 (6.00, 65
checks, 0 failed, 51 ok) matched; every job ended with the restart
proof above. WKW600T now asks ZwLoadDriver, at 6.00, for the host's own
service through \Registry\Machine\System\ControlSet001\Services\WDMHOST
and through CurrentControlSet: no library, so both went to the system,
which answered STATUS_IMAGE_ALREADY_LOADED (c000010e) on NT 3.1 and
4.0. The host's own DriverEntry log line shows the registry path the
system passes, the key's object name
(\REGISTRY\Machine\System\ControlSet001\Services\WDMHOST on NT 4.0).
The same probe under the previous host (WDMHOST SHA-256
6697637873c8d66a11922382a8cbc0bc1b7fcc7dfbd274ac1844556d9a86b85e, the
one that read the CurrentControlSet link with OBJ_OPENLINK; job
wwxntke-w6-nt31-600-link-1 on NT 3.1) refused the ControlSet001 load
with "host: KMDF service lookup failed (c0000034)": its link open
followed the link to ControlSet001, which has no SymbolicLinkValue, as
the disassembly above says; the CurrentControlSet load went to the
system (c000010e). The routing of a registered library (identity,
alias, inactive set, Clone, long names, the failure paths) is host
tests only: no KMDF library is registered in these guests.

Read once more on the host before the native-fallback changes (`WDMHOST.SYS` `4e6699304f54b65d4df5b2bbd016da9e826f7d156a577f46bc4c5bfbcd44e584`, `HOSTCTL.EXE` `2fc162b2819ac502ee2f9c13387f1864aea7c5ac8aaeac50b4859a6e981dea04`, same `WKW600T.SYS` `6f5a3567edbfedd9cbd8535adee68956ea52412e8f6fd88dd6333c7d232e2652`; ids `wwxntke-nt31-k2-25-r13`, `wwxntke-nt40-k2-25-r13`, `wwxntke-w6-nt31-600-1-r13` and `wwxntke-w6-nt40-600-7-r13`): all four exited 0. The WKKE2 reading passed on NT 3.1 and on NT 4.0 (`cpus=1/1`, 62 pass lines, none failed); the `600` reading gave `65 checks, 0 failed` and 51 ok on both, with `SERVICELOAD` for `ControlSet001` and for `CurrentControlSet` answered `c000010e` and the one `IoGetDeviceInterfaces(KSCATEGORY_AUDIO)` selftest line as before. The same four readings on the rebased host (`WDMHOST.SYS` `6db55636cd33f9d579e844aec986ae66443f49e9f8ce8639e0e35e7b852d75f7`, ids ending `-r12`) gave the same results, so the host before the native-fallback changes changed none of them.

Remaining limits of this record, each stated above: the native NT 3.51
and 4.0 grant-order reading of the Lite resources (record 0096); the
owner and waiter priority boosts and the wait diagnostics of the NT 3.1
Lite resources (record 0096, class B); the user-mode capture of
SeCaptureSecurityDescriptor (record 0107); the event handle of
IoCreateNotificationEvent on NT 3.1, 3.50 and 3.51, valid only in the
calling process (class B); the rig's residual, an unrelated HAL reboot
after the guest read the Enter; the refusals of the KMDF route (a key
that carries a library's name but is not its service key, a library
service name of 64 or more characters, a failed open other than as the
system's, a failed name read or walk), departures from native NT that
never hand a library to the system; the refusals in
[Host lock waits and callbacks](#host-lock-waits-and-callbacks);
only the exception code from the System helper is replayed on the
caller after cleanup; the hosted library load names the
driver object \Driver\ followed by the key's own name, while native NT
uses the key's ObjectName value when present; the name-only refusal
compares the key's own name with each whole Service value, so a Service
value with a separator in it is matched only by identity; and the KMDF library route
read in a guest only for non-library keys. WDMHOST now reports Windows
2000 and later by their kernel's header version (it took every build
from 1381 on for NT 4.0); it is built and read for NT 3.1 to 4.0 only.

## ExIsResourceAcquiredSharedLite on NT 3.50 to 4.0

The retail kernels of NT 3.50, 3.51 and 4.0 return a 16-bit count from `ExIsResourceAcquiredSharedLite`. The routine ends `mov ax, di; pop edi; pop esi; ret 4` (disassembled with a PE disassembler (pefile and capstone) from the `ntoskrnl.exe` of each release, under `E:/rdc-usb-scratch/integ-xhci/ntexp/` in `nt35`, `nt351` and `nt40`), so the high half of EAX is whatever the routine left there, the high half of the current thread pointer. Every WDM header (2000 DDK, XP DDK, WDK 7.1 `wdm.h`) declares the result ULONG, so a hosted driver that tests it reads a count of 0 as true. The ntread r2 guest legs found it: each failing value had the right low word and a junk high word (for example 80520001 for a count of 1 and 80520000 for 0).

The host answers the name on NT 3.50 to 4.0 with a stdcall wrapper (`whIsResourceAcquiredShared16` in `src/host/hexport.c`, decision and widening in `src/host/hres16.h`) that calls the kernel's routine and returns its low 16 bits as a ULONG. NT 3.1 keeps its own 32-bit resource family; Windows 2000 and later return a full ULONG and keep the kernel's routine. `src/qa/hres16_test.c` checks the binding by version and the widening (a native answer of ABCD0001 gives 1, 80520000 gives 0).

The companion routines were checked and need no wrapper: `ExIsResourceAcquiredExclusiveLite` is BOOLEAN and sets only AL, `ExGetSharedWaiterCount` and `ExGetExclusiveWaiterCount` use `movzx`, and `ExIsResourceAcquiredLite` is a header macro for the shared form. The ntread r3 legs `ntread-nt35b-n600-3`, `ntread-nt351-n600-3`, `ntread-nt40-n600-3` and, as the regression leg, `ntread-nt31-n600-3` passed with `WDMHOST.SYS` sha256 64eb422efa088e0c5ec47d85423065c990a7927c41d92b89e121519afc18b3c3.
