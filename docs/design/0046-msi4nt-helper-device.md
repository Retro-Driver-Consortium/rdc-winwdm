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
