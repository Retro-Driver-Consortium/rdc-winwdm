# WDM 1.20 supplement on Windows 98 FE, 98 SE and Me: guest readings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The readings behind the Windows 98 First Edition, Second Edition and Me claims of [approximate-apis](../using/approximate-apis.md) and the step 13 matrix ([wdm-120-xp-step13](wdm-120-xp-step13.md)), and the range-list readings on Windows 95, NT 3.1 to 4.0 and the Windows XP SP3 reference that move the range-list rows to exact. Every reading is on QEMU (an emulator reading), each a single run; each names the images it ran by SHA-256.

## What was run

The supplement is `WKW120.VXD` and `WKW120.SYS` (with the loader stub `WKW1209.SYS`) built with MSVC 6.0 and the 2000 DDK (`src/installer/build_msvc.py`, groups `w120` and `wkw120vxd`) from commit `a83e5f71`; the probes from the same tree with `wwe9evnt.c`'s root and adjacent-name cases, which the commit adding this page tracks:

| File | SHA-256 |
| --- | --- |
| `WKW120.SYS` | `7049c92a86360d81f02c915204ac4acea51b565e857ba492a6c056ac0c9815f0` |
| `WKW120.VXD` | `46b8823dad9ebc0ad61b6bc6253815a6f910a80484e38fb25a0ecea2b1532070` |
| `WKW1209.SYS` | `0bdda7697dcdaf10c3d4073edccce56e9dc5094ade5c79bda3727b25c7c3b385` |

The empty-list inversion fix (record [0109](../design/0109-wdm-120-98-family-exact-bindings.md) section 7) changed `WKW120.SYS` afterwards, in the shared range-list code only; the readings on that image (`af075cfb1a5017f271ed99d377238aa3a054462bb53262f5daaa6203f473a59e`, the VXD and loader stub unchanged) are the range-list rows and the 98 SE group c reading at the end of this page.

The probes but the range-list one are `src/qa/wwe9*.c`, built by `src/qa/wwe9build.py`, which also writes the expectation of each probe on each system (the probe loads and reports `failures=0`, or the load is refused because a name is refused). The range-list probe of this round, `WWE9RNGX.SYS` (`afe2abdd087e328bafa72a10e39f836f051569003ca241b02ac7f1583028be1c`, 39 checks; its 40-check successor is in the range-list section), is `src/qa/wwrng.c` built by `src/qa/wwrngbuild.py --tag WWE9RNGX --e9`. Each probe is a root-enumerated devnode loaded by NTKERN on a private overlay of the system's base image (98 FE, 98 SE without the USB supplement, Me), WINWDM's option off; a probe's lines come from the guest's port 0xE9 and its devnode's state from CONFIGMG.

## 98 FE, 98 SE and Me: the full round

Eight groups on each system, 150 probe and system pairs. The 147 judged against the expectations are all as expected. The other three are group c's `rng`, the older range probe `WWXPRNG.SYS` (`src/qa/wwxprng.c`): its count goes to `DbgPrint`, which this rig does not capture, but it returns a failure status when any of its checks fails, and its devnode started on all three. Group b was read again (`-g4`) with the final `WWE9EVNT.SYS` (`8b4b8ab653f05871b005279d85599a7e1b8a2b55bba9c57c69e1d501d3c0d5c2`) and group c (`-g5`) with the final `WWE9ATTSF.SYS` (`ba7731f1caed2809660bf4fbbf704e6f19641fba6ce8089da1940a8e9550af0a`); the other groups ran the same supplement and probes that build byte for byte from the same tree. An intermediate `WWE9ATTSF.SYS` that made a fresh device pair after deleting its first pair stopped producing output on 98 FE after its delete-pending checks had passed, twice (`wwx98-98fe-gc-g3`, log `2f2abd3211b639eea07b223d83f4a920b0c75528ca031936ca253d104efa92c7`, and `wwx98-98fe-gc-g3-r2`, log `d1d8ee6ce05ddda71227e570009b96d5828c6e9fd99846d721b653c2846b7f75`; the call it stopped in was not established; SE and Me passed); the final probe runs the delete case on its first pair as the earlier readings did and keeps the fresh pair only for a first stack that did not come apart.

| Job | System | Probes | Verdict | Log SHA-256 |
| --- | --- | --- | --- | --- |
| `wwx98-98fe-ga-g2` | 98 FE | a1, a1nt, crit, ftag, mtx, mtxlk | as expected | `fbbcfaee61b171b1b66a2ccb540c6afabcd318be203bb250f06aeb850cbebe14` |
| `wwx98-98fe-gb-g4` | 98 FE | critfe, eject, evnt, pgmdl, posys, shwx | as expected | `a22066ed783b8504ece30d80af2f1d73e636b177be047b638af935b50953d2b2` |
| `wwx98-98fe-gc-g5` | 98 FE | asirp, attsf, cond, rng, verif, zon | as expected | `800d6802b15be14cdf42ff7fc674cd760cf36a4ef275b7dfae0e418ef991fa19` |
| `wwx98-98fe-gd-g2` | 98 FE | align, ffrc, pref, rmlk, sdc, workitem | as expected | `e6d639ce4bb2ec775823ad0d6bad1c51094f79fca36deafcc83fdf48b15a9ee1` |
| `wwx98-98fe-ge-g2` | 98 FE | r01, r02, r03, r04, strm, wmip, wmis, wmiw | as expected | `45a3c1570d9f18a0cc97e2440778a4c4c80aa0446481efcf34ef176bc902915a` |
| `wwx98-98fe-gf-g2` | 98 FE | r05, r06, r07, r08, r09, r10, r11, r12 | as expected | `fb602a425a9e891b0db6d88ea786bc99d1b5aa5235a0ca44c05a27b1974cda09` |
| `wwx98-98fe-gg-g2` | 98 FE | r13, r14, r15, r16, r17, r18, r19, r20, r21 | as expected | `6afe96747bca335f785dc762c5a8effcccad6b9903439f535a1afefe9f4a0a43` |
| `wwx98-98fe-gh-g2` | 98 FE | rngx | as expected | `a63a4e64645bde73d31258ce97569095e0b0cc79e4526ab236580ded333c2aa5` |
| `wwx98-98se-ga-g2` | 98 SE | a1, a1nt, crit, ftag, mtx, mtxlk | as expected | `b9fc716e783433abe912800520b03f490a901b71268f8815bab0b0c10e5f931a` |
| `wwx98-98se-gb-g4` | 98 SE | critfe, eject, evnt, pgmdl, posys, shwx | as expected | `eed0e8fd8e36224d26296b084534aecd89cddf72822263fa2c4e6aad2089becd` |
| `wwx98-98se-gc-g5` | 98 SE | asirp, attsf, cond, rng, verif, zon | as expected | `b7f0d1da9fd0949cd1a75bfd92281021e85c02d5fa3341c20fcfb33f03ec18cc` |
| `wwx98-98se-gd-g2` | 98 SE | align, ffrc, pref, rmlk, sdc, workitem | as expected | `ead29245372b8724ac90f060b9149868a67d651cd37de7b5a2464a8cad4ec1f6` |
| `wwx98-98se-ge-g2` | 98 SE | r01, r02, r03, r04, strm, wmip, wmis, wmiw | as expected | `b6f4073bf23342be32d076601407e81d1315f2345ca8114c8cc79ad11ad375da` |
| `wwx98-98se-gf-g2` | 98 SE | r05, r06, r07, r08, r09, r10, r11, r12 | as expected | `2b7eedb2d84196ba5bc297b000c0dfa5fbc9b639ed800aa4efa5cbac18cda0ef` |
| `wwx98-98se-gg-g2` | 98 SE | r13, r14, r15, r16, r17, r18, r19, r20, r21 | as expected | `5975881781652665cd216be6688d4ce383fad6c7452215d8d41f2c552dffe85b` |
| `wwx98-98se-gh-g2` | 98 SE | rngx | as expected | `c6c4e0e3d225525c9d4511943e117fc9cfd120b7dbf3fa92db4e274689ee18a3` |
| `wwx98-me-ga-g2` | Me | a1, a1nt, crit, ftag, mtx, mtxlk | as expected | `07a9797051305f68ca44530b14f7c5f72ca32410048866ede640affaba19274a` |
| `wwx98-me-gb-g4` | Me | critfe, eject, evnt, pgmdl, posys, shwx | as expected | `25a1cbc693c6ee520eed8bcf57af8289ef889346f32c580be50ccd2adf6eabb4` |
| `wwx98-me-gc-g5` | Me | asirp, attsf, cond, rng, verif, zon | as expected | `227f05e1a81ada607e9aafbd9b4cd8270f301f92167a943be2c9f881768046d3` |
| `wwx98-me-gd-g2` | Me | align, ffrc, pref, rmlk, sdc, workitem | as expected | `0beadf903d45a0e547737fad00e48407141e31976dbedec9e8085b20c07939d9` |
| `wwx98-me-ge-g2` | Me | r01, r02, r03, r04, strm, wmip, wmis, wmiw | as expected | `42ea375c82592d51d1703a2290393b098160a7c0dd305b94467a674e66e9388e` |
| `wwx98-me-gf-g2` | Me | r05, r06, r07, r08, r09, r10, r11, r12 | as expected | `2c574a890526c1ea5cdaa99d9b92dcfb059d70741125a7e609a6e4d590af78aa` |
| `wwx98-me-gg-g2` | Me | r13, r14, r15, r16, r17, r18, r19, r20, r21 | as expected | `26f49128318c3daf129d98937104de7f8d2785c09169b21fa1a64a5486ce31ef` |
| `wwx98-me-gh-g2` | Me | rngx | as expected | `f232747f04d2e3d05bd029054cfdaf4ec523273751e057cbb1b5ff6616edac35` |

