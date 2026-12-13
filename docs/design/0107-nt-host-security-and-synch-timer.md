# 0107. NT host security services and synchronization timers

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision after independent
verification of the kernel capture layout, the service-slot lookup, the
split of one-shot (exact) and periodic (class B) timers, and the record
with its code as integrated with record 0086 (whose KMDF fallback table
no longer carries its own forms of these names).

## Security services

Supply missing exact services on NT 3.1 through 4.0 and prefer an exported
native service (maintainers). Resolve ZwSetSecurityObject against the
running kernel. On the reference kernels, ZwClose, ZwCreateFile, ZwReadFile
and ZwWriteFile use the x86 INT 2Eh ABI and their corresponding Nt exports
identify the service table. Require a unique candidate in initialized kernel
data, confirmed by all four pairs. Accept the NtSetSecurityObject address
only once in the slot range bounded by NtReadFile and NtWriteFile. Generate
the matching Zw call with a three-argument return, so the kernel dispatches
the service with KernelMode previous mode. An unverified lookup is logged
and left unresolved. This uses the running image's build and works without
reading a separate NTDLL from disk or relying on it matching that kernel.

Capture a descriptor into one caller-owned self-relative pool block.
Use the absolute and self-relative layouts from MSVC 6.0 WINNT.H and the
Windows 2000 DDK's ACL and SID layouts. Use the host's probe and bounded
snapshot validation for user mode. A kernel caller requesting no
capture gets the original pointer back without any read of the
descriptor, as on native NT 3.51 and 4.0, so a bad revision is not
reported there. NULL input yields a NULL result.

For kernel mode with capture requested, use the native NT 3.51 and 4.0
validation rules. Both check the descriptor revision and return
STATUS_UNKNOWN_REVISION for a revision other than 1. A nonzero
self-relative offset is interpreted from the descriptor base without a
minimum offset or wrap check. A present, non-NULL ACL is sized from its
AclSize alone. The kernel path does not check ACL length, alignment,
revision, ACE count or ACE contents. A non-NULL SID is sized as eight
bytes plus four bytes per subauthority, using the full count byte
without checking the SID revision or count limit. The user-mode branches
probe the input and validate the copied ACLs and SIDs.

The kernel capture places SACL, DACL, owner and group in that order,
rounding each reserved length to four bytes and copying only the
declared bytes. A present, non-NULL ACL with zero length still gets an
offset. The host copies AclSize bytes of each ACL and eight plus four
bytes per subauthority of each SID, and zeroes the rounding padding
after them; no other source bytes are copied.
The block is allocated with ExAllocatePoolWithTag and the native
tag 'SeSc' (63536553h; the native push and call at RVAs 855beh and 855ceh
on NT 3.51 and 9a905h and 9a915h on NT 4.0) where the kernel exports
that routine (NT 3.5 and later); NT 3.1 has no tagged pool and the
block is untagged there. Only a kernel-mode caller's no-capture request
returns the input; a user-mode one is captured.
The host uses guarded reads and publishes the result only on success.
Native kernel header and size reads are unguarded; native component
copies have exception handlers that free the allocation on a fault.
The native no-capture fast path returns the source before reading
its revision. The native capture stores the resolved owner, group, SACL
and DACL pointers over its stack copy of the header before copying that
header, so a field whose component is skipped (SACL or DACL present bit
clear, or a zero pointer or offset) reads 0; for example a SACL offset
with SACL_PRESENT clear becomes 0. A present component with zero length
still gets an offset, as above. The host does the same.

User mode keeps the host's stricter validation. Native NT 3.51 and 4.0
user-mode capture uses the same SACL, DACL, owner and group layout and
checks copied ACLs with an internal validator that accepts ACL revisions
2 and 3 only. The host user-mode order and ACL rules are not yet matched
to that; this is an open row for the user-mode capture path.

Disassemble the x86 ntoskrnl.exe export with Capstone from its RVA
through the five-argument return. The branches below test CurrentMode
immediately after the copy, before the corresponding validators.

| Kernel | Export RVA | SACL, DACL, owner and group validation branch RVAs | SHA-256 |
| --- | --- | --- | --- |
| NT 3.51 | 85288h | 85641h, 8569fh, 85716h, 85789h | 16a0f9e28f3e8fba93ff5383cb477667a0dc11b5726ca36805c5545836f20fe1 |
| NT 4.0 | 9a5c4h | 9a985h, 9a9e2h, 9aa5bh, 9aaceh | 50732823246e25e6165cc309aeb6291b062e3c7f2c5cffeb6ee7c21d3b5869af |

