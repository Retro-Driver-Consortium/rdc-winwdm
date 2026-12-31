# Readings of the small WDM 6.00 names

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The guest readings of design record [0218](../design/0218-small-wdm-600-names-nt.md). Every one is a single emulator reading, on QEMU without hardware acceleration, on a fresh overlay of an installed system. Nothing was read on a real machine.

## 1. NT 3.1 to 4.0

`WDMHOST.SYS` at the 6.00 level (`HOSTCTL wdm120 600`) loaded `WK6MORE.SYS` on QEMU's `edu` device and `WKW600T.SYS` on `pci-testdev`. `WK6MORE.SYS` calls each of the 71 names that the system has.

| System | Processors | `WK6MORE.SYS` | `WKW600T.SYS` | Run |
| --- | --- | --- | --- | --- |
| NT 3.1, build 528 | 1 | 71 checks, 0 failed | 74 checks, 0 failed | `ww110-names-nt31-c5a` |
| NT 3.5, build 807 | 1 | 71 checks, 0 failed | 74 checks, 0 failed | `ww110-names-nt35b-c5a` |
| NT 3.51, build 1057 | 1 | 71 checks, 0 failed | 74 checks, 0 failed | `ww110-names-nt351-c5a` |
| NT 4.0 SP1, build 1381 | 1 | 69 checks, 0 failed | 74 checks, 0 failed | `ww110-names-nt40-c5a` |
| NT 4.0 SP1, build 1381 | 2 | 69 checks, 0 failed | 74 checks, 0 failed | `ww110-names-nt40mp-c5a` |

- `KeSaveExtendedProcessorState` and its partner were there on NT 3.1, 3.5 and 3.51. The control word and a number in the register stack were back after the restore. On NT 4.0 both were missing, as they should be.
- `CmKeyObjectType` was there in the four runs with one processor. The system took it for a key and refused it for a file. With two processors it was missing, as it should be.
- With two processors the DPC for each ran on that one, and the interrupt's mask was the one processor it was connected for.
- The lower case of all 65536 characters gave the same number as on Windows 7.

The five rows were read again with the host of the 1.10 kit and the same two drivers, runs `ww110-names-nt31-f3a`, `-nt35b-f3a`, `-nt351-f3a`, `-nt40-f3a` and `-nt40mp-f3a`: the same numbers of checks, none failed.

Before these runs the same five systems ran an earlier build of the host and of the probe. Two groups of checks failed there, each by a fault of the probe. It opened its file with an attribute that these systems refuse, so that the key's type was not compared with a file's. It also set the idle counter back once a second against a time-out of two seconds that is counted once a second, so that a request could come in between. With both changed they passed on the earlier host too.

## 2. Windows 7

`WK6MORE.SYS` as a plain driver on Windows 7 SP1 x86, build 7601, one processor, run `ww110-names-win7-k6f`: 63 checks, 0 failed. It had no device there, so the interrupt and the idle time were left out. The build before the last one was used; the last one also gives back a counter set.

| Call | Windows 7 | The host |
| --- | --- | --- |
| `PcwCreateInstance` with more blocks than the counters use | `STATUS_INVALID_PARAMETER_4` | the same, since this reading |
| Power request of the display's or away mode's type | `STATUS_NOT_SUPPORTED` | the same, since this reading |
| A power request cleared with none set | `STATUS_NOT_SUPPORTED` | the same, since this reading |
| `PcwRegister` with an empty name | success | `STATUS_INVALID_PARAMETER_2`, as the page says |
| The three ETW writes with an unregistered handle | success | `STATUS_INVALID_HANDLE`, as the page says |
| `IoGetContainerInformation` without a container | success | `STATUS_INVALID_PARAMETER_2`, as the page says |
| A container notification with a wrong size in the structure | `STATUS_INVALID_PARAMETER_4` | the same |
| A container notification without an object | the system stopped | `STATUS_INVALID_PARAMETER_3` |
| A second wait on a cache-aware rundown structure | the system hung | returns at once, as the page says |

The last two were met in earlier runs, `ww110-names-win7-k6d` and `ww110-names-win7-k6e`. The probe leaves these calls out on Windows 7 since. That the second wait was the cause follows from the test running to its end without it.

## 3. Files

| File | SHA-256 |
| --- | --- |
| `WDMHOST.SYS` | `15bc13b53fdcd77bca1e3e98585bdeb907c3014b2bf5653238248ba1f49bb847` |
| `WDMHOST.SYS` of the 1.10 kit | `8b646a487d6785fdf78fa38ca578119906e981babcffde726e6b546ae898c8d8` |
| `HOSTCTL.EXE` | `10d5d95d376f0eb9df989d0af61d7a45ba034347a33a6fdb9915c639f1d0e276` |
| `WK6MORE.SYS`, on NT 3.1 to 4.0 | `cbf8eb2a70c4b864aabc9a72dba2695bb4dc11512ab97ced87664b66327d429d` |
| `WKW600T.SYS` | `1a0da57fa667a4a9a3f5bcfa3add913e9a4fb4b0e1b400eb37e3c1ce0b937239` |
| `WK6MORE.SYS`, on Windows 7 | `7dd4e274ee41c4ab21c762f58211b30068ef1b27424c0619ff31c6be70998e65` |

## 4. Not read

- A rundown count that is full, a second thread that waits on one structure, a release of no holds, and an extended-state save with no feature: host-tested only.
- A kernel for one processor that the host does not know, and NT 3.1 to 3.51 with several processors.
- A system with the kernel debugger on.
- Windows 95, whose idle detection shares code with these names.
- A driver other than the two test drivers.