What the probes read, beyond `failures=0` (the same values on the three systems unless named):

- `KeEnterCriticalRegion`, `KeLeaveCriticalRegion` (`crit`, `critfe`): bound on all three, on 98 FE to the native pair after the fingerprint of NTKERN's private routine (resolved through the HAL's `KfRaiseIrql` and `KfLowerIrql` links). Nesting restores the level; the region raises to `APC_LEVEL` (1) and a queued normal kernel APC runs after the last leave. Windows XP defers normal kernel APCs without changing the level; the 98 family has no separate normal and special kernel APC deferral, so the visible raise is a class B difference on all three, stated in [approximate-apis](../using/approximate-apis.md).
- `KeAcquireSpinLockRaiseToSynch`, `KeDelayExecutionThread` (`a1`, `a1nt`): for a driver importing them from `WKW120.SYS` directly (the probe; the adopted-image path reaches the same forms and is host-tested only) the acquire raises to `DISPATCH_LEVEL` (2) and returns the old level 0; an elapsed delay returns `STATUS_SUCCESS`. A native import keeps the system's own delay on all three (`STATUS_TIMEOUT`, 0x102) and, on SE and Me, the system's acquire, which raises to 28. 98 FE has no HAL export for the acquire and the supplement publishes the exact form there to every driver: the native probe `a1nt` loads on FE, its acquire raises to `DISPATCH_LEVEL` (2) and returns level 0 (readings below).
- `IoCreateNotificationEvent`, `IoCreateSynchronizationEvent` (`evnt`): a name in the root is created and reopened in another case as the same event; `\BaseNamedObjects` itself (any case, with or without a trailing backslash) and names under it are refused with NULL and the handle left as passed; `\BaseNamedObjectsWwe9N` and `\BaseNamedObjectsWwe9S` are ordinary events in the root.
- `IoAttachDeviceToDeviceStackSafe` (`attsf`): attaches and copies the stack fields; refuses an initializing stack top and a delete-pending one with `STATUS_NO_SUCH_DEVICE` and clears the output. Only the delete-pending state is checked on the 98 family: NTKERN's `IoDeleteDevice` sets bit 1 of the device object extension's word at offset 0x0C on all three; XP's unload-pending, remove-pending and remove-processed states have no verified equivalent there (class C).
- `SeSinglePrivilegeCheck` (`r20`): `TRUE` for `KernelMode`, as XP without a token; `FALSE` for `UserMode`.
- `KeWaitForMutexObject` (`mtx`): first, recursive and owner waits 0, a contended zero-timeout wait 0x102 and the waiting thread's wait after the release 0, as XP; `KeReadStateMutex` (`r21`) is refused on all three.
- WMI provider names (`wmip`): `IoWMIAllocateInstanceIds` gives first ids 0, 2 and 0 for three requests, status 0; `IoWMIRegistrationControl` registers and deregisters with status 0 and sends no system-control IRP during either call. `IoWMIWriteEvent` (`wmiw`): a 128-byte event 0 (WMI keeps the buffer), a 64 KB event 0x80000005 (the probe frees it), register and deregister 0. `IoWMISuggestInstanceName` (`wmis`): `WWE9WMIS probe` from the PDO, an empty name from the link alone, `WWE9WMIS probe_` from both.
- `PoRegisterSystemState` (`posys`): the registrations are made and all released; the refused names `r01` to `r19`: refused at load (`r05` to `r08`, the reserved mappings, read with the option off; with the option on they are expected to load, reading pending: record [0109](../design/0109-wdm-120-98-family-exact-bindings.md) section 6).
- `StreamClassFilterReenumerateStreams` (`strm`): refused on 98 FE and SE, the system's own on Me.

Not read: the effect of `PoRegisterSystemState` on 98 FE's idle policy (the supplement's private aggregate calls SHELL on the first and last registration; reading it needs an execution breakpoint on SHELL's service in a debugged FE guest, which the rig does not have; the invalid-flags stop is checked by host test against Windows XP SP3's code); the Windows XP comparison of the WMI provider and event names.

## Reserved mappings option-only: readings before the IRQL, teardown and direct-import rules

These readings used the images built before the rules of record [0109](../design/0109-wdm-120-98-family-exact-bindings.md) section 6 on the IRQL, the verified teardown and the direct importers (section 8): `WKW120.SYS` `cf2de401024ee67e72895d5cd74a45df98043db24228dd33ae9beb382b249e46`, `WKW120.VXD` `cb9b4408c354ff27c6b356610eb169d4639956615cc3e493036c898b41bdbc4a`, `WKW1209.SYS` `23f4a09b88ceae85dba77a34e4d668ad92dab0ac5ae896b479eea7230d28b745`, with the option on. The reservation probe and the MDL-protection probe are built outside the tree; their sources are to be added with the readings of the final images, which replace these.

| System | Reading | Log SHA-256 |
| --- | --- | --- |
| 98 SE | one start, no restart; the reservation probe loads, its map uses the reserved address and aliases the owned pages, failures=0; the MDL-protection probe failures=0; refused at load: `ExAcquireSharedWaitForExclusive`, `IoReportTargetDeviceChangeAsynchronous`, the eleven `IoWMI` consumers, `KeDeregisterBugCheckReasonCallback`, `KeRegisterBugCheckReasonCallback`, `KeReadStateMutex`, `ZwYieldExecution`, `MmAllocateContiguousMemorySpecifyCache`, `MmFreeContiguousMemorySpecifyCache`; none of the four reserved mappings | `fcb13f54a0499d474abbcae1706b74ff3b518400941c2bd4e4ef5758ace3783f` |
| Me | as 98 SE | `6bb921aa9d8959547cbc2a14556a12477a699959173832d20d8f4d71307eb554` |
| 98 FE | the reservation probe and the MDL-protection probe load, failures=0; refused as on 98 SE plus `IoRequestDeviceEject`, none of the four reserved mappings; then fatal exception 0E at 0028:C001539A after the AVStream loader stub's first line, before its target runs | `7d9cc82f05d5da459a87def332a81bd3b63a0def4df5c3eb5cd18d1bcdb76b91` |

