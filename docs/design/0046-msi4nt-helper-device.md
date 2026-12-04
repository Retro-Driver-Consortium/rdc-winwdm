# 0046 - Routine lookup through the msi4nt helper device

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Status: **agreed** under the maintainers' decision on proposed design records (roadmap question 11),
an independent review having checked the helper protocol, lookup and
collision handling against the implementation.
Question 538 records the implemented collision policy; questions 539 and
540 are answered by the maintainers (option (a) each).

## 1. What changes

WDMHOST.SYS creates \Device\Msi4Hlpr before any hosted entry runs,
unless the name already exists; then it logs through WhLog, skips its
helper device and continues loading. It answers msi4nt's MSI4HLPR protocol itself, with no extra installed
helper. New hmsihlpr.c/.h hold the adapter and pure validation and name
conversion. The host build includes the new source. Its existing
MmGetSystemRoutineAddress fallback uses a separate tolerant Unicode
adapter, preserving its previous conversion.

## 2. What stays

The hosted import resolver, its ordering, overrides, fallbacks and level
policy stay authoritative. No kernel/HAL export scanner is added. No
system file, installer setting, user link, registry value or MSI interrupt
policy changes. Windows 95 and the VMM backend are unchanged. No new
binary import is needed: creation, deletion and completion already exist.

## 3. The protocol as the host answers it

Interface facts: msi4nt design record 16, sections 4 and 6; record 15,
section 11; msi4nt.h's MSI4HLPR declarations and MsgIrqpHelperLook;
msi4hlpr.c's HelperDispatch. These are read-only interface references;
no implementation body is copied. This repository names its declarations
WK_MSIHLPR_*. On x86 the query is four 32-bit words (16 bytes): Size,
Magic, Version, Reserved. The reply is those words followed by a callable
pointer (20 bytes). Magic is 0x34484C50; version is 1. Internal IOCTL
CTL_CODE(FILE_DEVICE_UNKNOWN, 0x8D1, METHOD_BUFFERED, FILE_ANY_ACCESS)
is 0x00222344. Create and close succeed with zero bytes. Every other
request except that internal code fails STATUS_INVALID_DEVICE_REQUEST.

For the query, require KernelMode, a non-NULL SystemBuffer, input length
exactly 16 and output capacity at least sizeof(reply). Then require Size
16 and Reserved zero. These failures give STATUS_INVALID_PARAMETER.
Wrong Magic or Version gives STATUS_REVISION_MISMATCH. Every failure
returns zero bytes and leaves the buffer unchanged. Success overwrites
only sizeof(reply), supplies its size, magic, version, zero reserved and
the address of WhMsiFindRoutine, with that many bytes returned.

The reply is NOT a routine address for a name in the query. The library
casts FindRoutine to PVOID (NTAPI *)(PUNICODE_STRING), releases its device
reference and later calls that pointer with each Unicode routine name.
WhMsiFindRoutine is that callable function, not an import slot address.

## 4. IRQL and paging

The device dispatch and pure query core are nonpaged, synchronous and
stateless. Queries work through DISPATCH_LEVEL; there is no wait,
allocation, lock, worker or name resolution in a query. Inputs are the
I/O manager's buffered storage. The caller must supply valid kernel
storage; this is no user-buffer probing interface. The NT DDK's
IoCompleteRequest contract permits completion through DISPATCH_LEVEL.

The returned lookup follows the DDK MmGetSystemRoutineAddress contract:
PASSIVE_LEVEL only. At another IRQL it returns NULL before touching the
Unicode string or calling the loader. This is tested through a fake IRQL
argument. At PASSIVE_LEVEL the descriptor and its Length bytes must be
readable. No explicit waits or per-client state are introduced. The
loader's moduleExport in hload.c may make export data resident on touch;
nonpaged adapter code does not make that reader safe at DISPATCH_LEVEL.
Names are counted UTF-16, case-sensitive ASCII export names: reject NULL,
empty, odd length, Length beyond MaximumLength, embedded NUL, non-ASCII
or names of WH_MAX_NAME characters or more, without truncation.
These strict checks apply to the helper's WhMsiFindRoutine only. The
hosted MmGetSystemRoutineAddress fallback ignores MaximumLength, accepts
a counted trailing NUL and truncates to WH_MAX_NAME minus one characters,
as before. It also keeps the old byte casts, embedded NUL handling and
rounding down of odd byte lengths; it gains no new IRQL rejection.

