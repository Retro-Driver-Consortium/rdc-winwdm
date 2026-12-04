# The driver host as the host of bus drivers: host tests, imports and guest readings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was read for design record 0003 (roadmap tasks 4.4 to 4.6). Every guest reading here is on QEMU, and each was taken once: single readings. The host's log lines quoted are as it wrote them to I/O port 0xE9, which QEMU's debug console wrote to a file on the host side; the files named in section 6 hold them whole.

## 1. What was read, on what

- **The code:** `wt/ntgaps` at `dbc822b`. Built as `docs/testing/build-reproduction.md` builds, with the same tools; `WDMHOST.SYS` (SHA-256 `9666bd053748b55974b3cf893f6ceff7da19954524b587f1a126bda04c823eec`) and `WKBUS.SYS` (`c8103ddc3eb379f767efdcd5d7586a91b787ef6b1bfcdc287e147894215da565`) built again from that commit give the same bytes as the files the readings of sections 4.3 to 4.5 used; `HOSTCTL.EXE` was built from the same source as at `67171fb`, where a second build differed from the one read only in its link time stamp (bytes `0x88` and `0x89`).
- **The driver under test:** rdc-usb-windows' `rdcuxhci.sys`, its qemu flavour as its build placed it in `out/wdm/x86/qemu/` at `dev` `7a2d225` (535278 bytes, SHA-256 `c46e241277aa5bc178a17daac76dd578306f49805270672bf1cf3be6e18422e6`), with the INF built beside it (`rdcuxhci.inf`, 157 hardware IDs). Neither is tracked here.
- **QEMU** 11.1.0 for Windows, built from the QEMU repository (`https://gitlab.com/qemu-project/qemu`) at commit `e470268ff4` (the commit as `qemu-system-i386 --version` reports it, abbreviated), machine `pc` (i440FX), CPU `pentium`, 64 MB, no network. Devices: `qemu-xhci` (1B36:000D, a 64-bit memory BAR), `pci-testdev` (1B36:0005), `pci-bridge` (1B36:0001, class 0604), `usb-mouse`, `usb-storage` on a blank 4 MB image.
- **The guests:** installed NT 4.0 (build 1381), 3.51, 3.5 and 3.1 (build 528), each from a copy-on-write overlay on its installed disk, logged on as Administrator; the floppy carried the files and a `RUN.CMD`, typed at a command prompt; at its end the guest was shut down from the logon box's Shut Down. The guest-driving scripts are outside this repository (they drive QEMU's monitor and read the floppy image back).

## 2. Host tests

`make check` in `src` with the host's `gcc` 15.2.0 and GNU Make 4.4.1 under WSL 2, at `dbc822b`, and again at each later commit this record reads; since record 0003's callback rundown and detach barrier moved into `src/host/hrundown.c` it also runs `hrundown_test`, which printed "Driver host rundown: 415 checks of callback registration, notification, unregistration from inside and outside, 24 notifications at once, a notification without pool, an unregistration while pool fails, unregistrations twice and of a freed handle refused safely (the old order caught), and the detach barrier in fixed interleavings with two broken barriers caught, passed." The same test run against `hrundown.c` as it was at `ef48329` fails 8 checks, among them the unregistration that returned while its routine still ran. Before that: the seven programs of the import as before, and `htree_test`, which printed "Driver host tree: 46 checks of driver ranks, key names, the PCI walk through bridges, BAR decoding, teardown order and the version answer passed."; `make` exited 0.

## 3. Imports

- **The host's own:** `WDMHOST.SYS` imports 68 names from `ntoskrnl.exe` and 20 from `hal.dll` (one more than at `4e8187a`: `IoRegisterShutdownNotification`); every one is exported by NT 3.1, 3.5, 3.51 and 4.0, read from each system's own `NTOSKRNL.EXE` and `HAL.DLL`.
- **The drivers':** `src/qa/host_resolve.py` against rdc-usb-windows' import lists at `dev` `7bc461a` (`scripts/imports/rdcuxhci.sys-x86.allow` SHA-256 `b849d53c0686beb874f98dfac22e34c1fd17fef4c18e4bacfe684eae7e694b4d`, `rdcuehci.sys-x86.allow` `e702d9827d629166709c382375e1d142ac8f3a3b67dfebe8e775a27672336822`, `rdcucm.sys-x86.allow` `1082ba0bc8669123e47f69324e20bed97bd5295df60c93b727e8e94885c69f59`) and the systems' files (`NTOSKRNL.EXE` and `HAL.DLL` of NT 3.1: `3a73765d...`, `301e7d13...`; 3.5: `53fbab64...`, `14204502...`; 3.51: `16a0f9e2...`, `29b9283b...`; 4.0: `50732823...`, `63de7f6c...`, the first eight hex digits of each SHA-256 shown):

