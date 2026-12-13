# Hosted NT executive timers

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Design record 0090, section 3.21, and the maintainer ruling for the routed
NT timer family apply. The NT host publishes the family together to
opted-in hosted images after finding the required kernel primitives.
It does not raise the reported WDM level. NT 3.51 retains its native
create and set adapters at the default setting. The opt-in can route
a one-shot set on a native NT 3.51 handle to the old kernel entry.

## Interface and host checks

The Windows 2000 DDK's `ntddk.h` declares the APC callback forms
at lines 225-285, event initialization at line 9417, timer setup at
lines 9631-9659, dispatcher waits at lines 9670-9693, and the four
exported Zw timer calls at lines 19336-19366. The XP SP3 comparison uses a notification timer, a
synchronization timer, the previous signalled state, a periodic arm,
query and modify access masks, and the wake-request informational
status. The prior XP probe and image inspection are recorded in
[step 9](wdm-120-xp-step9.md). In the inspected XP SP3 x86 image,
the ZwSetTimer and ZwCancelTimer services pass previous mode to
ObReferenceObjectByHandle. At RVA 0xA0D4B the object manager bypasses
insufficient granted access for a KernelMode reference and refuses a
UserMode reference. The hosted Zw path uses KernelMode and its
object-reference entry takes the caller's supplied access mode.

The clock uses a native KTIMER and a DPC per arm. The dispatcher signal
is separate so that rearming a periodic clock cannot clear its signal.
An expiry can queue a normal kernel APC in the issuing thread's active
APC environment. A cancelled arm can still have a queued host APC or
DPC, but the old arm cannot signal a newly armed timer or enter the
driver. Driver work stays referenced during an accepted callback.
The resolver sends private closes to the timer provider before
the registry close wrapper. Ordinary closes still go through that
wrapper. A recurring zero-duration dispatcher check reaps terminated
process and issuing thread owners, including on NT 3.1.

The inspected x86 kernels supply KeInitializeApc, KeInsertQueueApc,
KeWaitForSingleObject and KeWaitForMultipleObjects. KeInitializeApc
takes eight stack arguments and uses environment value 2 for the
current environment. Its observed RVAs were 0x13b26 on NT 3.1,
0x1462c on NT 3.50, 0x1998c on NT 3.51, and 0x16b0e on NT 4.0. KeInitializeTimerEx is detected where
exported, and the earlier kernels use KeInitializeTimer for the
internal notification clock. The implementation does not read
thread or timer field offsets from those kernels.

Run `make -C src check` for the C model and altered copies. The model
executes the production routines and substitutes the kernel dispatcher,
process and thread objects, clock, pool, and APC queue. It covers named
open and collision, access masks, handle exhaustion and allocation
failure, timer reset and cancel, absolute and relative due times,
notification and synchronization waits, periodic scheduling, signed
query results, duplicate and close, old DPCs, APC cancellation and
thread and process rundown. It models delivery and rejection, including
an APC still queued when the timer is cancelled.

## Emulator readings

Single QEMU readings on NT 3.1 and NT 4.0 with the option on loaded
WWXPCAN.SYS through WDMHOST and reported `WWXPCAN: failures=0`. The
probe checks create and close, set and cancel before and after expiry,
zero-timeout and timed waits, and the result for an invalid handle.
The corrected WDMHOST.SYS SHA-256 was
`36783a76ec7180e9cb4330bd7657bc71e394a6183ec129d5a8b652b2c1a0fa33`.
WWXPCAN.SYS SHA-256 was
`5f1aa5827e7ba7297fcddf3d1eb0a03d4465a0148eb223d1157649ef7c666cba`.

Both readings are of that host image. It was built before a wait on a
native handle was left to the kernel's own Zw entry or, on NT 3.1, to
the host's trap, before the timer table's start was moved behind that
trap's, and before native timer handles were forwarded to the kernel's
routines where it exports them. No NT 3.1 guest has started the present
host image. NT 3.50, 3.51 and 4.0 started it and hosted a miniport in
the pended OID readings (`ndis-nt-translators.md`), which call nothing
of the timer table.

An earlier NT 3.1 run returned STATUS_INVALID_HANDLE on both private
closes. NT 4.0 stopped with INVALID_KERNEL_HANDLE on the first close.
These were the registry close precedence bug corrected before the
two passing readings.

## Guest readings owed

On NT 3.1 with the option on: the host's start on the present image, and
a wait through the trap on a native event, on a native file handle and
on a key the kernel refuses, with the same event wait with the option
off. On NT 3.1 and 4.0: a wait on more than eight handles, the frame
walk and a nonpaged priority allocation from a DPC, and a native timer
handle given to set, cancel and query.

NT 3.50 and 3.51 still need the baseline guest probe on this image.
The four NT profiles still need readings for periodic delivery,
issuing-thread APCs, object references, duplicate and mixed waits,
and owner cleanup. The private named
namespace has no native directory or security-descriptor integration.
Process teardown uses a periodic check and does not inherit handles into
a native child process. Mixed waits use host timers and only native
objects that can be safely identified as dispatcher objects by a
published type. Foreign consumers cannot act on private timer handles
through the native object manager. The relay signals at DPC delivery
and re-arms the period from that delivery. A periodic APC is coalesced
until the previous callback returns. An absolute arm goes to the
kernel, but the private query reports its initial conversion to tick
time if the system clock is changed after arming.


## Verification result

The complete WSL `make -C src check` run exited 0. The timer model
passed its cases and detected 13 intentional changes. The model
also passed under address and undefined-behavior sanitizers. The
single MSVC host group built WDMHOST.SYS, and all 121 imported names
resolved in the inspected kernel/HAL pair for each of the four NT
profiles.
