# Windows NT 3.1 to 4.0 USB readings: late drive letters, the controller inventory, the tree's fields, the NT 3.1 collision and USB serial

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

This record takes the NT 3.1 to 4.0 items that [untested-later-release.md](untested-later-release.md) listed as open: the drive letter of a USB stick that starts after boot on NT 3.50 and NT 3.1 ([wwusb4-usb-readings.md](wwusb4-usb-readings.md), "Finding 3"), the guest readings of task 4.10-R (design record 0056), the class name, class GUID and capability word of `HOSTCTL tree` (design record 0034, task 4.6), and the NT 3.1 collision row of task 4.9-R. All readings are emulator readings on QEMU, each a single reading unless two job ids are given. The job ids are guest queue jobs of owner `ntusbgap`. The job logs carry a `PKG-SHA256` line for every file of the packages the rig printed, but the `-fix` and `-fix2` jobs ran before the rig printed the package folders they used (`class-pkg-fix`, `class-pkg-fix2`): their hashes below are those of the staging folder, checked the same on the three machines; for `-fix2` the capture of `ntusbgap-nt35-multi-fix2-r2` (SHA-256 `fe5921467a1548c3ec86490c74d1bc40432e6c107492afdbe3a6062d128adda0`, four `host: MmAllocateContiguousMemory path reserve` lines) shows the changed host ran. The `-fix3` jobs' logs carry their package's hashes.

## Images and guests

- `WDMHOST.SYS` `686bceb0e533fd0a44a8bf93dcd1d0cec70be410e290bc3f6484b3478354700a` and `HOSTCTL.EXE` `f870f916e70320d2dacf25a1ed2969d1a6d619520acec025f020cf5912274f4c`, built from `dev` at `db916e98` (`build_msvc.py host` and `w32`).
- For the version pairings: the version 1 host and client, built from `f26463a0` (the merge before version 2 of the inventory): `WDMHOST.SYS` `b758e6b7082b6a989daac0a63bb814e882f8e8c94f0a49f0f80bbd3c68f3999d`, `HOSTCTL.EXE` `bbad212f4e186551f570915edf996c12f4b80490d6d5595bdad2c4f758e70b03` (staged as `HOSTCTL1.EXE`).
- rdc-usb-function-drivers `rdcumsc.sys`, the test build that also writes its log to port E9h (`scripts/build-msfe.ps1 -LogE9`): from its `0.1.3.0` branch at `da5e4cdf`, `606da12720407cc3ef8db3fb30d4a53b0d2000d5ff3e7c2dd804ec8209d8c171`; with the NT 3.1 replug change below (its branch `wt/ntusbgap` at `1c219b04`), `57ab2d438d7ba3681bf79969f193b680e18c7ce5b4bc7aaa3c8deaa748c11c8d`.
- `WDMHOST.SYS` with the NT 3.1 and 3.5 contiguous-memory change (record 0077, section 6; `wt/ntusbgap` at `096c177e`): `acd791304a224de40feda2328205519c8d40d1fcbdedd2cc2f318d3e5c315f69`; with the ceiling change after it (`9c540bf1`): `1ae0b340769d03d6441f7cc3bceae7d34361d6967467f55c17d318655a32eca9`.
- rdc-usb-windows `rdcuxhci.sys` `e3890ef802695d2ad5f919969f482aaf85cad7bc4f0b57dd9982ea5072b9c4ff` with `rdcuxhci.inf` `a6ccedc615a5c8f56176bab223f7730d2e33ebb1edf65aafc27ac00eebcb1b6f`, and `rdcuehci.sys` `36ec61f194cd6ca24a2b0ac632893e0306d3580e7bdfe79d57cde6cfccca29d7` with `rdcuehcw.inf` `c155f1fb68b5a5b1189b900f5a6ac873d174bc71e067e98fda70261619432269`, as the earlier NT readings staged them.
- Bases, raw disks, the same bytes on the three machines: NT 3.1 `9e6ae4c18489eeed93120ff27023f2f5b546136f11d3723bf8d2ba38980ba0f6`, NT 3.50 `16f20f6489a3089873d773cfc28a5bb74414a68503171b6d889fbefd197cb7eb`, NT 3.51 `ece7cfbda07969ab9fedfd5c00811a7350cd85123aba67aef100b7fae38414be`, NT 4.0 `433b8135de12e9e717a23c75768c57a5adb09ab1049972fc24070d7cd7196010`.