The 98 FE stop is a fatal exception 0E at 0028:C001539A on the loader stub's path between its first line and its target's `DriverEntry`. The same stop was seen with earlier images that share the same `WKW1209.SYS`. The section after the next places it.

## Readings with the images of the direct-import, IRQL and teardown rules, and the 98 FE stop placed

Images: `WKW120.SYS` `460324ae897c14546fb0f4ee52cb2d135822382cacd19945df8cb3f85e1b09f4`, `WKW120.VXD` `4587402b349a4fb44feab8942ee3da5970c5b8e0e908fa9e9d4420916a9ec4af`, `WKW1209.SYS` `8e8a46d83adf35985dd30cb4e641fc526b090e223a6a5f8ca21d144c1e576ad2` (the loader stub carries temporary step lines, `diag`). Package manifest (`SHA256SUMS`) `453f33c07f700a1e3f53d56ee73ff38a1082069c4b0ba56e21ce8c1a5c4c2aa5`; reading script `b20a85fc63d269aa1ff43881f7550b1bc84691204d48e311bfad7ccbfdfc7821`, wrapper `9498864a5e9fcc08c833db24d0f59c33f9b01317a05c007d70ee8593c3c49735`.

| System | Option | Reading | Input hash | Log SHA-256 |
| --- | --- | --- | --- | --- |
| 98 SE | on | one start, no restart, no second boot; the six probes (system range, lookup, reservation, protection, start attributes, shutdown event) started with problem 0 and failures=0; the reservation probe's map uses the reserved address; the four reserved-mapping names are not refused; the 19 refused names are `ExAcquireSharedWaitForExclusive`, `IoReportTargetDeviceChangeAsynchronous`, the eleven `IoWMI` consumers, `KeDeregisterBugCheckReasonCallback`, `KeReadStateMutex`, `KeRegisterBugCheckReasonCallback`, `MmAllocateContiguousMemorySpecifyCache`, `MmFreeContiguousMemorySpecifyCache`, `ZwYieldExecution` | `f9bf067d9a4f0fbc34b0c398fc056974b08a008db50e3b01c1fb4938ee5c68c2` | `94eef216b70c2bd82a9eec54476893fe9da7b569eaf06fadaab6bceb9af131a2` |
| Me | on | as 98 SE | `529e1a13dbee3cd18c452268f7a80366d2c0945a71629f38aff05552bc40d667` | `9a72e54b821ce290dd0be591382672b559381a8df76b472d843b37f3d82235b7` |
| 98 FE | on | fatal exception 0E at 0028:C001539A; no probe after the loader stub's first lines | `fdad498eef40740f654ddb5fedebe2c307ee8c9533299f833c217ec617efd477` | `ef93ac3c491cc24fbfc24265318616b6d46a0edc40087c5174c79521f338e652` |
| 98 SE | off | the system-range and lookup probes started, failures=0; the reservation probe was refused at load (devnode problem 2, its `DriverEntry` never ran); the same 19 names were logged as refused; the rest of the system kept loading, and the second start behaved the same | `474695bcc7dd154b5c83097732c85b39d08d9f5dfd42e6b2a8450b13df765214` | `c86bada641289626f595aafb35eb740ff29f43f2bd4f4ad8ee35ad6502ff1f7f` |

What the option-off reading shows and does not: the reservation probe imports its four names statically from `ntoskrnl.exe`, as every probe of the set does, so it was refused by the loader on the unresolved import, which is the rule for an `ntoskrnl.exe` import of an option name with the option off (record [0109](../design/0109-wdm-120-98-family-exact-bindings.md) section 6). The images read here wrote no line for such a name (the log lines in the reading are the 19 names refused whatever the option); the VxD now logs each, see below. The refusal of a call by a driver that imports an option name from `WKW120.SYS` directly, with its log line, is host-tested (`src/qa/wkw120_test.c`) and not read in a guest: no probe of the set is linked against `WKW120.SYS`.

98 FE: the step lines printed, in order, `AVStream probe DriverEntry`, `diag previous mode=00000000`, `diag service key=00000000`, `diag image value=00000000`, then the fault; no `diag create=` line. The same images on 98 SE and Me printed every line through `create`, `query`, `file buffer`, `read` (0x6000 bytes), the closes, `image read`, `image buffer`, `bound`, `freeing file` and `file freed`. The previous mode is 0 on all three, so it does not separate FE.

## Readings of the images with the VMM service-table check, and the 98 FE stop placed

Images: `WKW120.SYS` `ab53b9eebda8031f21b1db3b29b35ff3498550c70a3d7e8381947c5117e1f4c5`, `WKW120.VXD` `8c995fef0b69ce928139d531c7e9258fbd203b2a818333916a8e339f80ade5d2`, `WKW1209.SYS` `a7136e52bb8243f441d16a2263c160aa2c03d99b85e2e844da30ab020349073a` (the loader stub carries more temporary step lines, `diag`); package manifest `eadc73576dbafef2ececd2a25860cd0608ce4ae41bb2b7c2a880989b3ce3a41d`, reading script `e38df293f16b050fc8fe2fdf43ede332615bb929ec4f1650d05f15410d334967`, wrapper `6d917f6ca58f59db625779bc5e61b26410c30173c8478208dbae6f004f1c1071`.

| System | Option | Reading | Input hash | Log SHA-256 |
| --- | --- | --- | --- | --- |
| 98 SE | on | one start, no restart; six probes started, problem 0, `failures=0`; the four reserved mappings not refused; the same 19 refused names | `3fd74bcd22ad231d42d76aacfe68b9dc1904ee452336e262fba910392d75f8f8` | `912e2d56fa355e27c0c720cf1e6acbcccaa5bb5c9017cc69db18c76156113037` |
| Me | on | as 98 SE | `af2f58e06c73c57bd09313f2e1d888c8bfd6a9bbc77b6fb97214e3c04789a721` | `9c91adc58590484c1b459bace883fce06ef189ed105513c2e4e2e109fbbcd406` |
| 98 FE | on | no fatal exception; the reservation, protection and shutdown probes started, `failures=0`; the AVStream loader stub's open of the driver image returned `STATUS_INVALID_PARAMETER` (0xC000000D), the stub refused the load and the start-attributes probe's devnode has problem 2; the rig restarted once and the second run printed the same lines; the 20 refused names are the SE list plus `IoRequestDeviceEject` | `28bb1025c0c92a01ace370ef3189aeb0237e8be06ba474937bbdb5e7725203e2` | `0bfcf7d0b65add9b000729483267115c8489c9b564894102a68391e21d3bf370` |
| 98 SE | off | as the option-off row above: the reservation probe refused at load, no line naming its four imports | `7a4f8770d267cbdc7d7a195c442e79efa75a5d8d90bb467ccba8c9cc37ee7a73` | `c86bada641289626f595aafb35eb740ff29f43f2bd4f4ad8ee35ad6502ff1f7f` |

