# WDM 1.20 XP step 7 - Process, thread and version

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

This checkpoint covers the eight remaining pairs and 85 image imports in
[record 0063](../design/0063-wdm-120-xp-standard.md), section 5 step 7.
The RtlGetVersion row belongs to step 1. The step 3 gate remains parked.
[The capability matrix](wdm-120-surface/xp-step7-capabilities.csv) records the
state of every pair in both Windows 95 editions, the four NT host profiles,
the three NTKERN profiles and the four adopted Windows 2000 profiles.

## Providers

| Profile | Exact supplied | Native system | Baseline-retained partial | Opt-in partial | Held |
|---|---:|---:|---:|---:|---:|
| 95 retail, 95 OSR2 (each) | 2 | 0 | 4 | 0 | 2 |
| NT 3.1 | 3 | 0 | 1 | 0 | 4 |
| NT 3.50, NT 3.51 (each) | 3 | 1 | 1 | 0 | 3 |
| NT 4.0 | 3 | 4 | 0 | 1 | 0 |
| 98 FE, 98 SE, Me (each) | 2 | 2 | 0 | 0 | 4 |
| 2000 RTM, SP1, SP3, SP4 (each, adopted) | 3 | 4 | 0 | 1 | 0 |

Windows 95 gives FALSE for MmIsThisAnNtAsSystem. The default process
pointer, process ID, thread pointer and thread ID remain the hosted
forms. The process object is shared and the PID is fixed at 4. The
thread pointer is the current WINWDM scheduler object. Each scheduler
thread has a separate, stable ID. PsGetCurrentThreadId returns the same
value that PsCreateSystemThread reports in CLIENT_ID.UniqueThread, and
UniqueProcess matches the fixed PID. Execution outside scheduler threads
uses a shared system-thread object and ID. These are baseline-retained
partial rows. Native process lifetime, creator PIDs and per-thread
identities for foreign VMM contexts require a verified source. PsGetVersion and RtlVerifyVersionInfo are held
pending a source of actual version, build and maintenance facts.

The NT host uses the running system's IoGetCurrentProcess export for
the absent spelling PsGetCurrentProcess. Native resolution has
precedence and the fallback refuses a missing export. The returned
object is borrowed and follows the thread's attached context.
PsGetCurrentThread keeps the existing KeGetCurrentThread path.
NT 4.0 keeps both native ID exports. NT 3.1, 3.50 and 3.51 hold the
two ID names in the absence of a verified creator/thread identifier
query. The older host's numeric PsGetVersion fallback remains default
as baseline-retained partial because it supplies no native CSD or
checked-build fact. NT 3.1 holds the advanced-server predicate pending
an edition query whose semantics match the native predicate.
NT 3.50, 3.51 and 4.0 keep the native predicate.
[Server predicate contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddk/nf-ntddk-mmisthisanntassystem).
[Process alias contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-iogetcurrentprocess).
[Creator ID contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddk/nf-ntddk-psgetcurrentprocessid).

WKW120 retains native NTKERN process and thread exports. It supplies
the same FALSE predicate for 98 FE, 98 SE and Me. It holds both IDs,
PsGetVersion and RtlVerifyVersionInfo while native identity and
version facts are unqualified. The supplement registers the two new
default names as XP-extra rows after the earlier detector entries.

The adopted Windows 2000 stub and the supplement's runtime lookup
reuse the same resolver for PsGetCurrentProcess, PsGetCurrentThread
and VerSetConditionMask. The process and thread paths fall back to
IoGetCurrentProcess and KeGetCurrentThread from the running kernel.
All four tracked kernel catalogs supply those aliases. The ID,
PsGetVersion and advanced-server names keep their native providers.
The native process identities are borrowed and retain native lifetime
and IRQL rules.