## 5. Lifetime and unload

The host has no DriverUnload callback and remains resident while its
hosted images can retain pointers. Keep it that way: a file reference
protects only a query, not the returned function or resolved host code.
An unloadable helper with no pointer lifetime protocol would be unsafe.
STATUS_OBJECT_NAME_COLLISION from IoCreateDevice is logged through
WhLog and treated as a skipped helper: host startup continues without
owning or changing the existing device. Other helper creation failures
fail host startup.
If WDMHOST already owns `\Device\Msi4Hlpr`, the standalone `MSI4HLPR.SYS` fails in `DriverEntry` with `STATUS_OBJECT_NAME_COLLISION` (`0xC0000035`). WDMHOST already serves msi4nt at that endpoint, so the collision needs no action and the standalone helper should be left uninstalled when using WDMHOST.
If the next startup step fails, delete any helper we
created and the control device and stop the notice thread.
The helper stays DO_DEVICE_INITIALIZING until the last fallible startup
step has succeeded and WhLevelBegin has set up the level policy, before
any hosted entry runs. If the host registry key cannot be opened, publish
using the already initialized default tables before returning success.
WhMsiReady does nothing when helper creation was skipped. No resolver is
published from a host that can still fail startup or before policy setup.
The helper has a deletion function for that rollback, not an independent
unload path. Successful startup retains both devices for host lifetime.

## 6. Which names are answered

WhMsiFindRoutine converts the counted Unicode name and delegates to
WhResolveImport("ntoskrnl.exe", name) in hexport.c, as the host's
MmGetSystemRoutineAddress fallback does after its separate conversion. Host overrides win where that
resolver puts them first; actual kernel/HAL exports win where it puts
them first; hkernel.c, hkernel2.c, hkernel3.c and the remaining fallback
tables supply missing names. The HAL bus-data wrappers, processor and
thread routines therefore retain hosted-import semantics. Unknown names
return NULL. There is no new allowlist or independent fallback order.

## 7. Tests

qa/hmsihlpr_test.c runs the actual pure query core and Unicode adapter
against a fake resolver with host, system and unknown entries. Cover
both input length directions, NULL storage, caller mode, short output,
size, reserved, magic, version, rejection precedence and unchanged
buffers/zero bytes; exact and excess output capacity, reply fields and
callable resolver; create/close and unsupported majors/codes; counted,
invalid and unknown names; PASSIVE and DISPATCH cases with a fake;
strict helper versus tolerant hosted conversion, including trailing NUL,
MaximumLength, odd lengths, byte casts and truncation; the pure creation
decision skips STATUS_OBJECT_NAME_COLLISION but not other failures.
Compile it under CHECK_TESTS using the host compiler with warnings fatal.
Run text and gathered-list checks. The
[helper device test record](../testing/msi4nt-helper-device.md) records
the guest readings on NT 3.51 and NT 4.0 and the checks still owed.

## 8. Questions

Question 538 in fragments/wwrel/docs/roadmap.md records that name
collisions now skip the helper and keep the host loading. Questions
539 and 540 cover lookup IRQL and host lifetime. The maintainers chose option (a) for both:
the helper query is nonpaged and works up to DISPATCH_LEVEL, the returned Unicode lookup works at
PASSIVE_LEVEL only and returns NULL above it (539); the helper device is kept for the host's lifetime
with no unload callback and is deleted only on startup rollback (540).

## 9. The RDC helper endpoint

The mode 4 start in rdcuxhci first opens `\Device\RdcuHelper` to obtain
its routine resolver. The hosted NT start returned `C0000034` in
`msg4.helper` and then refused start with `msg4.status=5`. The standalone
rdcuhlpr.sys is outside the Windows 95 and legacy NT install paths.

Recommended option, lane decision. WDMHOST creates a second device,
`\Device\RdcuHelper`, beside `\Device\Msi4Hlpr`. Each device independently
skips and logs a name collision, which for the RDC endpoint can occur
with a manually installed provider. Any other create failure rolls back
both host-owned helper devices and fails startup. Both share the
publication and lifetime rules of section 5, including completion
through DISPATCH_LEVEL and a PASSIVE_LEVEL-only routine callback
(maintainers, questions 539 and 540). The original MSI4HLPR protocol,
host resolver policy, installer and VMM backend stay as before.