| Image (imports) | NT 3.1 | NT 3.5 | NT 3.51 | NT 4.0 |
|---|---|---|---|---|
| `rdcuxhci.sys` (77) | none missing; 33 from the host | none; 24 | none; 23 | none; 19 |
| `rdcuehci.sys` (55) | none; 29 | none; 20 | none; 19 | none; 14 |
| `rdcucm.sys` (66) | none; 31 | none; 21 | none; 20 | none; 16 |

  On NT 3.51 the host's exact `InterlockedIncrement` and `InterlockedDecrement`, used before the kernel's there, are counted as the host's (the first count of this table, before the script took that table in, had them as the system's).

  The same lists against the host at `4e8187a` (its tables read by the same script): `rdcuehci.sys` missing `HalSetBusDataByOffset`, `KeTickCount` and `ZwWaitForSingleObject` on NT 3.1, `rdcucm.sys` missing `KeTickCount` and `ExCreateCallback` on 3.1 and `ExCreateCallback` on 3.5, as the study found; nothing missing on 3.51 and 4.0. This is a reading of names, not of behaviour: `rdcuehci.sys` and `rdcucm.sys` were not run (section 5).

## 4. Guest readings

### 4.1 The DMA adapter for an xHCI controller, with the host unchanged

`WDMHOST.SYS` as placed (`0426c20b...`; replaced since, section 4.9), `HOSTCTL install rdcuxhci rdcuxhci.sys PCI\CC_0C0330`, `HOSTCTL start`, one `qemu-xhci` on bus 0.

- **NT 4.0:** `host: DMA adapter master=1 sg=1 max=ffffffff map registers=524289`, two common buffers allocated (409600 and 4608 bytes); then `rdcuxhci: CAPLENGTH/HCIVERSION dword=00000000`, `rdcuxhci: init REFUSED at step=00000004`, `host: rdcuxhci start device -> c0000182`. No stop; the shutdown ended normally.
- **NT 3.51:** the same adapter (524289 map registers), the same zero register and refusal.

So the HALs of NT 4.0 and 3.51 give an adapter for `rdcuxhci.sys`'s description (32-bit scatter/gather master, `MaximumLength` 0xFFFFFFFF), with one map register per page of 4 GB plus one. The zero register was the HAL's handling of the 64-bit BAR (record 0003, section 3.8). With the changed host, NT 3.1's HAL gives `map registers=16` for the same description (section 4.4).

### 4.2 The first readings of the changed host

Readings taken while the code was written, on NT 4.0 unless named; each found something the code now handles, and is not repeated as evidence:

- Two WKBUS children enumerated, started with their function driver and filter, their properties, keys and interfaces read; on the departure of one, NT 4.0 stopped with `STOP: 0x00000036 (0x804BFF10,...)`, `DEVICE_REFERENCE_COUNT_NOT_ZERO` for the child's PDO, deleted by its bus driver in `IRP_MN_REMOVE_DEVICE` while the function driver and filter were still attached (now held until they detach: record 0003, section 3.2).
- `rdcuxhci.sys` matched nothing: its `HardwareIds` (157 IDs) overflowed the host's 2 KB read.
- `HalAssignSlotResources` failed with `c0000018` for `qemu-xhci` behind four bridges and with `c0000001` for each bridge; the bridges' BAR 0 read back unchanged after the sizing write; their interrupt lines got vector 0.
- On NT 3.1, `STOP: 0x0000000D`, `MUTEX_LEVEL_NUMBER_VIOLATION`, in `WKBUS.SYS`'s `AddDevice`, which took a `KMUTEX` of level 0 (the test driver now takes an event).
- On NT 3.5 the host logged `kernel 3.10`: NT 3.5's kernel marks itself 1.0 as 3.1's does and exports no `NtBuildNumber`.
- On NT 3.5 and 3.51 the bridge never matched its filter: their HALs read its slot as empty (the bus behind it was walked as a root the HAL counts).
- On NT 3.51 the second controller's `AddDevice` failed with `c0000035`, `STATUS_OBJECT_NAME_COLLISION`, and the first root hub was named `\Device\RDCURH1073741824`: NT 3.51's `InterlockedIncrement` returns the sign of the result, not the result.
- On NT 3.51, once the bridge was read, the controller behind it was given `efff4000` by the HAL and its first register read zero: an address outside the bridge's window.

