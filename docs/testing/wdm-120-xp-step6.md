# WDM 1.20 XP step 6: DPCs, dispatcher and locks

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

This checkpoint covers [record 0063](../design/0063-wdm-120-xp-standard.md),
section 5 step 6. The [capability matrix](wdm-120-surface/xp-step6-capabilities.csv)
lists all 14 module/name pairs on both Windows 95 editions, the four NT
host profiles, the three NTKERN profiles and the four adopted Windows
2000 profiles. The [pair comparison](wdm-120-surface/xp-step6-comparison.csv)
covers the 62 image imports. The
[image comparison](wdm-120-surface/xp-step6-images.csv)
uses all 148 demanded XP-extra pairs from the original audit and the
step 1, 2, 4 and 5 manifests. The
[full audited comparison](wdm-120-surface/xp-step6-full.csv)
adds the 466-name surface using the full inventory identified by SHA-256
in the [step 3 preflight](wdm-120-xp-step3.md). These comparisons model
kernel and HAL binding. Guest loading and successful start require
separate readings.

## Provider status

Counts cover the 14 step 6 pairs on a CPU that advertises CMPXCHG8B
(CX8). Exact denotes a supplied form built from the contract. System
denotes the native route. Hosted pending denotes an existing default
hosted provider whose XP semantics still need qualification.
Baseline-retained partial (`legacy-partial` in the CSVs) denotes an
existing default bind with a narrower contract than XP.

| Profile | Exact supplied | System | Baseline-retained partial | Held | Hosted pending |
|---|---:|---:|---:|---:|---:|
| 95 retail, 95 OSR2 (each) | 10 | 0 | 1 | 1 | 2 |
| NT 3.1 | 5 | 4 | 1 | 2 | 2 |
| NT 3.50 | 3 | 6 | 1 | 2 | 2 |
| NT 3.51 | 3 | 9 | 0 | 0 | 2 |
| NT 4.0 | 1 | 11 | 0 | 0 | 2 |
| 98 FE | 7 | 1 | 0 | 6 | 0 |
| 98 SE, Me (each) | 7 | 2 | 0 | 5 | 0 |
| 2000 RTM, SP1, SP3, SP4 (each, adopted drivers) | 1 | 13 | 0 | 0 | 0 |

