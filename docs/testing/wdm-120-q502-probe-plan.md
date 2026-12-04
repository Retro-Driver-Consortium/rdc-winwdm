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
| ZwDeleteValueKey | A fresh test key has two deletion targets and a control DWORD. The probe calls native RtlDeleteRegistryValue with RTL_REGISTRY_HANDLE and verifies deletion through the fixture handle. It calls the WKW120 wrapper on the second value and verifies its removal and preservation of the control. Each delete call gets its own handle, and the probe records whether that handle survives. The wrapper must leave its handle open. The fixture handle also sets a 200-character `REG_SZ` value, verifies its removal through the wrapper, checks the control and is used to delete and close the key. |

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

The public `wdm98-*-notification-event-f1` and
`wdm98-*-synchronization-event-f1` QEMU jobs also passed on all three
guests with `ObjectType = NULL`.

The `f2` QEMU jobs used the type-checked form from `ad0e9f41`, passing
`*ExEventObjectType` from the supplement's data IAT slot.

| Guest | Notification job | Synchronization job | Result |
|---|---|---|---|
| 98 FE | `wdm98-98fe-notification-event-f2` | `wdm98-98fe-synchronization-event-f2` | FAIL |
| 98 SE | `wdm98-98se-notification-event-f2` | `wdm98-98se-synchronization-event-f2` | FAIL |
| Me | `wdm98-me-notification-event-f2` | `wdm98-me-synchronization-event-f2` | FAIL |

The `x2` QEMU jobs traced the failing reference inside the supplement.
The trace label `slot-addr` shows the content of WKW120's DATA IAT slot
and `slot-value` shows the result of dereferencing that content.
The slot content matched the event type object pointer obtained by a
separate probe image through `*ExEventObjectType` from the NTKERN cell.
VXDLDR bound WKW120's import by value. The extra dereference read the
type object's first word and `ObReferenceObjectByHandle` returned
`STATUS_OBJECT_TYPE_MISMATCH` (0xC0000024).

| Guest | Failing notification job | Slot content | First word |
|---|---|---|---|
| 98 FE | `wdm98-98fe-notification-event-x2` | `C1456378` | `C1456448` |
| 98 SE | `wdm98-98se-notification-event-x2` | `C1456228` | `C14562F8` |
| Me | `wdm98-me-notification-event-x2` | `C1456498` | `C1456568` |

Each of the six `x3` QEMU jobs passed the full named-event probe with
the type check enabled. The creator passed the IAT slot value, and the
trace gave reference status zero on both create and reopen.

| Guest | Notification job | Synchronization job |
|---|---|---|
| 98 FE | `wdm98-98fe-notification-event-x3` | `wdm98-98fe-synchronization-event-x3` |
| 98 SE | `wdm98-98se-notification-event-x3` | `wdm98-98se-synchronization-event-x3` |
| Me | `wdm98-me-notification-event-x3` | `wdm98-me-synchronization-event-x3` |

Each job is a single emulator reading. The creators close the handle
and return NULL on reference failure. Whether NTKERN can return a
handle to another object type under the same name with `OBJ_OPENIF`
is unread. The `y2` slot readings below confirmed `ExEventObjectType` and
`ExSemaphoreObjectType` on 98 FE, 98 SE and Me, and `IoFileObjectType` on
98 FE and 98 SE. The Me file type slot remains unread.

### Registry, event state, device queue and IRP reuse

One QEMU run per case and system passed in the jobs below. The registry
wrapper deleted the intended value, preserved the control value and kept
the caller's key handle valid. The event-state case passed at PASSIVE_LEVEL
and DISPATCH_LEVEL. It also matched the static import and public lookup to
the WKW120 export. The queue and IRP probes passed their behavior checks
and matched the public lookup to the export. The later registry fixture
adds a long `REG_SZ` case with `long-sz-set`, `long-sz-delete` and
`long-sz-gone` results. It checks the deletion and the control value
through the caller's handle. This case remains unread on the guests.

| Guest | Registry handle | Event state | Device queue | IRP reuse |
|---|---|---|---|---|
| 98 FE | `wdm98-98fe-registry-handle-t4` | `wdm98-98fe-event-state-t4` | `wdm98-98fe-device-queue-t4` | `wdm98-98fe-irp-reuse-t4` |
| 98 SE | `wdm98-98se-registry-handle-t4` | `wdm98-98se-event-state-t4` | `wdm98-98se-device-queue-t4` | `wdm98-98se-irp-reuse-t4` |
| Me | `wdm98-me-registry-handle-t4` | `wdm98-me-event-state-t4` | `wdm98-me-device-queue-t4` | `wdm98-me-irp-reuse-t4` |

Together with the named-event jobs above, these readings cover all six
question 502 cases on all three systems. The named-event and registry
jobs used the private exports while their public holds were still in
force. The 18 `wdm98-*-f1` QEMU jobs passed the same matrix with the
public lookup check on the build of 6ab70432.