### 4.3 NT 4.0: every step, at `dbc822b`

Devices: `qemu-xhci` at 0:5.0 (a mouse and the stick on it), `pci-bridge` at 0:6.0, `pci-testdev` at 0:7.0, a second `pci-bridge` behind the first, a second `qemu-xhci` behind it on bus 2 (a mouse on it). Installed: `rdcuxhci` (`/inf rdcuxhci.inf`), `wkbus` (`/inf wkbus.inf`), `wkfilt` (`/inf wkfilt.inf`), all three `WKBUS.SYS` or `rdcuxhci.sys`.

| Step | Observed (host log, `HOSTCTL` output) |
|---|---|
| Install | `INF settings: 8877 value(s) for 157 hardware ID(s) of rdcuxhci.inf; Function 1 for 157, Function 0 for 0`; `wkfilt.inf`: `Function 1 for 0, Function 0 for 2` |
| PCI walk | `host: PCI walk: 3 bus(es), 10 function(s), 5 stack(s) started` |
| 64-bit BAR | `host:   64-bit BAR 0: ffffffff ffafc004 as the HAL left it`, then `memory ffafc000 length 4000`; `rdcuxhci` started, its controller's registers read (`start device -> 0`) |
| xHCI behind bridges | `PCI 2:1.0 is behind a bridge: firmware BARs`, `memory fe600000 length 4000`, `interrupt line 11 -> vector 0`, `no vector for line 11: interrupt left out`; started, its root hub enumerated its mouse (record 0003, question 24) |
| DMA | `DMA adapter master=1 sg=1 max=ffffffff map registers=524289` for both controllers |
| Children | each controller's root hub (`USB\RDCUXHCI_ROOT_HUB`, `rdcuxhci` as its function driver, its interface `f18a0e88-...` on `\Device\RDCURH1`); the root hubs' USB devices (`USB\VID_0627&PID_0001`, `USB\VID_46F4&PID_0001`) as nodes with `no hosted driver`; WKBUS's two children with `wkbus` and upper filter `wkfilt`; the bridges started raw with `wkfilt` above |
| `busctl del 2` | `node 7 WKBUS\CHILD2 is gone`, `surprise removal -> 0`, two `deletion of ... waits for ... above it to detach` and their `deferred deletion ... done`, `remove -> 0`; no stop |
| `busctl add 3` | `bus relations: 2 reported, 1 new`, child 3 started |
| `eject 6` (a child) | `query remove -> 0`, interface disabled, `remove -> 0`; the tree shows it `removed` |
| `restart 6` | built and started again |
| `restart 2` (the bus FDO) | `query stop -> 0`, `stop -> 0`, `start device -> 0`, `bus relations: 3 reported, 1 new` |
| `rescan` | every started node's bus relations, nothing new |
| `eject 8` (a root hub) | `node 8 query remove`, its mouse removed first (`node 11 remove`), then `node 8 remove`; `restart 8` started it and enumerated the mouse again |
| `eject 0` (a controller) | `node 5 query remove`, `node 0 query remove`, then `node 9 remove`, `node 10 remove`, `node 5 remove`, `node 0 remove`: children first; `restart 0` started the controller, its root hub and its devices again |
| Shutdown | `host: node 15 shutdown power -> 0`, `node 0 ...`, ... `host: shutdown: 10 stack(s) told`, each controller after its root hub; `rdcuxhci:` logged its system power request for state 6 and `SuspendController: halted, USBCMD=00000000`; the guest reached "It is now safe to turn off your computer" |

Every `HOSTCTL` request returned status 0. `HOSTCTL list` showed the controllers' and root hubs' interfaces.