On a CPU without CX8, move ExfInterlockedCompareExchange64 from exact
to held on every profile in both option modes. Its fastcall form takes
three pointers and returns the prior 64-bit value on both paths. CPUID
leaf 1 EDX bit 8 guards publication. The 98-family registration skips
the row if the native import is absent and the CPU check fails or
cannot be called, without failing registration of its other names.
The adopted 2000 stub calls the supplement's runtime lookup for that
one name. Its generated unconditional table excludes that row. The XP
DDK ntddk.h:6864-6871 supplies the call shape. The locked instruction
and register pairs are described in the
[Intel instruction reference](https://cdrdv2-public.intel.com/812383/253666-sdm-vol-2a.pdf#page=320).

On 95, the HAL's stdcall lock pair passes the old IRQL through the
caller and uses the same primitives as the fastcall form. The DPC
queue puts high importance first, puts medium importance at the tail
and requests an immediate pass, and lets low importance reach the
tail without requesting an immediate pass. The periodic tick will
schedule a pass for a pending queue. KeSetTargetProcessorDpc binds
by default as baseline-retained partial. It stores zero for processor
zero and leaves the field intact for other numbers. The UP queue owns
only processor zero and ignores the target, so dispatch behaves as it
did with the baseline no-op. XP stores Number + MAXIMUM_PROCESSORS
without validating Number. Exactness requires matching that encoding
and qualifying dispatch behavior against XP on UP.
Importance wake timing and the pulse's priority increment and
Wait=TRUE behavior still need qualification. Set-base-priority is
held. The
[Microsoft DPC importance reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-kesetimportancedpc)
and the
[target processor reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddk/nf-ntddk-kesettargetprocessordpc)
describe placement, dispatch and the processor number.

On NT 3.1 the hosted fastcall decrement returns the x86 sign/zero
values 0x8000, 0x4000 and 0, using a locked decrement valid on the
386. Later NT retains its native ABI. The NT 3.1 and 3.50 hosted
KeSetImportanceDpc no-op binds by default as baseline-retained
partial. The DPC keeps the native queue's default importance and the
fallback leaves the DPC layout intact. Exactness requires verified
native queue ordering. A queue owned by the host for its own DPCs
remains a later item. Early NT still holds pulse and DPC targeting.
NT 3.51 and 4.0 resolve the native exports ahead of the fallback. The
existing host affinity fallback derives a contiguous mask from the
reported processor count, and its SList fallback masks local
interrupts. Their active-mask and interoperable SMP behavior remain
unqualified. The four NT queued-lock names retain their step 1 plain
partial contracts.

On 98 and Me the supplement supplies the three HAL IRQL/lock forms,
the native dispatcher mutex state read and the interlocked decrement,
exchange-add and CX8 compare-exchange. The exchange-add retries a
32-bit compare-exchange, using the value seen on failure for the next
attempt. It returns the old value on success. The XP DDK
inc/win_me/wdm.h:5562-5569,5636-5642,5793,6053-6059 and
ntddk.h:6782-6802,6844-6847 describe the layouts and calls.
The native importance and available SList forms take precedence.
98 FE holds SList flush until there is a verified protocol shared
with its push/pop. The three profiles also hold fast-mutex
try-acquire, pulse, active affinity, base priority and DPC target.
These need NTKERN object or scheduler qualification. Windows 2000
keeps the 13 native routes in these profiles. The earlier queued-lock
and flush rows and the step 10 processor-count data binder are
outside the 14 rows of this checkpoint.

## Import comparison

All 13 profiles show zero projected default image bind losses
against the original and previous providers. Retaining the target
setter restores the modeled default binds of DRIVER/diwan.sys and
eight SP3 AGP miniports on each Windows 95 edition. Retaining the
importance fallback restores the modeled default bind of SP3/ks.sys
on NT 3.1 and 3.50. The full comparison records only removed default
imports and has no rows after its header. These comparisons cover
section 8.2's audited default-bind check. The host resolver inventory
read against the four NT kernel and HAL export sets confirms partial
importance binding on NT 3.1 and 3.50 and system binding on NT 3.51
and 4.0. Other imports, hardware requirements and successful
DriverEntry remain separate guest checks.

## Host tests

`make check` passed under WSL, including 296 scheduler checks and
both default-bind alterations. The scheduler host test reads the old
pulse state and wakes a queued synchronization waiter, checks HAL
spin-lock IRQL save/restore, checks all decrement results and wrap,
checks the UP target in default mode and invalid-target preservation,
and checks medium/high queue order, low scheduling, cancellation and
the existing flush barrier cases. The WKW120 host test checks mutex
state, IRQL, spin locks and the exchange-add old value through the
supplement's forms. Its 2000 fixture refuses the CPU-gated lookup.
The WKW120.VXD host test runs registration with CX8 available,
unavailable and undetectable in both modes. The alteration test
catches a wrong active affinity bit, lost low-importance behavior,
re-gating the 95 target setter, removal of the NT default importance
fallback, and incorrect compare-exchange and exchange-add results.
Its 32-bit fastcall control also checks two contending updaters and
4000 updates.

## Linked builds and guest readings owed

Build the MSVC groups vmm, host, w120 and wkw120vxd for the four
resolver paths. The w120 group also builds the adopted 2000 stubs.
Build nt and class before the tests group for the three WWXP probes.
Use w32 for the loader tools. Check the linked probe IAT
against the three import allowlists. Check the x86 call site
especially for the HAL stdcall pair and for the register and stack
arguments and EDX:EAX result of ExfInterlockedCompareExchange64.

- With CX8 enabled, load WWXPCX8 in both option modes on 95 retail
  and OSR2, each NT host profile, each 98/Me profile with the
  supplement, and each adopted 2000 profile. Require
  `WWXPCX8: failures=0`. With CX8 masked, require failure to resolve
  `ntoskrnl.exe!ExfInterlockedCompareExchange64` in both modes,
  with no WWXPCX8 entry marker. On 98/Me also check that the other
  supplemental rows still register. On 2000 compare the adopted
  static and runtime addresses, including NULL on the masked CPU.
- Load WWXPDSP in both modes on the same profiles and require
  `WWXPDSP: failures=0` for mutex state, HAL lock and IRQL
  handoff, signed decrement and exchange-add. On 98/Me exercise
  native mutex acquire/release around the read, and native fast
  mutex acquire/release before qualifying the held try-acquire.
- In one-vCPU guests, load WWXPDPC in both modes on 95 retail and
  OSR2, NT 3.51 and 4.0, and the four adopted 2000 profiles. Require
  `WWXPDPC: mask=00000001 failures=0` and no
  `WWXPDPC: callback ran before cancellation`. On Windows 95 also
  require `loader status 00000000` and `0 missing` from LOADTEST.
  The Windows 95 default reading exercises the restored import in a runnable probe. The AGP
  import sets are covered by the audited comparison because the AGP
  miniports cannot be used for a Windows 95 default-load reading.
  On NT 3.1 and 3.50, and 98/Me, WWXPDPC still requires the held
  KeSetTargetProcessorDpc import. Require import refusal and no
  WWXPDPC entry marker there.
- The early NT importance reading needs a hosted probe with
  KeSetImportanceDpc as its only DPC setter import. Have its
  DriverEntry set high importance on an initialized DPC and print
  `DPC importance probe PASS` only if the DPC bytes are preserved.
  Require that marker and successful entry, with no
  `unresolved ntoskrnl.exe!KeSetImportanceDpc` diagnostic.
  The XP ks.sys image has other unresolved imports on early NT,
  listed in section 8.4, so its entry is unavailable as a judge.
- Read DPC execution IRQL and ordering separately, including idle
  low-importance dispatch, cancellation, targeting and flush
  concurrent with insertion and execution.
- Since record 0090: load WWXPFMX in both modes on 98 FE, SE and
  Me with the supplement and require `WWXPFMX: failures=0` (the
  supplement's try paired with the system's release); load WWXPSLF
  on NT 3.1, 3.50, 3.51 and 4.0 hosted and require
  `WWXPSLF: failures=0`, the sequence printed unchanged by the flush.
  A multiprocessor guest without CMPXCHG8B must instead report
  `ExInterlockedFlushSList` unresolved, with no probe marker.
  On 98 FE WWXPSLF is refused in both modes (`ExInterlockedFlushSList`
  held, xp-step13-bindings); 98 FE is not a target of the supplement,
  and the missing prerequisite is inferred, not read from the 98 FE
  NTKERN image.
- Since record 0090 (section 3.4): load WWXPPFT on Windows 95, hosted
  NT 3.1 through 4.0, 98 FE, SE and Me with the supplement, adopted
  Windows 2000 and native XP. Require `WWXPPFT: failures=0`, including
  on the 98-family legs with the option off. The probe imports `DbgPrint`,
  `ExIsProcessorFeaturePresent`, `RtlInitUnicodeString`, `ZwClose`,
  `ZwOpenKey` and `ZwQueryValueKey`. The x87 emulation check exempts only
  MMX, and only when the system's Windows NT CurrentVersion key reports
  `CurrentBuildNumber` as the REG_SZ string `1381`. A missing or invalid
  value keeps all four feature checks in force.
- Since record 0090 (sections 3.3 and 3.4): load WWXPSCH in
  default mode on 95 retail and OSR2 and hosted on NT 3.1, 3.50,
  3.51 and 4.0, one-vCPU guests, and require
  `WWXPSCH: order=HLM lowflush=1 failures=0`, with `order=LMH` on
  NT 3.1 and 3.50, whose DPC queue keeps no importance. A
  two-vCPU NT 3.51 or 4.0 guest must print `failures=0` too; a
  two-vCPU NT 3.1 or 3.50 guest must instead report
  `KeFlushQueuedDpcs` unresolved, with no probe marker. The Windows 95
  base-priority check expects XP-style saturation returns of +/-16.
  On NT 3.1 through 4.0 it expects the native effective increments
  of +/-7 when the system thread's base is clamped. On XP the probe
  checks the XP-style saturation sequence; on adopted Windows 2000 it
  is refused on `KeFlushQueuedDpcs` (record 0090 section 3.3, 2000 N),
  so the 2000 branch runs only where that name is supplied. The
  base-priority returns must agree on XP SP3. Read the pulse there
  for comparison and record the order and `lowflush` values
  (the examined XP SP3 UP flush returns at once).
- Read the remaining pulse, active mask, SList and dispatcher
  interoperability cases against native and hosted queues. Rerun
  the step 1 lock and flush probes and the section 8.4 protected
  default-load and start checks with the restored defaults.

No MSVC images or guests were run for this checkpoint.
