# 0097. NT host executive and dispatcher audit fixes

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision after independent
agreement on the native binding, wrap-safe clock and unsupported services.

## Changes

Keep native kernel and HAL exports first. On NT 3.1 and 3.5, append callback
registrations and keep each notification's rundown record on its kernel
stack. Keep invocation outside the spin lock at the caller's IRQL. Preserve
the existing protection against concurrent unregistration and self-removal.

On NT 3.1, interlock both halves of the large-statistic increment, with a
high-half update only on low-half carry. This is the historical x86
statistic increment contract for concurrent writers. The pair of stores
does not promise an atomic 64-bit snapshot to an independent reader. Claim
a fast mutex as before, saving the native current thread and old IRQL after
the successful claim. Clear an event with one signal-state store. Extend
a zone using the native ExExtendZone at DISPATCH_LEVEL under the caller's
native spin lock, as the NT 3.5 and 3.51 interlocked wrappers do.

For NT 3.1 through 4.0, use the native tick count and time increment for
interrupt time. On NT 3.1, sample the 32-bit count with the existing periodic
tick DPC. Publish the wrap count and the high bit of the sampled tick in one
aligned dword. Read the anchor before querying the live tick, then recover
ticks since the anchor by unsigned subtraction. This tolerates a wrap
between publication and query without waiting for a preempted DPC. Wraps
before the host starts sampling are unrecoverable through the 32-bit ABI.
Higher versions supply a consistent 64-bit count directly.

Keep a complete native critical-region pair. On identified NT 3.1 images
supply the missing enter by decrementing the native thread field, and use
native leave to deliver pending APCs at the outermost exit. Verify nesting
relative to the worker's initial value, which can already be disabled.
For an unidentified or unverified NT 3.x image missing either native
entry, bind both names to a logged no-op pair. A lone native leave would
otherwise change the disable count without a matching enter. An
unidentified image with a complete native pair keeps it. The private
KeAreApcsDisabled query still requires identification and verification.

The installed NT 3.1 kernel's KeLeaveCriticalRegion at RVA 16d56 increments
the dword at KTHREAD+194h. Its delivery path tests that field at RVA 13433
only for an APC with a normal routine. Special kernel APCs bypass that
test and remain subject to the native APC IRQL rules. KeInitializeApc
and KeInsertQueueApc are exported there. NT 3.5 and 3.51 export both
region routines and use a byte at 1aeh and 134h respectively, on both
verified UP and MP builds. The listed NT 4.0 kernels use a dword at d0h.