### 4.4 NT 3.1, 3.51 and 3.5

Devices: `pci-testdev` at 0:5.0, `pci-bridge` at 0:6.0, `qemu-xhci` at 0:7.0 (a mouse on it), a second `qemu-xhci` behind the bridge. The same three drivers; the host started, its tree read, one WKBUS child taken away, the tree read again, the guest shut down.

- **NT 3.1:** `host: KeTickCount kept by the host`; `host: HAL has no PCI handler, using configuration mechanism 1`; the bridge's BAR sized through mechanism 1 (`memory fea16000 length 100`, `interrupt line 10 -> vector 3a`); both controllers started, the one behind the bridge on bus 1 with `interrupt line 11 -> vector 3b irql 16` (translated as ISA, as on NT 3.1 every PCI function is), `DMA adapter master=1 sg=1 max=ffffffff map registers=16`; both root hubs started, the mouse a node with no driver; `PCI walk: 2 bus(es), 9 function(s), 4 stack(s) started`; the child's departure with its deferred deletions; `shutdown: 7 stack(s) told`; the guest reached its shutdown screen. No stop.
- **NT 3.51:** `host: kernel 3.51`; `host: PCI 0:6.0 (1b36:0001) is not shown by the HAL: read with mechanism 1`, then `wkfilt` above it; the 64-bit BAR of the controller on bus 0 put back (`64-bit BAR 0: ffffffff efff8004 as the HAL left it`); `host: PCI 1:1.0 is behind a bridge: firmware BARs` for the second, its line 11 translated by the HAL (`vector 3b irql 16`); both controllers and both root hubs started (`\Device\RDCURH1`, `\Device\RDCURH2`), `DMA adapter ... map registers=524289`; `PCI walk: 2 bus(es), 9 function(s), 4 stack(s) started`; the child's departure; `shutdown: 7 stack(s) told`; no stop.
- **NT 3.5:** `host: kernel 3.50`; the bridge shown by mechanism 1 and filtered as on 3.51; `DMA adapter master=1 sg=1 max=ffffffff map registers=16`; the first controller started with its root hub; for the second, behind the bridge, `common buffer 409600 bytes at 00000000 (0)` and `node 3 rdcuxhci start device -> c000009a`: NT 3.5's HAL refused the second 409600-byte common buffer in the 64 MB guest (record 0003, section 3.10); `3 stack(s) started`; the child's departure; `shutdown: 5 stack(s) told`; no stop.

[Design record 0077](../design/0077-nt-common-buffer-above-16mb.md) records two further NT 3.5 readings. In the second, the 64 MB guest could not allocate the 100-page buffer at controller start even with a 4 GiB ceiling. With the early contiguous reserve the host's log shows the reserve taken before the first image loads, the HAL returning NULL for 100 pages and the reserve serving them, and the controller, root hub and keyboard starting on NT 3.5 and NT 3.1 at 64 MB; at 128 MB on NT 3.5 the HAL serves the buffer itself beside the reserve. The record's section 4 lists each capture's SHA-256, the NT 3.51 reading and the registry checks of the rig that failed alike and are unrelated to DMA.

### 4.5 The saved shutdown log

The reading of section 4.3 was started again from its disk as it was after its shutdown: `HOSTCTL start`, then `HOSTCTL log /saved` printed 16714 bytes of the host's log as it stood after the shutdown requests, ending with the ten `shutdown power` lines and `host: shutdown: 10 stack(s) told`.

### 4.6 A failed restart, surprise removal with a handle open, the shutdown

At `468865e` (`WDMHOST.SYS` SHA-256 `53f60f49ae4713b7344a48aa957430e5fac3a768f2c199cc54daf9c3ff161650`, `WKBUS.SYS` `ba173717cc8e54608702bc427f440a752e709f8dec31b8b020e2c50536785dcb`, both the same bytes when built again from that commit), on NT 4.0 and NT 3.51, with the devices of section 4.3 but the stick. The readings of sections 4.3 to 4.5 were taken at `dbc822b`, before node references, the open-handle wait, the bounded shutdown and the failed-start teardown were added; these read those paths. `RUN.CMD` started the host, kept child 2's interface `\\.\WDMIF4` open for 60 seconds from a second command prompt (`HOSTCTL hold`), took child 2 away (`busctl del 2`), read the tree, waited, read it again, made the bus FDO's next start fail (`busctl fail`) and restarted it (`restart 2`), and the guest was shut down.

