# The VMM backend's PE loader, first stage, as read on QEMU

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Roadmap task 3.1: the imported tree's reading of the VMM image's PE loader, first stage, brought into this folder from `src/qa/evidence/vmm-pe-loader.txt`, which stays where it is (`src/qa/RESULTS.md` and the README cite its path; `AGENTS.md`, "Repository layout"). Nothing was run again for this record: each line says what that file says was read. Every reading is on QEMU and a single reading, and the file names no commit of the tree it read.

## 1. What was read, and how

| Item | As the evidence states it |
|---|---|
| The loader | `src/kernel/vxd_loader.c`, reached through the control code `WK_IOCTL_LOAD` (8337201Ch) by `W32_DEVICEIOCONTROL`; a Win32 program, `src/qa/load_client.c` (`LOADTEST.EXE`), sends the bytes of an x86 `.SYS` file |
| What it does | maps the image into locked system pages, applies the HIGHLOW base relocations, links the imports against the services of the VMM backend and reports each name it lacks as `module!name` (such a slot is linked to a stub returning `STATUS_NOT_IMPLEMENTED`); when nothing is missing, or with "run", makes a `DRIVER_OBJECT` and `DRIVER_EXTENSION`, calls `DriverEntry`, sends `IRP_MJ_CREATE`, one buffered `IRP_MJ_DEVICE_CONTROL` and `IRP_MJ_CLOSE` to the driver's first device, calls `DriverUnload` and frees the pages |
| The test driver | `src/qa/vmm_load_test.c` (`WKLOADT.SYS`), built as an ordinary NT driver; its control code returns the input XOR 57444D21h plus the number of creates, so the input 12345678h is expected to reply 45701B5Ah |
| The guests | Windows 95 (`w9x/win95q.raw`) and Windows 98 (`w9x/win98q.raw`, run with `-nic none`), which printed the same lines; QEMU 8.2.2 TCG, `-machine pc,acpi=off -cpu pentium2 -m 64`; `src/qa/w9x_boot.py` copies `WINWDM.386` to the system folder and adds it to the `[386Enh]` section, one boot, one start-up batch |
| The files read | `WINWDM.386` SHA-256 `3e3f140d0ef324ec13e7d8425c8e14a6578c737b081a1c4d2f56cf20b839deea`, `WKLOADT.SYS` `45df76601060af3a7347fdddd03ecef11eb6868c8661d842acf3cf26b7f0aaa4`, `LOADTEST.EXE` `3d7c751c0fc153a512baadb2d96bc78e428e156872c7650e171e30132d74e6d0`, `ICHAUD.SYS` `06f87017fd0ea01e6203418864c6819990edc85ee54ed8199e3f37ccc73a3f15` |

The batch was `WKLOADT.SYS`, `ICHAUD.SYS`, `ES1370MP.SYS`, `WKLOADT.SYS`. The `WINWDM.386` hash is the one `vmm-stage-2.md` states for the image built from source (its section 1).

## 2. What was observed

| Image | Size | Imports | Missing | `DriverEntry` | Control | Result |
|---|---|---|---|---|---|---|
| `WKLOADT.SYS` | 20,480 bytes, image 20,480 | 6 | 0 | status 0, one device | status 0, reply 45701B5Ah (4 bytes), unloaded | "loader test PASS", both times it was loaded |
| `ICHAUD.SYS` (Microsoft, unchanged) | 36,240 bytes, image 36,864 | 30 | 11, all `portcls.sys` names | status 103h, no device | status 103h, no reply | not run: its missing names were reported |
| `ES1370MP.SYS` (unchanged) | 37,520 bytes, image 40,960 | 53 | 31, of `ntoskrnl.exe` (DPCs, timers, work items, events, `IoGetDmaAdapter` and others), `HAL.dll` (`ExAcquireFastMutex`, `ExReleaseFastMutex`) and `portcls.sys` | status 103h | status 103h | not run: its missing names were reported |

The QEMU debug console of both systems showed the kit's start-up checks, then "WINWDM loader: image mapped", "WKLOADT: DriverEntry", "WINWDM loader: DriverEntry succeeded" and "WKLOADT: unloaded" for both test loads. The lines quoted above are the COM1 output of Windows 95.

## 3. What the evidence says was not done

Its own list of next stages: the host's PortCls and KS code on this backend, DPCs and timers, event waits, a PCI enumerator and resource assignment, interrupts through VPICD, `IoGetDmaAdapter` with physically contiguous common buffers, work items, registry keys and a Win32 or WinMM client path. It also says Windows 3.1 needs a 16-bit client for the loader and "it was not run". Later stages are recorded in `vmm-stage-2.md` and `vmm-stage-2-names.md`.

Not read here: any system other than Windows 95 and Windows 98; any run on a real machine; a second run of any line.