ReactOS 0.4.16, commit `822e8647792a2c43f033e3e00ed273d59f163c7b`,
`ntoskrnl/se/sd.c` (SHA-256
`60c8ee714e54714e5315a3e1647a85bfc2cf385a2b98cf2db98ce378a80cc0f4`),
was read for behavior. It also distinguishes user-mode probing, but
validates ACLs and SIDs in both modes. The two native kernels govern
the host's kernel capture behavior.

The two audited import names are present in the unchanged x86 RDC USB
helper. The resolver test reads their allow-list entries, exercises both
native and host precedence, and rejects malformed or ambiguous tables.
The legacy export catalogs are not tracked under scripts/imports/systems
in this tree. Read the NT kernel PE exports directly. All inspected ones
lack ZwSetSecurityObject. NT 3.51 and NT 4.0 export
SeCaptureSecurityDescriptor and ZwQuerySecurityObject.

Cross-check the discovered slot against the first instruction of the
matching x86 NTDLL NtSetSecurityObject export. The on-disk NTDLLs read
below are independent corroboration. They are unnecessary at host startup.

| NTDLL media | Slot (decimal) | SHA-256 |
| --- | ---: | --- |
| NT 3.1 | 150 | 7896b84445d58a9d1cb18043a89b029f3901f53d37bfa9f70437b65fe9501c94 |
| NT 3.5 | 157 | 9eec36caf1734434a31012bd11ba37bc748a2dfb2c3150606b426b444337872f |
| NT 3.51 | 164 | f609d5bc3db6da88e2de9da13badb590219fd298adecef658c0d12bb8c5d553e |
| NT 4.0 SP1 | 171 | 7d8627fabc27178b02a2a9f633cbc3315b891dbdc0f2d1ea8ea5089a77f5d787 |

The checked kernels give slots 150, 157 and 164 for NT 3.1, 3.5 and
3.51 respectively. The UP and MP NT 3.1 SP3, 3.5 SP3 and 3.51 SP5
kernels give the same slot as their respective references. The NT 4.0
reference gives 171 and the SP3 and SP6a UP and MP kernels give 172.
Record 0098 identifies the reference kernels by hash. The service-pack
checks without a corresponding NTDLL use the kernel export pairs only.

## Legacy NT version fallback

Keep native Rtl exports first. At startup obtain the build from
PsGetVersion or the kernel's NtBuildNumber where available. Otherwise
look in the Software hive at startup and retry at a PASSIVE_LEVEL version
call while the build is unresolved. CurrentBuildNumber accepts decimal
text. On NT 3.1, CurrentBuild also accepts the label that this kernel
writes, taking the middle number from a value such as
`1.528.1 () (...)`. A successful passive lookup is cached. An image
answer at elevated IRQL leaves the passive retry available. Match the
loaded PE's TimeDateStamp, SizeOfImage and CheckSum against the
recognized kernels of record 0098. The second field in the host's kernel
identity log is CheckSum. A verified image takes precedence over a
conflicting registry value. An unmatched image, absent native build and
unreadable registry value leave the build unknown. The fallback can bind
before the Software hive loads, and returns STATUS_NOT_SUPPORTED with a
diagnostic if none of its sources can supply the build at call time.
VerifyVersionInfo can compare the build even when extended product
facts are unavailable.

Use the installed NT 3.1 base and the matching UP and MP media kernels.
The running NT 3.1 build is the decimal value the kernel passes to the
formatter when publishing CurrentBuild. The immediate operands at RVAs
7a120h, 7a110h and 7c150h give 528, 511 and 511 for the installed UP,
media UP and media MP kernels respectively. NT 3.5 reads 0xf0000327
from RVAs 9b2c8h and 9cca0h in its UP and MP kernels to publish
CurrentBuildNumber, giving 807. Read the exported NtBuildNumber dword
from each recognized NT 3.51 and NT 4.0 file and mask to the low 14 bits,
giving 1057 and 1381. These sources distinguish the reported OS build
from the file version resource, which gives 3.10.511.1 for the installed
NT 3.1 kernel and 3.50.800.1 for the NT 3.5 kernels.

