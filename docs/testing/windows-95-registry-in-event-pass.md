# A hosted thread's registry call in an event's pass, on Windows 95: the hang, the fix and what is not shown

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was read for design record 0021, section 3.5. All guest readings are emulator readings: QEMU, Windows 95 OSR2, 64 MB, `-icount shift=4`. The rig restarts Windows in a loop, eight times, with a USB serial adapter on an xHCI controller unless said otherwise. "uw" is rdc-usb-windows.

In short: the closed cycle is proven in the memory of four stopped guests with winwdm 1.6. With the fix, the state that closes the cycle was not seen in any sample, and it was seen in most samples without it. No run shows the hang itself before the fix and its absence after it.

## 1. The hang, read in memory

The guest stopped while Windows started. Its memory was saved and the VMM's threads, the registry's mutex and VFAT's volume lock were read. The addresses came from the image's map and from a disassembly of the retail VMM and VFAT, used for facts only.

| Memory image | winwdm | uw | SHA-256 | Cycle |
|---|---|---|---|---|
| `021-1b` | 1.6 | 0.2.1.0 | `13be99a9e1d813c82ae5e122ea87d5dde6facb33f87b6dd7c1226d850e5ea807` | closed |
| `021-7` | 1.6 | 0.2.1.0 | `c5bc561c527fed3cdf7e5b1ce242fa93ef83498ccd4c2fd9b68ad0dc28c7cae8` | closed |
| `020-7` | 1.6 | 0.2.0.0 | `45350fb9b7fb5f0850f40f1b0064b232346d04c8f597e04da3bb2c291190ec77` | closed |
| `020-8` | 1.6 | 0.2.0.0 | `29d24427399ad75ea7172087a7b5b95ddc72ab70a9383136489b3cbecd9f7820` | closed |

In all four:

- Thread A took a page fault and holds VFAT's volume lock shared. WINWDM's pass runs on it in a VMM event. In the pass the hosted PnP thread opens `Software\WdmKit\Winmm95` and waits for the registry's mutex.
- Thread B owns that mutex, is opening `C:\WINDOWS\SYSTEM.DA0`, and waits for VFAT's volume lock exclusively.
- WINWDM's file worker waits for the same mutex.
- No address of `rdcuser.sys` or `rdcuxhci.sys` is on any thread's stack.

