# WDM 1.20 XP step 1 checkpoint

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

This is a source and host-test checkpoint for [design record 0063](../design/0063-wdm-120-xp-standard.md),
section 5 step 1. The queued-lock column covers the two `hal.dll` names and
the two `ntoskrnl.exe` names as a family. The version and flush names
are `ntoskrnl.exe` imports.

| Profile | In-stack queued locks | `KeFlushQueuedDpcs` | `RtlGetVersion` | DPC importance and target |
|---|---|---|---|---|
| 95 retail, 95 OSR2 | Hosted UP XP-shaped protocol, default, guest proof pending | Opt-in partial, hosted queue | Held | Hosted importance and UP target are partial |
| NT 3.1, NT 3.50 | Legacy plain-lock partial, default | Held | Held | Legacy importance no-op, target held |
| NT 3.51 | Legacy plain-lock partial, default | Held | Held | Native importance and target, XP contract reading pending |
| NT 4.0 | Legacy plain-lock partial, default | Held | Opt-in partial, basic buffer | Native importance and target, XP contract reading pending |
| 98 FE, 98 SE, Me | Held | Held | Held | Native importance, target held |
| 2000 RTM, SP1, SP3, SP4 | Held | Held | Opt-in partial, basic and eligible extended buffers | Native importance and target |

The [capability manifest](wdm-120-surface/xp-step1-capabilities.csv) lists
the six module/name pairs on every measured profile. No new row is
qualified as exact. The hosted UP lock family predates this checkpoint.
The pre-existing NT lock fallbacks stay in the default resolver through
this step, as covered by the step 3 migration in record 0063.

The four NT baseline images in the [XP audit](xp-surface-audit.md) were
read with `objdump -p`. Only NT 4.0 exports `PsGetVersion`. Disassembly
at RVA `34784` in that image and at RVA `3764a` in NT 4.0 SP6a
(`a019784c86f2c8490961e492c6ec888b59a83eb484b53d825b0b5603f6992d12`)
shows x86 callee cleanup of 16 bytes, a masked kernel build number, and
the CSD descriptor copied from the kernel into the caller's descriptor.
The fallback copies the counted CSD text into the XP buffer immediately.
The NT 3.x compatibility shim lacks native CSD facts. On NT 3.51 and
4.0 the baseline images export both DPC setters and the host resolves
them through its native-first path. NT 3.1 and 3.50 keep the existing
importance no-op and unresolved target setter.

The [Windows 2000 catalogs](../../scripts/imports/systems/README.md)
list `PsGetVersion` on all four releases. The RTM kernel at RVA
`52546` shows the same x86 cleanup, masked build, and borrowed CSD
descriptor as NT 4.0. The basic buffer uses its version and CSD facts. For the extended buffer the implementation
requires a valid product type and a representable suite mask from the
kernel shared page described in the Windows 2000 DDK 5.00.2195
`inc/ddk/ntddk.h` (the `KUSER_SHARED_DATA` product and suite fields).
It supplies zero numeric service-pack fields for an empty CSD and
refuses the extended buffer for a nonempty CSD pending a verified
numeric source. The static stub bind and the supplement's runtime
lookup prefer native resolution. The fallback is scoped to adopted
images running with the supplement option in force.

The 95 DDK `INC32/VMM.H` and `INC32/VWIN32.H` and XP DDK
5.1.2600.1106 `inc/win_me/{vmm.h,vwin32.h,regstr.h}` identify component
version services and the setup version keys. A source that supplies
the running OS build and maintenance text on each 9x edition is still
needed. The VMM version already used by the loader cannot distinguish
the Windows 95 retail and OSR2 build facts.

Hosted NT imports do not establish exclusive ownership of an individual
spin lock. Native NT code can still acquire the same lock using its plain
protocol, so all four fallbacks keep that protocol together. The native
DPC scheduler owns insertion, timer delivery, cancellation and callback
execution on NT. The host lacks a verified barrier and does not have
completion tracking for a separately owned DPC queue. A host-inserted
sentinel alone cannot establish completion across processors or native
priorities.

