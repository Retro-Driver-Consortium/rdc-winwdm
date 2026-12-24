# A hosted driver's kernel mutexes on NT 3.1

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The readings of design record [0200](../design/0200-driver-mutexes-on-nt-31.md). Every one is a single emulator reading, on QEMU without hardware acceleration, on a fresh overlay of an installed system. Nothing was read on a real machine.

## 1. The fault

`WK6USE.SYS`, whose mutexes are of level 0, under the `WDMHOST.SYS` of the 1.7 kit on NT 3.1, build 528: the system stopped at the probe's first wait for a mutex, with 0x0000000D (`MUTEX_LEVEL_NUMBER_VIOLATION`), all four parameters 0. Run `ww18kern-leg17-nt31-r1`.

## 2. With the change

The same probe under the changed host, at the 6.00 level (`HOSTCTL wdm120 600`), with `WKW600T.SYS` beside it. The rig makes 96 checks in each run. The rows but the first were judged from their saved logs with the full list of the probe's checks: the list at the time of the run lacked the two of `Wait` TRUE. On NT 3.5 and later the mutex routines are the kernel's own, so those rows are also the control.

| System | Processors given | Checks passed | Run |
| --- | --- | --- | --- |
| NT 3.1, build 528, on NTFS | 1 | 96 of 96 | `ww18kern-legn-nt31-r1` |
| NT 3.5, build 807 | 1 | 96 of 96 | `ww18kern-legm-nt35b-r3` |
| NT 3.51, build 1057 | 1 | 96 of 96 | `ww18kern-legm-nt351-r3` |
| NT 4.0 SP1, build 1381 | 1 | 96 of 96 | `ww18kern-legm-nt40-r3` |
| NT 4.0 SP1, build 1381 | 2 | 96 of 96 | `ww18kern-legm-nt40mp-r3` |

What the mutex lines gave, the same on all five:

- Two mutexes of level 0 were owned at once, one of them twice. `KeReadStateMutex` gave 1, then -1 and 0.
- Another thread's wait of no time gave `STATUS_TIMEOUT` while the first was owned, and its next wait got it after the last release. The releases gave -1, 0 and 0.
- A wait for any of an event and a mutex gave index 1. A wait for all with one object missing gave `STATUS_TIMEOUT` and took nothing. A wait for both mutexes took both.
- A normal kernel APC did not run while the thread owned a mutex, ran once after the release, and ran at once in a thread that owned none.
- `KeAreApcsDisabled` answered TRUE with a mutex owned.
- A release with `Wait` TRUE returned at `DISPATCH_LEVEL`, and the wait after it ended at `PASSIVE_LEVEL`. A normal kernel APC queued before that release ran in the wait, with the mutex free.
- The five names gave the same addresses by `MmGetSystemRoutineAddress` as by import.

## 3. A USB sound device unplugged while it plays

`RDCUAUD.SYS` of the usb-windows 0.2.1.0 kit, on NT 3.1, build 528, on NTFS, with QEMU's USB sound device. The driver takes a mutex of level 0 first thing when its device is surprise-removed.

- **The 1.7 kit's host** (`ntsound-nt31-a2`): 0x0000000D when the device was unplugged while a program played, all four parameters 0. The stop was in `KeWaitForSingleObject`'s check of a mutex's level. The host's removal of the node had called the driver, and no function of the host lay between that call and the wait.
- **The changed host, everything else the same** (`ww18kern-nt31-snd3`): the surprise removal and the removal gave 0, and no wave device was left. Plugged in again, the device played the test tone and recorded for 3 seconds with the right tones, and the system shut down by itself. Two runs with an earlier build of the change gave the same (`ww18kern-nt31-snd1`, `ww18kern-nt31-snd2`), and so did one on NT 3.50, whose mutexes are its own (`ww18kern-nt35b-snd1`).

The same driver gets the same surprise removal at every shutdown. With the device only attached and nothing played:

| Host | Shutdowns | Result | Runs |
| --- | --- | --- | --- |
| 1.7 kit | 5, each on a fresh disk | 0x0000000D in all 5 | `ww18kern-nt31-idle17-1` to `-5` |
| changed | 5, one after another on one disk | all 5 to the end | `ww18kern-nt31-idle5` |

One check of each run's setup, that of `midi` in `[Drivers32]`, fails with both hosts.

The own KMDF framework, whose loader has one of these mutexes, was read on NT 3.1 with an earlier build of the change (`ww18kern-kmdf-nt31-r2`): it loaded, a KMDF 1.9 driver started and passed its own checks, and Setup's upgrade and new installation passed. Four other checks of that run fail in the same way with a host before the change.

## 4. Files

The earlier build named above is `WDMHOST.SYS` `252557791a60717796b162728d1fb364e51d5f50225b9f5db887b6efabd0fcee`. It differs in a release with `Wait` TRUE.

| File | SHA-256 |
| --- | --- |
| `WDMHOST.SYS`, sections 2 and 3 | `6f552a53057c737697db25f9db9b0128287a33be4f9c7a8a24a6c60409c21da2` |
| `WK6USE.SYS`, section 2 | `997a87393036ceb6ba411df85daa25e45392e831d70c825f656b63ee640349ff` |
| `WDMHOST.SYS`, sections 1 and 3 (1.7 kit) | `99009c95711da31175762fb32a6b9bcecd48786e3c66d5eeec5cb68066c883fc` |
| `WK6USE.SYS`, section 1 | `b6f946b7e6ce86dc80a931ab7b5ffa5a19b00a00c78c315d80653899ea9a3bec` |
| `HOSTCTL.EXE` (1.7 kit) | `a7f3418dba8e3dddd65a93b78a0019a80ed28883b2ed4f1e85229064abbe66a6` |

## 5. Not read

- NT 3.1 with several processors, and its service pack kernels.
- An abandoned mutex, 64 objects, and an exception in a wait or a release: host-tested only.
- A KMDF 1.11 driver on NT 3.1 with the change.
- A named timer on NT 3.1, whose lock is one of these mutexes.
- `RDCUAUD.SYS` unplugged while idle, `RDCUMIDI.SYS` unplugged, and any other vendor's driver.
