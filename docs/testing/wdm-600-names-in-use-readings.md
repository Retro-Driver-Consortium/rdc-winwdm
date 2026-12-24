# Readings of the WDM 6.00 names that drivers use

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The guest readings of design record [0192](../design/0192-wdm-600-names-in-use-nt.md). Every one is a single emulator reading, on QEMU 11.1.0 without hardware acceleration, on a fresh overlay of an installed system. Nothing was read on a real machine.

## 1. NT 3.1 to 4.0

`WDMHOST.SYS` at the 6.00 level (`HOSTCTL wdm120 600`) loaded two test drivers: `WK6USE.SYS` on QEMU's `edu` device, which has an interrupt the driver can raise, and `WKW600T.SYS` on `pci-testdev`. The images were built from commit `1dae05a73`, whose code is the branch's last. `HOSTCTL.EXE` was that of the 1.6 kit.

| System | Processors given | `WK6USE.SYS` | `WKW600T.SYS` | Run |
| --- | --- | --- | --- | --- |
| NT 3.1, build 528 | 1 | 70 checks, 0 failed | 74 checks, 0 failed | `wdmexact-use-nt31-r5` |
| NT 3.5, build 807 | 1 | 70 checks, 0 failed | 74 checks, 0 failed | `wdmexact-use-nt35b-r5` |
| NT 3.51, build 1057 | 1 | 70 checks, 0 failed | 74 checks, 0 failed | `wdmexact-use-nt351-r5` |
| NT 4.0 SP1, build 1381 | 1 | 70 checks, 0 failed | 74 checks, 0 failed | `wdmexact-use-nt40-r5` |
| NT 4.0 SP1, build 1381 | 2 | 70 checks, 0 failed | 74 checks, 0 failed | `wdmexact-use-nt40mp-r5` |

The last row is the overlay of an installation made for several processors, started with two; the test drivers do not print how many the kernel used.

In each run the host's self-test gave 52 passes and its one known failure, `IoGetDeviceInterfaces(KSCATEGORY_AUDIO)`, which needs an audio device. The three images on the guest's disk had the hashes below, and the system shut down by itself.

What the lines show, the same on all five:

- **`ObDereferenceObjectDeferDelete`**: called at `PASSIVE_LEVEL`, `APC_LEVEL` and `DISPATCH_LEVEL`, the file object's close came once, from another thread, at `PASSIVE_LEVEL`. A dereference that was not the last closed nothing. The control, a plain dereference at `PASSIVE_LEVEL`, closed in the calling thread before it returned.
- **`IoConnectInterruptEx`**, **`IoDisconnectInterruptEx`**: connected by line, by message with a fallback routine, fully specified and by line again, each connection counted exactly the one interrupt raised for it. After the last disconnect the device asked once more and no count changed.
- **`EtwWrite`**: success at `HIGH_LEVEL` and for each of 70 registrations; `STATUS_INVALID_HANDLE` for a handle that was unregistered and for 0.

The first run on NT 3.51 did not start: that system's usual QEMU settings leave the local APIC out, and QEMU then refuses the `edu` device. The reading above has the APIC.

## 2. Windows 7

`WK6USE.SYS` as a plain driver on Windows 7 SP1 x86, build 7601, one processor, run `wdmexact-win7-r3`, with the system's own routines. The driver had no device there, so interrupts were not connected and only the refusals were read. The image was an earlier build of the same probe (SHA-256 in section 3).

| Call | Windows 7 | The host |
| --- | --- | --- |
| The three deferred dereferences | closed once, by another thread, at `PASSIVE_LEVEL` | the same |
| Threaded DPC | ran at `PASSIVE_LEVEL` | runs at `DISPATCH_LEVEL`, as Windows does with threaded DPCs off |
| `EtwWrite` with 129 descriptors, provider not enabled | success, where the page says invalid parameter | the same |
| `IoConnectInterruptEx`, `Version` 0 or 9 | `STATUS_NOT_SUPPORTED`, `Version` then 3 | the same |
| `IoConnectInterruptEx`, fully specified, no processor | `STATUS_INVALID_PARAMETER` | the same |
| `RtlIsNtDdiVersionAvailable`, 14 versions | TRUE for the five from 5.0 to 6.1 without a service pack or sub-version | the same |
| `RtlIsServicePackVersionInstalled`, 14 versions | TRUE for 0x06010000 and 0x06010001 only | the same |
| Power settings without a value | none for away mode, the battery, the lid and an unknown setting | the same |
| Power settings with a value | first call from another thread, after the registration returned; the values are its power scheme's | first call before the registration returns; fixed values |
| `IoIsWdmVersionAvailable` (6,0) and (6,1) | TRUE and FALSE | TRUE and TRUE |

This Windows 7 reported Service Pack 1 and still answered FALSE to `RtlIsServicePackVersionInstalled` for 0x06010100. The page says it should be TRUE. The host reports no service pack, so the case does not arise there.

