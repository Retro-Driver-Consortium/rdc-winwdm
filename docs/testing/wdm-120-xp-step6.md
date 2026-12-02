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

| Profile | Exact supplied | System | Option-only partial | Held | Hosted pending |
|---|---:|---:|---:|---:|---:|
| 95 retail, 95 OSR2 (each) | 10 | 0 | 1 | 1 | 2 |
| NT 3.1 | 5 | 4 | 0 | 3 | 2 |
| NT 3.50 | 3 | 6 | 0 | 3 | 2 |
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
schedule a pass for a pending queue. A targeted DPC uses processor
zero. Out-of-range target numbers leave its target intact. Targeting
is option-only until the UP contract is qualified against XP.
Importance wake timing and the pulse's priority increment and
Wait=TRUE behavior still need qualification. Set-base-priority is
held. The
[Microsoft DPC importance reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-kesetimportancedpc)
and the
[target processor reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddk/nf-ntddk-kesettargetprocessordpc)
describe placement, dispatch and the processor number.

On NT 3.1 the hosted fastcall decrement returns the x86 sign/zero
values 0x8000, 0x4000 and 0, using a locked decrement valid on the
386. Later NT retains its native ABI. The hosted NT 3.1 and 3.50
importance no-op is removed. Those systems also hold pulse and DPC
targeting. NT 3.51 and 4.0 resolve these through native exports. The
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

Moving KeSetTargetProcessorDpc to the option removes nine default
image binds on each 95 edition in the full audited comparison.
DRIVER/diwan.sys and eight SP3 AGP miniports bind with the option in
the same model. Removing the KeSetImportanceDpc no-op removes the
default SP3/ks.sys bind on NT 3.1 and 3.50, with no opted-in provider.
Other profiles show zero default losses for this step. The full CSV
also lists images with other unresolved audited imports. Step 6 is a
checkpoint until these losses are resolved under section 8.2 and
the pending semantics are qualified. The work required is a
qualified XP UP targeting path for Windows 95 and a verified
importance primitive or compatible queue path for early NT.

## Host tests

Run make check under WSL. The scheduler host test reads the old
pulse state and wakes a queued synchronization waiter, checks HAL
spin-lock IRQL save/restore, checks all decrement results and wrap,
checks the UP target and invalid-target preservation, and checks
medium/high queue order, low scheduling, cancellation and the
existing flush barrier cases. The WKW120 host test checks mutex
state, IRQL, spin locks and the exchange-add old value through the
supplement's forms. Its 2000 fixture refuses the CPU-gated lookup.
The WKW120.VXD host test runs registration with CX8 available,
unavailable and undetectable in both modes. The alteration test
catches a wrong active affinity bit, lost low-importance behavior
and incorrect compare-exchange and exchange-add results. Its 32-bit fastcall
control also checks two contending updaters and 4000 updates.

## Linked builds and guest readings owed

Build the MSVC groups vmm, host, w120 and wkw120vxd for the four
resolver paths. Build nt and class before tests for the three WWXP
probes. Use w32 for the loader tools. Check the linked probe IAT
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
- In one-vCPU guests, load WWXPDPC with the option enabled on both
  95 editions, and in both modes on NT 3.51, NT 4.0 and the four
  adopted 2000 profiles. Require
  `WWXPDPC: mask=00000001 failures=0` and no
  `WWXPDPC: callback ran before cancellation`. On 95 in default
  mode and on the other held profiles, require import refusal and
  no WWXPDPC entry marker. Read DPC execution IRQL and ordering
  separately, including idle low-importance dispatch, cancellation,
  targeting and flush concurrent with insertion and execution.
- Read the remaining pulse, active mask, SList and dispatcher
  interoperability cases against native and hosted queues. Rerun
  the step 1 lock and flush probes and the section 8.4 protected
  default-load and start checks after resolving the audited losses.

No MSVC images or guests were run for this checkpoint.
