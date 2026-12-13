# WDM 1.20 XP step 9

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

[Design record 0063](../design/0063-wdm-120-xp-standard.md) assigns
ten kernel pairs with 48 named imports across 25 distinct XP
images. The [capability matrix](wdm-120-surface/xp-step9-capabilities.csv)
checks that steps 1, 2 and 4 through 8 claimed none of these pairs.
Step 3 is the parked projection across the two surfaces.

## Providers

| Profile, each | Portable exact | Native | Baseline-retained partial | Option-only partial | Held |
|---|---:|---:|---:|---:|---:|
| 95 retail and OSR2 | 2 | 0 | 3 | 0 | 5 |
| NT 3.1, 3.50 and 4.0 hosted | 0 | 4 | 1 | 0 | 5 |
| NT 3.51 hosted | 0 | 4 | 3 | 0 | 3 |
| 98 FE and 98 SE | 2 | 0 | 0 | 2 | 6 |
| Me | 0 | 2 | 0 | 2 | 6 |
| 2000 RTM, SP1, SP3 and SP4, adopted | 0 | 10 | 0 | 0 | 0 |

The VMM and WKW120 on 98 FE and SE share the x86 zone implementation.
The WKW120 detectors leave both native exports in place on Me. All
four NT hosts use the kernel's zone calls and their existing wrappers
to the kernel's registry calls. The adopted 2000 profiles select all
ten native exports.

The XP DDK's zone declarations and free-list macros start at
`ntddk.h:12877`. XP initializes with an aligned segment address
and block size and allows trailing unused bytes. Extension also
checks the segment length's alignment. A failed alignment check
returns `STATUS_INVALID_PARAMETER` at initialization and
`STATUS_UNSUCCESSFUL` at extension. Only complete blocks are
linked, and each segment contributes its header and those blocks
to the total. The portable form rejects zero blocks, unusable
pointers and sizes, and extension totals that would wrap. These
facts were read with `objdump -p ntoskrnl.exe` and
`objdump -d --start-address=0x43256e --stop-address=0x4325cd
ntoskrnl.exe` for initialization and addresses `0x402407` through
`0x402462` for extension. The XP kernel's SHA-256 is
`e4efb6a6eb681d07c0ffff1ea60cfd9da92506ab2472fa1f5a91932c0a6c9ef2`.

On 95 and the NT hosts, normal reinitialization remains default.
The backend queues it while the driver is starting, drains in FIFO
order after successful DriverEntry, and permits a callback to register
again with a rising count. Failed entry discards queued callbacks.
The callbacks run outside the queue lock with the driver object and
context supplied at registration. The hosted scope is individual
driver startup. XP can order callbacks across drivers and across
system phases. The NT host keeps its own provider because its
mapped driver objects and startup are host-owned. All pre-2000
profiles hold boot reinitialization pending a verified phase after
boot devices have started. 98 FE, SE and Me also hold normal
reinitialization pending a supported NTKERN startup hook.
[Microsoft normal reinitialization contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddk/nf-ntddk-ioregisterdriverreinitialization)
and [boot reinitialization contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddk/nf-ntddk-ioregisterbootdriverreinitialization).

The 95 registry helpers keep their original default binding. The
VMM create operation can create a missing intermediate key. Its
check also preserves a borrowed handle where XP closes it. On the
98 family the two optional wrappers take absolute machine paths
at PASSIVE_LEVEL and delegate to NTKERN's Zw services. Each
successful operation closes its own handle. Relative roots and
borrowed handles are refused before calling NTKERN. The three
native profiles need a guest reading of namespace behavior,
including a missing parent for create.
[Microsoft registry check contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-rtlcheckregistrykey)
and [registry create contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-rtlcreateregistrykey).

NT 3.51's default timer create and set bindings use XP-width
adapters. The native functions clean 12 and 24 bytes from the
stack, respectively. XP uses 16 and 28. The native create supplies
a notification timer. Its set has a previous-state argument in
slot six and lacks period. The adapters support notification
timers and one-shot arms without wake or APC, delegate handle
ownership and access to NT, and refuse unsupported forms. Kernel
handle attributes are refused. The service stubs were read with
`objdump -d` at `0x8011b348` and `0x8011bb74`. The table at
`0x80140898` selects service routines `0x8014be5c` and
`0x8010dfdc`, which show the argument order and timer creation.
The NT 3.51 kernel's SHA-256 is
`16a0f9e28f3e8fba93ff5383cb477667a0dc11b5726ca36805c5545836f20fe1`.
Pre-2000 profiles hold cancel and the profiles other than NT 3.51
also hold create and set. No emulated handle class stands in for
native timer rights, naming or lifetime.

Pre-2000 profiles hold UUID creation pending a verified seed,
persistent sequence and clock rollback behavior. No process-local
counter is bound. The 2000 probe reads the success, local-only and
retry statuses and logs the first UUID for comparison across
starts. [Microsoft UUID contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddk/nf-ntddk-exuuidcreate).

## Default import comparison