Interface facts come from rdc-usb-windows version 0.1.3.0, commit
`d6161b0b5f231901200f3818aa1ced928446bfb8`.
`src/wdm/xhci_hlpr.h` declares the channel,
`src/wdm/xhci_hlpr.c` defines the answer and acceptance rules, and
`src/wdm/hlpr/rdcu_hlpr_entry.c` maps answers to NTSTATUS.
`src/wdm/rdcu_hcd_msi86.c` sends V2.0 for the service look and V2.1 for
the routine look. The host declares independent WK_RDCHLPR wire fields.

| Interface reference | SHA-256 of the Git blob contents |
|---|---|
| `src/wdm/xhci_hlpr.h` | `3c82ac9474ed3b124386a7198beb19610db699a333bbbe0012beb185d169b009` |
| `src/wdm/xhci_hlpr.c` | `832b9c47d06b4f4a5d1d38f2a238aeb508d6d5774f373a2a16018b9556220b01` |
| `src/wdm/hlpr/rdcu_hlpr_entry.c` | `d4cf594d1c1da5c08a77a5ef6c8da4bc80cfdae176e2c3216ab0aad24579d9c1` |
| `src/wdm/rdcu_hcd_msi86.c` | `87fcb6e1cf455e18febb33e213ec6d2dab92c1f7c5c9e9905faf0204c5cab1b1` |

Create and close succeed. The query is internal IOCTL `0x0022240B`
(FILE_DEVICE_UNKNOWN, function 0x902, METHOD_NEITHER, FILE_ANY_ACCESS).
Other requests get STATUS_INVALID_DEVICE_REQUEST. The query takes the
caller's writable kernel block from the DDK IO_STACK_LOCATION's
Type3InputBuffer and writes the reply in place by design. The V2.0
and V2.1 callers set equal input and output lengths and pass only that
pointer. The standalone helper also passes this block to XhciHlprAnswer
for the reply. Irp->UserBuffer is ignored. The caller must keep that
storage resident through completion at DISPATCH_LEVEL. The query
allocates nothing and never waits. User mode, NULL storage, unequal
lengths or Size differing from the input length get
STATUS_INVALID_PARAMETER. Equal lengths below
0x34 get STATUS_BUFFER_TOO_SMALL before reading the block. CallerMajor
other than 2 gets STATUS_REVISION_MISMATCH after checking Size.
Refusals return zero bytes and preserve the block.

The first 0x10 bytes belong to the caller. The host writes from 0x10 up
to min(Size, 0x38) and returns that end offset in Returned and
IoStatus.Information. The x86 fields are:

| Offset | Field | Reply |
|---|---|---|
| 0x10 | Magic | 0x504C4858 (XHLP) |
| 0x14, 0x16 | HelperMajor, HelperMinor | 2, 1 (16 bits each) |
| 0x18 | HelperVersion | 0x02010000, host endpoint version 2.1.0.0 packed one byte per part |
| 0x1C | Returned | min(Size, 0x38) |
| 0x20 | Services | Bit 2 only, when Size covers the 0x38-byte V2.1 block |
| 0x24 | Flags | 0 |
| 0x28, 0x2C, 0x30 | ConnectEx, DisconnectEx, SetTimerResolution | NULL |
| 0x34 | FindRoutine | WhMsiFindRoutine when covered, sharing the MSI4HLPR callback |

The V2.0 wire reply leaves both MSI and timer services unoffered. The
RDC driver's acceptance calls this NOT_ASKED for MSI below NT 6 and
NOT_OFFERED for the timer. V2.1 makes the resolver available for the
mode 4 start at PASSIVE_LEVEL.

Extend the existing pure test to exercise all refusals and statuses,
unchanged storage and zero information on failure, exact, intermediate
and excess lengths, wire offsets, untouched caller fields and tails,
service masks, fake IRQL cases and the shared collision decision. Build
the host and check its imports. Guest readings should exercise both
query versions and repeat the mode 4 start on legacy NT.

### 9.1 Guest probes for 4.9-R

