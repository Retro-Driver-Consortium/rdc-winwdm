# Target device notification and the reported level on the driver host: guest readings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was read for design record 0005, section 3.8 (the third part: target devices on the driver host), sections 1 to 7, and for design record 0006, section 12 (the override of the level a hosted image is told), sections 8 to 12. Every reading here is on QEMU, and each was taken once: single readings. The host's log lines quoted are as it wrote them to I/O port 0xE9, which QEMU's debug console wrote to a file on the host side; the files are in `docs/testing/wdm-110-notify/` (section 7).

## 1. What was read, on what

- **The code:** `wt/wbulk-nt` at `659aa5d`, built under WSL as `docs/testing/build-reproduction.md` builds, with the same tools. `WDMHOST.SYS` SHA-256 `4709c25832e7bc2f495f9c949c067c7f45f34650fb7e96a94874fbddaeba4af1` and `WKBUS.SYS` `6a06d39e6a9e5381cf315dfc56b9db58ab77b0660110b7759c46e852865632e5`, both the same bytes when built again at `03e9267`, where only a Makefile rule of the level images and documents had changed; `HOSTCTL.EXE` `39598f27aa4d63cd83b22e11c69f8f5e4a15bf41d9cbb6accca22a68d207876c` (built again it differs: Open Watcom's linker writes a time stamp; `src/qa/hostctl.c` was as `eb7add1` left it, and changed after these readings, section 3).
- **Before the third part:** `dev`'s `WDMHOST.SYS`, built from `dev` at `e774901`, SHA-256 `00fab3bb8e6fd790f326d1e933990271ed8843393647320bc26fcc34ccca9c64`, the same bytes as `bin/HOST/WDMHOST.SYS` on `dev` at `74bee72`; the same `WKBUS.SYS` and `HOSTCTL.EXE` as above.
- **QEMU** 11.1.0, machine `pc`, CPU `pentium`, 64 MB, no network, with `-device pci-testdev,bus=pci.0,addr=7` (1B36:0005), the device `WKBUS.INF` makes `WKBUS.SYS` the bus driver of; its two children `WKBUS\CHILD1` and `WKBUS\CHILD2` and their filter `wkfilt` (`WKFILT.INF`), as in `docs/testing/wdmhost-bus-drivers.md`.
- **The guests:** installed NT 4.0 (build 1381), 3.51, 3.5 and 3.1 (build 528), each from a fresh copy-on-write overlay on its installed disk, which was not written; logged on as Administrator; the floppy carried the files and a `RUN.CMD` typed at a command prompt; at its end the guest was shut down from the logon box's Shut Down. The guest-driving scripts are outside this repository.
- **What `RUN.CMD` did:** installed `wkbus` and `wkfilt` with their INFs, started the host, read the tree; had `WKBUS.SYS`'s control device watch children 1 and 2 (`HOSTCTL busctl watch`: open the child by its PDO's name and register for its target device changes; close the file at a query and at a completion, open and register again at a cancellation); reported a custom event on child 1 synchronously (`busctl custom`, which also reports what the call must refuse) and asynchronously (`busctl async`, the structure freed at once); took child 1 away (`busctl del 1`, a surprise removal); added child 3 and watched it refusing every query (`busctl veto 3`), then `HOSTCTL eject WKBUS\CHILD3`; had child 2's PDO refuse its next query (`busctl refuse 2`), then `eject WKBUS\CHILD2` twice; read the tree between the steps, `busctl stat` and the host's log.

## 2. With the third part: NT 4.0, 3.51 and 3.5

The same on the three systems: the same requests' results (`nt40-steps.txt`, `nt351-steps.txt` and `nt35-steps.txt` have the same bytes), the same notification outcomes in the same order, with the asynchronous ordering differing as named below, and kernel-identification, address and resource values (for example the port resource, `c000` against `eb00`) differing between systems, the tree after the last step the same (`*-tree4.txt`), `host: shutdown: 2 stack(s) told`, no stop. Read in `nt40-debugcon.txt`:

- **Registration:** `watch 1 open \Device\00000001 00000000, register 00000000`, the same for child 2.
- **A custom event, synchronously:** `watch 1 custom event 5d6c8a10 (1), file this watch's, size 36, data 1`, then `watch 1 report custom 00000000, its file afterwards none`: the registration was called with its own file object in the structure, which came back with none. What the call refuses: `system event c0000010, control device c0000010, file set c000000d, size 8 c000000d` (a system event's GUID and a device outside the host's tree `STATUS_INVALID_DEVICE_REQUEST`, a structure with a file object in it and one of 8 bytes `STATUS_INVALID_PARAMETER`).
- **A custom event, asynchronously:** on NT 4.0 and 3.5, `watch 1 report asynchronous 00000000, 1 custom event(s) told on return` (the event not yet told), then `watch 1 custom event 5d6c8a10 (2)` and `watch 1 asynchronous report done, 2 custom event(s) told`, the caller's routine after the event. On NT 3.51 the event and the routine came before the call returned (`report asynchronous 00000000, 2 custom event(s) told on return`, `nt351-debugcon.txt`): that the host's PnP work, in a system worker thread, ran before the caller's thread went on is inferred, not traced; record 0005 queues the event and does not order it against the call's return, and the event still came before the caller's routine.
- **A surprise removal with the file open** (`busctl del 1`): `host: node 1 WKBUS\CHILD1 is gone`, the stack's `pnp 0x17` (IRP_MN_SURPRISE_REMOVAL), `host: node 1 surprise removal -> 0`, then `watch 1 remove complete (1), file this watch's, after 0 query(ies) and 0 cancellation(s)`, `watch 1 closed its file`, `watch 1 unregistered 00000000`, and only then the stack's `pnp 0x02` (IRP_MN_REMOVE_DEVICE) and `host: node 1 remove -> 0`: the driver closed its handle in its routine, and the final removal was not held for it.
- **A refusal by a registration** (`eject WKBUS\CHILD3` with child 3 watched refusing): `watch 3 query remove (1), file this watch's, refused`, `watch 3 remove cancelled (1)`, `host: node 3 query remove refused by a notification -> c0000001`; no `pnp 0x01` (IRP_MN_QUERY_REMOVE_DEVICE) reached child 3's stack; `eject 3: status C0000001`; the tree kept child 3 started (`nt40-tree3.txt`).
- **A refusal by the stack** (`busctl refuse 2`, then `eject WKBUS\CHILD2`): `watch 2 query remove (1), file this watch's, agreed`, `watch 2 closed its file`, the stack's `pnp 0x01`, `child 2 refuses query remove`, `host: node 2 query remove -> c0000001`, the stack's `pnp 0x03` (IRP_MN_CANCEL_REMOVE_DEVICE), then `watch 2 remove cancelled (1), file another`: the cancellation after the request. The watch opened and registered again there (`watch 2 open ... register 00000000`). "file another" is the test driver's own account: the structure carries the file object of the registration being called, which the watch had closed at the query and no longer counts as its own.
- **An orderly removal** (`eject WKBUS\CHILD2` again): `watch 2 query remove (2), file this watch's, agreed`, the stack's `pnp 0x01`, `host: node 2 query remove -> 0`, `watch 2 remove complete (1), file another, after 2 query(ies) and 1 cancellation(s)`, `watch 2 unregistered`, then the stack's `pnp 0x02` and `host: node 2 remove -> 0`: the completion before IRP_MN_REMOVE_DEVICE, told once; `eject 2: status 00000000`.

## 3. With the third part: NT 3.1