- **NT 4.0** (`review-nt40-*.txt`): `host: node 7 surprise removal -> 0`, `host: node 7: 1 open handle(s), removal waits for them`; the tree read then showed `7 surprise wkbus upper:wkfilt WKBUS\CHILD2`; when `HOSTCTL hold` closed its handle, `host: node 7: its handles are closed`, the two deferred deletions and `host: node 7 remove -> 0`, and the next tree had no child 2. `restart 2` returned `C0000001`: `node 2 query stop -> 0`, `stop -> 0`, `wkbus start device -> c0000001`, `host: node 2 failed with children: they go first`, then child 1's surprise removal, its deferred deletion and `node 6 remove -> 0` before the bus FDO's own removal; the tree showed `2 failed wkbus` with no children. The shutdown: `host: shutdown: 6 stack(s) told`, each controller after its root hub. No stop.
- **NT 3.51** (`review-nt351-*.txt`): the same: `host: kernel 3.51`; child 2's removal held while `HOSTCTL hold` kept its handle (`1 open handle(s), removal waits for them`, the tree showing it `surprise`), then `its handles are closed` and `node 7 remove -> 0`; `restart 2` returned `C0000001` with `node 2 failed with children: they go first` and `node 6 remove -> 0`; `shutdown: 6 stack(s) told`; no stop.

### 4.7 Removals held for a handle open below

At `976ec3a` (`WDMHOST.SYS` SHA-256 `66e45fec8f9459e9d892beea0e0ca7fd9d6a49e6687aacf82296b07699e851e7`, `WKBUS.SYS` as in section 4.6; both the same bytes when built again from that commit), on NT 4.0 and NT 3.51 with the devices of section 4.6, each scenario a boot of its own; in both, child 2's interface `\\.\WDMIF4` was kept open for 60 seconds by `HOSTCTL hold` from a second command prompt, the tree read while it was open and again after it closed, and the guest shut down.

- **A failed restart** (`held-nt40-a-*.txt`, `held-nt351-a-*.txt`): `busctl fail`, `restart 2` returned `C0000001`; `node 2 failed with children: they go first`, both children surprise-removed, then `host: node 2: 1 open handle(s) below, its removal waits for them`; the tree showed `2 failed wkbus (removal held)` with both children `surprise`. When the handle closed: `host: node 2: the handles are closed`, `node 6 remove -> 0`, `node 7 remove -> 0`, `node 2 remove -> 0`; the next tree showed `2 failed wkbus` alone. The same on both systems; no stop.
- **An eject of the parent** (`held-nt40-b-*.txt`, `held-nt351-b-*.txt`): `busctl del 2` (`node 7: 1 open handle(s), removal waits for them`), then `eject 2`, which returned 0: `node 6 query remove -> 0`, `node 2 query remove -> 0`, child 1 removed at once (`node 6 remove -> 0`), then `host: node 2: 1 open handle(s) below, its removal waits for them`; the tree showed `2 started wkbus (removal held)` and `7 surprise wkbus upper:wkfilt (removal held)`. When the handle closed: `node 2: the handles are closed`, `node 7 remove -> 0`, `node 2 remove -> 0`; the next tree showed `2 removed wkbus`. The same on both systems; `shutdown: 6 stack(s) told`; no stop.

### 4.8 IoDetachDevice without the spin lock, and a second eject of a held node

At `a0e963d` (`WDMHOST.SYS` SHA-256 `77cafbee0813c75744a9822599585818123f819760ec2707e32a2c2f04121cf1`, `WKBUS.SYS` as in section 4.6; both the same bytes when built again from that commit), on NT 4.0, the eject scenario of section 4.7 with a second `eject 2` straight after the first (`detach-nt40-*.txt`): child 2 held open, `busctl del 2` (`node 7: 1 open handle(s), removal waits for them`), the first `eject 2` returning 0 with child 1 removed at once (its deferred deletion done through the changed `IoDetachDevice`) and `node 2: 1 open handle(s) below, its removal waits for them`, the second returning 0 with `host: node 2: removal already held` (one hold, counted once); the tree showed `2 started wkbus (removal held)`. When the handle closed: `node 2: the handles are closed`, the two deferred deletions, `node 7 remove -> 0`, `node 2 remove -> 0`, and the tree showed `2 removed wkbus`. `shutdown: 6 stack(s) told`; no stop. Single reading, on QEMU.