98 FE, in order: `AVStream probe DriverEntry`, the service key and image value read (status 0), the value length (12 characters), the name checked, the name copied (29 characters), the open with a name 80 bytes long, `create=C000000D`, then the closes and the refusal. So the fault of the first reading did not recur, and the same call, `ZwCreateFile` on the `\SystemRoot\System32\Drivers\<name>` path, answers `STATUS_INVALID_PARAMETER` on FE and succeeds on SE and Me. The observed result is the status; that FE's NTKERN does not resolve the `\SystemRoot` link there is the likely explanation and is not established independently. The FE reservation probe and the AVStream start-attributes probe are separate: the first passed, the second is the one whose load was refused. The earlier fault and this status are the same call; why the earlier images faulted instead of answering is not shown. xHCI98 (its design record 08, `docs/contributing/design/08-build-flavours-and-the-log-channel.md`, section 2.1, family 2, at its commit 044021d01) measured its own ring-0 file sink on 98 guests: all three path roots refused a read and two of them hung the boot on a write, which fits an FE file open that is fragile, and does not carry over to the stub's read opens on SE and Me.

The names were read in a guest on 95 RTM and OSR2. The reservation probe passed on 98 SE and Me with the option on, with the images of the sections above, and on 98 FE the reservation probe passed while the AVStream start-attributes probe's load was refused; the readings of the final images are in the section below on the image read.