VerSetConditionMask uses the XP DDK ntddk.h:4475-4499 ABI and the
three-bit condition slots for the eight attributes. Valid callers set
each selected slot once. Zero or invalid selectors leave the incoming
mask intact. The implementation preserves bits outside the slot.
[Condition-mask contract](https://learn.microsoft.com/en-us/windows/win32/api/winnt/nf-winnt-versetconditionmask).

RtlVerifyVersionInfo binds on NT 4.0 and adopted Windows 2000 with
WdmApproximate and the native PsGetVersion export. It compares
major/minor hierarchically and checks build and platform separately
at PASSIVE_LEVEL. It uses the same basic facts as the existing
RtlGetVersion fallback. It checks the extended input structure size,
selected fields and their basic operators. It returns
STATUS_REVISION_MISMATCH for a failed supported comparison and
STATUS_NOT_SUPPORTED for service-pack, suite, product or mixed
directional major/minor comparisons. The request buffer is read-only.
Full comparison requires qualified numeric service-pack and SKU
data and XP readings for the condition combinations.
[Version verification contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-rtlverifyversioninfo).

## Import comparison

[The pair comparison](wdm-120-surface/xp-step7-comparison.csv) contains
85 image imports per profile. [The image comparison](wdm-120-surface/xp-step7-images.csv)
checks each affected image across all of its 148-surface imports. The
manifest also asserts default-binding monotonicity per pair for all
148 XP and 466 WDM names against both the original audit and the
providers through step 6. Every previously bound import remains bound
in each of the 13 profiles. This also proves zero modeled default
image losses for images whose other imports belong to the 466-name
surface. With the fingerprinted full inventory from the step 3
preflight, run `python3 src/qa/wdxp_step7_manifest.py --write --imports IMPORTS.csv`
to write the full replay. Linked binaries and guest loading remain
separate readings.

## Host tests

The initial WSL make check run passed, including 122 I/O manager
checks. The scheduler fixture now passes 315 checks. The linked PortCls media cases skipped
without the optional media.

The VMM tests exercise the shared process pointer, compare hosted
thread and process IDs with the returned CLIENT_ID, and check the
thread object separately through the handle table. Successive
threads receive distinct IDs, and the outside ID stays stable. The
WKW120 fixture changes the attached object and observes the creator ID
and thread staying stable through attach and detach. It also checks
refusal of a missing alias and of the held 98-family lookups without a
provider call. The adopted-stub fixture checks option-off refusal and
scope to ntoskrnl.exe. The version tests check mask encoding, untouched
bits, invalid selectors, hierarchy, basic build changes, invalid
operators and sizes, and service-pack refusal. The alteration tests
redirect attached identity to the creator ID query, require a minor
match after the major has decided the result, and remove each of the
version lookup's option and capability gates.

## Linked builds and guest readings owed

Build MSVC groups vmm, host, w120 and wkw120vxd. Build nt and class
before tests and use w32 for the loader tools. Check the linked probe
IATs against the WWXPID, WWXPPID, WWXPSKU, WWXPCOND and WWXPVER allowlists.
Check the x86 stack cleanup and EDX:EAX condition mask across the call.

| Probe | Profiles and option mode | Judge |
|---|---|---|
| WWXPID | 95 retail and OSR2, all four NT host profiles, 98 FE, 98 SE, Me and all four adopted 2000 profiles, both modes | WWXPID: failures=0 |
| WWXPPID | 95 retail and OSR2, NT 4.0 and all four adopted 2000 profiles, both modes | WWXPPID: failures=0 |
| WWXPPID | NT 3.1, 3.50 and 3.51, 98 FE, 98 SE and Me, both modes | Unresolved PsGetCurrentProcessId or PsGetCurrentThreadId and no entry marker |
| WWXPSKU | 95 retail and OSR2, 98 FE, 98 SE and Me, both modes | WWXPSKU: advanced=0 failures=0 |
| WWXPSKU | NT 3.50, 3.51, 4.0 and all four adopted 2000 profiles, both modes | WWXPSKU: advanced=0 failures=0 on workstation or Professional. Require WWXPSKU: advanced=1 failures=0 on a server guest. |
| WWXPSKU | NT 3.1, both modes | Unresolved MmIsThisAnNtAsSystem and no entry marker |
| WWXPCOND | All 13 profiles, both modes | WWXPCOND: failures=0 |
| WWXPVER | NT 4.0 and all four adopted 2000 profiles, option on | WWXPVER: failures=0 |
| WWXPVER | All profiles with option off, and 95, NT 3.x, 98 and Me with option on | Refused load and no entry marker. PsGetVersion is also held on 95, 98 and Me. |

On 95 retail and OSR2, also read a scheduler-created system thread
in both modes. Compare its PsGetCurrentThreadId and
PsGetCurrentProcessId with the creator's CLIENT_ID and check that
its PsGetCurrentThread pointer differs from its ID.

Read actual attach/detach in NT 4.0 and adopted 2000 separately
from the WWXPID entry probe. Use a distinct, referenced process
at PASSIVE_LEVEL. Require a changed process pointer during attach,
the original pointer after detach, and identical creator PID, thread
object and TID throughout. On 2000 compare each probe's adopted
static address to its runtime lookup. Use the host fixture to judge
the missing-provider case until a guest can exercise that refusal.
Read the NT 3.x PsGetVersion fallback's numeric version and build with
optional NULL outputs. Numeric service-pack and checked-build evidence
is still owed before qualifying its full contract.
