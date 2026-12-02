# WDM 1.20 XP step 1 checkpoint

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

This is a source and host-test checkpoint for [design record 0063](../design/0063-wdm-120-xp-standard.md),
section 5 step 1. The queued-lock column covers the two `hal.dll` names and
the two `ntoskrnl.exe` names as a family. The version and flush names
are `ntoskrnl.exe` imports.

| Profile | In-stack queued locks | `KeFlushQueuedDpcs` | `RtlGetVersion` |
|---|---|---|---|
| 95 retail | XP-shaped hosted UP implementation from the first pass, guest proof pending | Held | Held |
| 95 OSR2 | XP-shaped hosted UP implementation from the first pass, guest proof pending | Held | Held |
| NT 3.1 | Existing plain-lock partial | Held | Held |
| NT 3.50 | Existing plain-lock partial | Held | Held |
| NT 3.51 | Existing plain-lock partial | Held | Held |
| NT 4.0 | Existing plain-lock partial | Held | Opt-in partial, basic buffer |
| 98 FE | Held | Held | Held |
| 98 SE | Held | Held | Held |
| Me | Held | Held | Held |
| 2000 RTM | Held | Held | Opt-in partial, basic and eligible extended buffers |
| 2000 SP1 | Held | Held | Opt-in partial, basic and eligible extended buffers |
| 2000 SP3 | Held | Held | Opt-in partial, basic and eligible extended buffers |
| 2000 SP4 | Held | Held | Opt-in partial, basic and eligible extended buffers |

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
spin lock. The NT host can pass locks to native plain-lock users. A
queued binding requires an ownership boundary covering every user of
that lock. A DPC flush requires completion of pending and already
running callbacks. The NT host currently routes DPCs to the native
scheduler and 95 needs a verified barrier across the hosted dispatch
and gateway contexts. No new flush binding is published.

## Checks and outstanding evidence

- The Windows 2000 host models exercise native precedence, missing
  providers, opt-in and strict lookup, counted CSD, build propagation,
  workstation and server facts, and extended-buffer refusal. The
  unchanged 95 host model exercises the four queued entry points and
  queue handoff.
- The alteration tests check the x86 calling convention, a missing
  release lookup, and an altered reported build. The drain completion
  alteration needs a barrier implementation.
- No static system import was added in this checkpoint. The before
  and after cohort comparison in section 8.2, the remaining capability
  and import gates, and linked-image checks remain open.
- Build `host` and `w120` for the version providers and their stubs.
  Build `vmm` for the 95 queued entry points, `wkw120vxd` for the
  98-family supplement integration, and `tests` for the guest probes
  once the step 1 probe is available. Read 95 retail and OSR2, NT 3.1,
  3.50, 3.51 and 4.0, 98 FE and SE, Me, and adopted images on 2000
  RTM, SP1, SP3 and SP4. Use UP and supported multiprocessor HALs
  where applicable. Check strict and opted-in binding, both version
  shapes against native system facts, and the applicable lock and
  scheduler contracts. No MSVC build or emulator reading was made
  for this checkpoint.