| Kernel | PE stamp / checksum | Region routine RVA | SHA-256 |
| --- | --- | --- | --- |
| NT 3.1 installed UP | 2c921d20 / 000c519c | 16d56 leave | fa93543f775ef08be70e8d07b5b4ee6317d66a46074e7984e1c6324796833ef0 |
| NT 3.1 media UP | 2c51c0e8 / 000c967a | 16d66 leave | 3a73765d37b3254ae711a9043cdcd03ba1d22a3ca6b12737775224dbc99a305f |
| NT 3.1 media MP | 2c51c08a / 000ca3d3 | 175f6 leave | 7848c8e6dc7348ff1cb121b9f638fd9d0a5b5b0bc19c94ad618d9d6cd766dbaf |
| NT 3.5 UP | 2e6a07f7 / 000bcfce | 1587a enter | 53fbab64fc65db823540bb6987ffeac0b869b09744739c94eb5cdd1ecf3eea58 |
| NT 3.5 MP | 2e6a0826 / 000bc81d | 171ba enter | 7f14444861ff70d7998b351d3f570889d8b1425997398871a785e2b3a6c7a0be |
| NT 3.51 UP | 2fc653bc / 000cec3e | 17334 enter | 16a0f9e28f3e8fba93ff5383cb477667a0dc11b5726ca36805c5545836f20fe1 |
| NT 3.51 MP | 2fc653e6 / 000cb271 | 185d2 enter | 4e8a5b5e3c61bf6cd04cf31a6b0df3a2da784bcaeaa2cfafc7aa72718c9bc4dd |
| NT 4.0 RTM UP | 3255a915 / 000d90d0 | 14096 enter | 50732823246e25e6165cc309aeb6291b062e3c7f2c5cffeb6ee7c21d3b5869af |
| NT 4.0 RTM MP | 3255a937 / 000e76ab | 14f82 enter | 5b68d9e7810d531a43b93af66729f7ff5abd19e0b1ae83fea5da353a440c9ca1 |
| NT 4.0 SP3 UP | 337546bf / 000e92eb | 1530a enter | 7987c15f22b7ec180887472a47069589cda3560039f65d6990d13b4ea0c7d20c |
| NT 4.0 SP3 MP | 337546ef / 000eabe4 | 161be enter | f0976363584633423904459695276900049359b2ff915d975a7a4b9d228f61f5 |
| NT 4.0 SP6a UP | 37e8005b / 000e5e5d | 15612 enter | a019784c86f2c8490961e492c6ec888b59a83eb484b53d825b0b5603f6992d12 |
| NT 4.0 SP6a MP | 37e80077 / 000f52df | 1652e enter | 5013668d9d887f1a723f4bb5adc6e7187eca36ecb428358e4bd16f49709f3b62 |
| NT 4.0 UP | 3255a915 / 000d90d0 | 14096 enter | 50732823246e25e6165cc309aeb6291b062e3c7f2c5cffeb6ee7c21d3b5869af |
| NT 4.0 MP | 3255a937 / 000e76ab | 14f82 enter | 5b68d9e7810d531a43b93af66729f7ff5abd19e0b1ae83fea5da353a440c9ca1 |
| NT 4.0 SP3 UP | 337546bf / 000e92eb | 1530a enter | 7987c15f22b7ec180887472a47069589cda3560039f65d6990d13b4ea0c7d20c |
| NT 4.0 SP3 MP | 337546ef / 000eabe4 | 161be enter | f0976363584633423904459695276900049359b2ff915d975a7a4b9d228f61f5 |
| NT 4.0 SP6a UP | 37e8005b / 000e5e5d | 15612 enter | a019784c86f2c8490961e492c6ec888b59a83eb484b53d825b0b5603f6992d12 |
| NT 4.0 SP6a MP | 37e80077 / 000f52df | 1652e enter | 5013668d9d887f1a723f4bb5adc6e7187eca36ecb428358e4bd16f49709f3b62 |

Supply KeInitializeTimerEx on NT 3.x. NotificationTimer uses the native
KeInitializeTimer. A synchronization request also returns an initialized
notification timer and logs once per host load until guest readings support
a dispatcher type for that version. The interface returns VOID. Keeping
the native type leaves the timer usable for arming and cancellation.

The NT 4.0 DDK defines the public TIMER_TYPE selectors as 0 and 1.
The private dispatcher header is a separate field. The native initializer
writes type 6 on NT 3.1 (RVA 32846) and type 7 on NT 3.5 and 3.51
(RVAs 23474 and 17e64). NT 4.0 KeInitializeTimerEx at RVA 150ee
adds 8 to the selector, yielding types 8 and 9. Its extended initializer
takes precedence. WKKE's synchtimer_type_plus1 case tries types 7, 8 and
8 on NT 3.1, 3.5 and 3.51 respectively. The expected evidence for enabling
a row is a successful first wait and a timeout on the second
(auto_reset=1). Two successful waits (auto_reset=0) leave the row disabled.
The earlier type-9 reading on NT 3.5 and 3.51 does not test their candidate.
The disassembled already-signaled wait paths compare against object type
1 before clearing the signal (NT 3.1 RVA 128e6, NT 3.5 RVA 4574,
NT 3.51 RVA 18f32). NT 4.0 instead masks the type with 7 first
(RVA 15fea), so its type 9 also clears. The NT 3.x disassembly predicts
no reset for the candidate values. These are static readings. The
candidate probe and hosted fallback are still owed a guest reading.

The zone probe uses the NT 4.0 DDK NTDDK.H ZONE_HEADER and
ZONE_SEGMENT_HEADER layouts. The native ExExtendZone routines add the
segment header and the complete blocks linked into the free list to
TotalSegmentSize. In each 128-byte segment the 8-byte header precedes three
32-byte blocks. The accounting increment is 104 bytes, excluding the
24-byte unused tail. The probe checks exhaustion and distinct block slots.