### 4.9 The rebuilt files of `bin/HOST`, NT 4.0

The reading of sections 4.3 and 4.6 repeated with the files that `bin/HOST` now holds (`docs/testing/build-reproduction.md`, section 4): `WDMHOST.SYS` (249856 bytes, SHA-256 `00fab3bb8e6fd790f326d1e933990271ed8843393647320bc26fcc34ccca9c64`) and `HOSTCTL.EXE` (70656 bytes, `f39e67cc6d067bb7f3e7931e35906b2ebb087c9be4dfd46bb12c578836e8b7ac`), built from the sources of `dev` at `9d06ab2`. `WKBUS.SYS` was built from the same sources (28672 bytes, `ae968670833de8d8fee11d9a42e3e573e220520ddaec2cf8f65b3d023145e0f1`; it is not the file of sections 4.3 to 4.8, whose hashes are given there), `wkbus.inf` and `wkfilt.inf` from `src/qa`, and `rdcuxhci.sys` with its INF as in section 1 (same SHA-256). `WDMHOST.SYS` as placed before (`0426c20b...`, cited in section 4.1) is replaced; sections 4.1 to 4.8 stay as the history of the readings they describe. Guest, QEMU options and the way of driving it as in section 1, an overlay on the installed NT 4.0 disk, each reading one boot, taken once: single readings. The devices were those of section 4.3 (`qemu-xhci` at 0:5.0 with a mouse and a 4 MB `usb-storage` stick, `pci-bridge` at 0:6.0, `pci-testdev` at 0:7.0, a second `pci-bridge` behind it, a second `qemu-xhci` on bus 2 with a mouse) for the first reading and, for the second, the same without the stick.