[Pair comparison](wdm-120-surface/xp-step9-comparison.csv) covers
624 profile/import combinations. The
[XP-extra image comparison](wdm-120-surface/xp-step9-images.csv)
and [full image comparison](wdm-120-surface/xp-step9-full.csv)
each cover 325 affected profile/image combinations. The full
comparison checks all audited imports in the 148 XP pairs and
466-name floor, including those on already unresolved images.
The named inventory uses SHA-256
`254f392b980a475838364b31587529290a4686f4a2197393aeb760465b9c711c`.
The comparison asserts that every original and previous default
binding remains default, and that no originally or previously
default-bound image becomes unbound. All 13 profiles show zero
modeled default losses against both baselines. The zone pair adds
full default coverage within the modeled names for
`SP3/sysaudio.sys` and `loose/nwlnkfwd.sys` on 98 FE and SE.

| Profile, each | Original / previous / current default-bound affected images | Current with option |
|---|---:|---:|
| 95 retail and OSR2 | 8 / 8 / 8 | 8 |
| NT 3.1, 3.50 and 3.51 | 9 / 9 / 9 | 9 |
| NT 4.0 | 9 / 9 / 9 | 12 |
| 98 FE | 0 / 0 / 2 | 7 |
| 98 SE | 0 / 0 / 2 | 6 |
| Me | 2 / 2 / 2 | 6 |
| 2000 RTM, SP1, SP3 and SP4, adopted | 10 / 12 / 12 | 17 |

Use `wdxp_step9_manifest.py --imports IMPORTS.csv --nt-exports
EXPORT_DIR` to verify the full comparison and four NT export
inventories. The original baseline uses step 3's model of dev
before step 1. The previous baseline overlays steps 1, 2 and 4
through 8. These are static kernel and HAL bindings. Linked-image
default-load replay, other imports and driver startup require guest
readings.

## Host checks

The x86 fixture exercises startup callback order, counts, failure
discard and registration outside the owned scope. The zone tests
exercise both exports, layout, alignment, free-list order and
unchanged guards on failure. The timer fixture verifies the
native argument order, handle and previous-state ownership, period,
wake and IRQL limits, and missing-provider refusal. The registry
fixture verifies create/check, missing key, each close, root
refusal and IRQL. The VxD fixture checks native zone detection
and registry registration with the option off and on.

The alterations catch early reinit, a lost zone block, dropped
timer period validation and leaked registry handles. The UUID log
judge catches the same sample returning after restart, failure
status and a missing marker. Held bindings are checked against
the 95 and NT resolver tables, the 98 supplement registration
list, and native export inventories. Guest refusals must occur
before DriverEntry, with no probe marker or probe-owned effects.

## Linked builds and guest readings owed

Build MSVC groups `vmm`, `host`, `w120`, `wkw120vxd` and
`tests`. The tests group uses `nt` and `class` prerequisites.
Use `w32` if the loader tools are absent. Check each linked probe
against its import allowlist. No MSVC build or guest reading was
run for this checkpoint.

| Guests | Positive markers | Refusals in both modes unless specified |
|---|---|---|
| 95 retail and OSR2 | `WWXPZON: failures=0`, `WWXPREG: failures=0`, `WWXPREN: failures=0`, and since record 0090 `WWXPUUI: failures=0 first=<uuid>`, with option off and on | WWXPBST on boot reinit, WWXPTMR and WWXPCAN on timer imports |
| NT 3.1, 3.50 and 4.0 hosted | Same four markers as 95 | Same three refusals |
| NT 3.51 hosted | Same four markers as 95, plus `WWXPTMR: failures=0` in both modes | WWXPBST on boot reinit, WWXPCAN on cancel |
| 98 FE, SE and Me with supplement | `WWXPZON: failures=0` in both modes. `WWXPREG: failures=0` with option on. Since record 0090 `WWXPUUI: failures=0 first=<uuid>` in both modes | WWXPREG with option off, WWXPREN on normal reinit, WWXPBST on boot reinit, WWXPTMR and WWXPCAN on timer imports |
| 2000 RTM, SP1, SP3 and SP4 adopted | All seven probes in both modes. Require `WWXPBST: failures=0` from a boot start, `WWXPCAN: failures=0` after wait and cancel, and `WWXPUUI: failures=0 first=<uuid>`. | Run a separate late startup case to check the missing boot phase. |

For a refused load, require the named unresolved import and no
probe marker. Use the ordinary missing-import refusal path. The
diagnostic RUN mode can enter a driver with missing imports.

On the 98 family, compare lookup and IAT addresses in both modes.
Check registry name roots, close, and the missing-parent case
on a disposable guest hive. On 2000, verify adopted IAT targets,
timer naming and rights, and both sides of the cancel/expiration
race. For UUIDs pass the first-start, restart and clock-rollback
logs to `wdxp_step9_judge.py` for each profile. The NT 3.1
WWXPUUI re-read after the event gate and critical-region changes
is owed (record 0090, section 3.21). On each backend replay the affected linked-image default-load cohort against both
baselines. No USB, host-controller, NDIS or supplicant file changes
are requested by this checkpoint.