## Synchronization timers

Use the native synchronization event tag for the waitable header of an
NT 3.x synchronization timer. Native timer initialization establishes the
timer's layout and list. Keep its header bytes other than the type, and
keep the native one-shot insert, expiry, cancellation and state read.
Keep native timer entry points on NT 4.0. Use the Windows 2000 DDK's
KTIMER and KEVENT headers and the native x86 NT 3.x operations.

On the reference kernels, KeSetTimer operates on the timer insertion
byte at offset 24h and its timer list at 18h. Its immediate expiry path
calls the native wait test at RVA 12a26h, 8d6eh and 39c0h respectively.
The corresponding wait satisfaction paths clear the signal for event
type 1 at 12906h, 16397h and 1d445h. Both the blocked native wait path
and the already-signalled path recognize the event type. Verify the
actual tag at startup using an expired one-shot, native WaitAll and
WaitAny, and a pair of zero-time waits after native KeSetEvent.
WaitAll claims the other dispatcher objects in the same native
transaction. No host wait hook or timeout conversion is necessary.

Use a private native timer and DPC to maintain periodic cadence. Publish
a period with native KeSetEvent on the client's waitable header.
Rearming the cadence timer leaves the client's latch set until a waiter
consumes it. A period with an already-signalled latch adds no second
signal. The timer lock serializes replacement, signalling and
cancellation. Cancellation or replacement removes that entry from
the list and clears its client pointer. If the native cadence timer
was still queued, free immediately. Otherwise its outstanding DPC
frees it without touching the client. The driver cancels before
reinitializing, freeing or unloading an active periodic timer. The
one-shot path has no side allocation or registry entry.

Allocate the cadence timer and DPC together at KeSetTimerEx, with no
allocation at expiry. The private timer uses the caller's first due time.
Track its expected deadline on the host's tick-based interrupt clock
(record 0097). For a future absolute first due time, let the native arm
follow wall-clock adjustments and map that deadline to the interrupt
clock at the first DPC.
At expiry advance by whole periods to the next scheduled deadline, and
arm for the remaining interval. DPC delay does not accumulate in that
schedule. If several deadlines elapsed during the delay, publish at most
one signal. If the first signal was delivered synchronously, publish
again only when at least one further deadline has elapsed.

If nonpaged allocation fails, log and arm one shot. KeSetTimerEx's
BOOLEAN reports previous insertion and has no error status. NT 3.x
KeSetTimer only queues a one-shot timer. The installed 3.1, 3.5 UP and
3.51 UP implementations at RVAs 13756h, f522h and 17ecah take the timer,
due time and DPC and insert one timer. NT 3.51's handle-based ZwSetTimer
also has a one-shot ABI, as described by the host adapter in hxptimer.h.
Neither supplies a periodic reinsert under the native dispatcher lock or
a callback in the expiry transaction. A DPC can be held off across a
deadline, even when a waiter was ready to consume it. Exact per-deadline
wakeup requires that native expiry-time facility. The adapter preserves
phase within clock granularity, but missed wakeups and the allocation
failure case still prevent an exact guarantee on NT 3.x.