On NT 4.0 cache the native suite mask once at initialization. The running
kernel's MmMapLockedPagesSpecifyCache export identifies SP4 and later,
which publish SuiteMask. Before SP3 the suite flags are absent. The
inspected SP3 UP and MP images keep the effective suite mask as a byte in
kernel data. Their unexported suite-verification routines use the byte at
RVA 4b2d8 (UP) or 4ebe8 (MP). No public API supplies this mask on SP3.
Use the byte only for those exact image identities. Other SP3 kernels
remain class C because they lack the published mask and their private
layout is unverified. Interpret suite identifiers as ordinals into the mask.

Use native DbgBreakPoint, including its exception behavior. The WDK
documents that an unhandled kernel breakpoint can cause a bug check.
Logging and continuing can bypass assertions or break-in requests.

## Class C

- KePulseEvent on NT 3.1 and 3.5 was listed here as needing a native
  dispatcher transaction spanning waiter wake, reset and the Wait=TRUE
  handoff, since a set followed by a reset exposes an interval to other
  CPUs or cannot perform that handoff. Record 0090, section 3.4, moves it
  out of class C: those kernels' KeSetEvent with Wait TRUE is that
  transaction. It satisfies the waiters under the dispatcher lock and
  returns with the lock held for the next wait, on the UP and the MP
  images read there, so the host clears the event inside the same hold
  and the hold either ends in a zero-time wait of its own or passes to
  the caller's next wait. The host binds that form.
- KeRaiseIrqlToSynchLevel on NT 3.1 through 3.51 needs the installed HAL's
  synchronization tier. KeSynchronizeExecution uses the level of its
  supplied interrupt object. Processor count does not identify the HAL
  or its interrupt-priority scheme. The examined NT 4.0 HAL raises to 28
  and the examined XP HAL raises to 2. XP MP's level of 27 therefore
  cannot be assumed for earlier HALs. NT 4.0 has the native routine.
- DbgBreakPointWithStatus on NT 3.1 through 3.51 needs an old debugger's
  status-bearing breakpoint protocol. A private trap cannot supply a trap
  site recognized by that debugger. NT 4.0 has the native routine.

Leave the unresolved names to the import resolver where the required
facility is absent. WKKEX is the only image in the allowlists and the
checked builds that imports these names. None is a reported-level guard.

## Reported levels

Check the imports affected by this audit in the running resolver before
choosing a system-wide or per-image WDM level. The WDM 1.0 kit imports
KeInitializeTimerEx and DbgBreakPoint. If either is absent, report no
complete WDM level. On NT 3.x KeInitializeTimerEx resolves only after
the startup dispatcher check, so a failed check leaves no complete
level. Require both critical-region routines for 1.10 and ExVerifySuite
for 1.20. The logged no-op critical-region pair of an NT 3.x kernel
whose thread layout is not verified does not suppress APCs; it counts
for 1.10 only under the approximation opt-in, and otherwise the level
is 1.0 with a log line. The opt-in can still enable its existing
approximations. The surface CSV records providers on the reference
kernels and the loader applies the same requirements to the actual
kernel image. The restored entry points keep the default 1.10 on all
four stock kernels. With the existing approximation opt-in the suite
fallback and the native/post-audit import checks determine the ceiling.

These gates run after record 0086's level choice, at every requested
level, 6.00 included: the level the option asks for (none, 1.20 or
6.00) is computed first and then lowered by the gates. A kernel without
the floor imports reports no level, one without the critical-region
pair 1.0 and one without ExVerifySuite 1.10, also when 6.00 was asked
for. The 1.0 cap for an unverified no-op region pair applies unless
WdmApproximate is set; 6.00 is itself asked for only through
WdmApproximate 2, so 6.00 on a kernel whose region pair is not verified
is reported only under that option, with the log line. The 6.00 tables
are in force only when the level after the gates is 6.00.

## Basis and checks

