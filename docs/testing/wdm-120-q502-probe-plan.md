# WDM 1.20 supplement: question 502 guest probe plan

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Task 1.5-R, design record 0041, section 4.2. The preceding
[XP driver readings](wdm-120-xp-drivers.md) established that the six
cases needed separate behavior probes with WKW120 active. These probes cover Windows 98
First Edition, Second Edition and Millennium Edition.

The scratch rig reuses the xp98 base images, XPDATA.SYS and the
Kernel32_Initialized VXDLDR probe route. It reuses the silent, preselected
WDM 1.20 setup from the 1.5-R rig. Each case starts on a separate copy
of the base and takes a clean restart after setup. The loader maps
XPDATA.SYS and calls it to confirm that the registered
MmHighestUserAddress import reads 0x7FFFFFFF. It looks up the selected
routine directly in the active WKW120.SYS PE export table. The probe
checks that this instance of the library published the same data cell.
For every case the current probe checks that public routine lookup
returns the same address as the WKW120 export. The event-state case
also checks the static import against that address.
The tests run at PASSIVE_LEVEL except the device queue calls and the
second pass of the event-state case, which run at DISPATCH_LEVEL.
The named-event probes use two absolute names at the NTKERN object root,
`\WkQ502Notification` and `\WkQ502Synchronization`, following the
[fully qualified name form documented for ZwCreateEvent](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntifs/nf-ntifs-zwcreateevent).
The event probes log the declared Type field as a diagnostic. Acceptance
is based on the documented calls and their results.

| Case | Required observations |
|---|---|
| KeReadStateEvent | The static import and public lookup match the export. At both PASSIVE_LEVEL and DISPATCH_LEVEL, native initialization, set and reset of a notification event give reads 0, 1 and 0 and the signaled read leaves the signal set. Two reads of a signaled synchronization event leave the signal available for a native wait, which consumes it and leaves the next read at zero. |
| KeRemoveByKeyDeviceQueueIfBusy | The first call on an idle native queue returns NULL and leaves it idle. Native insertion makes it busy and queues keys out of order. Supplemental removal selects the first key at or above the request, wraps to the smallest key, and clears each removed entry's Inserted flag. Removing from the busy empty queue clears Busy. A repeat returns NULL with Busy clear. |
| IoReuseIrp | A one-slot native allocation and a four-slot quota-charged allocation retain their original AllocationFlags, size and stack count. Reuse resets the current stack location, clears the populated slot, status information and cancel flag, and applies the requested status. Both calls are followed by native IoFreeIrp. |
| IoCreateNotificationEvent | The probe reads the initially signaled state through public KeReadStateEvent, resets the event and reopens the same name. The two handles refer to the same event. After closing the first handle, the probe reads zero and a zero-time wait times out. Setting the event gives a read of one and two consecutive successful native waits. |
| IoCreateSynchronizationEvent | The named reopen and the public state reads follow the same sequence. After setting and reading the event, the first zero-time wait consumes the restored signal and the second times out. |
| ZwDeleteValueKey | A fresh test key has two deletion targets and a control DWORD. The probe calls native RtlDeleteRegistryValue with RTL_REGISTRY_HANDLE and verifies deletion through the fixture handle. It calls the WKW120 wrapper on the second value and verifies its removal and preservation of the control. Each delete call gets its own handle, and the probe records whether that handle survives. The wrapper must leave its handle open. The fixture handle verifies both deletions and is used to delete and close the key. |

## First emulator readings

One QEMU reading per case and system reached the private export with the
public hold in force. Device queue removal and IRP reuse passed on all
three systems. On all three, the private KeReadStateEvent read zero after
native KeSetEvent, while native KeResetEvent returned a prior state of
one. The supplement's read of the declared SignalState field did not
track the native notification event.

Neither named-event probe obtained both outputs on its first open on any
system. The first readings combined the two outputs in one Boolean.
The revised probes identify each output and, on failure, repeat the
same call sequence through native ZwCreateEvent and
ObReferenceObjectByHandle to expose their statuses. Reopen and wait
semantics remain unread.

The registry probe reached a successful native ZwCreateKey on all three
systems, then exited before recording a value query or deletion. The
first readings omitted the disposition and write statuses. The revised
probe checks absence of the fixture with native ZwOpenKey before making
it, records the disposition and each setup call it attempts, and cleans
up after successful creation even when a value operation fails. The
native handle delete and the private wrapper are still owed.

## Follow-up emulator readings

One event-state-r4 run per system from RERUN-q502fix3 bound the public
KeReadStateEvent on Windows 98 First Edition, Second Edition and
Millennium Edition. Those binaries used the PASSIVE_LEVEL-only probe
from commit 2b1d21dd. The logs did not report the requested or measured
IRQL for that pass. Each logged Type 0x00000002 for both event kinds after
initialization. On each system the synchronization reads returned one
then zero, and the following native wait timed out with 0x00000102.
The Type-gated set was skipped and the first poll consumed the signal.
These runs preceded the corrected readings at both IRQLs below.

