# The shutdown deadlock of Windows 95

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was read for [issue 0004](../issues/0004-osr2-shutdown-screen-without-callback.md). All readings are emulator readings: QEMU, Windows 95 OSR2, 64 MB, `-icount shift=4`. Windows 95 retail and real computers were not read. The addresses come from the saved memory, where the loaded code of OSR2's own `KERNEL32.DLL`, `KRNL386.EXE` and `VWIN32` was disassembled, used for facts only. The files on that disk (OSR2 base image, SHA-256 `61da28e6123dafedb79430a635afa5fd291c366306f51c5e0552beb2aea74d50`):

| File | Version | SHA-256 |
|---|---|---|
| `KERNEL32.DLL` | 4.0.0.1111 | `e50329ab9bc89268a1eecf435ab04400ade702d349cb934ae83d38f9a3339435` |
| `KRNL386.EXE` | 4.0.0.1111 | `9518bc4d2db4b46abc3a39add88f8f6f05ebf189852b36ff4f296c54b27b446c` |
| `VMM32.VXD`, which holds `VWIN32` | none | `883c87bed0bb0288fa7220523e745a2bbc2788ce856ce23a52a58c711655295d` |

In short: Windows 95 can suspend a thread that owns a lock of `KERNEL32` and then wait for that lock itself. The shutdown never ends. It was seen with winwdm and without it, and a test without winwdm brings it about at will.

## 1. The closed wait

1. A program calls `ExitWindowsEx`. Near the end of the shutdown its thread runs a loop in `KRNL386` (segment 1, 73B9 to 73CD): it waits, with a time limit of 7FFFFFFF ms and again and again, for its own process to end.
2. Each pass of the loop calls `KERNEL32`'s wait (BFF96976), which takes two locks for a moment: the global lock at BFFBFA64 (taken at BFF74398, given back at BFF743D3), and a critical section at BFFBFA00 (taken at BFF74230, given back at BFF7426D) while it looks up the process.
3. Thread 1 of Windows' own kernel process runs the exit (`KERNEL32`, BFF9647F). It calls `VWIN32` service 2A003A, which suspends every thread of every other process (C026A93D). The service does not look at who owns the two locks.
4. If the program's thread owns one of them at that moment, it keeps it, because it no longer runs. Thread 1 then waits for that lock without a limit, and nothing else gives it back.

## 2. The memory images

| Image | winwdm | How | SHA-256 | Lock | Its owner | Who waits |
|---|---|---|---|---|---|---|
| `18-1` | 1.7, build B | a restart loop | `9535ddb18806a2bd55b6ee227a5d0b66deb93586650e4a3fff9bd126c98bd545` | global lock | the thread that asked for the restart, suspended | thread 1 |
| `18-3` | 1.5 | restart after a Setup | `ac822ed67d7f4571f88c3c595177514f470f0636a888a170d33a5ac568027cbc` | global lock | the same | thread 1 |
| `18-8b` | 1.7, build B | a restart loop | `9c0a61f16647f21f6a6447e69b79b92148d20371e03e0efe6b7297cf6553bbf1` | global lock | the same | thread 1 |
| `20-3` | 1.7, build A | a restart loop | `182940cb664d8667463b6c9d64153abedad6a39cd1cddf304756bd3ebaf2eecd` | global lock | the same | thread 1 |
| `20-5` | 1.7, build A | a restart loop | `2c615b935284430c10fff6669b70a9e2d73ecb0808f8f2f6671b0f6fbdb5a15f` | global lock | the same | thread 1 |
| `loop-8` | none | a restart loop | `ef8927712fee7d5ecae59ce35cac9f31a876353194b6562f76f787d993ab9f85` | critical section | the same | thread 1 |
| `in-2` | none | the hold of section 3 | `f0a0a93da2a057f5e922e5373fa34b66d6278777199f2837c23e59f1ca7dfee2` | global lock | the same | thread 1 |
| `in-3` | none | the hold of section 3 | `bcba1869d2cbabeddee1a5a8e00b8988ec89def507556ca6522819534a0e0deb` | global lock | the same | thread 1 |
| `in-3b` | none | the hold of section 3 | `ecc327a90dad53112acf05bca299b9fadb28c5475900ae92f9e591dad2445a15` | global lock | the same | thread 1 |

