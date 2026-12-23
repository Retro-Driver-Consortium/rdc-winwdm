# WDM 6.00 on NT 3.1 to 4.0 under WDMHOST.SYS: emulator readings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Draft record of what was read for design record 0086, sections 3 and 8 (task 1.12-R). Every reading is a single QEMU emulator reading (TCG, one processor, QEMU's `pci-testdev` attached as the test driver's device), on a read-only overlay of the lane's NT base image, through the shared guest queue. Nothing here was read on real hardware. What was not read is listed in section 5.

## 1. What was run

One host start per level, each on a fresh overlay, because the host reads `WdmApproximate` once and cannot be unloaded and started again in one boot (a first attempt that tried three levels in one boot read the first level three times and is not counted). Each start: `HOSTCTL install wkw600t WKW600T.SYS "PCI\VEN_1B36&DEV_0005"` (which registers the host and the test driver), `HOSTCTL wdm120 on` or `600` for the 1.20 and 6.00 levels, `HOSTCTL start`, eight seconds, `HOSTCTL selftest`, `HOSTCTL wdm120` (the level the host says it implements), `HOSTCTL log`. `WKW600T.SYS` (`src/qa/wkw600t.c`) is an ordinary WDM driver that imports every name of the 6.00 table (and the 1.20 approximation names), calls each with real arguments and prints one `WKW600T: PASS` or `FAIL` line per check, then `WKW600T: N checks, M failed`.

## 2. Readings

These are the final readings, taken after the fixes of the first independent review of the lane (design record 0086, section 3.5: names no longer supplied, APC-safe locks, rundown holds, full-reference interface keys). They were run on the second machine of the shared queue.

| System | Level | Job id | Host says | Test driver | Host self-test |
|---|---|---|---|---|---|
| NT 4.0 | default | wdm6nt3-nt40-default-3 | 1.10 | refused, 50 unresolved names logged | 33 ok |
| NT 4.0 | 1.20 | wdm6nt3-nt40-on-3 | 1.20 | refused, 45 unresolved | 33 ok |
| NT 4.0 | 6.00 | wdm6nt3-nt40-600-3 | 6.00 | loaded, 63 checks, 0 failed | 51 ok |
| NT 3.51 | default | wdm6nt3-nt351-default-3 | 1.10 | refused, 50 unresolved names logged | 33 ok |
| NT 3.51 | 1.20 | wdm6nt3-nt351-on-3 | 1.20 | refused, 46 unresolved | 33 ok |
| NT 3.51 | 6.00 | wdm6nt3-nt351-600-3 | 6.00 | loaded, 63 checks, 0 failed | 51 ok |
| NT 3.50 | default | wdm6nt3-nt35b-default-3 | 1.10 | refused, 50 unresolved names logged | 33 ok |
| NT 3.50 | 1.20 | wdm6nt3-nt35b-on-3 | 1.20 | refused, 46 unresolved | 33 ok |
| NT 3.50 | 6.00 | wdm6nt3-nt35b-600-3 | 6.00 | loaded, 63 checks, 0 failed | 51 ok |
| NT 3.1 | default | wdm6nt3-nt31-default-3 | 1.10 | refused, 50 unresolved names logged | 33 ok |
| NT 3.1 | 1.20 | wdm6nt3-nt31-on-3 | 1.20 | refused, 46 unresolved | 33 ok |
| NT 3.1 | 6.00 | wdm6nt3-nt31-600-3 | 6.00 | loaded, 63 checks, 0 failed | 51 ok |

In every run the host's self-test reports one failure, `IoGetDeviceInterfaces(KSCATEGORY_AUDIO)`, which needs an audio device the guests do not have; it is the same single failure at every level and is not a 6.00 result. The 6.00 runs add 18 passing self-test checks. "Host self-test" counts the lines ending in ` ok`. The test driver's check count is 63 on all four systems: the names that the fixes withhold on these kernels (guarded mutex and regions, the two I/O priority hints, `ObDereferenceObjectDeferDelete`) are checked by the driver as absent, and `KeFlushQueuedDpcs` is checked present (one processor); `IoTryQueueWorkItem` is checked to answer FALSE without queuing.

The default and 1.20 runs show that the default is unchanged (the test driver is refused naming the first missing name, as design record 0086, section 3 says) and that 1.20 supplies only its own names.

An earlier round with the same sources before the last change (ids `wdm6nt2-<system>-<level>-1` of the previous lane, `WDMHOST.SYS` `7025dbc05d288caf45cccd2f9dc783eca4066eb433f158006e3b3808e6d3cc34`) read the same on NT 3.50, 3.51 and 4.0, and on NT 3.1 read 59 checks, 0 failed, because the property names were withheld there: the project's NT 3.1 kernel (retail, stamp `2c921d20`, checksum `000c519c`) was not in the host's table of kernels whose thread APC-disable count is known (`src/host/hio120.c`). That kernel's file was read from the guest image, and its row is now in the table (`docs/testing/wdm-120-s4.md`).

## 3. Package hashes

All twelve runs of section 2 used `WDMHOST.SYS` `99793f14fe605db01971b847d1c737121106c84542e4e10c553608ae22c00df8`, `HOSTCTL.EXE` `f9df05d14e7a9aad2b5113cf3ebfbdaa78423d176ec26f748453ab270b78fcb7` and `WKW600T.SYS` `3558a21e925809658fcf622a9cb19b33d0e22ca9ac4563ae7bf1cf3a463f6beb` (the guest queue's wrapper printed each file's hash into every job's log; the copies read back from the guests' floppies match). Built by `build_msvc.py host wkw600test w32` with MSVC 6.0; `scripts/check-imports.py` passes both drivers (`WDMHOST.SYS` 120 imports, `WKW600T.SYS` 77). Base images: the `nt31`, `nt35b`, `nt351` and `nt40` bases of the shared queue.