The answer for (6,1) is the reading record [0086](../design/0086-nt-wdm600-and-kmdf.md), section 3.2, waited for. The host was changed after these readings: it answers FALSE for (6,1) since, as every run of section 4 read.

## 3. Files

| File | SHA-256 |
| --- | --- |
| `WDMHOST.SYS` | `af497dfe1480b1d300b27525b52f393c5fb38fa54c5d41683911b2821188e060` |
| `WK6USE.SYS` | `e3d341163ab73bf06b72d121a25451c92088b752ac9b589999a6382dbe8cb1fb` |
| `WKW600T.SYS` | `389ce16d11cfd245076e7fb143d578867f243889ee955f8d9be0f517b44968b3` |
| `HOSTCTL.EXE` | `c5dc3a6bca34a0dc84c70e65a91ac1dd2d0b51911cfdf221f4a33ca9e3ef50c0` |
| `WK6USE.SYS` on Windows 7 | `0c62ba8b040c07601ee439d3f3dcab67a43cc44a0ebeba51b94a0da9ee327140` |

## 4. The last four names

The readings of design record [0194](../design/0194-last-four-wdm-names-in-use-nt.md), taken the same way with later builds of the same three images. The first four ran the build of commit `455c2f119`. NT 3.1 ran the next one, `9c8202acb`, which differs in the probe's judgement for NT 3.1 alone; `WDMHOST.SYS` and `WKW600T.SYS` are the same files in both.

| System | Processors | `WK6USE.SYS` | `WKW600T.SYS` | Count of critical regions | Run |
| --- | --- | --- | --- | --- | --- |
| NT 3.5, build 807 | 1 | 76 checks, 0 failed | 74 checks, 0 failed | found at 1AEh, one byte | `wdmexact-use-nt35b-r7` |
| NT 3.51, build 1057 | 1 | 76 checks, 0 failed | 74 checks, 0 failed | found at @351@, one byte | `wdmexact-use-nt351-r7` |
| NT 4.0 SP1, build 1381 | 1 | 76 checks, 0 failed | 74 checks, 0 failed | found at D0h, a dword | `wdmexact-use-nt40-r7` |
| NT 4.0 SP1, build 1381 | 2 | 76 checks, 0 failed | 74 checks, 0 failed | found at D0h, a dword | `wdmexact-use-nt40mp-r7` |
| NT 3.1, build 528 | 1 | 76 checks, 0 failed | 74 checks, 0 failed | from the list, not searched for | `wdmexact-use-nt31-r8` |

- **`KeAreApcsDisabled`**: FALSE before and after a critical region, TRUE once and twice inside it, and TRUE with a kernel mutex held. Windows 7 gave the same seven answers. NT 3.1 answers FALSE with the mutex held. Each search gave the listed place, on both threads. No kernel outside the list was read.
- **`KeSetTargetProcessorDpc`**: with two processors the DPC for each ran on that one. With one processor it ran once with its arguments.
- **`PoSetSystemWake`**, **`PoGetSystemWake`**: the mark was on the IRP that was given it and not on another, was gone after `IoReuseIrp`, and was on none of 63 IRPs allocated where a marked one had been freed. A wait/wake request of `PoRequestPowerIrp` had no mark on arrival and had it once set. On Windows 7 the probe does not make these calls: its first build, which made them there on IRPs without a device, stopped the system.

The first run on NT 3.1 stopped with 0x0000000D (`MUTEX_LEVEL_NUMBER_VIOLATION`). The probe waited for a mutex initialised with level 0, as drivers for later Windows do, and NT 3.1 takes no such wait. The probe now gives its mutex level 1. The host of that build did not help a driver that uses level 0 there; since record [0200](../design/0200-driver-mutexes-on-nt-31.md) it does, and the probe uses level 0 again.

| File | SHA-256 |
| --- | --- |
| `WDMHOST.SYS` | `5a059f15a03b6c2707ec44cd79d5dfe30a5b27e2fe1ba504a5320fa8d40a03c8` |
| `WKW600T.SYS` | `4782b7a42fdf73984ac2f9d313b79eee7cfbe3f718bcc08f0abb9f0db34e4897` |
| `WK6USE.SYS`, on NT 3.5 to 4.0 and on Windows 7 (run `wdmexact-win7-r9`) | `d0675d8fbd26db6f92d7141c9f37ae75d094efba1ed1e2df98fc75c682319634` |
| `WK6USE.SYS`, on NT 3.1 | `0a4bb79c261eab0100e5c59e554652d1332c9834758100b6f7785e60101fff64` |

## 5. Not read

- A device with more than one line interrupt, a line that fails after another was connected, and a resource list with device-specific data: host-tested only.
- Service packs other than those above, and NT 3.1 to 3.51 with several processors.
- A driver other than the two test drivers.