The first reading on NT 3.1 ran the same `RUN.CMD` (`nt31-first-*.txt`): the registrations, both custom events, the asynchronous report and the surprise removal of child 1 gave the lines of section 2 (the asynchronous event after the call returned, as on NT 4.0), but `busctl add 3` failed (`add failed, error 998`): `WKBUS.SYS` could not make child 3's device, `bus child 3 autogenerated name refused c0000005, naming it` and `bus child 3 IoCreateDevice c0000005`, both called from the control device's request in `HOSTCTL`'s thread; children 1 and 2, made when the bus started, were made. Why NT 3.1's `IoCreateDevice` answers `STATUS_ACCESS_VIOLATION` there is not read. With no child 3, `busctl veto 3` failed, and `eject WKBUS\CHILD3` found no node and submitted node 0xFFFFFFFF, which `HOSTCTL` printed as `eject all: status C000000E` and the host rejected: `HOSTCTL` passed the "not found" of its name lookup, ~0, on as a node number; it now refuses an `eject` or `restart` of a device ID that is not in the tree (`src/qa/hostctl.c`, after this reading; the readings here used the `HOSTCTL.EXE` of section 1). The refusal by the stack and the orderly removal of child 2 then gave the lines of section 2.

A second reading on NT 3.1 with a `RUN.CMD` of its own (`run-notify31.txt`) reads the refusal by a registration on child 1, made at the bus's start, and the surprise removal last (`nt31-*.txt`): child 2 watched, child 1 watched refusing every query (`busctl veto 1`), the two custom events on child 2, `eject WKBUS\CHILD1`, `busctl refuse 2` and `eject WKBUS\CHILD2` twice, then `busctl del 1`. Read:

- the custom events as in section 2, on child 2 (`custom event 5d6c8a10 (1)`, `report custom 00000000, its file afterwards none`, the same refusals), the asynchronous one told after the call returned and before the caller's routine;
- `watch 1 query remove (1), file this watch's, refused`, `watch 1 remove cancelled (1)`, `host: node 1 query remove refused by a notification -> c0000001`, no `pnp 0x01` to child 1's stack, `eject 1: status C0000001`;
- child 2's refusal by its PDO and its orderly removal, the same lines and order as in section 2;
- the surprise removal of child 1, still watched: `pnp 0x17`, `host: node 1 surprise removal -> 0`, `watch 1 remove complete (1), file this watch's, after 1 query(ies) and 1 cancellation(s)`, the file closed and the registration taken away, then `pnp 0x02` and `host: node 1 remove -> 0`;
- `host: shutdown: 1 stack(s) told`; no stop.

## 4. Before the third part: NT 4.0

The same `RUN.CMD` under `dev`'s host (`before-nt40-*.txt`): the registrations succeeded (`register 00000000`) and no `watch` routine was ever called; `report custom 00000000` with nothing told, and every refusal answered `00000000` (`system event 00000000, control device 00000000, file set 00000000, size 8 00000000`); `report asynchronous 00000000, 0 custom event(s) told on return` and the caller's routine never called; the surprise removal of child 1 with no completion told; `eject 3` returned `00000000` with child 3's watch never asked (`host: node 3 query remove -> 0`, `node 3 remove -> 0`); the stack's refusal of child 2 refused the first `eject 2` (`C0000001`) and the second removed it. `busctl stat` read `bus 1=MR 2=PR 3=PR` against `bus 2=PR 3=PRS` with the third part (`*-steps.txt`). No stop.

## 5. Imports

`WDMHOST.SYS` at `659aa5d` imports two names more than `dev`'s (`scripts/check-imports.py --report` on both images, the import check of task 0.4, taken from `wt/wbulk-v95`): `ntoskrnl.exe!ZwDeleteValueKey` and `ntoskrnl.exe!ZwFlushKey`, which the level mark of record 0006, section 12 uses. Both are in the export tables of NT 3.1's, 3.5's, 3.51's and 4.0's `NTOSKRNL.EXE` (618, 751, 854 and 1011 names, read from each system's own file with a reader of the PE export directory). `scripts/imports/wdmhost.sys.allow`, which comes with task 0.4's check on another branch, needs the two rows when the two branches meet.

## 6. Not read