## 3a. Readings after the second review's fixes

The twelve readings of section 2 were retaken after the second review's fixes (ids `wdm6nt3-<system>-<level>-3`; an earlier round `-2` on `WDMHOST.SYS` `3a8c1f4feb07ecd57329177e14fe0ec8c76a74d7fac9e8400a6935bbf376a8c8` read the same; a round `-1` on `99004b49c8c06e4b8480a8abc9927d42ce1899e1c024d844d867641bd0e2e93b` found that `RtlGetVersion` answered `STATUS_NOT_SUPPORTED` (and with it `PriorityHintExports` failed, 3 failures) on NT 3.50, 3.51 and 3.1 at 6.00, because the first fix of finding 4 asked only the kernel for `PsGetVersion`, which those systems do not export; the host now asks the kernel first and its own routine second, and the NT 4.0 reading of that round already passed). All twelve are as section 2 reads: 63 checks, 0 failed at 6.00; default and 1.20 refuse as before; self-test 33 ok and 51 ok. `WDMHOST.SYS` `99793f14fe605db01971b847d1c737121106c84542e4e10c553608ae22c00df8`, `HOSTCTL.EXE` and `WKW600T.SYS` as above.

Multiprocessor affinity (finding 1): inconclusive, host-tested only. `AFFPROBE.EXE` (`src/qa/affprobe.c`) restricts its process to processor 0 and asks the `WK_AFFPROBE` build of the test driver (`WKW600T.SYS` `53ec442f92bf6047aeade58b44e099717b92ff6a6c1cde64b8c55b9ffb285948`, not part of the default image) to run the hosted `KeSetSystemAffinityThreadEx` with a mask outside the process, then the revert. NT 4.0 with its multiprocessor kernel (`ntkrnlmp.exe`, stamp `3255a937`) and `halmps.dll` booted through a boot.ini entry (`/kernel` and `/hal`), QEMU `-cpu pentium3 -smp 2`: job `wdm6nt3-smprun3-1` printed `SURVIVED`, but the guest had ONE active processor (system mask 1; the HAL did not start the second), and with one active processor the host returns before any setter runs (`WhAffinityChange`, `active == 1`), so the reading exercised none of the fix. The control with the host of `49b2e61d` (`wdm6nt3-smpctl1-1`) survived too, so the pair does not discriminate. The retries (`wdm6nt3-smprun4-1`, `wdm6nt3-smpctl2-1`) timed out with no result. The affinity fix (the System-thread-only `KeSetAffinityThread` gate, the saved original mask, the failed-set record and the revert) is therefore verified by host tests only (`src/qa/haffinity_test.c`); the reading on a two-processor NT 4.0 base is owed (section 5). This paragraph describes the earlier host; the two-processor reading on the final host is section 3b.

## 3b. Readings after the third review's fixes, and the two-processor reading

Host `WDMHOST.SYS` `59d7373f419807f10c523d6f3fd29f7ca9945f2887c17d6c75103a4f87ce39d7`, `HOSTCTL.EXE` `f9df05d14e7a9aad2b5113cf3ebfbdaa78423d176ec26f748453ab270b78fcb7`, default `WKW600T.SYS` `3558a21e925809658fcf622a9cb19b33d0e22ca9ac4563ae7bf1cf3a463f6beb`, the affinity-probe build of `WKW600T.SYS` (`WK_AFFPROBE`) `53ec442f92bf6047aeade58b44e099717b92ff6a6c1cde64b8c55b9ffb285948`, `AFFPROBE.EXE` `7c66894be9c1cc610389b4667f1a4e1caff458ad2fa779396025aa70993d9658` (it now exits 5, `NOT-TWO-CPUS`, unless the system mask has two bits). The twelve readings of section 2 were taken again on this host (ids `wdm6nt7-<nt40|nt351|nt35b|nt31>-<default|on|600>-1`, package `pkg8`): every one exited 0, and at 6.00 the probe printed `63 checks, 0 failed` on all four systems; the one `selftest` failure line is the same `IoGetDeviceInterfaces(KSCATEGORY_AUDIO)` line the earlier rounds show (the guest has no audio interface).

The two-processor reading, base `nt40-mps2.img` (SHA-256 `8a5771ce3a7472404ccadfb726588071d57271f11bc05241b6a2202c2487048b`, overlay only), NT 4.0 build 1381 with `ntkrnlmp.exe` (884,928 bytes), QEMU `-cpu pentium -smp 2,sockets=2,cores=1,threads=1`, `NUMBER_OF_PROCESSORS` 2, system mask 3:

- New host, id `wdm6nt7-mpnew-1`, exit 0. `AFFPROBE 2 1` (user thread, process restricted to processor 0, mask 2 outside it): `SURVIVED`, previous 0, no rebinding, and the host log says `no exact thread affinity setter for this call (IRQL 0, mask 2)`. `AFFPROBE 3` and `AFFPROBE 2` (process mask 3, user thread): refused too, previous 0, and the host log carries its refusal line once per boot (the line is logged once, so the later calls add no line; the thread ran on processor 1 in the second call by the scheduler's choice, not by a bind). The test driver's own `DriverEntry` check in the System thread (`WKW600T`, not the host) bound to the processor the thread was already on and passed, and the log shows no refusal line before `AFFPROBE 2 1`, which is an inference that the call was not refused; that check could not tell a bind from a refusal, the previous mask was not printed and the restore was not observed, so this reading does not read a System-thread move to the other processor (section 3c does). `63 checks, 0 failed`.
- Old host (`a63f0570...`, the host of the earlier fix), id `wdm6nt7-mpold-1`: the guest stopped with `STOP: 0x00000003 INVALID_AFFINITY_SET` at `AFFPROBE 2 1` (screenshot kept with the run's evidence), as the review predicted. The pair therefore discriminates.

Still not read: the System-thread set at `APC_LEVEL` or `DISPATCH_LEVEL` (the deferred migration of `KeSetAffinityThread`), the 33-thread slot exhaustion and a refused final revert; these are host-tested only. Notification callbacks racing a driver unload and interface registration with a failing registry write are host-tested only as well.


## 3c. Readings after the fourth review's fixes, with a System-thread move to the other processor

Host `WDMHOST.SYS` `6bfce94a8a2b238ae7dd6596242d53c824ecb2d75944ce098bc16ec6bee49051`, `HOSTCTL.EXE` `c27a09b4bd268454943aa25aba0b1e97ef3346a5faf7c63d64dc51ba01886029`, default `WKW600T.SYS` `3558a21e925809658fcf622a9cb19b33d0e22ca9ac4563ae7bf1cf3a463f6beb` (unchanged), the affinity-probe build of `WKW600T.SYS` `facca3af18f392841fb4c0be2db4ba5792657d596baa988a7e42af250dc2ca6b`, `AFFPROBE.EXE` `7c66894be9c1cc610389b4667f1a4e1caff458ad2fa779396025aa70993d9658` (unchanged); these supersede the host hashes of sections 2, 3a and 3b. Built with MSVC 6 (`build_msvc.py host wkw600test`, with `WK_AFFPROBE=1` for the probe image, and `build_w32.py` for `HOSTCTL.EXE`); `scripts/check-imports.py` passes for `WDMHOST.SYS` (120 imports), `WKW600T.SYS` (77) and `HOSTCTL.EXE` (59).

The twelve readings of section 2 were taken again (ids `wdm6nt8-<nt40|nt351|nt35b|nt31>-<default|on|600>-1`, package `pkg9`): every one exited 0 with the same host hash, default reported 1.10, `on` 1.20 and `600` 6.00, the four 6.00 runs printed `63 checks, 0 failed`, and the one `selftest` failure line is the `IoGetDeviceInterfaces(KSCATEGORY_AUDIO)` line of the earlier rounds.

The two-processor reading, same base and options as section 3b, id `wdm6nt8-mp-1` (package `pkgmp9`), exit 0, `NUMBER_OF_PROCESSORS` 2, system mask 3, `68 checks, 0 failed`. The probe build now also runs, from the System thread of `DriverEntry`, a move to the other processor: it reads the thread's affinity with `KeSetAffinityThread` (original `3`), binds with `KeSetSystemAffinityThreadEx` to the processor it is not on, and after `KeRevertToUserAffinityThreadEx` reads the affinity again. The line reads `WKW600T: AFFPROBE System original 3 other 1 previous 0 restored 3 cpu 1 bound 0`: the thread was on processor 1, was moved to processor 0 (mask `1`), the hosted call's previous mask is 0 for a first-level set as designed, and after the revert the real affinity was `3` again (not `1`). So the System-thread `KeSetAffinityThread` bind, the migration and the exact restore are read at `PASSIVE_LEVEL` on NT 4.0 with two processors. The three `AFFPROBE` user-thread calls were refused as in section 3b (previous 0, the thread unmoved or left to the scheduler, no bugcheck).

What these readings show of the fix commit: with the affinity set and revert at `DISPATCH_LEVEL`, the registration count against the owner, the interface lock and write order and the sized copy buffer in the host, the services return the results of section 2 on all four systems, and on two processors a System thread is moved and its affinity restored exactly. They do not read the cases those changes are for; the following are host-only. Not read (host-tested and source-checked only): a DPC interleaving the affinity set, a System-thread set at `APC_LEVEL` or `DISPATCH_LEVEL`, the 33-thread slot exhaustion, a refused final revert and the stale record after it, a registration made while a driver unloads, two registrations racing for an interface index, an AddReg value above 1 KB, and `HOSTCTL kmdf repair` (host-tested decision only; no guest run of the tool).

## 3d. Readings after the fifth review's fixes

Host `WDMHOST.SYS` `93786027afd008e7860b8ae075efd35cc172f9ae263c0ecfb59875f6d745d0d5`, `HOSTCTL.EXE` `59ebde717baf8500df7d84da7d0c2a1239035bd82bde17b842cd5304847dbcdb`, default `WKW600T.SYS` `c00c90b0711314073b11214ebd12dae9191b97eedc1e8453d2425f0902907b30` (its source is unchanged; rebuilt with the rest), the affinity-probe build of `WKW600T.SYS` `7d404f74b51786bf66eca2435e7b4c0ffedb5bd35206d9b7a49fb3d40466afd3`, `AFFPROBE.EXE` `7c66894be9c1cc610389b4667f1a4e1caff458ad2fa779396025aa70993d9658` (unchanged); these supersede the hashes of sections 2 to 3c. Built with MSVC 6 (`build_msvc.py host wkw600test`, with `WK_AFFPROBE=1` for the probe image, and `build_w32.py` for `HOSTCTL.EXE`); `scripts/check-imports.py` passes for `WDMHOST.SYS` (120 imports), the default `WKW600T.SYS` (77) and `HOSTCTL.EXE` (59). The probe image is not part of any package and has no list of its own; it adds `IoCreateSymbolicLink` and `RtlInitUnicodeString` to the default image's imports, both exported by all four systems.

The twelve readings of section 2 were taken again (ids `wdm6nt9-<nt40|nt351|nt35b|nt31>-<default|on|600>-1`, package `pkg10`): every one exited 0 with the hashes above (the wrapper printed them into each job's log and the copies read back from the guests' floppies match), default reported 1.10 and refused the test driver (`c000007a`, unresolved names logged), `on` reported 1.20 and refused it, `600` reported 6.00 and the test driver printed `63 checks, 0 failed` on all four systems; the self-test counted 33 ok at default and 1.20 and 51 ok at 6.00, with the one `IoGetDeviceInterfaces(KSCATEGORY_AUDIO)` failure line of the earlier rounds.

The two-processor reading, same base and options as section 3b, id `wdm6nt9-mp-1` (package `pkgmp10`), exit 0, `NUMBER_OF_PROCESSORS` 2, system mask 3, `68 checks, 0 failed`. The System-thread line reads `WKW600T: AFFPROBE System original 3 other 2 previous 0 restored 3 cpu 0 bound 1`: this time the thread started on processor 0 and was moved to processor 1, the other direction from section 3c, and its affinity was `3` again after the revert. The three `AFFPROBE` user-thread calls were refused as before (previous 0, the host's refusal line logged).

What these readings show of the fix commit: with the interface lock taken inside a critical region at every level, the registration admission against an unloading owner, the AddReg filter of the host's own interface values and the changed `HOSTCTL kmdf repair` in place, the services return the results of section 2 on all four systems and nothing else changed in the readings. They do not read the cases those changes are for; host-only (host tests and source checks): a kernel APC entering `IoGetDeviceInterfaces` on a thread that holds the interface lock, the same-thread re-entry refusal, a registration made during `DriverUnload` or in the gap before the driver is destroyed, an AddReg `Enabled` value, and `HOSTCTL kmdf repair` on a replaced key (no guest run of the tool).

## 3e. Regression readings after the integration with records 0096 to 0098 and 0107

Host `WDMHOST.SYS` `076a826ae6b77c4e887bd2c414e4ccbe34a68837eb21b3a8ea33dac68a39c7a0`, `HOSTCTL.EXE` `7fb446095c66b463303a5a74a39c8d9747edf0b6633ae4167c7d53d305b48da1`, default `WKW600T.SYS` `4607b299d2d7bb9fdd11bd87eeb7290a6d7d75809d63d7819fc06340e09159b0`; the host carries the NT 3.x audit of records 0096 to 0098 and 0107 (one System-process helper, one level computation with the import gates applied at every level, the XP version rules). Two of the twelve readings of section 2 were taken again on NT 4.0, same steps (ids `wwxntke-w6-nt40-default-2` and `wwxntke-w6-nt40-600-2`): both exited 0 with the hashes above printed into each job's log. Default reported 1.10 and refused the test driver (`c000007a`, unresolved names logged), and the self-test counted 33 ok; `600` reported 6.00, the test driver printed `63 checks, 0 failed` and the self-test counted 51 ok. Both had the one `IoGetDeviceInterfaces(KSCATEGORY_AUDIO)` failure line of the earlier rounds. These are the counts of section 3d. An earlier pair on the previous build (`WDMHOST.SYS` `5beff077ba116e17de4f6e20b61025023449dfe4da6327843fa0a7e33c2d6879`, ids `-1`) counted one ok fewer at each level, with the self-test line `resource free again FAILED`: its self-test released an executive resource with no owning thread, and it now passes the owning thread. The registry, version and lock services of the integrated host on all four systems are read in records 0098 and 0107 (WKKE2, jobs `wwxntke-<nt31|nt35b|nt351|nt40|nt40mp2>-k2-15`). NT 3.1, 3.50 and 3.51 were not read again with `WKW600T.SYS` on this host.

The pair was read again on the host with record 0098's System-process helper (`WDMHOST.SYS` `41aeb82aeb432a1df30c0f73425a5b56aedf2f66ad8434247c16fcfecef1116c`, same `HOSTCTL.EXE` and `WKW600T.SYS`; ids `wwxntke-w6-nt40-default-4` and `wwxntke-w6-nt40-600-4`): the same results and counts (default 1.10 with `c000007a` and 33 ok; `600` 6.00, `63 checks, 0 failed`, 51 ok; the one `KSCATEGORY_AUDIO` line). The WKKE2 readings of that host are jobs `wwxntke-<nt31|nt35b|nt351|nt40|nt40mp2>-k2-20`.

Read again on the host with the reserved shutdown thread of record 0098 (`WDMHOST.SYS` `61cea67faefbb5fa6ac646ae3d4d12f8e53ddc7d7a7727a0a57b555c555dfad8`, same `HOSTCTL.EXE` and `WKW600T.SYS`; ids `wwxntke-w6-nt40-default-5` and `wwxntke-w6-nt40-600-5`): the same results and counts (default 1.10 with `c000007a` and 33 ok; `600` 6.00, `63 checks, 0 failed`, 51 ok; the one `KSCATEGORY_AUDIO` line), and both guests restarted from the safe-to-turn-off box. The WKKE2 readings of that host are jobs `wwxntke-<nt31|nt35b|nt351|nt40|nt40mp2>-k2-21`.

Read again on the host whose KMDF lookup failure refuses the load (`WDMHOST.SYS` `873f4ba12cc89bb6cb52a2d2a1be482ba2d5a1ab12092216325c6e3bbf5b8237`, same `HOSTCTL.EXE` and `WKW600T.SYS`; ids `wwxntke-w6-nt40-default-6` and `wwxntke-w6-nt40-600-6`): the same results and counts (default 1.10 with `c000007a` and 33 ok; `600` 6.00, `63 checks, 0 failed`, 51 ok; the one `KSCATEGORY_AUDIO` line), and both guests restarted after Restart was pressed on the safe-to-turn-off box, matched on a fresh screendump before Enter (the first form of that rig: its log does not yet check that the guest ran before and after the screendump, and no form of it tells a reset just before Enter from the Restart; record 0098 lists which jobs used which form). The WKKE2 readings of that host are jobs `wwxntke-<nt31|nt35b|nt351|nt40|nt40mp2>-k2-22`.

Read again on the host that routes a KMDF library named through the active numbered control set (`WDMHOST.SYS` `c83cf3a75bd2ff4a75a9e2913cbef4ca6a13737467e79227bd84123c4256bb4f`, same `HOSTCTL.EXE`, default `WKW600T.SYS` `0c94698c11d6ac02c7a6ea4041b7b46085257e5cfb2c6a96531716c5d3a087b0`, rebuilt because it shares the host's service-path header; ids `wwxntke-w6-nt40-default-7-r6` and `wwxntke-w6-nt40-600-7-r6`): the same results and counts (default 1.10 with `c000007a` and 33 ok; `600` 6.00, `63 checks, 0 failed`, 51 ok; the one `KSCATEGORY_AUDIO` line). Both guests restarted from the safe-to-turn-off box on the rig of record 0098 that tells a guest reset from the Restart (QMP SHUTDOWN after the key, the Enter put and read by the guest, then the controller reset pulse, no triple fault, the stopped frame in the box's mode). The WKKE2 readings of that host are jobs `wwxntke-<nt31|nt35b|nt351|nt40|nt40mp2>-k2-25-r6`.

Read again on the host that reads a KMDF service path the way the system does and proves a numbered control set live by the `CurrentControlSet` link (`WDMHOST.SYS` `6697637873c8d66a11922382a8cbc0bc1b7fcc7dfbd274ac1844556d9a86b85e`, same `HOSTCTL.EXE`, `WKW600T.SYS` `8b4b61554d6e4aa82ebaa27c642f5cf8c7573738d589531aebdea1f2ae844045`, rebuilt for the shared header; ids `wwxntke-w6-nt40-default-7-r9` and `wwxntke-w6-nt40-600-7-r9`): the same results and counts (default 1.10 with `c000007a` and 33 ok; `600` 6.00, `63 checks, 0 failed`, 51 ok; the one `KSCATEGORY_AUDIO` line), both restarts proven on the same rig. The WKKE2 readings of that host are jobs `wwxntke-<nt31|nt35b|nt351|nt40|nt40mp2>-k2-25-r9`.

Read again on the host that routes the hosted `ZwLoadDriver` and `ZwUnloadDriver` by the key the path opens (record 0098; `WDMHOST.SYS` `f0ebeda9741b71f8a8b1a817b0a1037af5e28e256541ee2e1c96b00904ca4a7d`, same `HOSTCTL.EXE`, `WKW600T.SYS` `6f5a3567edbfedd9cbd8535adee68956ea52412e8f6fd88dd6333c7d232e2652`, which now also asks `ZwLoadDriver` for the host's own service through `ControlSet001` and `CurrentControlSet`; ids `wwxntke-w6-nt40-default-7-r10`, `wwxntke-w6-nt40-600-7-r10` and, on NT 3.1, `wwxntke-w6-nt31-600-1-r10`): default 1.10 with `c000007a` and 33 ok; `600` 6.00, `65 checks, 0 failed` (the two new checks: both loads answered `STATUS_IMAGE_ALREADY_LOADED`, `c000010e`, from the system), 51 ok, the one `KSCATEGORY_AUDIO` line; both restarts proven on the same rig. The same `WKW600T.SYS` under the previous host `6697637873c8d66a11922382a8cbc0bc1b7fcc7dfbd274ac1844556d9a86b85e` on NT 3.1 (id `wwxntke-w6-nt31-600-link-1`) failed the `ControlSet001` check with `c0000034` and the host line `KMDF service lookup failed (c0000034)`: NT 3.1 follows the `CurrentControlSet` link even when it is opened with `OBJ_OPENLINK` (record 0098). The WKKE2 readings of the new host are jobs `wwxntke-<nt31|nt35b|nt351|nt40|nt40mp2>-k2-25-r10`.

Read once more on the host before the native-fallback changes (`WDMHOST.SYS` `4e6699304f54b65d4df5b2bbd016da9e826f7d156a577f46bc4c5bfbcd44e584`, `HOSTCTL.EXE` `2fc162b2819ac502ee2f9c13387f1864aea7c5ac8aaeac50b4859a6e981dea04`, same `WKW600T.SYS` `6f5a3567edbfedd9cbd8535adee68956ea52412e8f6fd88dd6333c7d232e2652`; ids `wwxntke-nt31-k2-25-r13`, `wwxntke-nt40-k2-25-r13`, `wwxntke-w6-nt31-600-1-r13` and `wwxntke-w6-nt40-600-7-r13`): all four exited 0. The WKKE2 reading passed on NT 3.1 and on NT 4.0 (`cpus=1/1`, 62 pass lines, none failed); the `600` reading gave `65 checks, 0 failed` and 51 ok on both, with `SERVICELOAD` for `ControlSet001` and for `CurrentControlSet` answered `c000010e` and the one `IoGetDeviceInterfaces(KSCATEGORY_AUDIO)` selftest line as before. The same four readings on the rebased host (`WDMHOST.SYS` `6db55636cd33f9d579e844aec986ae66443f49e9f8ce8639e0e35e7b852d75f7`, ids ending `-r12`) gave the same results, so the host before the native-fallback changes changed none of them.
Read on the host whose deferred start phases are an explicit retry state (`WDMHOST.SYS` `143d2b82f4b767ded33a871706ad42563ffbbb59f9ba0f29c8a6f02779508bd8`, `HOSTCTL.EXE` `2fc162b2819ac502ee2f9c13387f1864aea7c5ac8aaeac50b4859a6e981dea04`, `WKW600T.SYS` `6f5a3567edbfedd9cbd8535adee68956ea52412e8f6fd88dd6333c7d232e2652`, `WKKE2.SYS` `b5e2b66713820a1db6d95c062ba927ee5611803e28bcd0bc0b02da48dc9a15a9`, `KE2CALL.EXE` `e0f3fb8bee9bf10f981460338f35e72aa8e5f74c355616f085c322093ea5abb9`; ids `wwxntke-nt31-k2-25-r25`, `wwxntke-nt40-k2-25-r25`, `wwxntke-w6-nt31-600-r25` and `wwxntke-w6-nt40-600-r25`): all four exited 0 and each log carries the package line with that `WDMHOST.SYS` hash. The WKKE2 reading passed on NT 3.1 and on NT 4.0 (`cpus=1/1`, 62 pass lines, none failed); the `600` reading gave `65 checks, 0 failed` and 51 ok on both, with `SERVICELOAD` for `ControlSet001` and for `CurrentControlSet` answered `c000010e` and the one `IoGetDeviceInterfaces(KSCATEGORY_AUDIO)` selftest line as before. The pass and fail set is the same as on the host before it. This reading is interim: it is superseded by the next one.
Read on the host whose PCI walk takes the newest WINUSB answer (`WDMHOST.SYS` `1d0f3f86f6ebb0b6b3d1b497a493308b4262a28a02193c9adbf0303edfc7ad82`, with the same `HOSTCTL.EXE`, `WKW600T.SYS`, `WKKE2.SYS` and `KE2CALL.EXE` as the reading above; ids `wwxntke-nt31-k2-25-r26`, `wwxntke-nt40-k2-25-r26`, `wwxntke-w6-nt31-600-r26` and `wwxntke-w6-nt40-600-r26`): all four exited 0 and each log carries the package line with that `WDMHOST.SYS` hash. The WKKE2 reading passed on NT 3.1 and on NT 4.0 (`cpus=1/1`, 62 pass lines, none failed); the `600` reading gave `65 checks, 0 failed` and 51 ok on both, with `SERVICELOAD` for `ControlSet001` and for `CurrentControlSet` answered `c000010e` and the one `IoGetDeviceInterfaces(KSCATEGORY_AUDIO)` selftest line as before. The pass and fail set is the same as on the host before it. This reading is interim: it is superseded by the next one.
Read last on the host with the latest fix (`WDMHOST.SYS` `7a9e7180b54dd7d3c80141ad697500e6ce168f92eb323a7e1e58b0407ed85522`, with the same `HOSTCTL.EXE`, `WKW600T.SYS`, `WKKE2.SYS` and `KE2CALL.EXE` as the readings above; ids `wwxntke-nt31-k2-25-r27`, `wwxntke-nt40-k2-25-r27`, `wwxntke-w6-nt31-600-r27` and `wwxntke-w6-nt40-600-r27`): all four exited 0 and each log carries the package line with that `WDMHOST.SYS` hash. The WKKE2 reading passed on NT 3.1 and on NT 4.0 (`cpus=1/1`, 62 pass lines, none failed); the `600` reading gave `65 checks, 0 failed` and 51 ok on both, with `SERVICELOAD` for `ControlSet001` and for `CurrentControlSet` answered `c000010e` and the one `IoGetDeviceInterfaces(KSCATEGORY_AUDIO)` selftest line as before. The pass and fail set is the same as on the host before it.

## 4. A defect the readings found

On NT 3.1 only, the 6.00 start stopped the guest with `STOP: 0x0000000D MUTEX_LEVEL_NUMBER_VIOLATION` in two runs (ids `wdm6nt-nt31-600-4` and `-5`): first at the first call of `EtwActivityIdControl`, then, with the two locks given higher levels, at the first device property call. NT 3.1 checks the level of a `KMUTEX` against those its thread holds, and the host's property and activity locks were `KMUTEX`es. They are now binary semaphores (`src/host/hwdm600.c`), and `wdm6nt-nt31-600-6` passed (the earlier round of the first version of this record; its ids and hashes are superseded by section 2). NT 3.50, 3.51 and 4.0 did not stop with either form.

## 5. What was not read

- The 6.00 option's mark rule (a `LevelsPending` mark left by a start that did not finish making the next start ignore the option), a driver's own `WdmLevel` lowering the answer, and a second hosted driver without a level of its own seeing the system-wide level at once.
- A Windows 7 kernel's answer to `IoIsWdmVersionAvailable` (6,1) (design record 0086, section 3.2); read since, FALSE ([the names in use](wdm-600-names-in-use-readings.md)).
- Setup's choice of 6.00 (the installer change is the sibling lane's) and `HOSTCTL wdm120 600` with the host started at system start.
- KMDF 1.9 and 1.11 under the host (task 6.17-R): `HOSTCTL kmdf register`, the host's answer to `ZwLoadDriver` for the library service and a framework client are host-tested only and have no guest reading.
- The multiprocessor affinity paths sections 3b and 3c did not read: a DPC on the thread during a set, a System-thread set at `APC_LEVEL` or `DISPATCH_LEVEL`, the 33-thread slot exhaustion, a refused final revert and the stale record after it, and a System thread attached to another process (host-tested only).
- Real hardware, and any system but the four. The multiprocessor gates of the fixes (`KeFlushQueuedDpcs` withheld where the kernel cannot target a DPC at each processor, the per-processor markers, the affinity slots on SMP) are host-tested only.
- The paths the fixes made correct by lifetime rather than by result: a completion routine registered with `IoSetCompletionRoutineEx` racing the driver's unload, a work item queued from `DriverUnload`, a notification callback unregistering itself while another thread's callback runs, kernel APCs arriving inside the property and activity locks, interface references longer than 63 characters through registration, enumeration and removal. Each is covered by host tests of its decision logic and source-structure checks (`src/qa/hwdm600_test.c`, `haffinity_test.c`, `wdm_level_surface.py`), not by a guest reading.

## 6. WDM 6.00 processor, power and miscellaneous host services

The x86 calling forms and layouts are from WDK 7.1 `inc/ddk/wdm.h` and
the decorated symbols of `lib/win7/i386/ntoskrnl.lib`. For the return
paths and output writes, disassemble the exported entry points of Windows
7 SP1 x86 `ntoskrnl.exe` version 6.1.7601.17514, SHA-256
`d74e389d1a3ed4c79ffc7c0af1c092102f13e67168ab66a9296cdde62a2c6cf8`.
Read the function ranges by export RVA relative to the PE image base.
The x86 APC wrapper returns success without changing either argument.
The inactive DPC watchdog path returns STATUS_UNSUCCESSFUL with no output
write. The power watchdog only writes its output when returning TRUE.
The device-busy routines operate on a Windows 7 power manager record with
separate activity and busy-period counters. The processor registration
sends the start sequence before completing it and retains the returned
registration on a veto. These are offline reference observations.

The x86 host test `build/hcov2a_test` exercises all 15 new entry points,
including sparse affinity, registration failure and cleanup, and untouched
outputs when the corresponding facility is absent. The native
`WDMHOST.SYS` build matches its existing import allowlist. Guest readings
for these entry points are owed.

## 7. WDM 6.00 string, resource and S-list host services

WDK 7.1 `inc/ddk/wdm.h` gives the signatures, the PASSIVE_LEVEL
requirement for both UTF conversions, the x86 descriptor layouts and the
large memory flags. It declares `RtlUnicodeToUTF8N`'s
`UTF8StringActualByteCount` as required (`__out`). The x86 reference is the Windows 7 SP1 kernel in
section 6. Read the x86 instructions at the PE image base plus each
export RVA below.

| Entry | RVA | Observed behavior |
|---|---|---|
| `RtlUTF8ToUnicodeN` | `0x2de756` | Counts bytes. A continuation outside the permitted second-byte range is consumed before substitution. A short buffer can receive the high surrogate alone. |
| `RtlUnicodeToUTF8N` | `0x2de4b8` | The sizing path at RVA `0xf41cb` ignores an odd trailing byte. The writing path rejects an odd source byte count with STATUS_INVALID_PARAMETER_5. A short destination receives only whole UTF-8 sequences. The sizing path returns STATUS_INVALID_PARAMETER for a NULL byte-count pointer. The conversion epilogue at RVA `0x2de73d` writes through that pointer unconditionally. The host returns STATUS_INVALID_PARAMETER before converting when the pointer is NULL. |
| `RtlCmEncodeMemIoResource` | `0x3904` | Chooses the memory type and length field from the length. A failed large encoding still writes the start and clears the size flags. |
| `RtlCmDecodeMemIoResource` | `0x13dbe` | Memory and port lengths are unshifted. Other types take the first large-width flag, in 40, 48, 64 order, or return zero without a flag. |
| `RtlIoEncodeMemIoResource` | `0x365b` | Chooses the large width by length and doubles an unencodable alignment until it fits the selected units or fails. |
| `RtlIoDecodeMemIoResource` | `0x90ff` | Scales alignment and length in the same units and copies the requested address bounds. |
| `RtlFindClosestEncodableLength` | `0xf0fc7` | Rounds up to the first encodable length or returns STATUS_UNSUCCESSFUL with a zero result above the largest encodable length. |
| `FirstEntrySList` | `0x39514` | Returns the low pointer of the x86 header in a single read. |

The four CM and I/O descriptor helpers retain their original bindings
through `WhKernelFallback3` below WDM 6.00. At 6.00 they use the Windows
7 forms in `WhWdm600Exports`. Native kernel and HAL exports take
precedence at both levels.

The legacy CM and I/O encoders use the supplied descriptor type. The
6.00 encoders choose the memory type from the sizes and reject invalid
types. A misaligned large CM length returns STATUS_INVALID_PARAMETER in
the legacy form, after setting the size flag, and STATUS_UNSUCCESSFUL at
6.00, after clearing the size flags. The legacy I/O encoder discards
low length and alignment bits for large memory. At 6.00 it rejects an
unrepresentable length and increases an unaligned alignment by powers
of two if it can be represented. With no large-size flag, both legacy
decoders read a large-memory descriptor's length unscaled, and the I/O
decoder reads its alignment unscaled. Both 6.00 decoders return zero for
those fields. For other non-memory, non-port types, the legacy CM
decoder returns zero and the I/O decoder reads the fields unscaled.
The 6.00 decoders use the first size flag or return zero.

`build/hcov2b_test` exercises all eight 6.00 entry points.
`wdm_level_surface.py selftest` checks both the default and WDM 1.20
fallback imports on all four NT profiles and checks precedence with a
synthetic export from either native module. The rebuilt WDMHOST.SYS
matches the existing allowlist with 128 imports. Guest readings for
the entry points and their bindings are owed.

## 8. Legacy NT executive, share access and memory forms

The reference is Windows 7 SP1 x86 `ntoskrnl.exe` version 6.1.7601.17514,
SHA-256 `d74e389d1a3ed4c79ffc7c0af1c092102f13e67168ab66a9296cdde62a2c6cf8`.
Export RVAs below are relative to its PE image base. The declarations
are in WDK 7.1 `inc/ddk/wdm.h` and `inc/ddk/ntddk.h`.

| Export | RVA | Observed behavior |
| --- | --- | --- |
| `ExEnterCriticalRegionAndAcquireResourceExclusive`, `ExEnterCriticalRegionAndAcquireResourceShared` | `b433e`, `213f2` | Decrement the normal APC disable count, acquire with wait, then return the same thread field as `PsGetCurrentThreadWin32Thread` (RVA `66d1e`). |
| `ExSetResourceOwnerPointerEx` | `8dfa7` | Flag 1 associates the tagged owner with the current thread for owner accounting. With zero flags the routine transfers to the tagged owner. NT 4.0's base export (RVA `8db0` on the NT 4.0 RTM UP image in record 0097) has no equivalent flag. The NT 3.50 and 3.51 UP reference kernels in that record have no base export. |
| `ExInitializeRundownProtectionCacheAware`, `ExSizeOfRundownProtectionCacheAware` | `167b87`, `167b65` | The native buffer holds a header and one or more counters. The host's phase 1 allocator uses one opaque counter, so its initializer and size use that same format. |
| `MmAllocateContiguousMemorySpecifyCacheNode` | `db58b` | Rejects a subpage boundary. The x86 allocation path in this image forwards the range, size, boundary and cache type without the node hint. |
| `MmIsIoSpaceActive` | `dae5b` | Tests mapped PFNs against the inclusive page range. An overlap can be outside the mapped byte span but on the same physical page. |
| `IoCheckShareAccessEx`, `IoSetShareAccessEx` | `23dbe0`, `94aa4` | Read data or execute counts as read, write data or append counts as write, and DELETE counts as delete. A present, false write-permission input forces shared read. Metadata-only checks leave the counts untouched and metadata-only sets zero them. A sharing violation returns `c0000043`. The file-object extension can bypass counting on Windows 7. |

Windows 7 SP1 x86 also exports `ExReleaseResourceAndLeaveCriticalRegion`
at RVA `0xa2dba`. WDK 7.1 `inc/ddk/wdm.h` declares it FASTCALL
with a DISPATCH_LEVEL ceiling. The x86 routine passes the resource in
ECX to `ExReleaseResourceLite` (RVA `0x580ef`) before restoring the normal APC
disable count. The kernel and HAL named export directories of the NT 3.1
installed UP, NT 3.50 UP, NT 3.51 UP and NT 4.0 RTM UP references from
record 0097 have no such export, and the host tables previously lacked
the name. The XP x64 catalog records the export too.

The four legacy UP kernels in record 0097 use these same FILE_OBJECT
access and share fields in `IoRemoveShareAccess` and `IoUpdateShareAccess`.
Both native routines skip metadata-only opens. Their respective export
RVAs are `670f0/69030` (3.1), `48bd0/4fc38` (3.50),
`52766/52bd6` (3.51) and `60e24/612a6` (4.0 RTM).

The batch C host test exercises all ten names with modeled kernel
providers. It checks nesting, release order, failed-acquire unwind, the
compatible rundown cell, allocator argument forwarding and refusal, page overlap
and map failure cleanup, and both share-access paths. No legacy NT guest
reading has been made for this batch.

## 9. Legacy NT debug-print callbacks and other I/O services

The Windows 7 SP1 x86 reference is the kernel identified in section 8.
The declarations are in WDK 7.1 `inc/ddk/wdm.h`. Status values are in
`inc/api/ntstatus.h`.

| Export | RVA | Reference behavior |
| --- | --- | --- |
| `DbgSetDebugPrintCallback` | `f07ed` | NULL returns STATUS_INVALID_PARAMETER. Enabling adds a registration. Disabling removes one matching registration, waits for active calls and returns STATUS_NOT_FOUND when there is no match. The formatted callback at RVA `b0e9c` receives a counted string, component and level using the x86 stdcall convention. Plain DbgPrint at RVA `121ea` supplies component 101 and level 3. The Windows 7 dispatcher raises to synchronization IRQL for this path. |
| `IoAllocateSfioStreamIdentifier`, `IoGetSfioStreamIdentifier`, `IoFreeSfioStreamIdentifier` | `cc495`, `94134`, `cc4ef` | Read or change identifier state in an I/O-manager file-object extension. No equivalent file-object teardown path is available to WDMHOST. |
| `IoRegisterContainerNotification`, `IoUnregisterContainerNotification`, `IoGetContainerInformation` | `2af58f`, `2af7cf`, `2af51f` | Register and remove session notification state. The query reads the supplied session object, or the current session when the input is NULL, and returns its session state. |
| `IoGetBootDiskInformationLite` | `16452e` | Before the initialization cutoff it calls into the INIT section at RVA `389787` for loader partition records. At or after the cutoff it returns STATUS_TOO_LATE. |

The host callback test reads return codes, duplicate registrations, the
counted string and arguments, delivery and suppression by IRQL, nested
prints, and registration changes during delivery. A concurrent test
keeps a callback running while unregister and module retirement both
wait for it, then checks that both finish and the registration is freed.
The host log test checks formatted callback output, component and level,
filtering, and that internal log output bypasses the callbacks. Both host
tests passed. The rebuilt WDMHOST.SYS matches the existing allowlist
with 128 imports. No legacy NT guest reading has been made for this batch.