The `wdm98-98fe-diag-registry-g1`, `wdm98-98se-diag-registry-g1` and
`wdm98-me-diag-registry-g1` QEMU jobs also checked the native handle-mode
delete of a missing value. On each guest it returned
`STATUS_OBJECT_NAME_NOT_FOUND`, and a subsequent query on the supplied
handle returned `STATUS_INVALID_HANDLE`. The next open reused the same
handle value. Closing the old value after the new handle was closed
returned `STATUS_INVALID_HANDLE`.

## Data imports of the 98-family images

The baseline is commit `d24f8642`. The baseline and corrected images
were built with MSVC 6.0, the Windows 2000 and NT 4.0 DDKs, NASM and
JWlink using `src/installer/build_msvc.py` groups
`w120 wkw120vxd ndis51vxd wpavxd`, with the release flags. The table
uses the PE import names from the built images and the x86 short COFF
import records from the Windows 2000 and XP (5.1.2600.1106) DDK
`ntoskrnl.lib`, `hal.lib`, `ndis.lib` and `ks.lib`. Their import-type
fields identify the data exports. For LE images, the module and fixup
tables read by `scripts/check-imports.py` show callable VxD services
and no external import modules.

| Image | Entries read | Data imports and verdict |
|---|---:|---|
| `WKN51.VXD` | 28 | None. Safe. |
| `WKN50F.SYS` | 13 | None. Safe. |
| `WKN51L.SYS` | 14 | None. Safe. |
| `WKN51M.SYS` | 14 | None. Safe. |
| `WKN51R.SYS` | 40 | None. Safe. `WkN51NativeProbe` is a function supplied by the NDIS 5.1 host that returns a pointer. |
| `WKW1209.SYS` | 13 | None. Safe. `WkAvs9xApi` is a private VxD bridge function that returns a pointer. |
| `WKNWPA.VXD` | 26 | None. Safe. |
| `WKW120.SYS` | 397 | Nine boot data imports. Six safe in both builds and three fixed, listed below. |
| `WKW120.VXD` | 17 | None. Safe. |

VXDLDR fills the WKW120.SYS bootstrap import address table (IAT) from
the native tables registered under `ntoskrnl.exe` and `hal.dll`.
`WkW120Imports` holds a pointer to each IAT slot. On the 98 family
`MmGetSystemRoutineAddress` reads that slot to return its bound
value. `WkW120Initialize` selects the supplement's exported routine
targets and leaves the boot IAT alone. In both builds, each slot below
has one data-section relocation from `WkW120Imports`. The linked code
references in the table are x86 HIGHLOW relocation operand RVAs.

| WKW120.SYS import | IAT RVA | Verdict and linked use |
|---|---:|---|
| `ntoskrnl.exe!ExEventObjectType` | `0x1469c` | Fixed. Baseline code thunk at `0x13632`. Corrected IAT load at operand `0xe671` in AVStream event registration. |
| `ntoskrnl.exe!ExSemaphoreObjectType` | `0x14698` | Fixed. Baseline code thunk at `0x1362c`. Corrected IAT load at operand `0xe678` in AVStream semaphore registration. |
| `ntoskrnl.exe!IoFileObjectType` | `0x14690` | Fixed. Baseline code thunk at `0x13620`. Corrected IAT loads at operands `0x8528`, `0xb9dc` and `0x11b67` for peer-pin validation, connection and master-clock assignment. |
| `ntoskrnl.exe!IoDriverObjectType` | `0x147cc` | Safe. Common lookup slot only. |
| `ntoskrnl.exe!KdDebuggerNotPresent` | `0x14864` | Safe. Common lookup slot only. |
| `ntoskrnl.exe!KeTickCount` | `0x14900` | Safe. Common lookup slot only. The native AVStream clock calls `KeQueryInterruptTime`. |
| `ntoskrnl.exe!Mm64BitPhysicalAddress` | `0x14914` | Safe. Common lookup slot only. |
| `ntoskrnl.exe!NlsMbCodePageTag` | `0x14960` | Safe. Common lookup slot only. |
| `hal.dll!KdComPortInUse` | `0x14c60` | Safe. Common lookup slot only. |