- On NT 3.1, a child added after the bus's start (its `IoCreateDevice` refused, above), and so the steps of section 2 on such a child.
- The two-processor NT 4.0 kernel (`RN40-10` of the round's plan), hardware profiles (record 0005, section 3.6), and a driver of the system's that is not hosted registering on a hosted device's file object.
- `HOSTCTL restart` after a removal on request (the "once a life" rule's restart half) and a failed restart telling the registrations: not in this `RUN.CMD`.
- The VMM backend's notification: not touched by the third part.

## 7. Evidence

In `docs/testing/wdm-110-notify/`, as captured, with only line endings made CRLF and bytes outside printable ASCII written as `?`: `<system>-debugcon.txt` (the host's log), `<system>-steps.txt` (what each request returned, and `busctl stat`), `<system>-tree<n>.txt` (`HOSTCTL tree` between the steps), for `nt40`, `nt351`, `nt35`, `nt31` (the second NT 3.1 reading), `nt31-first` (the first) and `before-nt40` (section 4); `run-notify.txt` and `run-notify31.txt`, the two `RUN.CMD` files.

## 8. The level override: what was read, on what

- **The code:** the `WDMHOST.SYS` and `HOSTCTL.EXE` of section 1, and the test images of `src/qa/level_drv.c` built with them: `WKLVLA.SYS` SHA-256 `fbc0512a769e69b570faddb5961dbd873f4574b42d086547312a7ba135a86511`, `WKLVLB.SYS` `0611e8cdd95ef2d347db0a85632e5c582f10b8069badf6eec491968ef1667c12`, `WKLVLIB.SYS` `515bc3a68042ef3953f040b1e60098b08d2d1697f440d99865bf2efa71bb878b`, the same bytes when built again at `03e9267`. Each of the two drivers prints, from `DriverEntry` and two seconds later, `IoIsWdmVersionAvailable` for (1,0), (1,0x10) and (1,0x20) through its own import (`own`), through the routine `MmGetSystemRoutineAddress` gives (`routine`) and through the library, which asks with its own import (`library`), and `USBD_GetUSBDIVersion`'s version (`usbdi`). The choice itself is host-tested in `htree_test` (73 checks at `659aa5d`).
- **The guests:** those of section 1, NT 4.0, 3.51, 3.5 and 3.1, without the PCI test device.
- **Two starts of each system** (`run-level.txt`, `run-level2.txt` in `docs/testing/reported-levels/`): the first boot copied `WKLVLIB.SYS` to `%SystemRoot%\System32\drivers`, installed `wklvla` and `wklvlb` (`HOSTCTL install`, no INF), gave `wklvla` 1.0 and asked 1.20 for `wklvlb` (`HOSTCTL level`), started the host and read `HOSTCTL level`; then, the drivers loaded, gave `wklvlb` and the library 1.0 and `wklvla` automatic, read `HOSTCTL level` again, and the guest was shut down. The second boot ran on an overlay of the first boot's disk, started the host and read `HOSTCTL level` and the log.

## 9. The first start

The same on the four systems (`HOSTCTL level`'s lists, `*-boot1-level1.txt` and `*-boot1-level1b.txt`, have the same bytes on all four):

- `HOSTCTL level wklvla 1.0`: "wklvla will be told WDM 1.0 from its next start."; `HOSTCTL level wklvlb 1.20`: "1.20 is above what this host reports (1.10); nothing was changed."; `HOSTCTL level wklvlib 1.0` made the library's entry ("wklvlib: an entry made for the library ...\wklvlib.sys", the folder as each system has it: `C:\WINNT` on 4.0, `C:\WINNT35` on 3.51 and 3.5, `C:\winnt` on 3.1).
- `host: wklvla told WDM level 100 (its own setting)`, then `host: wklvla.sys has a level of its own and imports WKLVLIB.SYS, which answers for itself`; no line for `wklvlb`, which is automatic.
- `wklvl A DriverEntry: own 1.0=1 1.10=0 1.20=0 routine 1.0=1 1.10=1 1.20=0 library 1.0=1 1.10=1 1.20=0 usbdi 300`: A's own import answers 1.0; the routine `MmGetSystemRoutineAddress` gives answers the system-wide level, 1.10; the library, automatic, answers 1.10 for itself. `wklvl B DriverEntry: own 1.0=1 1.10=1 1.20=0 routine 1.0=1 1.10=1 1.20=0 library 1.0=1 1.10=1 1.20=0 usbdi 300`: B answers 1.10 everywhere. `usbdi 300` in every line. The same two seconds later (`wklvl A later`, `wklvl B later`).
- `HOSTCTL level`: `wklvla.sys   1.0 (its own setting; the host reports 1.10)`, `WKLVLIB.SYS   1.10 (automatic)` with "a library, used by wklvla.sys" and "a library, used by wklvlb.sys", `wklvlb.sys   1.10 (automatic)`.
- **A change while loaded:** after the three changes, `HOSTCTL level` read the same list: the drivers loaded keep what they were told.

## 10. After the restart

The second start, the same on the four systems (`*-boot2-level2.txt` have the same bytes on all four):

- `host: WKLVLIB told WDM level 100 (its own setting)`, `host: wklvlb told WDM level 100 (its own setting)`, `host: wklvlb.sys has a level of its own and imports WKLVLIB.SYS, which answers for itself`; no line for `wklvla`, now automatic.
- `wklvl A DriverEntry: own 1.0=1 1.10=1 1.20=0 routine 1.0=1 1.10=1 1.20=0 library 1.0=1 1.10=0 1.20=0 usbdi 300`: A, automatic, answers 1.10 by its own import and through the routine, and the library, told 1.0 by its own entry, answers 1.0. `wklvl B DriverEntry: own 1.0=1 1.10=0 1.20=0 routine 1.0=1 1.10=1 1.20=0 library 1.0=1 1.10=0 1.20=0 usbdi 300`: B's own 1.0, the routine 1.10, the library 1.0.
- `HOSTCTL level`: `wklvla.sys   1.10 (automatic)`, `WKLVLIB.SYS   1.0 (its own setting; the host reports 1.10)` with its two users, `wklvlb.sys   1.0 (its own setting; the host reports 1.10)`.
- `host: wklvlib has no ImagePath`, once in each second start: the host takes every key under `Drivers` for a driver to load, and the library's entry, which has no `ImagePath`, is logged so and given `HostStatus` (`src/host/hmain.c`, `hostDriver`); nothing else followed from it in these readings.
- No start of these readings logged "Level settings were ignored: the last start did not finish.": the mark of the first start was taken away at its end.

## 11. The level override: not read

- The mark found at a start (a start stopped while a driver told a level of its own was loading), and `IgnoreLevels`: no driver that stops the system on 1.0 was run (record 0006, section 10).
- The library loaded first for a user with a value of its own and for one without, in one start, with and without an entry for the library: in each start here it was loaded for `wklvla`, the first driver loaded.
- A system-wide `WdmLevel`: not written in these readings (its choice is host-tested in `htree_test`).
- Windows 95 and Windows 3.x, where a value changes nothing (record 0006, section 4.2): no VMM guest was run for this.

## 12. The level override: evidence

In `docs/testing/reported-levels/`, captured as in section 7: `<system>-boot1-debugcon.txt` and `<system>-boot2-debugcon.txt` (the host's log of each start), `<system>-boot1-steps.txt` (what each `HOSTCTL level` answered), `<system>-boot1-level1.txt`, `<system>-boot1-level1b.txt` and `<system>-boot2-level2.txt` (`HOSTCTL level`), for `nt40`, `nt351`, `nt35` and `nt31`; for NT 4.0 also `nt40-boot1-inst.txt`, `nt40-boot1-start.txt`, `nt40-boot1-log1.txt`, `nt40-boot2-start2.txt` and `nt40-boot2-log2.txt`; `run-level.txt` and `run-level2.txt`, the two `RUN.CMD` files.