- **Every step** (`rb-nt40-*.txt`): `HOSTCTL tree` against the loaded host printed twelve nodes (`rb-nt40-tree1.txt`; the `HOSTCTL.EXE` that `bin/HOST` held before answered `unknown command tree` when run on the build host, and no guest read it). `PCI walk: 3 bus(es), 10 function(s), 5 stack(s) started`; `64-bit BAR 0: ffffffff ffafc004 as the HAL left it`, `memory ffafc000 length 4000`; `PCI 1:1.0` and `PCI 2:1.0 is behind a bridge: firmware BARs` with `interrupt line 11 -> vector 0 irql 0` and `no vector for line 11: interrupt left out`; `DMA adapter master=1 sg=1 max=ffffffff map registers=524289`; `INF settings: 8877 value(s) for 157 hardware ID(s)`. The ten requests (`busctl del 2`, `busctl add 3`, `eject 6`, `restart 6`, `restart 2`, `rescan`, `eject 8`, `restart 8`, `eject 0`, `restart 0`) returned status 0 (`rb-nt40-steps.txt`); the tree after `busctl del 2` had no node 7 (`rb-nt40-tree2.txt`), after `restart 2` showed the bus FDO's children 6, 12 and 13 (`rb-nt40-tree6.txt`), and at the end the first controller's root hub as node 15 with its two devices as nodes 16 and 17 (`rb-nt40-tree9.txt`). `deletion of ... waits for ... above it to detach` and `deferred deletion ... done` were logged for three deletions. The shutdown logged `shutdown power -> 0` for each of the ten started nodes and `host: shutdown: 10 stack(s) told`. No stop was seen: the harness reported none and the guest was shut down from the logon box's shutdown dialog. Compared with `nt40-debugcon.txt` (section 4.3) after the hexadecimal values are masked, the `host:` lines differ in one added line, `host: kernel image ... a thread's priority is its byte 33`, which the source adds in a later commit (task 1.4), and in the addresses of the common buffers.
- **A failed restart with a handle open** (`rb-nt40-v-*.txt`): `HOSTCTL hold` kept child 2's interface `\\.\WDMIF4` open for 60 seconds (`rb-nt40-v-hold.txt`), `busctl del 2`: `host: node 7 surprise removal -> 0`, `host: node 7: 1 open handle(s), removal waits for them`, the tree showing `7 surprise wkbus upper:wkfilt (removal held)`; when it closed, `host: node 7: the handles are closed`, `node 7 remove -> 0`, and the next tree had no child 2. `busctl fail`, then `restart 2` returned `C0000001`: `node 2 query stop -> 0`, `stop -> 0`, `wkbus start device -> c0000001`, `host: node 2 failed with children: they go first`, `node 6 surprise removal -> 0`, `node 6 remove -> 0`, `node 2 remove -> 0`; the tree showed `2 failed wkbus` with no children. `host: shutdown: 6 stack(s) told`. No stop. The same as section 4.6's NT 4.0 reading; the `(removal held)` label in the tree is section 4.7's.

Not read with the rebuilt files: NT 3.1, 3.5 and 3.51 (a reading of NT 3.51 was started and given up while the host's load stayed above the limit for guests), and the held eject and second eject of sections 4.7 and 4.8.

## 5. Not read

- `rdcuehci.sys` and `rdcucm.sys`: no build of either was at hand, so the host's `KeTickCount` was read only as started (NT 3.1), and its callback objects, `ZwWaitForSingleObject` and its HAL configuration calls on behalf of a driver were not exercised by a driver that calls them.
- `rdcucm.sys` as the upper filter of a Thunderbolt or USB4 bridge: the same arrangement was read with `WKBUS.SYS` as `wkfilt` above QEMU's `pci-bridge`, which `rdcucmf.inf` also lists.
- A host with WINUSB's NT driver installed, so the refusal of USB host controllers then (record 0003, section 3.11) was not read.
- A class driver on a USB device: none is hosted on NT yet; the devices are nodes with no driver.
- Machines: every reading is on QEMU.

## 6. The evidence

In `docs/testing/wdmhost-bus-drivers/`, the host's log of each reading as QEMU's debug console wrote it (lines of `rdcuxhci.sys` appear twice: the driver writes them to the same port and through the host's `DbgPrint`), and the files `RUN.CMD` wrote to the floppy (the floppy's drive letter taken out of the install outputs, where `HOSTCTL` names the INF it read):

| File | What | Bytes |
|---|---|---|
| `o10-nt40-debugcon.txt` | NT 4.0, the host unchanged: the DMA adapter and the zero register (section 4.1) | 11233 |
| `o10-nt351-debugcon.txt` | NT 3.51, the host unchanged (section 4.1) | 11233 |
| `nt40-debugcon.txt` | NT 4.0, every step (section 4.3) | 104783 |
| `nt40-steps.txt` | NT 4.0: what each HOSTCTL request returned | 278 |
| `nt40-inst.txt` | NT 4.0: HOSTCTL install of wkbus and wkfilt | 487 |
| `nt40-instx.txt` | NT 4.0: HOSTCTL install of rdcuxhci | 5966 |
| `nt40-tree1.txt` | NT 4.0: the tree after the start | 969 |
| `nt40-tree4.txt` | NT 4.0: the tree with a child removed on request | 970 |
| `nt40-tree7.txt` | NT 4.0: the tree at the end | 1041 |
| `nt40-list.txt` | NT 4.0: HOSTCTL list | 428 |
| `nt40-saved.txt` | NT 4.0, the next boot: HOSTCTL log /saved (section 4.5) | 16792 |
| `nt31-debugcon.txt` | NT 3.1 (section 4.4) | 54879 |
| `nt31-tree1.txt` | NT 3.1: the tree after the start | 702 |
| `nt35-debugcon.txt` | NT 3.5 (section 4.4) | 35068 |
| `nt35-tree1.txt` | NT 3.5: the tree after the start | 635 |
| `nt351-debugcon.txt` | NT 3.51 (section 4.4) | 54772 |
| `nt351-tree1.txt` | NT 3.51: the tree after the start | 702 |
| `review-nt40-debugcon.txt` | NT 4.0 after the review (section 4.6) | 48075 |
| `review-nt40-steps.txt` | what each request returned | 69 |
| `review-nt40-hold.txt` | HOSTCTL hold, the handle kept open | 57 |
| `review-nt40-tree2.txt` | the tree while the handle was open | 890 |
| `review-nt40-tree3.txt` | the tree after it closed | 821 |
| `review-nt40-tree4.txt` | the tree after the failed restart | 752 |
| `review-nt351-debugcon.txt` | NT 3.51 after the review (section 4.6) | 48003 |
| `review-nt351-steps.txt` | what each request returned | 69 |
| `review-nt351-hold.txt` | HOSTCTL hold, the handle kept open | 57 |
| `review-nt351-tree2.txt` | the tree while the handle was open | 890 |
| `review-nt351-tree3.txt` | the tree after it closed | 821 |
| `review-nt351-tree4.txt` | the tree after the failed restart | 752 |
| `held-nt40-a-debugcon.txt` | NT 4.0, a failed restart with child 2 held open (section 4.7) | 47977 |
| `held-nt40-a-steps.txt` | what each request returned | 49 |
| `held-nt40-a-hold.txt` | HOSTCTL hold | 57 |
| `held-nt40-a-tree2.txt` | the tree while the handle was open | 905 |
| `held-nt40-a-tree3.txt` | the tree after it closed | 752 |
| `held-nt351-a-debugcon.txt` | NT 3.51, a failed restart with child 2 held open (section 4.7) | 47666 |
| `held-nt351-a-steps.txt` | what each request returned | 49 |
| `held-nt351-a-hold.txt` | HOSTCTL hold | 57 |
| `held-nt351-a-tree2.txt` | the tree while the handle was open | 905 |
| `held-nt351-a-tree3.txt` | the tree after it closed | 752 |
| `held-nt40-b-debugcon.txt` | NT 4.0, an eject with child 2 held open (section 4.7) | 47978 |
| `held-nt40-b-steps.txt` | what each request returned | 46 |
| `held-nt40-b-hold.txt` | HOSTCTL hold | 57 |
| `held-nt40-b-tree2.txt` | the tree while the handle was open | 852 |
| `held-nt40-b-tree3.txt` | the tree after it closed | 753 |
| `held-nt351-b-debugcon.txt` | NT 3.51, an eject with child 2 held open (section 4.7) | 47667 |
| `held-nt351-b-steps.txt` | what each request returned | 46 |
| `held-nt351-b-hold.txt` | HOSTCTL hold | 57 |
| `held-nt351-b-tree2.txt` | the tree while the handle was open | 852 |
| `held-nt351-b-tree3.txt` | the tree after it closed | 753 |
| `detach-nt40-debugcon.txt` | NT 4.0 after the detach change: an eject held, a second eject (section 4.8) | 47775 |
| `detach-nt40-steps.txt` | what each request returned | 72 |
| `detach-nt40-hold.txt` | HOSTCTL hold | 57 |
| `detach-nt40-tree2.txt` | the tree while the handle was open | 852 |
| `detach-nt40-tree3.txt` | the tree after it closed | 753 |
| `rb-nt40-debugcon.txt` | NT 4.0, the rebuilt `bin/HOST` files, every step (section 4.9) | 104857 |
| `rb-nt40-steps.txt` | what each request returned | 259 |
| `rb-nt40-inst.txt` | HOSTCTL install of wkbus and wkfilt | 481 |
| `rb-nt40-instx.txt` | HOSTCTL install of rdcuxhci | 5963 |
| `rb-nt40-list.txt` | HOSTCTL list | 428 |
| `rb-nt40-tree1.txt` | HOSTCTL tree after the start | 945 |
| `rb-nt40-tree2.txt` | the tree after child 2 was taken away | 879 |
| `rb-nt40-tree6.txt` | the tree after the bus FDO restarted | 1013 |
| `rb-nt40-tree9.txt` | the tree at the end | 1015 |
| `rb-nt40-v-debugcon.txt` | NT 4.0, the rebuilt files, a failed restart with child 2 held open (section 4.9) | 48175 |
| `rb-nt40-v-steps.txt` | what each request returned | 69 |
| `rb-nt40-v-hold.txt` | HOSTCTL hold | 57 |
| `rb-nt40-v-tree2.txt` | the tree while the handle was open | 883 |
| `rb-nt40-v-tree3.txt` | the tree after it closed | 801 |
| `rb-nt40-v-tree4.txt` | the tree after the failed restart | 734 |