Use the same rows on NT 3.1, 3.50, 3.51 and 4.0. The
[helper test record](../testing/msi4nt-helper-device.md#owed-readings)
lists every check name and the guest commands. The fixtures are built
by the explicit msiq and host-msiq-fail groups and are QA images.

1. WKMSIQ.SYS sends buffered MSI and neither-buffered RDC internal
   device controls to opened devices. It checks MSI reply Size, Magic,
   Version, Reserved and FindRoutine and checks the RDC V2.1 prefix Size,
   returned length, Magic, major/minor, version, Services, Flags,
   the three NULL service addresses and FindRoutine. The V2.0 length,
   service mask and untouched V2.1 tail are read separately.
2. It checks lookup.same-pointer across the two devices. The hosted
   address checks compare with the IAT-bound IoCreateDevice, and the
   kernel address checks compare with the IAT-bound RtlInitUnicodeString
   from the kernel on each system.
3. lookup.unknown, lookup.empty, lookup.odd, lookup.non-ascii and
   lookup.long each expect NULL.
4. msi.query-dispatch and rdc.query-dispatch issue their IRPs between
   KeRaiseIrql and KeLowerIrql. The 2000 DDK NTDDK.H IRP completion
   contract lets the probe retain the IRP until it can read the final
   status and byte count and free the IRP. The caller-owned kernel buffers
   stay resident through completion. The
   lookup.dispatch and lookup.passive checks expect NULL and the
   imported IoCreateDevice address, respectively.
5. The address checks run after both file objects are dereferenced.
   MSIQ.EXE reopens the devices after the DriverEntry-only probe has
   finished. The evidence is the retained callback call and the later
   native opens. WDMHOST supplies no unload callback.
6. WDMHOSTF.SYS uses WK_TEST_FAIL_AFTER_HELPER to force the status at
   the last fallible startup step, WhCreateBusDriver, after helper
   creation and before publication. It takes the existing WhMsiDelete,
   control deletion and WhWdmExit cleanup. MSIQ.EXE checks the three
   native names after the failure. An ordinary host then starts on
   the same boot.
7. WKMSICM.SYS or WKMSICR.SYS owns its corresponding native name
   before the host starts. The host logs the skip for the collision;
   msi.collision-owner or rdc.collision-owner reads the fixture's
   customer status 0xE0004D51 with zero bytes. The other endpoint runs its
   reply and resolver checks under the ordinary host. Use separate boots
   for both owners.

## 10. Hosted NT interrupt mode 4 reading

In a single NT 3.1 QEMU reading with both helper devices served,
rdcuxhci accepted the RDC routine lookup (`msg4.helper=00000001`).
`MsgIrqIsaClaim` returned `MSGIRQ_STATUS_UNSUPPORTED` (5) at the msi4nt
claim preflight (`msg4.claim=00000005`). WDMHOST already supplies
`IoReportResourceUsage`, but rdcuxhci's `hcdMsgNtResolve` hides the name
as specified in rdc-usb-windows design record 0009 section 13.4. The
preflight also found no `IoReportResourceForDetection`. The forced mode
4 start refused with `STATUS_DEVICE_CONFIGURATION_ERROR` (`C0000182`),
the specified outcome for this failure.

Number owed. Enabling strategy 0 on hosted NT 3.x/4.0 belongs to main
as an rdc-usb-windows driver policy change.

## 11. Hosted NT interrupt mode 4, strategy 0 (supported, no host change)

The maintainers chose to make forced interrupt mode 4 with the default
strategy 0 work on NT 3.1, 3.50, 3.51 and 4.0 under `WDMHOST.SYS`
(question 671, option A: "make it work"). The change is in rdc-usb-windows,
design record 0231 (an amendment of its record 0009, section 13.4): its
resolver passes `IoReportResourceUsage` through on a qualified host (major 3
or 4, all three standard names resolved) and claims exclusively there.
`WDMHOST.SYS` needs no change: the helper's routine service already answers
`IoReportResourceUsage` through `WhResolveImport`, and the shim forwards the
owner device, resource lists, override flag, conflict flag and status to the
native routine with the hosted driver object mapped to its real host driver
(`src/host/hkernel.c`, `src/host/hdriver.c`). The report takes no
`pnpMutex` and no other host gate, and the withdrawal after the controller is
silent is the same call with an empty list, so the host's PnP gate and the
library's worker thread do not wait on each other (read from the sources, and
in the guest runs listed in `docs/testing/msi4nt-helper-device.md`).

Supported: strategy 0 with an exclusive claim on a one-processor Standard PC
HAL (NT 3.1, 3.50, 3.51) and on `halapic.dll` (NT 4.0), on a processor with a
local APIC. Not supported or not read: multiprocessor HALs, a claim shared
between two controllers, the upper input pool, and recovery from a crash of
the hosted driver before it withdraws its claim (the line stays held until
the next boot). A line another driver holds is a refusal, not a hang.