The r3 notification-event and synchronization-event probes on all
three systems failed on the first open under `\BaseNamedObjects`.
The direct ZwCreateEvent diagnostic returned STATUS_OBJECT_PATH_NOT_FOUND
(0xC000003A) in all six runs because NTKERN lacks that directory.
The root-level reruns are recorded below.

In each registry-handle-r3 run, creation, all three writes and the
initial value queries succeeded. Native RtlDeleteRegistryValue
returned STATUS_SUCCESS with RTL_REGISTRY_HANDLE. The next query on
that handle returned STATUS_INVALID_HANDLE (0xC0000008), as did the
wrapper called with the same handle. The revised fixture opens a
fresh handle for each deletion and checks the values on a separate
handle. Acceptance still requires the wrapper's handle to survive.

### Named events

The root-level notification and synchronization probes each passed once
on 98 FE, 98 SE and Me after changing the supplement reference to
`ObjectType = NULL`. Each created a signaled event, reopened the same
object with a distinct handle and passed the wait checks above. The
earlier trace reached the marker after `ZwCreateEvent` and exited before
the marker after `ObReferenceObjectByHandle` (for example,
`wdm98-98se-notification-event-t2`). The supplement was reading its own
`ExEventObjectType` import thunk as data. The separate native diagnostics
`wdm98-98fe-diag-named-event-p2`, `wdm98-98se-diag-named-event-p1` and
`wdm98-me-diag-named-event-p2` observed `STATUS_OBJECT_NAME_EXISTS`
(0x40000000) on the second `ZwCreateEvent` with `OBJ_OPENIF`.

| Guest | Notification job | Synchronization job |
|---|---|---|
| 98 FE | `wdm98-98fe-notification-event-t3` | `wdm98-98fe-synchronization-event-t3` |
| 98 SE | `wdm98-98se-notification-event-t3` | `wdm98-98se-synchronization-event-t3` |
| Me | `wdm98-me-notification-event-t3` | `wdm98-me-synchronization-event-t3` |

### Registry, event state, device queue and IRP reuse

One QEMU run per case and system passed in the jobs below. The registry
wrapper deleted the intended value, preserved the control value and kept
the caller's key handle valid. The event-state case passed at PASSIVE_LEVEL
and DISPATCH_LEVEL. It also matched the static import and public lookup to
the WKW120 export. The queue and IRP probes passed their behavior checks
and matched the public lookup to the export.

| Guest | Registry handle | Event state | Device queue | IRP reuse |
|---|---|---|---|---|
| 98 FE | `wdm98-98fe-registry-handle-t4` | `wdm98-98fe-event-state-t4` | `wdm98-98fe-device-queue-t4` | `wdm98-98fe-irp-reuse-t4` |
| 98 SE | `wdm98-98se-registry-handle-t4` | `wdm98-98se-event-state-t4` | `wdm98-98se-device-queue-t4` | `wdm98-98se-irp-reuse-t4` |
| Me | `wdm98-me-registry-handle-t4` | `wdm98-me-event-state-t4` | `wdm98-me-device-queue-t4` | `wdm98-me-irp-reuse-t4` |

Together with the named-event jobs above, these readings cover all six
question 502 cases on all three systems. The named-event and registry
jobs used the private exports while their public holds were still in
force. The final guest readings with the public lookup check on the
exact committed tip are pending.

## Data imports of the 98-family images

The audit compared the image selections in `src/mk` and the installer,
the NDIS generators, the import allow-lists in `scripts/imports` and
the generated `wkw120imp.asm` and import definitions. The x86 Windows
2000 and XP DDK import libraries identify the kernel and HAL data
symbols. The LE allow-lists for `WKW120.VXD`, `WKN51.VXD` and
`WKNWPA.VXD` contain callable VxD services only. The PE import lists
of `WKN50F.SYS`, `WKN51L.SYS`, `WKN51M.SYS`, `WKN51R.SYS` and
`WKW1209.SYS` contain routines only. `WkN51NativeProbe` and
`WkAvs9xApi` are calls that return pointers. The single-import
`WKD*.SYS` PE detectors have no entry point or executable reads.
The `MmHighestUserAddress` detector tests binding alone. The NDIS
miniport probes have routine imports. The Windows 2000-only WDM
adoption stubs and `WKNWPAP.SYS` are outside the 98-family route.

For the WKW120.SYS boot imports below, `wkw120vxd_plat.c` loads the
library through `_PELDR_LoadModuleEx`. VXDLDR fills its import address
table (IAT) from the native tables registered under `ntoskrnl.exe` and
`hal.dll`, as in design records 0039 and 0041. The generator puts the
address of each IAT cell in `WkW120Imports`. On the 98 family,
`MmGetSystemRoutineAddress` reads that slot to return the native
address. `WkW120Initialize` selects the supplement's exported routine
targets and leaves the boot IAT alone. The following direct reads are
from the source and linked-image audit. Only the named-event failure
and the published address ceiling were read by the question 502 guests.