The rig is the class rig of the earlier NT readings (`run_clswdm.py` with the wrapper of [wwusb4-usb-readings.md](wwusb4-usb-readings.md)): QEMU's `qemu-xhci` with a `usb-storage` stick holding a FAT16 volume, the guest's `RUN.CMD` installing the drivers with `HOSTCTL install`, starting the host with `HOSTCTL start` after the system has started, and reporting `ST` lines on COM1. Cases added for this record are described where they are used.

## Item 1: the drive letter of a stick that starts after boot

### Cause and fix

The cause was in rdc-usb-function-drivers, not in WDMHOST: `rdcumsnp.c`'s `NtLoadDiskClass` chose the class service by the `CurrentVersion` string and knew only `4.0` and `3.51` ([wwusb4-usb-readings.md](wwusb4-usb-readings.md), "Finding 3"). It is not an OS limit. That repository's branch `0.1.3.0` takes the `Scsidisk` service for `3.5`, `3.50`, `3.1` and `3.10` too, and accepts NT 3.1's partition number 0 for the first partition (its design record 0091; commits `f86e1f21` and `44447036`). The readings below are the first with the current `dev` host.

| System | Job | Class load | Letter | Storage leg |
|---|---|---|---|---|
| NT 3.1 | `ntusbgap-nt31-msc-inv-r1` | `disk class Scsidisk load status 00000000`, `Harddisk1 Partition0 appeared after disk class load`, the rescan `c0000010` | `DOS letter D: assigned to Harddisk1 Partition1` | `ST DRIVE D ok`, `ST READ ok`, `ST WRITE ok` |
| NT 3.50 | `ntusbgap-nt35-msc-inv-r1` | `Scsidisk load status c000010e`, the alias path (`disk class alias Scsidisk result 00000000`) | `D:` | the same |
| NT 3.51 | `ntusbgap-nt351-msc-inv-r1` | the alias path, as NT 3.50 | `E:` | the same |
| NT 4.0 | `ntusbgap-nt40-msc-inv-r1` | `Harddisk1 Partition0 appeared after disk rescan` | `E:` | the same |

No run logged `unsupported NT version`.

### Replug, and the NT 3.1 defect it found

The class rig's `msc-replug` case pulls the stick (`device_del`) once its letter has been read and written, puts it back on the same port, and looks for the volume again. With the `0.1.3.0` image NT 3.50, 3.51 and 4.0 passed (`ntusbgap-nt35-msc-replug-r2`, `ntusbgap-nt351-msc-replug-r2`, `ntusbgap-nt40-msc-replug-r2`: `slot 0: device removed`, the slot again, `medium changed, 1 mounted volume(s) marked for verification`, `ST DRIVE2` with the letter, `ST REREAD ok`). NT 3.1 did not (`ntusbgap-nt31-msc-replug-r2`): the letter was released at the removal and never came back, `ST DRIVE2 none`, and the log's last storage line was `rdcumsnp: Harddisk1 has unnumbered extents with no matching partition device`.

A read-only diagnosis of rdc-usb-function-drivers' source against NT 3.1's binaries found a defect of `rdcumsc.sys`, not an OS limit. Once the first letter has been used, `Partition1` has a mounted volume. NT 3.1's `IoGetDeviceObjectPointer` on the partition's name then returns the file object of the Scsidisk partition with the mounted FAT volume's device as the related device (`NTOSKRNL.EXE` `IoGetRelatedDeviceObject`, RVA 0x16D16). The letter refresh sent `IOCTL_DISK_GET_PARTITION_INFO` to that device; Fastfat refuses it on a direct open (RVA 0x666A, `STATUS_INVALID_PARAMETER`), so the candidate was dropped before NT 3.1's partition-number allowance was applied. Scsidisk itself answers the request for an existing numbered partition (RVA 0x0880). The fix (rdc-usb-function-drivers `1c219b04` on its branch `wt/ntusbgap`, record 0091, section "NT 3.1 mounted partition on replug") sends the request to the file object's Scsidisk device in that case only (the NT 3.1 allowance active, an open with no file name, a related device of type `FILE_DEVICE_DISK_FILE_SYSTEM`), leaves the volume's verify flag in place, and logs a failed partition query with the device type and status. Its host tests: the two MSVC 6.0 builds and the Open Watcom build of `rdcumsnt` 261,917 checks each, the read-only probe 281, 242 of 242 storage altered copies caught (among them one without the redirect and one with it on every version), the link resolver 34 checks and 9 of 9 altered copies.

