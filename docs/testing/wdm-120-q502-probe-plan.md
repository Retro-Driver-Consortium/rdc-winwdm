# WDM 1.20 supplement: question 502 guest probe plan

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Task 1.5-R, design record 0041, section 4.2. The preceding
[XP driver readings](wdm-120-xp-drivers.md) established that the six
imports remained held with WKW120 active. These probes cover Windows 98
First Edition, Second Edition and Millennium Edition.

The scratch rig reuses the xp98 base images, XPDATA.SYS and the
Kernel32_Initialized VXDLDR probe route. It reuses the silent, preselected
WDM 1.20 setup from the 1.5-R rig. Each case starts on a separate copy
of the base and takes a clean restart after setup. The loader maps
XPDATA.SYS and calls it to confirm that the registered
MmHighestUserAddress import reads 0x7FFFFFFF. It looks up the selected
routine directly in the active WKW120.SYS PE export table. The probe
checks that this instance of the library published the same data cell.
For event state, both the static import and public routine lookup must
resolve to that export. For the other cases, public lookup must still
withhold the name and the probe calls the private export.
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
These runs preceded the DISPATCH_LEVEL pass. Both IRQL passes are owed
for the corrected implementation.

The r3 notification-event and synchronization-event probes on all
three systems failed on the first open under `\BaseNamedObjects`.
The direct ZwCreateEvent diagnostic returned STATUS_OBJECT_PATH_NOT_FOUND
(0xC000003A) in all six runs because NTKERN lacks that directory. Guest
readings of the root-level names, including reopen and waits, are owed.

In each registry-handle-r3 run, creation, all three writes and the
initial value queries succeeded. Native RtlDeleteRegistryValue
returned STATUS_SUCCESS with RTL_REGISTRY_HANDLE. The next query on
that handle returned STATUS_INVALID_HANDLE (0xC0000008), as did the
wrapper called with the same handle. The revised fixture opens a
fresh handle for each deletion and checks the values on a separate
handle. Acceptance still requires the wrapper's handle to survive.

## Reproduction

The driver source is src/qa/wkw120_q502.c. The scratch rig builds one
driver per case with MSVC 6.0 and the Windows 2000 DDK declarations
(ntddk.h, documented structures and calling conventions). The probe imports other than `KeReadStateEvent` are checked against the
three native export catalogs in scripts/imports/systems. The event-state and named-event
cases install the rebuilt WKW120.SYS and WKW120.VXD before restarting.
The loader uses the same VXDLDR service ABI as
the production WKW120 VxD, as documented in the
[supplement VxD record](wdm-120-supplement-vxd.md).

A reading requires an ordered debug transcript with successful public
and private registration controls, the routine's behavior result and
the loader's completion line. The queue legs retain the debug, serial
and emulator logs in each run folder. Separate jobs preserve the
other cases when a guest stalls or a probe fails. RERUN46 supplied the
first readings. RERUN-q502fix5 lists the follow-up runs for the corrected
public event-state implementation. RERUN-q502fix6 lists the root-level
named-event and isolated registry-handle reruns for question 502 in
record 0041. The separate remove-lock checks are still owed.
