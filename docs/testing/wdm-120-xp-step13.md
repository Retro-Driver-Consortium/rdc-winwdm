# WDM 1.20 XP step 13 reporting checkpoint

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

This records the binding inventory, completion check and default-load
comparison for [0063](../design/0063-wdm-120-xp-standard.md), sections 4
and 5, step 13. It adds zero pairs. The backend level publishers are
still at step 12. The synthetic complete-profile test exercises the
reporting policy in the host model. The 98/Me registration and 2000
adoption paths still need end-to-end exact-default fixtures.

## Binding and level results

The [binding report](wdm-120-surface/xp-step13-bindings.csv) has 614
core rows per profile, plus supplemental bindings. It carries each module/name pair, the default and
opted-in binding, the source receipt, and the outstanding qualification.
It replays the step capability checks against the resolver inventories
and catalogues. The [step 3 gate](wdm-120-xp-step3-gate.md) supplies
the native-fold hash and the option-only MmAdvanceMdl binding on
adopted Windows 2000. A hosted-pending row
keeps its existing default bind and needs XP contract evidence. The
native-verified classification records the native binding evidence.
For typed native data it also records the outstanding runtime address
and width check.

The eleven shared range-list names are exact on 95 retail and OSR2,
NT 3.1 to 4.0, 98 FE, 98 SE and Me. The QEMU readings on each
match the 47 lines (40 checks and seven notes) from Windows XP
SP3, including the statuses, outputs, stdcall conflict callback
and shared and conflict flags.
`RtlMergeRangeLists` is held on those profiles. Windows 2000 uses
its own range-list exports.
[Range-list readings](wdm-120-98-family.md#range-lists-95-nt-31-to-40-the-98-family-and-windows-xp-sp3).

The exact-default gate and the opted-in 591(a) gate are false on all
13 profiles. A held pair also blocks XP-standard readiness independently.
The counts below are for the XP surface. The 466-name rows are in
the same report and are checked independently. The question 502
named-event creators are retained by default with a partial
classification on 98 FE, 98 SE and Me: local events in the NTKERN
root only, with `\BaseNamedObjects` and non-kernel callers refused.
`ZwDeleteValueKey` is retained by default with a partial classification
on those three systems because a delete failure other than
`STATUS_OBJECT_NAME_NOT_FOUND` may leak the private handle. Handle
ownership on those failures remains unread.

| Profile | Held or missing | Default-retained, option-only or conditional | Lower default answer |
|---|---:|---:|---|
| 95 retail | 63 | 47 | 1.0 |
| 95 OSR2 | 63 | 47 | 1.0 |
| NT 3.1 | 46 | 22 | 1.10 |
| NT 3.50 | 40 | 22 | 1.10 |
| NT 3.51 | 31 | 21 | 1.10 |
| NT 4.0 | 26 | 19 | 1.10 |
| 98 FE | 84 | 10 | Native 1.0 |
| 98 SE | 83 | 10 | Native 1.0 |
| Me | 83 | 10 | Native 1.05 |
| 2000 RTM | 17 | 3 | Native 1.10 |
| 2000 SP1 | 17 | 3 | Native 1.10 |
| 2000 SP3 | 17 | 3 | Native 1.10 |
| 2000 SP4 | 17 | 3 | Native 1.10 |

For the per-profile blocker list, filter the binding report to the
running profile, surface XP and a nonempty readiness blocker. The
source receipt identifies the paired contract in the corresponding
step record. The early held sets need queue and lock interoperability
(step 1), verified cache policy and placement (step 2), resource and
PnP ownership (step 4), and mapping, section and pin lifetimes (step 5).
The dispatcher and CPU-dependent rows need native scheduler and object
qualification (step 6). Identity, system-version facts, case mapping,
file/registry handle lifetimes, timer delivery and UUID allocation are
tracked in steps 7 through 9. The security, verification and data-cell
rows need native ownership or typed address evidence (step 10). The
file and disk rows need bounded I/O and native handle provenance
(step 11). The remaining step 12 blockers concern DMA, controller
objects and crash behavior, including resource ownership and
crash-reason dispatch. In particular, all four 2000 profiles still hold the two
bug-check reason callbacks. Their native level remains 1.10.

The 95 and NT host opted-in publishers currently return 1.20.
Applying 591(a) while XP pairs are held would lower those answers.
That conflicts with the instruction to preserve every current answer.
The adopted Windows 2000 RTM, SP1, SP3 and SP4 profiles pass the
separate step 3 default-load gate with 0 / 0 losses each. The other
nine profiles defer that gate. The Windows 2000 level publishers
still answer native 1.10.

## Default-load comparison

The [audited comparison](wdm-120-surface/xp-step13-full.csv) uses the
unchanged XP SP3 inventory identified in the step 3 record. It checks
all 614 pairs per profile and each audited image with a tracked import.
The output lists the XP-extra importers, named class drivers, and
level-query importers. The [host-free comparison](wdm-120-surface/xp-step13-comparison.csv)
uses the checked XP audit and WINWDM class import allowlists. The two
controller binaries match the hashes in 0063 section 8.4.
Their [comparison](wdm-120-surface/xp-step13-controllers.csv) confirms
that the recorded xHCI image imports the level query, and that the
two PCI imports protected by question 592 still bind by default on 95.
The XP SP3 portcls.sys and ks.sys in the full inventory also import
the level query. The WINWDM class allowlists are checked separately.

Every image that bound in the original or step 12 model still binds
within the two surfaces. There are zero modeled default losses on
all 13 profiles. The projected withdrawal column separately removes the
documented baseline-retained partial providers. It shows 90 potential
image losses per 95 edition, 57/59/71/73 on NT 3.1/3.50/3.51/4.0,
37/38/38 on 98 FE/SE/Me, four more on 98 FE where the binding
depends on the critical-region fingerprint (26 on each of the three
only for KeDelayExecutionThread, whose default 98 rows are the native
delay since record 0109: the exact form binds adopted images and
direct WKW120.SYS imports only) and 6 per adopted 2000 profile. This projection
also includes the retained live HAL cell, which the step 3 gate
preserves. These are
the image counts in the output cohort. Pending qualification by itself
does not remove a provider in this projection. Driver entry and the
effects of a different answer to a level query require guest readings.

With the original audit imports, controller binaries and NT kernel/HAL
pairs available, rerun the report as follows:

```text
python3 -I -B src/qa/wdxp_step13_manifest.py --imports IMPORTS.csv --controllers CONTROLLER_DIR --nt-exports NT_EXPORT_DIR
```

`make check` checks the staged inventory. `make xp-completion` prints
each incomplete XP pair and exits nonzero until both surfaces qualify
for the final level. The alteration suite checks missing and invented
rows, module and profile changes, partial default bindings, absent
native data proof, failed detection and registration, premature
supplement publication, and a code address in a data IAT entry.

## Steps 1 through 12 emulator readings

The following summarizes the orchestrator handoff and its completed run
logs. Run IDs identify the checkpoint legs. In the NT step 7 positive
logs, the recorded `RESULT` lines have `failures=0`; the old runner's
judge exited nonzero on those lines. Step 11 was staged and queued
during this checkpoint. Count each probe only in the mode and profile
recorded by its run. The range-list readings linked above are from
later runs and close the range-list portion of the step 12 readings
on the nine hosted profiles.

| Profile | Recorded readings | Still owed |
|---|---|---|
| 95 retail | Step 4 resource/detection and step 6 default DPC (a1). Step 7 identity, conditions, process ID, SKU and version refusal in both modes (b1). Step 8 RTL, NLS, uppercase and divide legs (c1). Step 9 registry, reinit and zone legs (d1). Step 10 address, CPU, hard-error, security and verify legs (e1). | Remaining mode and provider cases in steps 1-2, 4-10; step 11 file/debugger/exception and disk refusals; step 12 probes and refusals. |
| 95 OSR2 | Step 4 resource/detection and step 6 default DPC (a1). Step 7 probes in both modes (b1). Step 8 RTL, NLS, uppercase and divide legs (c1). Step 9 registry, reinit and zone in both modes (d1). Step 10 address, CPU, hard-error, security and verify legs (e1). | Remaining cases in steps 1-2, 4-10; step 11 file/debugger/exception and disk refusals; step 12 probes and refusals. |
| NT 3.1 | Step 7 identity and conditions; process ID, SKU and version refusals (b1). Step 8 divide, NLS and RTL (c1). Step 9 registry, reinit and zone (d1). Step 10 address, CPU, descriptor and named hard-error, verify and system-data refusals (e1). | Steps 1-2 and 4-6 applicable cases, remaining step 7-10 mode/provider cases, step 11 file/disk/debugger/exception, step 12 probes and refusals. |
| NT 3.50 | Step 7 identity, conditions and SKU; process ID and version refusals (b1). Step 8 divide, NLS and RTL (c1). Step 9 registry, reinit and zone (d1). | Steps 1-2 and 4-6 applicable cases, remaining step 7-9 cases, steps 10-12. |
| NT 3.51 | Step 7 identity, conditions and SKU; process ID and version refusals (b1). Step 8 divide, NLS and RTL (c1). Step 9 registry, reinit, timer and zone (d1). Step 10 address, CPU, descriptor and verify; hard-error and system-data refusals (e1). | Steps 1-2 and 4-6 applicable cases, remaining step 7-10 cases, steps 11-12. |
| NT 4.0 | Step 7 identity, conditions, process ID and SKU; version refusal (b1). Step 8 divide, NLS and RTL (c1). Step 9 registry, reinit and zone (d1). Step 10 address, CPU, descriptor, hard error and verify; system-data refusal (e1). | Steps 1-2 and 4-6 applicable cases, including MP and cache-policy cases; remaining step 7-10 cases; steps 11-12. |
| 98 FE | No completed handoff leg for this profile. | Applicable readings in steps 1-2 and 4-12, using the registered supplement. |
| 98 SE | No completed handoff leg for this profile. | Applicable readings in steps 1-2 and 4-12, using the registered supplement. |
| Me | No completed handoff leg for this profile. | Applicable readings in steps 1-2 and 4-12, using the registered supplement. |
| 2000 RTM | No completed handoff leg for this profile. | Applicable readings in steps 1-2 and 4-12, using the adopted-image path. |
| 2000 SP1 | No completed handoff leg for this profile. | Applicable readings in steps 1-2 and 4-12, using the adopted-image path. |
| 2000 SP3 | No completed handoff leg for this profile. | Applicable readings in steps 1-2 and 4-12, using the adopted-image path. |
| 2000 SP4 | No completed handoff leg for this profile. | Applicable readings in steps 1-2 and 4-12, using the adopted-image path. |

Step 3 projected the migration; it has no standalone guest result.
Use the individual checkpoint records for the full case lists,
positive markers and named refusals. The step 12 crash case requires
`WWXPBUG: failures=0` followed by a recorded stop with
`E257120C 00000000 00000000 00000000 00000000`. Require
`WWXPRNG: failures=0` for successful adopted range runs. A refusal
requires a named unresolved import and no probe entry.

## Task 1.8-R emulator legs

The default storage startup replays on 95 retail, OSR2, NT 3.51 and
NT 4.0 passed through e1. The hosted marker is
`host: node <n> usbstor start device -> 0`. The logs reviewed for this
checkpoint establish storage start. The complete storage leg also
requires path ownership plus file copy, flush, reopen and byte-identical
readback with hashes and traces. Those full receipts are still owed
on each profile. NT 3.1, NT 3.50, 98 FE/SE, Me and the four 2000
profiles still need the storage start reading as well.

Every profile still needs the strict 148-import `WKXP120.SYS` leg,
with a linked import comparison, typed data references, no placeholder
binds and an observed level. Its missing pairs currently block
completion. Every profile still needs the native-protocol RNDIS leg,
with active miniport and link and 100 matching replies to 100 numbered
pings. Include supported MP emulator/HAL readings where applicable.
Request the USB/controller lane to run the storage and default xHCI/EHCI
initialization cases. Request the NDIS lane to run RNDIS with the
unchanged XP miniport. The checkpoint introduced no backend MSVC changes.
The final runtime step will need `vmm`, `host`, `w120`,
`wkw120vxd`, `w120stub`, and `nt class tests` for probe
builds. Use `w32` when the guest loader tools need rebuilding.

## Guest readings taken after the checkpoints

Each step checkpoint was built with MSVC 6 (groups vmm, host, nt,
class, w120, wkw120vxd, tests and w32) and read in QEMU guests: Windows
95 retail (RTM) and OSR2 by LOADTEST, NT 3.1, 3.50, 3.51 and 4.0
through the hosted loader. The Windows 98 and Me profiles and the
adopted 2000 profiles were not read. The WdmApproximate option was set
on 95 only; the NT readings were taken with the option off. Every
default-load leg (rdcuehci with USBSTOR on 95 retail and OSR2,
USBSTOR on NT 4.0 and NT 3.51) passed at each step.

| Step | Commit | WINWDM.386 SHA-256 | kitload WINWDM.386 SHA-256 | WDMHOST.SYS SHA-256 |
|---|---|---|---|---|
| 6 | 935e8d4e | a324028fe139899f1d3c9ff3c960c4408ccd009cfc09dc6c8ac1c4e934c88c79 | 14b64cf656e0c81fb56889d03810798b5f2ada399a240adc53354922ee24574c | 2ab3f4ea4ffa9ddc6dd8f690a177a34df47932ca981a6404b9cabb5ddf43b49b |
| 7 | 440b9261 | c5cc584eb4c2e6bf6cc37215e1073ef7706d1047e7cb0c33ef902b5385cc3a6b | 683eca03ad382d2cc073b5a0ddc3e26a4cad43eb6ffd38e19bca765f65511120 | 6d55a38fc61f75cea2cc4a9a4f53f64733da5fa75aa9dd7424bb4e218a319274 |
| 8 | 4da6e320 | c20541c2edb06a9723e6bc689d303054152223621c1ed097824c8d2be995e4a6 | 46363d8ed03c750df53e557bc59b7961d8504849ecf9a20bf561d1337e82b711 | 8f06333cf8c63e71f2a444c1119369c5abfd6f665f13659b82e18fce1524d5de |
| 9 | d1554374 | 6aa8923190b51fa0978e2c347c714b01715a9ea31cde6414031b638c5b7503dd | 81fa6a6bdc8c47d68c4d68bd5737fb261f14cb44f47823c0df68eccdf7bb4414 | 1bd22678edee572011efeafa38074a42ea5e9fca18cc35fa42aec9d50fdf2d85 |
| 10 | 41ce5bf6 | f0ae63a7d0e0cc3bb8bf89fc10317cdb03ca7f96430b76cf49a60579a40e93d6 | 36818f346dc46e3a4bab4a134279a9eb186a646961930d5f5d17347423fa882f | 6a7b7b0a49d5986bc5a5f535973023e7b04ce09e73742531282c7c67fd8181d0 |
| 11 | 98ce839c | 2f57c8edbf04971d3c8a56c6e42b5c6fd53861a9a6147242ee68e42f1aa53033 | 4347a50373d68915ee07aa65d757c7c4b759204430fb98d795de0f73e7d80544 | e321a1d408572ec5d2eb27f15bd2990522aaf3ce138b7bc6da5543e308f529a9 |
| 12 | 68537e09 | 91ce0f26eb483ef38919913e881c1cd819d79995f9b149fa0b64cc066414a033 | 51e663546d5f4f47699144f5225b3483d2f9097c0337c173524e672b45b6addd | e321a1d408572ec5d2eb27f15bd2990522aaf3ce138b7bc6da5543e308f529a9 |
| review fixes | d5e73caa | b976cfe05a6e27705e6111834ccb0103c941bc51914ea855147968e49a57d699 | e76ab1caad2a555511f8c8dbfe92f8fa1a5b50f1cd7d164e01bc59dfd797e1ad | 5a3e3aff16de2b8bc977568217e11764aa2ab9fbac6d84ec6a988960623c2d06 |

Results by step. A positive probe passed when its terminal line read
`failures=0`; a refusal passed when the loader named the unresolved
import, DriverEntry did not run and the probe printed no marker.

- Step 6: WWXPDPC passed in default mode on 95 retail and OSR2 (the
  setter is bound by default again); WWXPRES and WWXPDET loaded with
  no missing import and DriverEntry C00000BB on both editions.
- Step 7: WWXPID, WWXPCOND, WWXPPID and WWXPSKU passed on both 95
  editions in both modes and on the NT hosts (WWXPPID on NT 4.0 only;
  NT 3.1, 3.50 and 3.51 refused it; WWXPSKU refused on NT 3.1).
  WWXPVER refused everywhere with the option off and on 95 with it on.
- Step 8: WWXPRTL and WWXPUP passed on 95; WWXPNLS refused with the
  option off and passed with it on; WWXPDIV refused on 95 and passed
  on the NT hosts; WWXPRTL, WWXPNLS and WWXPDIV passed on NT 3.1, 3.50,
  3.51 and 4.0.
- Step 9: WWXPZON, WWXPREG and WWXPREN passed on both 95 editions in
  both modes and on NT 3.1, 3.50, 4.0 and 3.51; WWXPTMR passed on NT
  3.51.
- Step 10: WWXPSEC, WWXPCPU and WWXPVFY passed on 95; WWXPADR, WWXPVDV
  and WWXPHRD refused there; the NT matrix of the step 10 note passed
  on NT 3.1, 3.51 and 4.0 (NT 3.50 was not read; WWXPSYS refused).
- Step 11: WWXPSEH needs `LOADTEST ... run` on 95 (the loader lists an
  image with structured exceptions as missing fs!structured exceptions
  otherwise) and passed with the option on; WWXPDBG and WWXPDSX
  refused or passed as the Step 11 matrix specified at this checkpoint.
  The updated WWXPDBG expects 1, 0 and 1. The Step 11 note and
  record 0108 list the owed legacy and native XP readings.
  WWXPFIL and WWXPDSK passed on NT 3.1, 3.51
  and 4.0 (WWXPDSK on a second disk with one MBR partition, WWXPFIL on a
  two-byte file at C:\XP11FILE.TXT).
- Step 12: WWXPBUG printed `failures=0` and then the bug check
  E257120C with four zero parameters on both 95 editions in both
  modes; WWXPRSN and WWXPRNG refused on 95 and on NT 3.1, 3.51 and 4.0.

WWXPFIL on 95 (diagnosed). The probe never started its thread because
the VMM probe loader frees the image of a driver with no device as
soon as DriverEntry returns, before the thread can run; the probe now
makes a device, which keeps the image resident, and its thread
started, opened the file and read it. The read then showed a defect of
WINWDM.386: IFSMgr leaves ECX at the requested count on a short read,
so ZwReadFile reported the requested length (8 for a two-byte file, at
offsets 0, 1, 2 and 5) and success at the end of the file. ZwReadFile
on a system file now takes the count from the file size (design record
0072). Open readings: the 98, Me and 2000 SP1 and SP4 profiles, the NT
option-on modes, the actual attach and detach readings of step 7, the
debugger-byte-only WWXPSYS variant and the WWXPLVL level reading
remain owed.

Reinitialization order. IoRegisterDriverReinitialization calls made
during DriverEntry run after that DriverEntry returns; a call made from
a reinitialization routine is held and runs in a later pass, at the end
of the load round (a bounded flush of at most 16 passes), after the
other drivers of the round have loaded, with the driver's
DRIVER_EXTENSION Count continuing across passes. On WINWDM.386 the
flush runs once a stack's images have all loaded and before the first
AddDevice; an aborted assembly keeps the pending calls, and a call is
dropped with its driver. VMM ZwCreateFile and ZwOpenFile refuse
FILE_SYNCHRONOUS_IO_ALERT and FILE_SYNCHRONOUS_IO_NONALERT without
SYNCHRONIZE (STATUS_INVALID_PARAMETER); ZwOpenFile still refuses the
alertable option. Host tests: wdxp_step9_test and vmm_pnplife_test.

Open item, WDMHOST early Ready (present before this branch, not read
on a guest). hostDriver publishes a driver's Ready and CanAdd as soon
as its DriverEntry returns success, before the load round's flush runs
its held reinitialization calls. Failure scenarios: a device start that
a PnP worker makes in that window can call AddDevice on a driver whose
deferred setup has not run; a bus child reported mid-round can start
without a configured filter whose own entry is still to come, or bind a
lower-ranked function driver; a WINUSB whole-device arrival can find
CanAdd false and get no PDO, then stay unbound until replug. A fix that
holds all starts and matches until the round ends (tried and removed)
creates its own waits: a reinitialization routine that waits for a
child's interface arrival while the hold stops that child's start, and
a delayed PnP worker taking over a boot-provider load's deferred start.
A later lane should design the fix without a global hold, for example
per driver (publish Ready for a driver once it has no pending
reinitialization call and its dependencies have loaded) with the
post-round rematch covering nodes and USB arrivals that found it not
ready.

Open item, WINWDM filters enter before AddDevice. Stack assembly loads
every image of a stack, then flushes reinitialization, and only then
calls AddDevice, so a filter's DriverEntry now runs before the first
AddDevice of the stack and its image is kept. Failure scenario: two
devices share an upper filter U with different software keys; the first
device's function driver fails AddDevice; U's DriverEntry has already
run with that device's RegistryPath, so a U that reads and caches its
settings at entry uses the first device's key for the second. Before
this branch a failed function driver stopped assembly before U loaded.
This is inherent in the flush placement (Windows runs reinitialization
before AddDevice, which needs every image of the stack loaded first). A
filter that does no per-device work at DriverEntry is unaffected.