The rows are split by that limit. On NT 3.1, 3.5 and 3.51 the
synchronization timer's one-shot use (KeInitializeTimerEx with
SynchronizationTimer, KeSetTimer, KeSetTimerEx with period 0,
KeCancelTimer, KeReadStateTimer and every wait form) is exact: it is the
native one-shot timer with the native synchronization event tag, read in
the guest. The periodic use (KeSetTimerEx with a nonzero period on a
synchronization timer) is class B: its phase and its coalescing of
signals that a waiter has not yet consumed are those of the native
periodic timer, but a cadence DPC held off past a whole period loses
that wakeup, which a native periodic timer delivers from the expiry
transaction, and a failed nonpaged allocation at KeSetTimerEx arms it
once, which a native periodic timer never does. The missing facility is
a periodic reinsert in the NT 3.x timer expiry under the dispatcher lock;
the kernel has none, so exact delivery is impossible from outside it.
Building it would mean patching the running kernel's timer expiry code
or its timer table, which is unsafe: the code differs per kernel image
and service pack, runs at clock and dispatch level under the dispatcher
lock, and a fault there stops the system. A periodic notification timer on
NT 3.1, 3.5 and 3.51 has the same limit: the host's earlier adapter
(record 0086's base) re-arms it from a DPC of its own and arms it once
when its tracking entry cannot be allocated, so it is class B for the
same missing facility. The per-name surface rows in wdm120-state.csv
(KeSetTimerEx and KeInitializeTimerEx) stay exact because that file has
no free-text field and one-shot use is exact; the NT 3.1, 3.5 and 3.51
KeSetTimerEx rows of xp-step13-bindings.csv, which has a note column,
name the periodic class B limit there, and this paragraph and the
approximate-names page (docs/using/approximate-apis.md) carry the
periodic class B row. NT 4.0 uses its native periodic timers and is
exact.

## Verification

Host tests exercise exact stub bytes, table identity and refusal, descriptor
layout, validation and allocation failure. The capture tests cover a
seven-byte ACL, an invalid ACL revision and missing ACE, an invalid SID
revision and excessive count, and a zero-length ACL addressed inside a
self-relative descriptor. The hosted WKKE2 probe sets and queries a
disposable object's DACL and exercises descriptor capture. The native
NT 3.51 and 4.0 emulator readings for the seven-byte ACL both returned
STATUS_SUCCESS. The earlier host on NT 3.1 and 3.5 returned
STATUS_INVALID_ACL. WKKE2 now checks for success and frees the copy.
WKKE2 also checks that a no-capture call with descriptor revision 2
returns the input and that a kernel capture clears a SACL offset whose
SACL_PRESENT bit is clear.
Timer probes cover one-shot contention, periodic signalling, WaitAny and
WaitAll, along with notification behaviour. WKKEX still checks unrelated
unsupported imports and treats KeInitializeTimerEx as a supported timer
import. Guest readings: WKKE2 jobs wwxntke-nt31-k2-10 and
wwxntke-nt35b-k2-10 (hosted NT 3.1 build 528 and NT 3.5 build 807) and
wwxntke-nt351-k2-10 and wwxntke-nt40-k2-10 (comparison guests, which
also load the host; native SeCaptureSecurityDescriptor on NT 3.51 and
4.0, native timers on NT 4.0, host timers on NT 3.51) passed every
check, with WDMHOST SHA-256 b603c01885d4d4d284feef71ed303f129d2705512476beef2bd805b0cbe98897
and WKKE2 a1f42d278cfb279ba92b960cb739d6a1ae1443f3d7e9b764c96a47f522094083.
WKKEX jobs wwxntke-nt31-ref-2, wwxntke-nt35b-ref-2 and wwxntke-nt351-ref-2
refused exactly KePulseEvent (not on NT 3.51), KeRaiseIrqlToSynchLevel and
DbgBreakPointWithStatus with c000007a, and wwxntke-nt40-ref-2 loaded with
all three native. Those guests had one processor.

The host that keeps registry handles in the System process and follows
the XP version rules was read again: WKKE2 job wwxntke-nt31-k2-12 (WDMHOST
SHA-256 050a12525487c469ea69f3618266859adc8677273df0886c8ca29210a99f00c1,
with the NT 3.1 open by name) and wwxntke-nt35b-k2-11,
wwxntke-nt351-k2-11 and wwxntke-nt40-k2-11 (WDMHOST
2f41e6f3154eecdcd2916da49ac1574cfc8a1c21b10ca8a8911ca797918b585d; the two
builds differ only in the NT 3.1 path), all with WKKE2
85e2a03e0849e569ac3b959eaf7772d6b55db94600033480e0d5dbd55e2e935e, passed
every check, including the five new version cases, the five-period
timing and period cancellation. The report fails a run that lacks any of
them. The same WKKE2 on the two-processor NT 4.0 MPS guest
(wwxntke-nt40mp2-k2-11, processor mask 3) passed the queued spin lock
workers with the two threads on separate processors; that checks mutual
exclusion and the IRQL contract across processors, not the order of
handoff. WKKEX jobs wwxntke-nt31-ref-4, wwxntke-nt35b-ref-3,
wwxntke-nt351-ref-3 and wwxntke-nt40-ref-3 gave the same refusals as
before. In the NT 3.51 and 4.0 comparison guests the host still binds
ZwSetSecurityObject, the version routines and the queued spin locks, and
on NT 3.51 the synchronization timers; SeCaptureSecurityDescriptor is
the kernel's own on both, and the timers are the kernel's own on NT 4.0.

After the integration with record 0086 the same probes were read on the
integrated host (WDMHOST SHA-256
076a826ae6b77c4e887bd2c414e4ccbe34a68837eb21b3a8ea33dac68a39c7a0, WKKE2
44df99b1ddbbd6f054b9a964b1f0ac7d3f87b910da2bd6231334d3276fd037ff,
KE2CALL
36d17a6d269d17dad4b7151d1c7b3faa185adf95cecbbc2e714807df9a870574,
HOSTCTL
7fb446095c66b463303a5a74a39c8d9747edf0b6633ae4167c7d53d305b48da1): WKKE2
jobs wwxntke-nt31-k2-15, wwxntke-nt35b-k2-15, wwxntke-nt351-k2-15 and
wwxntke-nt40-k2-15 passed every check, including the security descriptor
captures, ZwSetSecurityObject, the synchronization timers with five
periods and period cancellation, and the registry operations from a
program's thread, and wwxntke-nt40mp2-k2-15 (two processors, mask 3)
passed the same with the queued spin lock workers on separate
processors. WKKEX
(b3db78ca20bb0f1ba8adba2ca68e947136093115cebd413fa725f6fdbdfd41c9) jobs
wwxntke-nt31-ref-6 and wwxntke-nt35b-ref-6 refused exactly
DbgBreakPointWithStatus, KePulseEvent and KeRaiseIrqlToSynchLevel with
c000007a, wwxntke-nt351-ref-6 exactly DbgBreakPointWithStatus and
KeRaiseIrqlToSynchLevel, and wwxntke-nt40-ref-6 loaded with all three
native; KeInitializeTimerEx was not refused on any. These supersede the
hashes of the readings above.

The same probes were read again on the host with record 0098's
System-process helper (WDMHOST SHA-256
41aeb82aeb432a1df30c0f73425a5b56aedf2f66ad8434247c16fcfecef1116c, WKKE2
7c3c06c6f1a5109350e71b37e4e75f7010fb4f4330f946a081164b8ace2495f9, KE2CALL
5f82ee8f3f4fce7bf23274b84577eb333379c425bff966167b4507c99ae2186c,
HOSTCTL
7fb446095c66b463303a5a74a39c8d9747edf0b6633ae4167c7d53d305b48da1): WKKE2
jobs wwxntke-nt31-k2-20, wwxntke-nt35b-k2-20, wwxntke-nt351-k2-20,
wwxntke-nt40-k2-20 and wwxntke-nt40mp2-k2-20 passed every check, and
WKKEX (b3db78ca20bb0f1ba8adba2ca68e947136093115cebd413fa725f6fdbdfd41c9) jobs
wwxntke-nt31-ref-8 refused exactly DbgBreakPointWithStatus, KePulseEvent
and KeRaiseIrqlToSynchLevel with c000007a and wwxntke-nt40-ref-8 loaded
with all three native. These supersede the hashes above.

They were read once more on the host with the reserved shutdown thread
of record 0098 (WDMHOST SHA-256
61cea67faefbb5fa6ac646ae3d4d12f8e53ddc7d7a7727a0a57b555c555dfad8, WKKE2
b5e2b66713820a1db6d95c062ba927ee5611803e28bcd0bc0b02da48dc9a15a9, KE2CALL
93e704f389ec8c7023be6ddaf7f4d94117956d0e76ab891e90d7b6a653ab6c01, same
HOSTCTL and WKKEX): WKKE2 jobs wwxntke-<nt31|nt35b|nt351|nt40|nt40mp2>-k2-21
passed every check; WKKEX jobs wwxntke-nt31-ref-9 and wwxntke-nt35b-ref-9
refused exactly DbgBreakPointWithStatus, KePulseEvent and
KeRaiseIrqlToSynchLevel with c000007a, wwxntke-nt351-ref-9 exactly
DbgBreakPointWithStatus and KeRaiseIrqlToSynchLevel, and
wwxntke-nt40-ref-9 loaded with all three native. Each of these guests
restarted from the safe-to-turn-off box, so its shutdown completed.
These supersede the hashes above.

Host tests exercise positive and mismatched kernel identities, late
registry availability, failure without a build, and periodic deadlines
with DPC delays. WKKE2 also checks each of five wakes against its
scheduled deadline, with clock and scheduling tolerance, and verifies
cancellation.