| System | Job (image with the fix) | Result |
|---|---|---|
| NT 3.1 | `ntusbgap-nt31-replug-fix-r1`, `ntusbgap-nt31-replug-fix-r2` | `DOS letter D: assigned`, released at the removal, `ST DRIVE2 D ok`, `ST REREAD ok`; every check passes in both |
| NT 3.50 | `ntusbgap-nt35-replug-fix-r2` | `ST DRIVE2 D ok`, `ST REREAD ok`, every check passes |
| NT 3.51 | `ntusbgap-nt351-replug-fix-r1` | `ST DRIVE2 E ok`, `ST REREAD ok`, every check passes |
| NT 4.0 | `ntusbgap-nt40-replug-fix-r2` | `ST DRIVE2 E ok`, `ST REREAD ok`, every check passes |

The multi-disk leg below confirms it on NT 3.1: with the `0.1.3.0` image (`ntusbgap-nt31-multi-r2`) every letter came at the first arrival and none came back after the replug, the xHCI restart or the EHCI restart (`ST DRIVE2`, `DRIVE3` and `DRIVEB2 none`); with the fix (`ntusbgap-nt31-multi-fix-r1`) all three came back.

### How xHCI98 handled it

xHCI98 (read only) has no Windows NT 3.x or 4.0 storage path: its storage driver's plan puts NT4 outside the product scope and supports Windows 98 SE, Me and 2000 and later, where the system's mount manager or the 9x I/O Supervisor assigns the letter. It has no handling of this case to compare.

## Item 2: the controller inventory (task 4.10-R)

### Several disks on one shared port under two controllers

A case added to the class rig for this record (`msc-multi`): QEMU's `qemu-xhci` with stick A, and ICH9's EHCI with its three UHCI companions carrying a Bulk-Only device with two LUNs (B and C), all present when the host starts. `RUN.CMD` installs `rdcuxhci.sys`, `rdcuehci.sys` and `rdcumsc.sys`, starts the host, finds each volume by its own marker file and reads and writes it, and reads `HOSTCTL controllers` and `HOSTCTL controllers /machine` after each step: stick D plugged on the xHCI (`device_add`), stick A pulled and put back, `HOSTCTL restart` of the xHCI node, `HOSTCTL eject` of the EHCI node, then `HOSTCTL restart` of it and `HOSTCTL rescan`. `rdcuxhci.sys` is carried on a second floppy (B:), since NT 3.1 has no driver for the IDE CD-ROM and the first floppy has no room.

NT 4.0 (`ntusbgap-nt40-multi-r2`) and NT 3.51 (`ntusbgap-nt351-multi-r2`) passed every check: letters, reads and writes of A, B, C and D, A again after the replug and after the xHCI restart, and B again after the EHCI's restart. The inventory, as read on NT 4.0 (NT 3.51 the same with port 1):

| Step | Inventory |
|---|---|
| A, B, C present | `USB controllers: 5, SCSI ports: 1, disks: 3`; `\Device\ScsiPort2` with unknown controller association (the shared port made in `DriverEntry`); `Harddisk1` target 0, storage node 10, controller node 0 (xHCI); `Harddisk2` target 1 and `Harddisk3` target 2, both storage node 11 (the two-LUN device), controller node 4 (EHCI); `/machine`: `H 2 0 5 1 3`, and the D rows `D 0 10 2 0 0 0 1`, `D 4 11 2 0 1 0 2`, `D 4 11 2 0 2 0 3` |
| D plugged | `disks: 4`, `Harddisk4` target 3, storage node 12, controller node 0 |
| A pulled | `disks: 3`, no row for `Harddisk1`; the rows of disks 2 to 4 still listed past the gap |
| A back | `Harddisk1` target 0 again, a new storage node (13) |
| xHCI restarted | `restart 0: status 00000000`; A and D listed again under new storage nodes (15 and 14) |
| EHCI ejected | `eject 4: status 00000000`; the controller row `EHCI, removed`; `disks: 2`, the rows of B and C gone |
| EHCI restarted, rescan | `restart 4: status 00000000`, `rescan all: status 00000000`; `EHCI, started`, `disks: 4`, B and C under a new storage node (17) |