Two more hangs left no memory image (the rig's first one, and `021-6`, at the restart after the second Setup). Their logs look alike; their cause is not proven.

The hang came with uw 0.2.0.0 and with 0.2.1.0, so it is no regression of 0.2.1.0. By the code it needs neither the adapter nor USB: the PnP thread's read of the sound setting is enough. Without an adapter it was never reproduced (16 restarts).

## 2. The restart loops

| winwdm | uw | Loops | Result |
|---|---|---|---|
| 1.6 | 0.2.1.0 | 8 | 5 passed all 8 restarts; `021-1b` hung at restart 2, `021-7` after 3 good ones, `021-6` before the loop |
| 1.6 | 0.2.0.0 | 8 | 6 passed; `020-7` hung after 4 good ones, `020-8` after 6 |
| 1.6, no adapter | 0.2.1.0 and 0.2.0.0 | 1 each | both passed |
| 1.7 before the fix | 0.2.1.0 | 4 | all passed |
| 1.7 with the fix | 0.2.1.0 | 9 | 7 passed; 2 stalled at a shutdown (section 4); none hung at a start |

The loops do not show the fix: 1.7 before the fix did not hang either. The counts are too small for a failure rate.

## 3. The blocked pass, before and after

A stress made the state likely: with the sound setting on and no USB, one thread flushes the registry while three threads read pages of a mapped file at random, the disk limited to 80 or 300 operations a second. The guest's memory was sampled about every 10 seconds. A sample counts as blocked when a hosted thread, in a pass of an event, waits for the registry's mutex.

| Image (`W100.386`, SHA-256) | Run | Blocked passes | Samples with the file worker waiting |
|---|---|---|---|
| 1.7 before the fix, `6bc7443903bfbc4787e3a15f0b5d4e75414c58fe3ef1dcb2b95f90e6cced2371` | 80, first | 46 of 53 | 48 |
| the same | 80, second | 28 of 29 | 28 |
| the same | 300 | 57 of 61 | 57 |
| with the fix, own build, `3a7c5ca7a9b040df6dd5e0b047b19a8eb30cfa61b2d3a3430643c2babb94670d` | 80, 80, 300 | 0 of 29 in each | 28 in each |
| with the fix, the 1.7 candidate, `f9152fb89849de9c50e19ba3f400cb99a1b0f200e09b0f9c554258e63b939e45` | 80, 80, 300, and 80 with a USB controller | 0 of 29 in each | 28 in each |
| no winwdm | 80, 80, 300 | none possible | none possible |

- With the fix the file worker waits in the hosted thread's place, and the pass ends.
- The first run at 80 before the fix ended early through a fault of the rig; its samples stand.
- **The stress itself stops Windows.** All three runs without winwdm fell silent and stayed so after the disk's limit was lifted, as did all seven with the fix and one of three before it. VFAT lets page reads take the lock while an exclusive request waits, so readers that overlap can hold the registry's writer off for good. A silent guest under this stress therefore says nothing for or against winwdm. Only the blocked samples do.
- A form of the stress in which the readers pause gave the same picture: 0 of 44 and 0 of 30 blocked with the fix, 36 of 40 and 25 of 28 before it. In all of these runs, and in the one without winwdm, Windows fell silent and answered again once the limit was lifted. The series was cancelled before its end.

## 4. Stalls at the shutdown

Three guests stopped on the screen "Please wait while your computer shuts down", 240 seconds after the restart was asked for.

| Memory image | winwdm | Where | SHA-256 |
|---|---|---|---|
| `18-1` | 1.7 with the fix | restart 7 of a loop | `9535ddb18806a2bd55b6ee227a5d0b66deb93586650e4a3fff9bd126c98bd545` |
| `18-8b` | 1.7 with the fix | restart 7 of a loop | `9c0a61f16647f21f6a6447e69b79b92148d20371e03e0efe6b7297cf6553bbf1` |
| `18-3` | 1.5 | first restart after the Setup of uw 0.2.1.0 | `ac822ed67d7f4571f88c3c595177514f470f0636a888a170d33a5ac568027cbc` |

- It is not the hang of section 1: the registry's mutex and VFAT's lock are free, and no pass is blocked.
- WINWDM had not been told of the shutdown. In both 1.7 images its worker sleeps, its queue is empty and no registry call is out.
- `MSGSRV32` waits for an event inside `USER`, with none pending. In `18-8b` the program that asked for the restart waits for its own process to be ended. What should wake `MSGSRV32` is not known.
- By symptom this is [issue 0004](../issues/0004-osr2-shutdown-screen-without-callback.md). The cause of these three was found later: [the shutdown deadlock of Windows 95](windows-95-shutdown-deadlock.md).
- With the fix, 2 of 70 restarts of the loops stalled; before it, none of 32 with 1.7 and none in the loops with 1.6. The two series ran on different machines. `18-3` shows that the fix is not needed for a stall; that the fix makes it more frequent is not excluded.

## 5. Host tests

- `vmm_file_test`, `vmm_plat31_test`, `vmm_pnplife_test`, `vmm_gate_test`, `vmm_gate_load_test`, `vmm_sched_test`, `vmm_sync_test`, `vmm_hio_test`, `vmm_wdm_test`, `winmm95_ks_test` and both forms of `wklog_privacy_test` passed on `1688107d4`. After it, `ce4dd75ff` queues a refused cancellation; `vmm_pnplife_test` was run again on it and passed with 3629 checks, the others were not.
- Altered copies: `vmm_file_alter.py`, 35 faults caught, on `1688107d4`; `vmm_native_alter.py`, 6 caught, on `ce4dd75ff`.
- The MSVC 6.0 build of the `vmm` group ended with exit 0 on both.
- The diagnostic log's inventory (`hostctl_collect_formats.txt`) was read against the changed code. The new texts are one fixed line of the audio shutdown and two of the PnP manager, which carry a request's number and, in the log, the stack's number in place of the device's name. `HOSTCTL log collect` gives out none of the three and counts them as omitted.

## 6. What is not shown

- The hang with the unfixed image and its absence with the fixed one, in one series.
- The hang without an adapter.
- Any failure rate, for the hang or for the stall at the shutdown.
- The cause of the stall at the shutdown: found later, see section 4.
- The parts that record 0021, section 3.5, leaves as they were: registry calls before the worker first runs and after the shutdown has begun, and the VMM's page locks and CONFIGMG's other services in a pass. They are in task 1.26 of the [release 2 roadmap](../roadmap-release-2.md).

The seven memory images are kept for issue 0004 and task 1.26.