Build A is the 1.7 candidate M4a, without the registry fix of [design record 0021](../design/0021-file-worker-at-kernel32.md), section 3.5 (`W100.386` `6bc7443903bfbc4787e3a15f0b5d4e75414c58fe3ef1dcb2b95f90e6cced2371`); build B is M5, the released 1.7 (`W100.386` `f9152fb89849de9c50e19ba3f400cb99a1b0f200e09b0f9c554258e63b939e45`).

The five images with winwdm are those of the queue jobs `rig95-loop18-1`, `-loop18-3`, `-loop18-8b`, `-loop20-3` and `-loop20-5`; the other four are those of `ww95stall-loop-8`, `-in-2`, `-in-3` and `-in-3b`. The hashes were taken from the saved files. In each image the page tables were walked, and the locks, the owner's thread object, its suspend count and the lock's waiters were read by a script (`checkany.py` for the global lock); the critical section was read by hand. The images and the scripts are kept, not tracked.

- The threads of the other processes were all suspended once. In the images with the global lock no thread of Windows' kernel process was suspended.
- In `loop-8` the exit was one service further (2A0038). It had suspended the kernel process's other threads too and waited for the critical section, whose owner stood at BFF7426D, the start of giving it back.
- In the five images with winwdm no address of `WINWDM.386` or of a hosted driver is on the owner's or the waiting thread's stack in ring 0. WINWDM's worker slept.
- In those five `MSGSRV32` waits for an event. It is a suspended bystander.

## 3. The moment forced, without winwdm

The guest is Windows 95 OSR2 with only the test agent: no winwdm, no USB controller. Through QEMU's debugger the thread in the loop was held at one address, by pointing it at a two-byte loop on its own stack, and sent back once Windows had suspended it or had restarted. No byte of Windows' code was changed.

| Held at | Lock owned there | Runs | Shutdown |
|---|---|---|---|
| BFF969CE | the global lock | 3 | none ended within 240 seconds; the same screen, the closed wait in all three images |
| BFF96990, just before it is taken | none | 5 | 5 of 5 ended |

- Queue jobs: `ww95stall-in-2`, `-in-3` and `-in-3b`; `ww95stall-out-4b` with five restarts. Their transcripts name the address, the lock's owner and the end of each shutdown.
- Jobs without a reading: `in-1` and `out-1`, where the rig's condition for the thread was wrong and nothing was held; `out-2` and `out-3`, where the thread was held and the rig did not see it suspended within 90 seconds. That rig did not watch for a restart; the one of `out-4b` did, and saw Windows restart within two seconds of each hold. `out-3b` and `out-4` were cancelled before a result.

## 4. How often

Restarts asked for by the test agent. A stall is a shutdown that had not ended after 240 seconds.

| Windows 95 OSR2 with | Machine 1, ended | Machine 1, stalled | Machine 2, ended | Machine 2, stalled |
|---|---|---|---|---|
| no winwdm, no USB (`ww95stall-loop-1` to `-10`) | 102 | 1 | 125 | 0 |
| winwdm 1.6, rdc-usb-windows, a USB serial adapter (`loop19`) | 67 | 0 | see below | see below |
| winwdm 1.7 build A, the same devices (`loop20`; on machine 2 `loop17`) | 58 | 2 | 32 | 0 |
| winwdm 1.7 build B, the same devices (`loop18`) | 84 | 2 | not counted | not counted |

- On machine 2, 1.6 had no stall at a shutdown in the loops of the [earlier record](windows-95-registry-in-event-pass.md); four of them hung at a start instead, so they are not counted here. That record's 2 of 70 for the released build is an earlier count of the same series, before it ended; its 0 of 32 is the entry of build A on machine 2.
- The stall with 1.5 (`18-3`) came at a restart after a Setup and is in none of these counts.
- The count without winwdm shows that Windows 95 stalls by itself.
- Every stall that was not forced was on machine 1. There, 1 of 103 without winwdm and 4 of 146 with 1.7 do not show a difference (Fisher's exact test, p = 0.41), and 0 of 67 with 1.6 against 4 of 146 does not either (p = 0.31).
- The series differ in more than winwdm: the USB devices and drivers, and the Setups run before the loop.
- A thread holds the locks for a very short time, so anything that changes the timing can change the rate, winwdm and the load of the machine included.

## 5. What is not shown

- The rate on a real computer, on Windows 95 retail, or for a shutdown from the Start menu, where another program's thread asks for it.
- The cause of the first stall of issue 0004, which left no memory image.
- Whether winwdm changes the rate.