`objdump -r` on `ks_connect.obj`, `ks_avstream_event.obj`,
`ks_avstream_objects.obj` and `ks_avstream_clock.obj` showed direct
relocations to the object-type symbols in the baseline and relocations
to `__imp__` symbols in the corrected build. The baseline map and
`objdump -d -M intel` show that the direct symbols name `jmp [IAT]`
thunks. The DATA-import audit build shows loads from the IAT with no
jump or call through these slots. That build still dereferenced the
slot value in the private KS paths. The current code uses the slot
value as the type pointer on the 98 family and reads the type from
the cell on Windows 2000. The generated kernel and HAL archives
contain zero DATA records for the baseline and exactly these nine for
the audit build. The named-event readings that established the slot
convention are under [Named events](#named-events).

`group_w120` in `src/installer/build_msvc.py` links all four
affected objects with `WK_AVS_NATIVE` into the same `WKW120.SYS`
used by the 98 kit and the Windows 2000 stubs. `src/mk/w120.mk` and
`desktop.nsi` select that image for the optional supplement. Setup
places it with `WKW120.VXD` and `WKW1209.SYS` in `System\WKW120`.
The release VxD is built with `WK_AVS_9X` and can publish the private
`WkAvs9xApi` bridge after its detector and provider initialization.
An explicitly adopted devnode can use `WKW1209.SYS` to bind its
complete private KS group to `WkW120AvsAddress` in `WKW120.SYS`,
then reach these event, connection and clock paths on matching
requests. Setup leaves devnode loader selection alone. Its ordinary
WDM registration does not publish these AVStream paths as system KS
exports. See the [AVStream qualification record](avstream-step-6.md#qualification-and-limits)
for the tester's devnode and the release build's buffer restrictions.
The private KS handle paths and lookup-only imports in the table have
no new guest reading.

The import checker accepted all the corrected images in the table.
It rejected the baseline at the `IoFileObjectType` thunk. In an altered
copy of the corrected image, replacing the load at RVA `0x8526`
(`8B 0D`) with `FF 25` while keeping the IAT operand and relocation
caused the same check to reject the image. A separate allow-list copy
with the `DATA` declaration removed from `IoFileObjectType` caused
the checker to reject the unchanged corrected image.
`src/qa/wkw120_data_test.py` checks the generated import definitions
during `make check`, including the six lookup-only data names. The
same test rejected the baseline generator's definitions.

The named-event host fixture supplies the type pointer in the simulated
98-family slot, with a decoy as the type's first word. It also checks
the Windows 2000 cell-address path and the creator's failure cleanup.
The AVStream fixture rejects a reference given the decoy with
`STATUS_OBJECT_TYPE_MISMATCH`. Seven independently altered source
copies restored the extra dereference at one use each. The host suites
caught both named-event kinds, AVStream event and semaphore registration,
peer-pin validation and attachment, and master-clock assignment.

The 98-family `ntkern.exp` and `ntoskrnl.exp` catalogs list
`ExEventObjectType` by name. The LE fixup reader in
`src/qa/vxd_export_tables.py` located the native data cell in
NTKERN object 1 at offsets `0x588` (FE and SE) and `0x5D4` (Me).
The hashes of the provider files are in
[the XP driver readings](wdm-120-xp-drivers.md#supplement-startup).
`PsThreadType` and `PsProcessType` are absent from the audited
import sets. The single-import `WKD*.SYS` detectors have no entry
point or executable reads, so the `MmHighestUserAddress` detector
tests binding alone. WKW120.SYS defines that name as resident,
read-only data without a boot import. The VxD publishes the PE export
address under `ntoskrnl.exe` through `_PELDR_AddExportTable` as
described in records 0039 and 0041. Each question 502 guest probe
previously read `0x7FFFFFFF` through the registered import and in
the library's export cell.

## Final readings on the released build

One QEMU reading per case and system on the build of commit 6ab70432 (all six names registered, the probe checking the public lookup for every case): event state, device queue, IRP reuse, notification event, synchronization event and registry handle each passed on Windows 98 First Edition, Second Edition and Me. The 18 queue jobs are wdm98-98fe-, wdm98-98se- and wdm98-me- with the case name and the suffix f1. These are emulator readings, single.

Rerun on the build of commit e1f33921 (the type-checked named events through the by-value slot, the delete wrapper that queries first, and the probe's missing-value delete, which expects STATUS_OBJECT_NAME_NOT_FOUND and a valid caller handle): the same six cases on First Edition, Second Edition and Me all passed, and the diag-registry case completed on each. The 21 queue jobs carry the suffix f3. Emulator readings, single.

Rerun on the build of commit fd5b0ec9 (the delete wrapper that queries with KeyValueBasicInformation over the shared terminated name, and the probe's deletion of a 200-character REG_SZ through the wrapper): the six cases passed on First Edition, Second Edition and Me; the long value was set, deleted through the wrapper (status 0), gone on the caller's handle (0xC0000034) and the control value kept. The 18 queue jobs carry the suffix f4. Emulator readings, single.

## Object-type slot readings

A tracing build of WKW120.SYS (not committed) printed the IAT slot content of the three object-type data imports at the named-event call, and the probe image printed the value it reads from the same NTKERN cells (jobs wdm98-98fe-, wdm98-98se- and wdm98-me- with diag-named-event-y2 and notification-event-y2). The slot content equals the probe's own value for ExEventObjectType and ExSemaphoreObjectType on First Edition, Second Edition and Me, and for IoFileObjectType on First Edition and Second Edition. On Me the two IoFileObjectType values differ by 0x20 (C1457BE8 in the library run, C1457BC8 in the probe run); the two were read in separate boots. The Me file type slot remains unread pending a same-boot comparison. The matching readings confirm that the slot holds the type object pointer in the other cases.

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
