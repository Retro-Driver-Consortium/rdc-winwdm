# Kernel stack for registry writes on NT 3.1 to 3.51

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The readings of design record [0204](../design/0204-kernel-stack-for-registry-writes.md). All are emulator readings, on QEMU without hardware acceleration, 64 MB, one processor, NTFS system disks, with QEMU's USB sound device (`usb-uac`, UAC 1) and the drivers of usb-windows 0.2.1.0. Nothing was read on a real machine.

## 1. The fault

NT 3.51, build 1057, the `WDMHOST.SYS` of the 1.7 kit (SHA-256 `99009c95711d...`): the kit installed, installed again over itself by the Setup under test, then the USB drivers. The next start stopped with 0x0000007F, first parameter 8. The disk as that start found it was kept and started again:

| Host | Disk | Starts with the device | Runs |
| --- | --- | --- | --- |
| 1.7 | first | 7 of 7 stopped | `ww18df-mk-1`, `-play-1` to `-3`, `-old3-1` to `-3` |
| 1.7 | second, made the same way | 1 of 1 stopped | `ww18df-mk-2` |
| changed | first, nothing else on it changed | 3 of 3 started, the sound device played and recorded | `ww18df-fix7-1` to `-3` |

A start of the first disk without the sound device went through under the 1.7 host, and the start after it, with the device, did too (`ww18df-swold-1`): the hive had grown in the first.

At the stop the memory and the registers were kept. The task register pointed at the double fault's task; the main task had its stack pointer 32 bytes below the thread's limit (`fa428000`, the stack from there to `fa42a000`), in `ntfs.sys`. Depth below the top of the stack:

| Depth | Where |
| --- | --- |
| 1,604 | `WhIoRegisterDeviceInterface`, called through `rdcuaud.sys` and the host's start of its device |
| 4,332 | the call of `ZwSetValueKey` in `WhSetValue`, below `registerInterfaceOf` |
| 5,340 | `NtSetInformationFile` |
| 5,496 to 8,176 | `ntfs.sys` |

The `SYSTEM` hive had the same length (1,150,976 bytes) and the same free cells on disks that stopped and disks that did not. On the two that stopped, the hive file's run list filled its only extension record (1,016 of 1,024 bytes used). On two that started (`ww18df-mf-1`, `-m17-1`) it had been split over two records already.

## 2. What the writes use

A measuring build, not kept, filled the free stack before each registry write and read it after. On the first disk, two runs with the same figures (`ww18df-meas-g1`, `-g2`), counted from 128 bytes below the caller:

- the deepest write of a value: 4,300 bytes, an interface's `Identity` (the build logged each new maximum: 452, 820, 3,136, 4,300);
- the deepest making of a key: 1,412 bytes.

That the deepest write is the one that grew the hive is inferred from section 1's stack.

`IoRegisterDeviceInterface` was entered with 5,476 to 6,608 bytes left.

## 3. A system already stuck

The first disk again: started without the sound device, the changed kit's Setup run over the 1.7 kit, restarted with the device. Setup ended, the host on the disk was the changed one, and the device played and recorded: 2 of 2 (`ww18df-stuck7-1`, `-2`).

## 4. Whole runs with the changed host

Setup, the USB drivers' Setup, a start with the sound device that plays and records, both removals. The kit's Setup was a test build of 1.8, the host the changed one (SHA-256 `81e7dda76c32...`).

| System | Kit | Checks passed | Run |
| --- | --- | --- | --- |
| NT 3.51 | new kit | 23 of 23 | `ww18df-f7-fresh-nt351` |
| NT 3.51 | upgrade of 1.7, no host registered | 27 of 28 (phase9-done failed) | `ww18df-f7-noreg-nt351` |
| NT 3.51 | the same, again | 27 of 27 | `ww18df-f7b-noreg-nt351` |
| NT 3.51 | upgrade of 1.7, host registered by hand | 28 of 28 | `ww18df-f7-reg-nt351` |
| NT 3.50 | upgrade of 1.7, no host registered | 28 of 28 | `ww18df-f7-noreg-nt35b` |
| NT 3.1 | new kit | 20 of 20 | `ww18df-f7-fresh-nt31` |

The one check of `ww18df-f7-noreg-nt351` that failed is the rig's: it read the guest's end mark of the last start while the file was still empty. The file was complete afterwards, and every check of the guest passed.

On NT 3.51 a longer run with the sound device and the changed host (`ww18df-usb7-nt351`): three starts, with UAC 1 on UHCI, UAC 2 on EHCI and QEMU's `usb-audio` (playback only). In each the device played, was unplugged while a program played, was plugged in again and played again; the first two recorded before and after as well. All three starts went to their end and shut down.
