# Windows 95: a device started, stopped or removed while its driver needs the file worker

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The readings of design record [0021](../design/0021-file-worker-at-kernel32.md), section 3.5, "A committed PREREMOVE" and "A request that is not committed". Emulator readings on QEMU without hardware acceleration, each run on a fresh overlay of an installed system. Nothing was read on a real machine.

## 1. The method

The rdc-winwdm 1.7 kit was installed by its Setup, and in the runs of the change its `WINWDM.386` was then replaced. `WKSTOPF.SYS` (`src/qa/stopfile95.c`) was the driver of QEMU's `edu` PCI device. At `IRP_MN_STOP_DEVICE` it writes and reads a file, then opens a registry key, and it reports each step on the debug port. A Win16 program made the CONFIGMG calls:

- `Query_Remove_SubTree` and `Remove_SubTree`, on which CONFIGMG sends WINWDM a PREREMOVE;
- `Disable_DevNode` and `Enable_DevNode`, on which it sends a CONFIG_STOP and a START.

## 2. A device removed

| System | `WINWDM.386` | The removal | Runs |
| --- | --- | --- | --- |
| Windows 95 OSR2 | the 1.7 kit's | the system stopped answering | `ww18kern-l95-old-95osr2-r5` |
| the same, with registry flushes and page faults meanwhile | the 1.7 kit's | the system stopped answering | `ww18kern-l95-oldbusy-95osr2-r5` |
| Windows 95 OSR2 | final | done in 605 ms | `ww18kern-l95-new-95osr2-g1` |
| Windows 95 retail | final | done in 577 ms | `ww18kern-l95-new-95rtm-g1` |

- **With the 1.7 kit's image** the log ends with the driver's "stop 1", before the result of its file call, and "request 20 committed, waiting past 10 s for it to finish". The system did not answer for the 240 seconds the rig waited.
- **With the final image** the file was written and read, the key opened, and both CONFIGMG calls gave 0. The system then restarted by itself, and the driver started again.
- Earlier builds of the change gave the same on OSR2 and retail (`-r5`, `-r6`), one of them with the registry flushes and page faults (`ww18kern-l95-newbusy-95osr2-r5`).

## 3. A driver installed on a running system, stopped and started

The device was added while Windows was off. At the next start Windows installed the driver from its INF, and "No" was answered to the restart it offers. The device was then stopped and started five times, and the system restarted six times. With the 1.7 kit's image the system was restarted once before the five stops, since the device did not run.

| System | `WINWDM.386` | Runs | The device ran after its installation | A stop took | Restarts with the driver started in time |
| --- | --- | --- | --- | --- | --- |
| Windows 95 OSR2 | the 1.7 kit's | 3 | in none | 11.1 to 11.2 s | 18 of 18 |
| Windows 95 OSR2 | final | 3 | in all | 1.1 to 1.2 s | 18 of 18 |
| Windows 95 retail | final | 2 | in both | 1.1 to 1.2 s | 12 of 12 |

- **With the 1.7 kit's image** the START was "not served within 30 s, withdrawn". It was served after that, and the driver was stopped again. Each of the 15 stops was withdrawn after 10 seconds, told to CONFIGMG as failed, and served late.
- **With the final image** no request was withdrawn or served late.
- The build before the final one gave the same in 3 runs on OSR2 and 1 on retail.

So the caller that spun was the cause of both: nothing else differed between the two images' runs.

Runs: `ww18kern-l95-oldfirst-95osr2-r1` to `-r3`; `ww18kern-l95-newfirst-95osr2-g1` to `-g3`; `ww18kern-l95-newfirst-95rtm-g1` and `-g2`.

## 4. The start hang of 1.7

The stress of [windows-95-registry-in-event-pass.md](windows-95-registry-in-event-pass.md), on Windows 95 OSR2 with the final image, at 80, 80 and 300 disk requests a second: 0 of 55, 0 of 29 and 0 of 29 samples in a blocked pass, and the file worker waiting in 53, 28 and 29. The 1.7 kit's image gave 0 of 29 in each. The change does not bring that hang back in this stress. As in every run of it, Windows itself fell silent, which says nothing for or against winwdm. Runs `ww18kern-stress-80-1-r3`, `ww18kern-stress-80-2-r3`, `ww18kern-stress-300-3-r3`.

## 5. Files

| File | SHA-256 |
| --- | --- |
| `WINWDM.386`, the 1.7 kit's | `f9152fb89849de9c50e19ba3f400cb99a1b0f200e09b0f9c554258e63b939e45` |
| `WINWDM.386`, final (`W100.386`) | `3d65c96a1d6c68f8b4b38482ab0b89020f88d964538ea03ab6674f8f4f90d416` |
| the same, the build before the final one | `c6399c872efbbf05f4bdf0a37f7c81f6d757e7c60424931c4de065674a7cc3f2` |
| the same, the first build, for a PREREMOVE only | `e915b9b22ccc6639c0b908fbfa32446dd1206e0080d3173d27b58c02e252b758` |
| `WKSTOPF.SYS` | `3b10198e6aca6b9fc2a566416a90fb06b4a2610f522c3398f205d02c29936ffc` |

## 6. Not read

- A stop behind a registry call that the worker had begun, a caller whose thread holds a lock that the worker needs, and a shutdown that comes during the wait: host-tested only.
- A vendor's driver. `WKSTOPF.SYS` uses no resource of its device.
- The 1.7 kit's image on Windows 95 retail.
