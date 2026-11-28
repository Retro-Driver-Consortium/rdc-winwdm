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
checks that this instance of the library published the same data cell
value and that its public routine lookup still withholds the selected
name. The loader and probe leave the registration flags in force.
The tests run at PASSIVE_LEVEL except the device queue calls, which
run at DISPATCH_LEVEL.

| Case | Required observations |
|---|---|
| KeReadStateEvent | Native initialization, set and reset give the supplement reads 0, 1 and 0. Native set and reset report the prior states 0 and 1. Two reads of a signaled synchronization event leave the signal available for a native wait, which consumes it. |
| KeRemoveByKeyDeviceQueueIfBusy | The first call on an idle native queue returns NULL and leaves it idle. Native insertion makes it busy and queues keys out of order. Supplemental removal selects the first key at or above the request, wraps to the smallest key, and clears each removed entry's Inserted flag. Removing from the busy empty queue clears Busy. A repeat returns NULL with Busy clear. |
| IoReuseIrp | A one-slot native allocation and a four-slot quota-charged allocation retain their original AllocationFlags, size and stack count. Reuse resets the current stack location, clears the populated slot, status information and cancel flag, and applies the requested status. Both calls are followed by native IoFreeIrp. |
| IoCreateNotificationEvent | The first named open is signaled. The probe resets it and reopens the same name. The two handles refer to the same event, and after closing the first handle a zero-time wait through the remaining object times out. Setting the event then allows two consecutive successful waits. |
| IoCreateSynchronizationEvent | The named reopen follows the same sequence. After setting the event, the first zero-time wait consumes the signal and the second times out. |
| ZwDeleteValueKey | A fresh test key has two deletion targets and a control DWORD. The probe calls native RtlDeleteRegistryValue with RTL_REGISTRY_HANDLE and verifies deletion through the open handle. It calls the WKW120 wrapper on the second value and verifies its removal and preservation of the control. It deletes and closes the fixture key. |

## First emulator readings

One QEMU reading per case and system reached the private export with the
public hold in force. Device queue removal and IRP reuse passed on all
three systems. On all three, the private KeReadStateEvent read zero after
native KeSetEvent, while native KeResetEvent returned a prior state of
one. The supplement's read of the declared SignalState field did not
track the native notification event. The revised probe also records the
field directly and checks the native zero-time wait at each state.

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

## Native event state

WKW120 imports KeSetEvent and KeResetEvent from the system. To locate the
state they use, read the LE objects and internal fixups in each
NTKERN.VXD with the reader in src/qa/vxd_export_tables.py. At the
PELDR_AddExportTable call for ntoskrnl.exe, resolve each name through its
16-bit ordinal index into the address array. Disassemble the resulting
entry points and their relative call targets as x86-32.

| NTKERN.VXD sample | SHA-256 | KeSetEvent, object 1 offset | KeResetEvent helper, object 1 offset |
|---|---|---|---|
| Windows 98 First Edition | 2feadb0da9cca62dceb0d326e32e59c685d424f3b3488ace05f5314ea5f98f60 | AC86h | E14Eh |
| Windows 98 Second Edition | fc635ee394f3bde5823c6b900e5ca4739a3f326b8fa611beb9122a0fc54e672e | B0F3h | E50Eh |
| Windows Millennium Edition | ab2d01dd05f9dbd3c09970c4b69702826701c166684a53b72f221ee19a66b950 | B8EEh | F086h |

In each image, KeSetEvent saves the dword at event offset 8 before calling
VWIN32 service 002A000Eh and returns the saved value. KeResetEvent's
helper saves the same dword across service 002A0010h and returns it.
The Windows 98 DDK VWIN32.INC names those services _VWIN32_SetWin32Event
and _VWIN32_ResetWin32Event. Together with native reset returning one in
all three first emulator readings, this locates the native signal state
at offset 8. The 98 DDK's declared SignalState is at offset 4. Its
declaration gives no way to make a non-consuming read of the native
synchronization event.

MSVC 6.0 built the replacement WKW120.SYS. The host test distinguishes
offset 8 from the DDK field. It fails on the previous implementation and
passes with the replacement. Public lookup still withholds the name.
The event-state rig installs the replacement before the clean restart
and calls its private export. Fresh emulator readings on all three
systems are owed.

## Reproduction

The driver source is src/qa/wkw120_q502.c. The scratch rig builds one
driver per case with MSVC 6.0 and the Windows 2000 DDK declarations
(ntddk.h, documented structures and calling conventions). Every probe
import was checked against the three native export catalogs in
scripts/imports/systems. The loader uses the same VXDLDR service ABI as
the production WKW120 VxD, as documented in the
[supplement VxD record](wdm-120-supplement-vxd.md).

A reading requires an ordered debug transcript with successful public
and private registration controls, the routine's behavior result and
the loader's completion line. The queue legs retain the debug, serial
and emulator logs in each run folder. Separate jobs preserve the
other cases when a guest stalls or a probe fails. RERUN46 supplied the
first readings. RERUN-q502fix2 lists the three event-state reruns.
The follow-up jobs are unsubmitted. Question 502 and the separate
remove-lock checks remain open.