| Boot import | Runtime use inside WKW120.SYS |
|---|---|
| `ExEventObjectType` | The named-event creators no longer read it. The AVStream event registration in `ks_avstream_event.c` still reads it to reference a caller's event handle. Its code uses the same incorrect thunk binding in the inspected image. The import is still required. |
| `ExSemaphoreObjectType` | The same AVStream path reads it for a caller's semaphore handle. Linked to a thunk in the inspected image. |
| `IoFileObjectType` | `ks_connect.c`, `ks_avstream_objects.c` and `ks_avstream_clock.c` read it when referencing peer or clock handles. Linked to a thunk in the inspected image. |
| `IoDriverObjectType` | Common lookup slot only. |
| `KdDebuggerNotPresent` | Common lookup slot only. |
| `KeTickCount` | Common lookup slot only. The native AVStream clock calls `KeQueryInterruptTime`. |
| `Mm64BitPhysicalAddress` | Common lookup slot only. |
| `NlsMbCodePageTag` | Common lookup slot only. |
| `hal.dll!KdComPortInUse` | Common lookup slot only. |

The three `ntkern.exp` and `ntoskrnl.exp` catalogs list
`ExEventObjectType` by name. Reading the LE tables with the fixup
reader in `src/qa/vxd_export_tables.py` and following the name
ordinal into the address array identifies its NTKERN data cell in
object 1 at offsets 0x588 (FE and SE) and 0x5D4 (Me). The hashes of
these three NTKERN files are in
[the XP driver readings](wdm-120-xp-drivers.md#supplement-startup).
The supplement's own import library is the source of the thunk.
`mkw120sys.py` emits the boot names without `DATA`. In the earlier
MSVC image, `objdump -r wkw120.obj` shows a direct relocation to
`_ExEventObjectType`. The map and `objdump -d WKW120.SYS` put that
symbol at the code jump through `__imp__ExEventObjectType`. Reading
the code bytes as a pointer explains the crash even though a separate
probe can use the native data. The same relocation and disassembly
checks identify all three AVStream thunk bindings in the rebuilt
image. Their guest effects are inferred. The caller-handle paths
still request their corresponding types. The rebuilt event creator
has no relocation to the type symbol.

`PsThreadType` is outside the audited import sets. The 98-family
catalogs omit `MmHighestUserAddress`. WKW120.SYS defines it as resident,
read-only data, with no boot import for it. The VxD resolves the PE
data export on the library handle and publishes that address under
`ntoskrnl.exe` via `_PELDR_AddExportTable`, as documented in 0039 and
0041. Every question 502 probe read 0x7FFFFFFF through the registered
import, with the same value in the active library's cell.

## Final readings on the released build

One QEMU reading per case and system on the build of commit 6ab70432 (all six names registered, the probe checking the public lookup for every case): event state, device queue, IRP reuse, notification event, synchronization event and registry handle each passed on Windows 98 First Edition, Second Edition and Me. The 18 queue jobs are wdm98-98fe-, wdm98-98se- and wdm98-me- with the case name and the suffix f1. These are emulator readings, single.

## How xHCI98 handled the same gaps

Read-only reading of the xHCI98 tree for the names of question 502, recorded as what it did and not as a reading of its behavior on a guest. Its Windows 98 notes list `KeReadStateEvent` as missing and tell a driver to keep a state variable updated with the event, or to use a zero-time wait when the wait's consume and reset side effects are intended (`docs/usb-xhci-info/win98-wdm.md`, the row for that name). Its registry code treats `ZwDeleteValueKey` as having no Windows 98 evidence and empties a value rather than deleting it (`src/cm/cm_qryos.c`, `src/cm/cm_query.h`), looking the routine up at run time where it exists (`src/cm/cm_oscnt.c`). It does not use the named-event creators. WKW120 differs by design: it supplies the names so that drivers of other origin load unchanged, with the zero-time wait form for the event state, and the readings above are what lets it do so for the delete and the named events.

## Reproduction

The driver source is src/qa/wkw120_q502.c. The scratch rig builds one
driver per case with MSVC 6.0 and the Windows 2000 DDK declarations
(ntddk.h, documented structures and calling conventions). The probe imports other than `KeReadStateEvent` are checked against the
three native export catalogs in scripts/imports/systems. The event-state and named-event
cases install the rebuilt WKW120.SYS and WKW120.VXD before restarting.
The loader uses the same VXDLDR service ABI as
the production WKW120 VxD, as documented in the
[supplement VxD record](wdm-120-supplement-vxd.md).

A reading with the current probe requires an ordered debug transcript
showing public lookup agreement with the WKW120 export, the routine's
behavior result and the loader's completion line. The queue legs retain the debug, serial
and emulator logs in each run folder. Separate jobs preserve the
other cases when a guest stalls or a probe fails. RERUN46 supplied the
first readings. RERUN-q502fix5 lists the follow-up runs for the corrected
public event-state implementation. RERUN-q502fix6 lists the root-level
named-event and isolated registry-handle reruns for question 502 in
record 0041. Question 503 leaves the supplemental wait routine unavailable
on Second Edition and Me by design, so no readings of the supplemental
remove-lock group are owed on those two systems.