The Windows 2000 DDK supplies the x86 prototypes and layouts. The Windows
NT kernel and HAL export tables give native precedence. The WDK documents
event clearing, timer types, interrupt time and the breakpoint exception.
ReactOS 0.4.16, commit 822e8647792a2c43f033e3e00ed273d59f163c7b, was
consulted for behavior only, in its callback, x86 interlock, event, timer,
clock and x86 breakpoint code.

[Kernel export history](https://www.geoffchappell.com/studies/windows/km/ntoskrnl/api/index.htm)
and [HAL export history](https://www.geoffchappell.com/studies/windows/km/hal/api/index.htm)
record which platforms have native entry points. The
[NT 4.0 export additions](https://geoffchappell.com/studies/windows/km/ntoskrnl/history/names40.htm)
and [product suite history](https://www.geoffchappell.com/studies/windows/km/ntoskrnl/api/ex/exinit/productsuite.htm)
give the service-pack feature gates. The WDK contracts for
[timer initialization](https://learn.microsoft.com/windows-hardware/drivers/ddi/wdm/nf-wdm-keinitializetimerex)
and [breakpoints](https://learn.microsoft.com/windows-hardware/drivers/ddi/wdm/nf-wdm-dbgbreakpoint)
describe the semantics used in the classification.

Exercise callback order and allocation failure with the existing rundown
test. Exercise the statistic with concurrent carry, the fast mutex with
successful and failed claims, the event with adjacent fields intact, the
clock across tick wrap, and the zone with lock and status checks. Check
the region pair, breakpoint and withheld names through the import policy.
Check suite mask decoding including absent and unrecognized values. Run
the neighboring host tests and link WDMHOST.SYS.

## System ACL getter

Both x86 forms of rdcuhlpr.sys in the RDC USB 0.1.3.0 kit import
ntoskrnl.exe!RtlGetSaclSecurityDescriptor. The matching rdc-usb-windows
scripts/imports/rdcuhlpr.sys-x86.allow records the wdmsec.lib import.
The four stock UP references in the kernel identity table give this
export matrix when read with src/qa/host_resolve.py's pe_exports:

| NT kernel | SACL | DACL | Owner | Group | Control |
| --- | --- | --- | --- | --- | --- |
| 3.1 installed UP | Absent | Native | Native | Native | Absent |
| 3.5 UP | Absent | Native | Native | Native | Absent |
| 3.51 UP | Absent | Native | Native | Native | Absent |
| 4.0 RTM UP | Absent | Native | Native | Native | Absent |

The media and MP variants, and the NT 4.0 SP3 and SP6a images already
identified above, give the same export results.

Supply the SACL getter as an exact fallback in the native-first NT
kernel table. The DACL, owner and group getters bind natively. The
control getter remains outside this change and is absent from both
helper imports. This change adds no reported-level requirement.

Use the x86 NTAPI calling convention and ACL type from the Windows 2000
DDK and the absolute and relative SECURITY_DESCRIPTOR layouts and
control bits from the MSVC 6.0 WINNT.H. The
[WDK SACL getter contract](https://learn.microsoft.com/windows-hardware/drivers/ddi/ntifs/nf-ntifs-rtlgetsaclsecuritydescriptor)
sets the caller's IRQL limit at APC_LEVEL. ReactOS 0.4.16, commit
822e8647792a2c43f033e3e00ed273d59f163c7b, sdk/lib/rtl/sd.c, was read
for behavior only.

Reject any revision other than 1 with STATUS_UNKNOWN_REVISION before
writing outputs. Report presence from SE_SACL_PRESENT. When present,
return the absolute pointer or resolve the unsigned 32-bit offset
from the start of the self-relative descriptor. A zero offset or a
null absolute pointer gives a present NULL SACL. Report defaulting
from SE_SACL_DEFAULTED only when present. With the presence bit clear,
leave the pointer and defaulting outputs untouched.

Exercise both layouts, both defaulting values, present NULL SACLs,
an absent SACL with a stale pointer and defaulting flag, and rejection
of an invalid revision in the host test. The WKKE2 guest probe calls
the actual import and checks its documented outputs for the same
cases. The four stock guests reach the fallback. A kernel that
exports the routine takes the native path before the fallback.