On Windows 95, a PASSIVE_LEVEL opt-in caller drains the hosted DPCs queued
at entry. The dispatcher marks that boundary with interrupts masked and
runs callbacks ahead of the marker at DISPATCH_LEVEL with interrupts enabled.
Cancellation can remove a pending DPC. Later insertions, including
high-priority ones, stay after the marker. A running DPC already owns
DISPATCH_LEVEL on this UP scheduler, so a valid PASSIVE_LEVEL call
cannot start until it returns. The caller's IRQL is restored at the
boundary. The drain cannot cover VMM deferred callbacks, future timer
expirations, or other work outside the hosted DPC queue. The same lookup
gate applies to PE imports and the loader's kernel routine lookup.

## Checks and outstanding evidence

- WSL `make check` exited 0. The scheduler reported 243 passing
  checks. The XP version and queued-lock tests passed, all four
  changes were rejected by the alteration tests, and the manifest
  checked six pairs across 13 profiles. The repository text and list
  checks passed.
- The host scheduler model exercises dispatch and gateway callers,
  completion, cancellation, insertion during the drain, an empty
  queue, invalid IRQL, and restoration to PASSIVE_LEVEL. It checks
  opt-in refusal and excludes the HAL and Windows 3.x from the binding.
  The queued-lock model executes the four x86 entry points, IRQL
  operations and contended handoff. The Windows 2000 host models cover
  native precedence, missing providers, strict and opt-in lookup,
  counted CSD, reported build, and extended-buffer refusal.
- The alteration script requires the calling-convention change to
  fail compilation. It requires the missing release, premature drain
  completion and changed build to fail their runtime assertions.
- No backend static system import was added. The existing `w1*.allow`,
  `winwdm.386.allow` and `wdmhost.sys.allow` rows still describe system
  dependencies. The new probe has its own six-entry list. The existing
  WDMHOST.SYS and six VMM images were checked against their lists.
  Fresh linked-image checks are owed.
- The [before](wdm-120-surface/xp-step1-before.csv) and
  [after](wdm-120-surface/xp-step1-after.csv) import comparisons apply
  section 8.2 to the 15 XP SP3 image imports of the six step 1 pairs.
  They use the audited importer identities from `xp-surface.csv` and
  report both default and option-enabled binding on each profile.
  There are no lost default bindings in these pairs. Full image
  loadability depends on its other imports.
  The full linked-image cohort and the other section 8.2 gates still
  need their first post-change reading.

## Guest follow-up

Build `vmm` for WINWDM.386 and the `kitload` variant, and `nt class
tests` for WWXPLOCK.SYS. Build `w32` if the rig needs LOADTEST.EXE.
Before loading, check the actual probe imports with
`python scripts/check-imports.py <path-to-WWXPLOCK.SYS>`. The probe
calls these named PE imports as x86 fastcall routines.

| Import module | Name |
|---|---|
| hal.dll | KeAcquireInStackQueuedSpinLock |
| hal.dll | KeReleaseInStackQueuedSpinLock |
| ntoskrnl.exe | KeAcquireInStackQueuedSpinLockAtDpcLevel |
| ntoskrnl.exe | KeReleaseInStackQueuedSpinLockFromDpcLevel |

On 95 retail and OSR2, use the kitload WINWDM.386 and
`LOADTEST WWXPLOCK.SYS`. Require zero missing imports, a successful
DriverEntry, and the `WWXPLOCK` PASS line on the debug console.
The probe checks the XP queue tail and old IRQL, nests an AtDpcLevel
acquire and release, and checks the return to PASSIVE_LEVEL. Read
the hosted drain separately with a PASSIVE_LEVEL caller and
`ntoskrnl.exe!KeFlushQueuedDpcs`, once with the option off to check
refusal and again with it on to check completion and late insertion.
Since record 0090 (section 3.3) the 95 barrier is bound without the
option, so the option-off reading checks completion as well; on NT 3.1
to 4.0 the host binds record 0086's marker form at every level where
the kernel has none, except on a multiprocessor NT 3.1 or 3.50.

Build `host` to read NT 3.1, 3.50, 3.51 and 4.0. Use UP and supported
multiprocessor HALs where applicable. Check the native setters on
3.51 and 4.0, the older fallback limits, and the NT 4.0 opt-in version
against native system facts. Build `wkw120vxd` and `w120` for 98 FE,
98 SE, Me, and adopted images on 2000 RTM, SP1, SP3 and SP4. Check
held-name refusal, native lookup precedence, and both version shapes
under strict and opted-in binding where applicable.
No MSVC build or emulator reading was made for this checkpoint.