The fix, read with the next images: when the `\SystemRoot` open fails on the 98 family (replaced on 98 FE by the VxD read described below), the stub opens the same file under `\DosDevices\<Windows directory>\SYSTEM32\DRIVERS\`, and then under `\??\<Windows directory>\SYSTEM32\DRIVERS\`, with the Windows directory the VxD's own (the bridge hands it over); each failed open is traced with its status, and when every route fails the load's status is the last route's. The Windows directory is converted with the system ANSI code page (NTKERN has no OEM conversion, so a non-ASCII directory whose boot code page differs fails the route, traced), and a directory that does not convert or does not fit skips the drive-path routes; a stub that finds an older bridge (interface version 1, which has no Windows directory) keeps the `\SystemRoot` route only. On SE and Me a successful `\SystemRoot` open is the existing route; a failed one there would also retry. On 98 FE the stub no longer opens the image with `ZwCreateFile` at all: it reads it through `WKW120.VXD` (the section below).

With the option off the VxD now logs `WKW120: refusing <name>` for each option-only name it does not publish (the four reserved mappings among them), so the refusal of an `ntoskrnl.exe` import by the loader is named in the log; the reading above is of images before that line.
## 98 FE reads the driver image through the VxD

The drive-path routes were replaced for 98 FE (record [0109](../design/0109-wdm-120-98-family-exact-bindings.md) section 6): the VxD reports whether the system is the first edition (VMM 4.10 with a `VersionNumber` that names the first-edition build; a value it cannot read was answered as not determined and took the same route), and then the loader stub asks it for the image (bridge interface version 3, the file read through IFSMgr ring-0 file I/O under the Windows folder) and never calls `ZwCreateFile`. SE and Me keep the `ZwCreateFile` open. These are the images read below: the r16 FE result verifies this route.

Changes after the r16 images, read with the next ones: the VxD checks the running VMM first and, under VMM 4.10, reports the first edition for the first-edition build and "not determined" when `VersionNumber` cannot be read or names a build it does not recognize (the stub reads through the VxD in both cases); the read waits for IFSMgr's `Device_Init` (`DDB_DEVICE_INIT_DONE`, the `IFSMgr_Ring0_FileIO` service slot and a version answer) and is refused with no file call before; and the stub refuses a bridge older than version 3, or one without the build answer, before any file call.

Images: `WKW120.VXD` `0f5538e25e6c9cf486ccdc2bbc3955107beb5e74d5c2b04b2f87fecce603de27`, `WKW1209.SYS` `1c1d0c7bdd8613db6fe56706a849b618afc076f106819c2fea9b8c7dc9d29d26`, `WKW120.SYS` `9543b79af309f7703bbd8eb8903995fdf09294b649a448686c97f445c463791f` (unchanged); package manifest `153fee8cdce7271976105702a4a5ea067e459528d91441b675ee5d0665488e11`, reading wrapper `91064b95eb82c55b25dc0dafe053043e24df220c53469f71522fa3bd896434e0`, reading script `4631f1690f72c6a341bd616c40fa97081fdbcb75fef8ee3f102386a83e009df7`. The old-bridge leg used the same package with `WKW120.VXD` `83edc31f5bf637a6fe970487cacd347927581e9c3d57570ab63634112223b2cb` (bridge interface version 1; package manifest `15f7f303d97b4e56743b3e881a19b30df21d885b2f87443671cf588333da7b77`).

| Job | System | Option | Reading | Result SHA-256 | Debug log SHA-256 |
| --- | --- | --- | --- | --- | --- |
| `wwapprox3-r16-98fe-core` | 98 FE | on | one start, no restart; the reservation, protection, start-attributes (`si`) and shutdown probes started, problem 0, `failures=0`; the stub logged `WKW120: image read through the VxD (98 first edition)` and `WKW120: AVStream target DriverEntry completed`, with no `ZwCreateFile` status line: the load that was refused with `STATUS_INVALID_PARAMETER` in the sections above is now accepted | `7c25d9d07bb811cf3b9d17fbee16740f94fe5e4595a9af5b289197f3b87b7817` | `2b6167b34b95b8593b2555a8f04d97f865b8c8a934083a56d4d757b20aedf620` |
| `wwapprox3-r16-98se-core` | 98 SE | on | one start; probes `r9`, `lk`, `rm`, `mc`, `si`, `sd` all started, problem 0, `failures=0`; no first-edition line (the `ZwCreateFile` route) | `19ac3221ccd5f35c1a647c70813854eb959682cf8b37aa07187cecfee84bb5d9` | `fef614cd455a52cf3b6ca4fb51d59d5ee0f764eb96eceba79db58f33d0b54b21` |
| `wwapprox3-r16-me-core` | Me | on | as 98 SE | `bb47163ea27c1c72013a94c92dc671a3cb8980545f05a46653bdc19c49e8ae0f` | `97f5e9a7fb08fcc57caa7c97718cf4c350e9d4a564b4dd31f990024bbe081141` |
| `wwapprox3-r16-98se-optoff` | 98 SE | off | `r9` and `lk` started, `failures=0`; the reservation probe refused at load (problem 2) with the option-only names logged as `WKW120: refusing <name>`, as in the option-off row above (the job's exit status 1 follows from the refused probe, as for the earlier option-off jobs); the rig restarted once and the second run printed the same lines (the debug-log hash is of the first run) | `b11735f58a6eb96babc2196c072e68cd1d29f165bc7b3fedbd1aef28172acd56` | `b636482eeae94ebef4626bcff0a0f82f5f6ec1587b3f48f1202e1632e0169b73` |
| `wwapprox3-r16o-98se-core` | 98 SE | on | old VxD (bridge version 1): not completed; `r9` and `lk` passed (`failures=0`), the reservation probe printed its first mapping lines (`map uses the reserved VA`, `map aliases the owned pages`) and the guest then stopped at 923 seconds with the CPU in VMM code, interrupts off (EIP `C0057ED5`, EFLAGS 2, CR0 `8000001B`); the rig raised its hang record (the result hash is of the rig's result file, with no probe marked passed); no second map set, no `failures=` line for `rm`, no `mc`, `si` or `sd` probe | `ab5b1e9f3599a4183260b80c844e2bd96fc8dac58dd3650f721191d9b63cb245` | `dd2334ce7c3a9b131b5ca3616223889098a2b5d6679439579c5f461f4ee8c687` |

98 FE passes, for the four probes that leg requested, with the image read through the VxD; 98 SE and Me with the option on and 98 SE with it off read as expected. The old-bridge leg (a stub of this tree against the earlier VxD, a mixed pair the kit never ships) did not complete and is not read as passing. It was repeated as `wwapprox3-r16o-98se-core-2` together with a control of the matching images, `wwapprox3-r16-98se-core-2`: the control passed (`r9`, `lk`, `rm`, `mc`, `si`, `sd` all started, problem 0, `failures=0`; its result and debug-log hashes are those of `wwapprox3-r16-98se-core` above), and the old-bridge repeat hung again, with a result file and a debug log byte-identical to the first (hashes as in the table) and the same stop (EIP `C0057ED5`, interrupts off, 929 seconds). So the stop reproduces with the earlier VxD and not with the matching one: it is read as a hang of the old-VxD and new-stub pair. Its debug log ends during the reservation probe, after that probe's first mapping lines, and holds no AVStream `DriverEntry` line, so the stub's route choice was not reached and the stop does not show a stub hang; its cause is not diagnosed. The pair is not shipped, and no earlier release of the supplement is public, so no upgrade path crosses it. With the stub of the change that follows these readings, a bridge older than version 3 is refused before any file call, so this pair is read again on the new images. The register dump and the screen captures of the stopped guest are kept with the job.

### Readings of the images with the IFSMgr wait and the stub's version checks

Images: `WKW120.VXD` `83ca505b04acfbfd29985cd08ff470b6626ae8453887d0801e4a3643aa10d367`, `WKW1209.SYS` `a9f1d4e3f7151f0cd679f48ab6b6ae7fb5590fc2fb3d762aca9ad72e5558d480`, `WKW120.SYS` `2454ee9585ae91eb8eb2565e3ea9571ca955b020f4e2642763fe344f617eabe5`; package manifest `4b4644a49f0326aa02c6fac3ffd93f7e06412534fbbbf78328efc74bb69f67f0`, reading wrapper `adaf881b07cecc86c9ac803d81195df74295749a88bfa5d557d9692c6da46d7a`, reading script `bfca24b414e840308ad6bac0a6c45af3313bdf2a051734095153c5e865190cea`. The old-bridge leg used the same files with the `WKW120.VXD` replaced by `83edc31f5bf637a6fe970487cacd347927581e9c3d57570ab63634112223b2cb` (bridge interface version 1; package manifest `021b4575b55ac01034f59f2f00096cf7c851598241acf7984c4e59cefaf853ff`). These are the images of the kit built from the branch head; the head's later commits changed host tests only.

| Job | System | Option | Reading | Result SHA-256 | Debug log SHA-256 |
| --- | --- | --- | --- | --- | --- |
| `wwapprox3-r17-98fe-core` | 98 FE | on | one start from a cold boot, no restart; `rm`, `mc`, `si`, `sd` started, problem 0, `failures=0`; `WKW120: image read through the VxD (98 first edition)` and `WKW120: AVStream target DriverEntry completed`: the read was not refused by the IFSMgr wait on this boot | `2a9c77302b1d5d17b19e8d03e62e68340a493917ffd91a823a1474f1e506738e` | `80d82c42090a6966b07e722e0a3d597f1243952140b93d0502d9df9ad60999c5` |
| `wwapprox3-r17-98se-core` | 98 SE | on | one start; `r9`, `lk`, `rm`, `mc`, `si`, `sd` all started, problem 0, `failures=0` | `19ac3221ccd5f35c1a647c70813854eb959682cf8b37aa07187cecfee84bb5d9` | `6b53d27943bd81b9fc22921e4fde19868852987781d548bc5845650975bb3807` |
| `wwapprox3-r17-me-core` | Me | on | as 98 SE | `f92d67b358596147b33670a2cd726562a2acf3bd83033311aa035a7b1e784f6c` | `aab97f63a950b4408aebbcaf663ff264d6af6e715571de287af6cb842c819fb0` |
| `wwapprox3-r17-98se-optoff` | 98 SE | off | `r9` and `lk` started, `failures=0`; the reservation probe refused at load (problem 2) with the option-only names logged as `WKW120: refusing <name>`; the job's exit status 1 follows from the refused probe; the rig restarted once (the result file and exit status are of the second run, the debug-log hash is of the first) | `b11735f58a6eb96babc2196c072e68cd1d29f165bc7b3fedbd1aef28172acd56` | `edc5c9d01dcbe38057635471e5bdc6d97c466173435f4d6173ae0479a30336ce` |
| `wwapprox3-r17o-98se-core` | 98 SE | on | old VxD (bridge version 1): not completed. The debug log ends at `WKW120: image hold bound`, after the old VxD's `WKW120: refusing <name>` lines (it logs them for the names it does not publish, with the option on as well) and before any probe: no probe started. The guest stopped at 923 seconds with the CPU in a 16-bit segment (ES `024C`, EIP `00000724`, EFLAGS `202`); the rig raised its hang record | `ab5b1e9f3599a4183260b80c844e2bd96fc8dac58dd3650f721191d9b63cb245` | `cc1a154503eb6a48617f0fdb9c78c93585db49e6f74ab0818474c60d876a4d77` |

98 FE, 98 SE and Me with the option on and 98 SE with it off read as expected with these images. The old-bridge leg (these images' stub against the earlier VxD, a mixed pair the kit never ships) did not complete: the expected outcome with the stub's version check (a refusal with a log line and no hang) was not read. It stops earlier than the reading of the previous images (which stopped inside the reservation probe), so the stop is not a property of one probe's step; the stub and VxD pair is the only difference identified from the passing legs. The cause is not diagnosed, and the hang is not counted as a pass. The pair is not shipped, no earlier release of the supplement is public (so no upgrade path crosses it), and the stub's version check is covered by host tests; the leg is accepted as not counted.

### Readings of the images of the merged branch head

Images, built with MSVC 6.0 and the 98 DDK by `src/installer/build_msvc.py` (groups `vmm`, `w120`, `ndis51vxd` and `wkw120vxd`) from the merge of v1.3 `23c38a2b` (head `e73aa220`): `WKW120.VXD` `562cba4dd28a6d620ddb7d5b9e0fa1e9103e113f5ced1681fa50ab5ed54e7202`, `WKW1209.SYS` `751acd5a343869efdde463a2f7c69ba9783e810231227823278acb762d759ea7`, `WKW120.SYS` `cb1ece141657196cbe3095b8fa8cf0cd4f526bc75f13b0341333b8b4368d762f`, `WKN51.VXD` `a69311e4142e3d2b5ddee22a1133c696bf7f6bbd8435701c915091f0dfa6ae7a`, `WINWDM.386` `9c7a93e479f6eba174cf3306cd0f14f1b7116f094ffa2e410a3f1b3296c9fb77` (not in the reading package). Package manifest (`SHA256SUMS`) `494788f3683de5052bb76c811290032e196979cedeb91d54c359eccd9359d3d8`, reading wrapper `4e3a3bc1e2e08dbee7cec93444e9ef15d56f5bbe5dd3c17c9d7e2f37f0d739eb`, reading script `fb669881fbb3ef2ed349508f07fd3badb1399d8625d4efe86e958fa589e99f3a`. The driver sources of the 98 family are those of the readings above; the merge brought in v1.3's changes to the other drivers.

**Import check for build `7c907b8b6`.** `check-imports-final.log` records exit 0. Strict allowlist comparison covered 94 images with 0 failures. Import parsing and reporting covered the other 497 images with 0 failures.

| Job | System | Option | Reading | Result SHA-256 | Debug log SHA-256 |
| --- | --- | --- | --- | --- | --- |
| `wwapprox3-r20-98fe-core` | 98 FE | on | one start from a cold boot; `rm`, `mc`, `si`, `sd` started, problem 0, `failures=0`; `WKW120: image read through the VxD (98 first edition)` and `WKW120: AVStream target DriverEntry completed`; the desktop at the end shows no dialog | `2a9c77302b1d5d17b19e8d03e62e68340a493917ffd91a823a1474f1e506738e` | `a3084ba825e6f1025068862683142c650c829e811cbe5dc6b1497df413b398a4` |
| `wwapprox3-r20-98fe-boot2` | 98 FE | on | the same four probes started, `failures=0`, on the second boot (`run2`): `AVStream target DriverEntry completed` with no `image read through the VxD` line (the early route); the first boot's log has the line | `c8011ecfc8de57d684abe9810f0570a2cad133fbfa71f0c074a8fbcfcad11d23` | first boot `a3084ba825e6f1025068862683142c650c829e811cbe5dc6b1497df413b398a4`, second `4e2dea98be39782bfb139dc0eee7517b57468ec904bfbc927f86b9d829a069c7` |
| `wwapprox3-r20-98se-core` | 98 SE | on | one start; `r9`, `lk`, `rm`, `mc`, `si`, `sd` all started, problem 0, `failures=0` | `19ac3221ccd5f35c1a647c70813854eb959682cf8b37aa07187cecfee84bb5d9` | `648651a48a9fa61a519ddff80304edc3e5c71f9f6cfddc599548d691d49c960d` |
| `wwapprox3-r20-me-core` | Me | on | as 98 SE | `daf43804825449ad575dade10a9eb38bb9275daaeb79a0c745a97f5d6c123b16` | `a119a4ccab9f9adf8b652b617944f38b7d8236994d12af921dd46de60562f3cb` |
| `wwapprox3-r20-98se-optoff` | 98 SE | off | `r9` and `lk` started, `failures=0`; the reservation probe refused at load (problem 2) with the option-only names logged as `WKW120: refusing <name>`; the job's exit status 1 follows from the refused probe; the rig restarted once (the result file is of the second run) | `b11735f58a6eb96babc2196c072e68cd1d29f165bc7b3fedbd1aef28172acd56` | `e88a9ab05b222146cf89b4f69202c9aef0ca877dc2ef7282f6ee237fee5df3cd` |

The readings are as the readings of the previous images: 98 FE (cold boot and second boot), 98 SE and Me with the option on, and 98 SE with it off, as expected. The final screen of the 98 FE, 98 SE and Me core legs shows the desktop with no dialog. Each row is one QEMU run. The two 98 FE first-boot debug logs are byte-identical (SHA-256 begins `a3084ba8`).

### Bridge version 4 and Windows 2000 adoption in QEMU

The earlier jobs (`r21b` and `r21c`) used build `7c907b8b6`.
Job `wwapprox3-r21d-98se-core-fold` used images from the v1.3 merge
(`80ddc4ecd`) plus the `hbus_remove_test` commit `f4f49fe29`.
Each row records one QEMU job. The option-on 98-family jobs checked the
bridge and AVStream driver start. The Windows 2000 jobs exercised six
services adopted through `WKW120L.SYS` with `WKW120.SYS`.

| Job | Guest | Machine | Exit | Verdict | `result.json` SHA-256 (debug log where said) |
| --- | --- | --- | --- | --- | --- |
| `wwapprox3-r21b-98fe-core` | Windows 98 FE | Box 3 | 0 | PASS, 4/4 probes, one VxD image read and one AVStream DriverEntry completion | `2a9c77302b1d5d17b19e8d03e62e68340a493917ffd91a823a1474f1e506738e` |
| `wwapprox3-r21b-98se-core` | Windows 98 SE | Box 2 | 0 | PASS, 6/6 probes, zero VxD image reads and one AVStream DriverEntry completion | `19ac3221ccd5f35c1a647c70813854eb959682cf8b37aa07187cecfee84bb5d9` |
| `wwapprox3-r21b-me-core` | Windows Me | Box 3 | 0 | PASS, 6/6 probes, zero VxD image reads and one AVStream DriverEntry completion | `f92d67b358596147b33670a2cd726562a2acf3bd83033311aa035a7b1e784f6c` |
| `wwapprox3-r21b-98se-optoff` | Windows 98 SE | Box 2 | 1 | PASS for the native option-off control. `r9` and `lk` passed. The expected `rm` reservation-probe refusal (problem 2, status `088006a5`) caused the rig's exit 1. | `b11735f58a6eb96babc2196c072e68cd1d29f165bc7b3fedbd1aef28172acd56` |
| `wwapprox3-r21c-98fe-boot2` | Windows 98 FE | Box 3 | 0 | PASS, 4/4 probes on the second boot. The first boot logged one VxD image read and the second logged zero. AVStream DriverEntry completed on both. | `6bc6c3c336ba22d7b176417f8844acc34d9aa50de5c8d15d54333856a93c7364` |
| `wwapprox3-r21c-w2k-rtm-adopt` | Windows 2000 RTM | Box 3 | 0 | PASS, six adopted services returned 0, six probes reported `failures=0`, and `DONE.TXT` reported PASS | `fd8e08c259791dfa6f96e60a54a3f495bca7691f71c44ee37a542db08bfadb6e` (debug log; no result.json fetched) |
| `wwapprox3-r21c-w2k-sp4-adopt` | Windows 2000 SP4 | Box 3 | 0 | PASS, six adopted services returned 0, six probes reported `failures=0`, and `DONE.TXT` reported PASS | `ad977226389e03c2a79487302aca34409d2caf19ad97b7cb93a398516a8b902a` (debug log; no result.json fetched) |
| `wwapprox3-r21d-98se-core-fold` | Windows 98 SE | Box 3 | 0 | PASS, 6/6 probes, zero VxD image reads and one AVStream DriverEntry completion | `9a4f767f3404ebdcb0c3df34e3993f527f9419a0f2119f53ba4f2fe34b0058cd` |

The two attempts of job `wwapprox3-r21b-98se-optoff` (`run1` and `run2`)
have byte-identical debug logs with the same 67 `WKW120.VXD` export
publication refusals. The 98 SE option-off load census of kit drivers and
the option-off guest reading of owned bindings in the WINWDM VMM PE loader
remain unread. The native control used NTKERN.

## Range lists: 95, NT 3.1 to 4.0, the 98 family and Windows XP SP3

`src/qa/wwrng.c` calls the eleven range-list names (all but `RtlMergeRangeLists`): 40 checks of status and output, the conflict callback (stdcall) with a stack-balance check, the inversion of an empty list (success, the destination left empty: record [0109](../design/0109-wdm-120-98-family-exact-bindings.md) section 7), and seven notes: four of statuses and calls (a blocked search, a copy into a non-empty list, a stale iterator, the callback's call count) and three of flags (`RTL_RANGE_SHARED` 1, `RTL_RANGE_CONFLICT` 2): of two overlapping shared ranges after a third range is added with `RTL_RANGE_LIST_ADD_IF_CONFLICT` over the second only, and of the second after the third is deleted. On 95 the names are `WINWDM.386`'s, on NT 3.1 to 4.0 `WDMHOST.SYS`'s, on the 98 family the supplement's, and on Windows XP SP3 the system's own (the reference, read with the probe built `--e9`).

The providers and probes of these readings are built with MSVC 6.0 and the 2000 DDK from the tree that adds the empty-list case (`src/installer/build_msvc.py` groups `vmm`, `host`, `w120` and `wkw120vxd`; the probe by `src/qa/wwrngbuild.py`): `WINWDM.386` `aefef6e08a8d60e2dfeb0a0a5d7a6279aed715252ec971fbe5807a0cbd9641b0`, `WDMHOST.SYS` `29829cf4273b3b282e21dd4e1919d56650286fc01abf4836b338ac2ec504423c` (with `HOSTCTL.EXE` `3e9a77faacd7d2268dfbcc4d9c2a2397828b6106630cdebdc5e3a5c3135f5cb5`), `WKW120.SYS` `af075cfb1a5017f271ed99d377238aa3a054462bb53262f5daaa6203f473a59e` with `WKW120.VXD` `46b8823dad9ebc0ad61b6bc6253815a6f910a80484e38fb25a0ecea2b1532070` and `WKW1209.SYS` `0bdda7697dcdaf10c3d4073edccce56e9dc5094ade5c79bda3727b25c7c3b385` (both unchanged); `WWRNG.SYS` `4633f3384a50e4660218606d7c02ca563d295855801ed874af66e1ffa82f3b7b` (lines through `DbgPrint`), `WWRNG.SYS` built `--e9` `35f2fc3cdfc78de563056a863af5408134f20d3a23b15913a9c417e25151e369` (XP), `WWE9RNGX.SYS` `244f29619215a516d94090469659f885260595ed67ff737b549f569b0e225d47` (98 family).

| Job | System | Provider | Result | Log SHA-256 |
| --- | --- | --- | --- | --- |
| `wwx98-rng-xp-i1` | Windows XP SP3 | the system's (base image `533887683b6f368cfb6fe5a198b305a6d709ec97f5d3e524ccdffbab01ad236d`) | 40 checks, 0 failures | `93427157c0c8f2fb0007e175c03327cbd7ac51030776376165b87c6758c272e2` |
| `wwx98-rng-rtm-i1` | 95 RTM | `WINWDM.386` | 40, 0 | `1ce37cc14bde768f07bf8fa82d69f0d83e3af5049d998cb31e966fdb86e189c8` |
| `wwx98-rng-osr2-i1` | 95 OSR2 | `WINWDM.386` | 40, 0 | `f1ff316f1cd7a918446fbbaccd930e77fac577fcc4dff86e9be95faf09c39b68` |
| `wwx98-rng-nt31-i1` | NT 3.1 | `WDMHOST.SYS` | 40, 0 | `47c37e9880c25e13e0eeecc5c57ad6a84e8e1e94963a2f8c5f12b72244975108` |
| `wwx98-rng-nt35b-i1` | NT 3.5 | `WDMHOST.SYS` | 40, 0 | `3129f5ae409e643faed094df3d7d5a971441235f4902d0fce01b574715b25a6b` |
| `wwx98-rng-nt351-i1` | NT 3.51 | `WDMHOST.SYS` | 40, 0 | `e230b5b7f1810ae8684a03a9f184627a17b9892de5125a02f45744ce57777aba` |
| `wwx98-rng-nt40-i1` | NT 4.0 | `WDMHOST.SYS` | 40, 0 | `b89726cc990257eb46337dad594af15c2c3ecd7da3b5aa312bc98eed2076066f` |
| `wwx98-98fe-gh-i1` | 98 FE | the supplement | 40, 0 | `55db1641f7eab8e17120f7c7e4d79d74b69c2ea3877268fb3b5eec0df00f321b` |
| `wwx98-98se-gh-i1` | 98 SE | the supplement | 40, 0 | `80cc22675f50eade49edd261bfdcf089c3e11e117652bc3e18c32e9ab4b81dcf` |
| `wwx98-me-gh-i1` | Me | the supplement | 40, 0 | `bcbb6c6bf896bfa382c0ade43c815f624038004969ffa99d4cbeb9a39c52d9e4` |
| `rangecr2-rng-rtm-a1` | 95 RTM | `WINWDM.386` with the clean-room `vxd_range.c` | 40, 0 | `51f3daec8969ccd45a99614c6af23e636bfa00c3ceaf48fa28b57fe4414e6764` |
| `rangecr2-rng-osr2-a1` | 95 OSR2 | `WINWDM.386` with the clean-room `vxd_range.c` | 40, 0 | `fa83f8587a3b9b8a1be28eaa909ff38b31ce01af04ebf4e659f4b3abcedf8170` |

On every system the 47 lines (40 checks and seven notes) are the same as Windows XP SP3's, line for line: the statuses (`STATUS_RANGE_LIST_CONFLICT` 0xC0000282, `STATUS_INVALID_PARAMETER` 0xC000000D, `STATUS_NO_MORE_ENTRIES` 0x8000001A, `STATUS_RANGE_NOT_FOUND` 0xC000028C, `STATUS_UNSUCCESSFUL` 0xC0000001), the empty-list inversion (status 0, the destination empty), four callback calls, and the flags: after the conflicting add the first shared range 1 and the second 3 (shared and conflict), the second 1 again after the conflicting range is deleted. The 95 and NT readings use `WWRNG.SYS` with lines through `DbgPrint` (95: WINWDM's debug console; NT: the host's log), the 98 family `WWE9RNGX.SYS` from the same source. The earlier readings of the probe without the empty-list case (39 checks, the same on all ten systems: jobs `wwx98-rng-xp-h1`, `-rtm-h1`, `-osr2-g1`, `-nt31-h1`, `-nt35-h1`, `-nt351-g1`, `-nt40-g1` and `wwx98-{98fe,98se,me}-gh-g2`) are superseded by these. `RtlMergeRangeLists` is not provided and not read.

The 95 range-list provider was then rewritten clean-room (`src/kernel/vxd_range.c`, record [0094](../design/0094-win95-dispatch-stall-and-mappings.md#range-lists)), so the `wwx98-rng-rtm-i1` and `wwx98-rng-osr2-i1` rows above read the replaced implementation. The rewrite's readings are the two `rangecr2-rng-*-a1` rows: `WINWDM.386` `ba489145aa084496cc46fc2d79c3ac39d488279fcdfe7a147d513207e5cebe1e` (the vmm group built with MSVC 6.0 from the rewrite), the same `WWRNG.SYS` `4633f3384a50e4660218606d7c02ca563d295855801ed874af66e1ffa82f3b7b` (rebuilt byte for byte) and `BOOT98SE.IMG` `a003128d5d926cd06263a0459ceb6eb6b63bd2d33b9249a740f26651b6df75b9`. On both, `RESULT checks=40 failures=0` and the 47 lines are the same as `wwx98-rng-xp-i1`'s, line for line. A later change to the rewrite (record 0094, deviation 2) is only on a path the probe's routine does not reach, since the routine never changes the list.

The same 98-family jobs also loaded `WWE9RNG.SYS` (`src/qa/wwe9rng.c`, with its empty-list inversion check; `fb397cd2c64156a376699bfd2937136e4f84203ca3a6044837b64189a3553c44`): started, `failures=0` on all three. Group c was read again on 98 SE on this supplement (`wwx98-98se-gc-i1`: asirp, attsf, cond, rng, verif, zon; as expected; log `4a52c93d74fbd59b80fd31184c4438c2a8394318b3e87c652397a204872e32c2`), its `rng` the older `WWXPRNG.SYS` as in the full round.

## `KeAcquireSpinLockRaiseToSynch` published on 98 FE

The supplement then published the name to every driver on 98 FE (record [0109](../design/0109-wdm-120-98-family-exact-bindings.md) section 3.2). Built from the same tree with the registration flag of that one name cleared: `WKW120.VXD` `653423fec95b7aa778a181a6de8f2c90123acf075b0ec5036572a664ab89bd15` (`WKW120.SYS` `af075cfb1a5017f271ed99d377238aa3a054462bb53262f5daaa6203f473a59e` and `WKW1209.SYS` unchanged); probe `WWE9A1NT.SYS` `5ae2375ee49d9c42feff61da913f299de2f11fe7b6ab21e993b426dfa45718b3`, which now accepts either level and logs the one it was bound to.

| Job | System | Probes | Reading | Log SHA-256 |
| --- | --- | --- | --- | --- |
| `wwx98-98fe-ga-j1` | 98 FE | a1, a1nt, crit, ftag, mtx, mtxlk | as expected; `WWE9A1NT` loads and binds level 2, delay status 0x102 | `01ced045646e35fa7a7329344ec63fb92261c83ec39e05876ed02db910b401d8` |
| `wwx98-98se-ga-j1` | 98 SE | a1, a1nt, crit, ftag, mtx, mtxlk | as expected; `WWE9A1NT` binds the native level 28, delay 0x102 | `8eff42b20776666483b37060b01c592f3f482ca532cfa75324e2e7107e66a8d2` |
| `wwx98-me-ga-j1` | Me | a1, a1nt, crit, ftag, mtx, mtxlk | as expected; `WWE9A1NT` binds 28, delay 0x102 | `20d6dc6179c9ecd698452eca5d6ca65066935a6c11407efdcc844cfc1bef5e91` |
| `wwx98-98se-gc-j1` | 98 SE | asirp, attsf, cond, rng, verif, zon | as expected (regression) | `a34c9c4f824535e4c4eb8656e1d8db34e1ffc077dfe36b10a663750cb0ed27cd` |

On 98 FE the HAL has no export for the name, so before this change the `WWE9A1NT` load was refused. Now a driver loaded the native way, importing the name from the HAL, loads and its acquire raises to `DISPATCH_LEVEL` (2), returns the old level 0 and restores it on release: exact. The probe cannot know its system, so the judge compares the logged level: 2 on FE, 28 on SE and Me, each on both of the probe's loads. On SE and Me the registration of the name is unchanged by the detection (the native export is present), so those two keep the native level 28 and the delay's 0x102.

## Target change, ejection, shared wait and the region composites

The readings of record [0109](../design/0109-wdm-120-98-family-exact-bindings.md) sections 6.1 to 6.4: `IoReportTargetDeviceChangeAsynchronous` supplied only with the option, `IoRequestDeviceEject` native on 98 SE and Me and refused on 98 FE, `ExAcquireSharedWaitForExclusive` refused, the critical-region pair unchanged on a matching FE, and the routine lookup. Each table row records one QEMU run on a private overlay. `WKW120.SYS` and the original `WKW120.VXD` were built from `5d042553` with MSVC 6.0 and the 2000 DDK using `src/installer/build_msvc.py` (groups `w120` and `wkw120vxd`). The probes were built with `src/qa/wwe9build.py`. The two option-on reruns used `WKW120.VXD` rebuilt from `ba83cad5`:

| File | SHA-256 |
| --- | --- |
| `WKW120.SYS` | `49fc02dae847341cf63e27b6535e8a98af7985a021e408716d42a82f2dc2c88c` |
| `WKW120.VXD` | `a26852ffd020bfe0d169006d6433b863a24dcddf2573eb40101d747dba8d4428` (r1 jobs); `94836b7bd0c3f501351ee208a6ecd85b50e52426e1b927c0a187a6fb9a0e4f8b` (r2 jobs) |
| `WKW1209.SYS` | `0bdda7697dcdaf10c3d4073edccce56e9dc5094ade5c79bda3727b25c7c3b385` |
| `WWE9R01.SYS` | `a6d8ee4d6526264741c7b83d0667ef58d265e7054be48978a9d9bc303330060e` |
| `WWE9EJECT.SYS` | `f7a0c8a6a9cafdafb2ebac14c681cc38ea8c17be6549ff33d2cf60e64d0785ac` |
| `WWE9SHWX.SYS` | `2933ca3b617b8cbac9ca2badff7ec43301f10bf6cfc70a577db60d3fa0763310` |
| `WWE9CRITFE.SYS` | `8956629e289ab4fe18aa076f283d46c36f3a72aec5da670fdaf0e0fc8d8d063c` |
| `WWE9MTXLK.SYS` | `e75720865abf63cf84911e7ff7b53b66a70bc451a0ba957366fed35b376a0297` |

Each job loads the five probes (eject, shwx, critfe, mtxlk, r01) with the option off or on and judges each against the expectation `wwe9build.py` writes for that system and option.

| Job | System | Option | Verdict | Log SHA-256 |
| --- | --- | --- | --- | --- |
| `ww98names-98fe-off-r1` | 98 FE | off | as expected (5 of 5) | `9fb314468c3f00aaf816d7c8e069a530676990c90bf88be277aea11737cb2f92` |
| `ww98names-98fe-on-r1` | 98 FE | on | as expected (5 of 5) | `d3ea5a04f562af1860bbe88ba10d2a5c80602fabc79afa15e65a033d4e797bad` |
| `ww98names-98se-off-r1` | 98 SE | off | as expected (5 of 5) | `8e07f171b92a2d3da4c2f550dd31192b08d770dc859edff018e36c65187b4242` |
| `ww98names-98se-on-r1` | 98 SE | on | as expected (5 of 5) | `5e3ab792ad53ce30e2b66a122db0674075e522c232d66cb6bc01b602bb4c241b` |
| `ww98names-me-off-r1` | Me | off | as expected (5 of 5) | `185342f3b8cfe1b8e322d9b9c0bc7b1a631b57ddb22317777ccff950baa495d0` |
| `ww98names-me-on-r1` | Me | on | as expected (5 of 5) | `b269c2bb80d9779d8ba8dc37d67b39a27642b6d4b07f6ff1536ea437e0618572` |
| `ww98names-98se-on-r2` | 98 SE | on | as expected (5 of 5) | `5b89977393e88500d96d4c85c380a392311714ddd8f31994c1ac872b913be861` |
| `ww98names-me-on-r2` | Me | on | as expected (5 of 5) | `403f566fbc047b9768a5d386a1947ba133db6e6d7a0f0f4b515a1a0a82e39f03` |

The `-r2` jobs reran the 98 SE and Me option-on legs after `WKW120.VXD` was rebuilt (`WKW120.SYS`, `WKW1209.SYS` and the five probes unchanged, the staged folder sha256-identical on both machines that ran them). Every probe came out as in r1: `eject`, `critfe`, `mtxlk` and `r01` loaded with `failures=0` (devnode problem 0, started), `shwx` refused (problem 2, no output).

What was read:

- `WWE9R01` (`IoReportTargetDeviceChangeAsynchronous`): with the option off the load is refused on all three (devnode problem 2, no output). With the option on it loads on all three, and in `AddDevice`, for its own PDO, reads `STATUS_INVALID_DEVICE_REQUEST` for the three removal GUIDs, a size below the fixed part and a name offset past the end of the notification, `STATUS_NOT_SUPPORTED` for a non-NULL callback, and `STATUS_PENDING` for a custom notification with no callback at `DISPATCH_LEVEL`; its ten checks ok, `failures=0`.
- `WWE9EJECT` (`IoRequestDeviceEject`, import only): refused on 98 FE with either option; loads with `failures=0` on 98 SE and Me with either option, bound to the system's own export. No eject is requested: the root devnode has no eject hardware.
- `WWE9SHWX` (`ExAcquireSharedWaitForExclusive`, import only): refused on all three with either option.
- `WWE9CRITFE` (the critical-region pair): loads with `failures=0` on all three systems with either setting. On FE the guest's `NTKERN.VXD` matched the fingerprint. Publication of the 6.00 composites with a matching pair and withholding on an unmatched FE were checked in host tests (record 0109, section 6.4).
- `WWE9MTXLK` (the routine lookup): loads with `failures=0` on all three with either option.

Not read in a guest: a callback of `IoReportTargetDeviceChangeAsynchronous` (refused with a non-NULL callback, host-tested), the delivery of the custom notification to a native subscriber (class C, record 0109 section 6.1), a hardware eject, and the 6.00 composites themselves.