So the v2 disk rows match each disk's own SCSI address and native disk number with a shared port under two controllers, two LUNs of one device, a gap in the disk numbers, a port slot used again after a removal, and a controller removed and restarted; the port row keeps unknown node fields, as record 0056 says of a shared port made in `DriverEntry`. The SCSI address comes from the class driver's own answer to `IOCTL_SCSI_GET_ADDRESS` (the inventory's breadcrumb `inv: scan registered units N candidates N joined N`); on NT 3.1, 3.50 and 3.51 the stock `SCSIDISK.SYS` answered it, NT 4.0's `DISK.SYS` on a nonzero port (`ScsiPort2`), and the item 1 readings give the single-disk rows on all four systems (`\Device\Harddisk1: SCSI port 0, path 0, target 0, LUN 0, storage node 2, controller node 0` on NT 3.1 and 3.50, port 1 on NT 3.51, port 2 on NT 4.0).

NT 3.50 found a host defect. With the current host (`ntusbgap-nt35-multi-fix-r1`, and a repeat with the whole console kept, `-r3`, cancelled once the restart had been read) every step passed up to the EHCI's eject and restart, after which the inventory listed both EHCI disks again (`disks: 4`, storage node 17) but no letter came back for them (`ST DRIVEB2 none`): the host log filled with `rdcuehci: usbnt: usbdi: no contiguous memory for a 65536 byte buffer`. `rdcuehci.sys` takes its transfer buffers from a direct `MmAllocateContiguousMemory` import, which the host resolved to the kernel, past its early NT 3.1 and 3.5 reserve (design record 0077); the 64 KiB class failed from the device's start on (the first transfers used smaller classes). The host now resolves that pair to its own on NT 3.1 and 3.5, the kernel first and the reserve after a NULL (record 0077, section 6; `wt/ntusbgap` `096c177e`, `WDMHOST.SYS` `acd791304a224de40feda2328205519c8d40d1fcbdedd2cc2f318d3e5c315f69`). With it NT 3.50 passed every check of the leg as it then stood twice (`ntusbgap-nt35-multi-fix2-r1`, `-r2`, four `MmAllocateContiguousMemory path reserve` lines, no allocation failure; after the restart the leg looked for B's volume only), and NT 3.1 (`ntusbgap-nt31-multi-fix2-r1`) and the NT 3.51 and 4.0 replug legs (`ntusbgap-nt351-replug-fix2-r1`, `ntusbgap-nt40-replug-fix2-r1`) passed again. With the ceiling change (`WDMHOST.SYS` `1ae0b340769d03d6441f7cc3bceae7d34361d6967467f55c17d318655a32eca9`, `wt/ntusbgap` at `9c540bf1`; the job logs carry the package hashes) the leg reads both EHCI LUNs after the restart: B and C found again, the known file and the file written before the eject compared byte for byte, a new file written and compared. NT 3.50 `ntusbgap-nt35-multi-fix3-r1` and `-r2` passed every check (`ST DRIVEB2`, `READB2`, `WRITEB2`, `KEEPB`, `DRIVEC2`, `READC2`, `WRITEC2`, `KEEPC` ok; no `no contiguous memory` line; the `-r1` console capture was not kept with the evidence, so its reserve-path line count is not shown here; the `-fix2-r2` capture `fe592146` shows the reserve path running). NT 3.1 (`ntusbgap-nt31-multi-fix3-r1`) passed the same leg as a regression. xHCI98 (read only) takes its staging slabs through the adapter's `AllocateCommonBuffer` and frees them through `FreeCommonBuffer` at stop, a route the reserve already served; it has no NT 3.x path.

NT 3.1 with the replug fix (`ntusbgap-nt31-multi-fix-r1`) passed every check, and its inventory was the NT 4.0 table step for step with `ScsiPort0`: the same disk numbers, targets, storage nodes (10, 11, 12, 13, 15, 14, 17) and controller nodes, the gap after A was pulled, `EHCI, removed` with two disk rows after the eject and four after the restart.

### Control-device access and version pairings

A rig helper (`INVQ.EXE`, not tracked) opens `\\.\WDMHOST` for `GENERIC_READ` and sends both inventory requests and the three node requests (for a node number no host has), then opens it for read and write and sends the former `FILE_ANY_ACCESS` node codes and a rescan of all nodes. A second copy, started from another console (`start`) before the host is started, sends the version 1 request every 20 ms for 45 s and counts the answers. The same leg runs `HOSTCTL.EXE` of version 1 (`HOSTCTL1.EXE`) beside the current one. A variant of the leg stages the version 1 host with the current `HOSTCTL.EXE`.

| Reading | NT 3.1 (`ntusbgap-nt31-acc-r3`), NT 3.50 (`ntusbgap-nt35-acc-r2`), NT 3.51 (`ntusbgap-nt351-acc-r2`), NT 4.0 (`ntusbgap-nt40-acc-r2`) |
|---|---|
| read handle, version 1 request | answered, `version 1 size 104` |
| read handle, version 2 request | answered, `version 2 size 140` |
| read handle, eject, restart, rescan (`0x0022A414`, `418`, `41C`) | each refused with error 5 (access denied) |
| read-write handle, former codes `0x00222414`, `418`, `41C` | each refused with error 1 (invalid function) |
| read-write handle, rescan of all nodes | answered |
| version 1 client against the version 2 host | `HOSTCTL1 controllers /machine`: the version 1 `H` line (`H 1 0 1 1`) with the C and P rows; the current client on the same host adds the disk count and the `D` row (`H 2 0 1 1 1`, `D 0 2 <port> 0 0 0 1`) |
| the inventory while the host starts its stacks | on NT 3.51 one request waited 1,913 ms and returned busy (error 170, `STATUS_DEVICE_BUSY`), the next 5,239 answered; on NT 4.0 one busy after 1,031 ms, 1,404 answered; on NT 3.1 none busy, the longest request 945 ms, 1,469 answered; no other error (the NT 3.50 leg ran with an earlier poll window that outlasted the leg and left no count) |

The version 2 client against the version 1 host (`ntusbgap-nt351-v1h-r2`, `ntusbgap-nt40-v1h-r2`, the v1 `WDMHOST.SYS` above): the version 2 request is refused with error 1, and `HOSTCTL controllers` falls back to version 1 (`USB controllers: 1, SCSI ports: 1, inventory flags: 0x0`, no disk count; `/machine` `H 1 0 1 1`), the access rows as above. The poll there read busy once after 1,032 ms (NT 4.0) and twice (1,292 ms and 1,001 ms, NT 3.51) and nothing else. The busy answers come at the first requests, while the host holds its PnP lock to start the stacks; the wait is the one-second bound of record 0056, and the next request answers. That reading is of a PnP lock held during the host's own start, not of a lock held on purpose.

## Item 3: the tree's class, class GUID and capability word

`HOSTCTL tree` on all four systems (the item 1 jobs) ended each line with the fields of design record 0034, section 3.2:

    0 started rdcuxhci PCI\VEN_1B36&DEV_000D&SUBSYS_11001AF4&REV_01 [0] \Device\WdmPdo0 class:USB guid:{36FC9E60-C465-11CF-8056-444553540000} caps:00000020
      1 started rdcuxhci USB\RDCUXHCI_ROOT_HUB [0] \Device\RDCURH1 class:USB guid:{36FC9E60-C465-11CF-8056-444553540000} caps:00000000
        2 started rdcumsc USB\VID_46F4&PID_0001 [RDCSTOR0001] \Device\RDCUDEV1 caps:00000014

The same three lines, byte for byte, on NT 3.1 (`ntusbgap-nt31-msc-inv-r1`), 3.50, 3.51 and 4.0. The controller and the root hub, whose driver an INF installed (`rdcuxhci.inf`, class `USB`), carry the class and its GUID; the stick, installed by its hardware ID with no INF, carries none, as the record says of a node with no class. The words: `20h` the host's own PCI PDO (`CM_DEVCAP_SILENTINSTALL`), `0` the root hub, `14h` the stick (`CM_DEVCAP_REMOVABLE` and `CM_DEVCAP_UNIQUEID`). The multi-disk runs show the same fields on the UHCI and EHCI controllers and their root hubs (`class:USB`, `caps:00000020` and `caps:00000000`).

## Item 4: the NT 3.1 collision row of task 4.9-R

The NT 3.1 base's system disk is NTFS, which the offline FAT16 hive writer of the earlier rows cannot reach. The NT 3.1 row is read with the native owner started in the guest before the host is installed: a rig helper (`SVCLOAD.EXE`, not tracked) makes the fixture a demand-start kernel driver service and starts it (`CreateService`, `StartService`). The rest is the earlier row's (`MSIQ.EXE` before and after, `WKMSIQ.SYS` hosted), with the current host.

| Row | Job | Result |
|---|---|---|
| `\Device\Msi4Hlpr` owned by `WKMSICM.SYS` | `ntusbgap-nt31-coll-msi-r1` | `svcload: service WKMSICM started`; before the host the owner opens (0) and the other two names are absent (`0xc0000034`); `host: Msi4Hlpr already exists; skipping helper device`; `WKMSIQ: RESULT checks=33 failures=0`; after the host all three names open |
| `\Device\RdcuHelper` owned by `WKMSICR.SYS` | `ntusbgap-nt31-coll-rdc-r1` | the same with `RdcuHelper`; 21 of 21 |

The difference from the other three systems is that the owner starts at demand from the Service Control Manager rather than at system start; the host meets an existing name in both.

## USB serial on NT 3.1 to 4.0

The release 1 readings already passed rdc-usb-function-drivers' `rdcuser.sys` on all four systems under the host behind UHCI ([wwusb-usb-readings.md](wwusb-usb-readings.md), "EHCI, hubs, serial, controller inventory": 4,096 bytes echoed at 9600 and 115200, the line requests, a pull while open and a replug; 23 checks each). These readings add what those did not: bytes compared byte for byte in both directions on the host side, bytes the device sent before a removal, a read pending at the removal, a write while removed, and a shutdown with the port held open. `rdcuser.sys` is built from that repository's `0.1.3.0` branch at `da5e4cdf` (`scripts/build-srfe.ps1`, x86 `94b604ea02779ddf140d0c9b267f3d02730ed302c36f487536d946ff45c4e75d`), behind `rdcuxhci.sys` on `qemu-xhci`, with QEMU's `usb-serial` (FTDI 0403:6001), whose character device is a socket to the rig's own peer.

A rig helper (`SERX.EXE`, not tracked; Win32, kernel32 only) opens COM3 at 115200 8N1 and writes 4,096 bytes of a fixed pattern, which the peer compares byte for byte; the peer then sends a second 4,096-byte pattern, which `SERX.EXE` compares. On a one-byte request the peer sends 256 bytes of a third pattern; `SERX.EXE` reads them 1.5 s later with a 3 s timeout, then begins a read with no timeout; the rig takes the adapter away (`device_del`) once that read has begun, puts it back when `SERX.EXE` asks, and the peer echoes from then on. A second `SERX.EXE` started from another console holds the port open with a pending read while the rig shuts the guest down.

| Check | NT 3.1 (`ntusbgap-nt31-serx-r2`), NT 3.50 (`ntusbgap-nt35-serx-r2`), NT 3.51 (`ntusbgap-nt351-serx-r2`), NT 4.0 (`ntusbgap-nt40-serx-r2`) |
|---|---|
| guest to host, 4,096 bytes | `peer: pattern A match (4096 bytes)` on each |
| host to guest, 4,096 bytes | `SR X-RX 4096 match` on each |
| bytes the device sent before the removal | `SR X-QUEUED bytes=256 match` on each |
| a read pending when the adapter was taken away | ended with error 2 (`ERROR_FILE_NOT_FOUND`), no bytes, on each |
| a write while removed | refused with error 2 on each |
| close, replug and reopen | the handle closed; the port opened again 8 or 9 s after the replug; 1,024 bytes echoed byte for byte on each |
| shutdown with the port held open by a pending read | the guest reached the end of its shutdown on each; no stop |

Every check of the four runs passed. A first run (`-r1`) read the queued bytes and the pending read in one read and could not tell them apart (`bytes=0 error=2`); the rig was split into the two steps above, not the driver changed.

FTDI's own pair (`ftdibus.sys` with `ftserial.sys`) is not read on NT: `ftserial.sys` calls the Windows 95 VMM directly and stopped NT 3.50 and 4.0 with trap 0xD ([release-1-ftdi-faults.md](release-1-ftdi-faults.md), "Windows NT 3.1 to 4.0"); the hosted path cannot take it.

## Not read

- A non-administrator's open of the control device (the access rows were read with an administrator's read handle); a PnP lock held on purpose past the one-second bound (the busy answers came while the host started its own stacks); a trace showing that the inventory's `Partition0` open mounts nothing and reads no media; a `rdcuas.sys` port with its dedicated creation origin.
- `WKBUS.SYS` installed by an INF that names a class (record 0034's planned tree case); the tree's fields were read on the USB drivers instead.
- A native SCSI disk beside the stick on NT 3.50 and NT 3.1 (rdc-usb-function-drivers' rescan path through an existing class disk there), and the stick with the packaged `rdcumsc.sys` rather than the test build that logs to port E9h.
- Each row is a single reading but the NT 3.1 replug with the fix, read twice.
