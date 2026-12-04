# Release 2 lane C, third run: the findings of the second run, read again

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

This record follows [wwusb-usb-readings.md](wwusb-usb-readings.md) (the first two runs of lane C). The third run (guest queue owner `wwusb4`) takes
the four findings the second run left open: the missing disk row of the NT 3.51 controller inventory (roadmap task 4.10-R), `rdcuxhci.sys` in
interrupt mode 4 under the host (4.8-R and 4.9-R), `rdcumsc.sys` giving no drive letter on NT 3.50 and NT 3.1 for a stick that starts after boot
(task 5.2-R of rdc-usb-function-drivers, 4.10-R here), and the Windows 95 retail and OSR2 rows of 3.5-R. All readings are emulator readings on QEMU.
Each job id below is a guest queue job; each job's own log carries the `PKG-SHA256` lines of every file staged, so a result can be tied to its bytes.

The code changes of this run are on two branches of this repository: `wt/wwusb4-inv` (the inventory; code at `035b50e7`, head `c450ff38` with the records) and `wt/wwusb4-msi` (the helper
endpoints and their test drivers; code at `a56ea5b8`, head `ecc67230` with the records). The NT readings below used the merge of the two, with nothing else changed, as `WDMHOST.SYS`
`d507f0d5ff64738047684c39cb16538ec9aeac3d093a289dc6ad8d40e2a93af4` (the default build of the merge). Each branch's own independent checks are in its
records (design records 0046 sections 9 and 10, and 0056, and the test records `msi4nt-helper-device.md` and `host-controller-inventory.md`).

## Rig

The same wrapper as the second run (`read.py`), copied for this owner, with the cases this run adds: `xhci-hid-m4n` (the class rig's controller leg with
`RdcUsbInterruptMode` 4 and NO `rdcuhlpr.sys` installed: the package holds the file, the run never installs it), `msiq`, `msiq-fail` and
`msiq-coll-msi` / `msiq-coll-rdc` (the 4.9-R rows, below), and an evidence filter that prints the host's `msg4.*`, `intr.*`, `inv:` and
`rdcumsnp:` lines from the debug console. Packages: `WDMHOST.SYS` above; `HOSTCTL.EXE` `25cd2498fa34d0e1934202d9b3ad511173097490a028e5b9ed71a9ed96168e28`;
`rdcuxhci.sys` `e3890ef802695d2ad5f919969f482aaf85cad7bc4f0b57dd9982ea5072b9c4ff` with `rdcuxhci.inf` `a22471758a65e21bdf210daded148ab7c862fed4d9fbe528b2093f3f6a49cc0c`
(every `RdcUsbInterruptMode` 4); `rdcumsc.sys` `848310c18240de27f0fd9050d270fa3a30cc5a877aeab33ea271b18b701cd5ad`; `WINWDM.386`
`7193c30154e0f111fd712f8edd2a5fb461becde3ace51f539bf9c49b7ccc5a3b`. Bases are the second run's (NT 3.1, 3.50, 3.51 and 4.0 `halapic.dll`; Windows 95
retail `bde84ebf320c6aa289fda5997825e0f5d661740f63b20419cdae5f04639f6712` and OSR2 `61da28e6123dafedb79430a635afa5fd291c366306f51c5e0552beb2aea74d50`).
Jobs ran on the third machine (box 3) and on this one; the queue chose.

## Finding 1: the NT 3.51 inventory has its disk row

The second run read `SCSI ports: 1, disks: 0` on NT 3.51 although the stick's letter, a read and a write passed. The cause is in the host's scan
(`src/host/hbus.c`, `inventoryDiskAddress`): it opens `\Device\Harddisk<n>\Partition0` and, before it asks the class disk for its SCSI address, requires the
device's driver to be named `\Driver\Disk` or `\Driver\ScsiDisk`. On NT 3.51 `rdcumsc.sys` makes the disk class driver appear by loading the inbox
`SCSIDISK.SYS` late under a private alias (rdc-usb-function-drivers record 0029, section 11), and the loaded driver object is named
`\Driver\RdcUsbDiskClassAlias`; the host refused it. NT 4.0 adds its disk class through a rescan of the existing `\Driver\Disk` and never met the alias.
Binary reading of NT 3.51's `SCSIDISK.SYS` (19,952 bytes): it increments the configuration's `DiskCount` after it makes `Partition0`, and answers
`IOCTL_SCSI_GET_ADDRESS` from cached fields, so neither the loop limit nor the address query was in the way.

The change (record 0056, new section) accepts exactly the alias name and its numbered forms (`...Alias`, `...Alias<decimal>`; exact length, ASCII case
fold, overflow checked, nothing else with the prefix) and keeps every other check: device type, the verify flag, top of stack, the canonical name, the
100 ms bound, the ownership join; it adds a bounded breadcrumb log (a per-scan budget and summary lines only when counts change).

| Host | Job | Result |
|---|---|---|
| NT 3.51 | `wwusb4-nt351-xhci-msc-inv-r3` | `USB controllers: 1, SCSI ports: 1, disks: 1`; `\Device\Harddisk1: SCSI port 1, path 0, target 0, LUN 0, storage node 2, controller node 0`; the port row `controller association unavailable` as before; the breadcrumbs read `inv: disk 0: driver name mismatch \Driver\Atdisk`, `inv: disk 1: class alias \Driver\RdcUsbDiskClassAlias` (disks 2 to 4 the same), `inv: scan registered units 1 candidates 4 joined 1`; the storage leg's 11 checks pass (`ST DRIVE E`, read, write) |
| NT 4.0 | `wwusb4-nt40-xhci-msc-inv-r3` | the same table as the second run (port 2, disk 1 joined); `inv: disk 0: SCSI port 0 is absent or ambiguous` (the IDE disk), `inv: scan registered units 1 candidates 4 joined 1`; 11 checks pass |

Both also ran with the earlier head of the change (`29cf70ff`, before the review round's breadcrumb changes) as `-r1`: the same disk rows and join
(`wwusb4-nt351-xhci-msc-inv-r1`, `wwusb4-nt40-xhci-msc-inv-r1`; their logs carry no breadcrumb lines, the filter that prints them was added for `-r2`); the table above is the final head's `-r3`. In `inv: scan registered units 1 candidates 4 joined 1` the
candidates are the disks that passed the class checks (disks 1 to 4 on NT 3.51), the units the registered storage units, the join the rows kept. Not read: that the query window causes no mount and no media
I/O (the open asks `FILE_READ_ATTRIBUTES` and the query is the class driver's cached answer; no filesystem trace was taken), two LUNs, shared ports under
two controllers, port reuse after a removal.

## Finding 2: interrupt mode 4 under the host, and the helper rows of 4.9-R

### What the lookup needed

`rdcuxhci.sys` in mode 4 does not ask `\Device\Msi4Hlpr`: its lookup (`HcdMsiFindRoutineLook`, and the first look `hcdHlprLook`) opens
`\Device\RdcuHelper` and sends the V2 query of its own protocol (internal device control `0x0022240B`, METHOD_NEITHER, the block at `Type3InputBuffer`,
`Magic` `XHLP`, major 2, minor 1, the routine service asking for a block of `0x38` bytes). `rdcuhlpr.sys`, which owns that name elsewhere, is not offered on
Windows 95 and NT, so the second run read `msg4.helper=C0000034`. Decision (the maintainers answered 4.9's questions 539 and 540 with option (a); this is
the recommended reading of them, lane decision, recorded in design record 0046, section 9): the host serves that name too, beside `\Device\Msi4Hlpr`, the
same collision, publication and rollback policy, resident for the host's lifetime. It offers only the routine service (the `FindRoutine` the other device
returns); the MSI pair and the timer routine are not offered (bits 0 and 1 clear, pointers NULL), so the V2.0 look (`0x34` bytes) is accepted with both
services "not offered", which is what `rdcuxhci.sys` needs below NT 6.

### 4.9-R's rows (design record 0046, section 9)

WKMSIQ.SYS (`a58e0e184c4b1b518a305444b1db14d3fdcaf08e2768f7e17fdad903aae34e9f`) is a hosted test driver that queries both devices and the returned
lookup in its `DriverEntry` and prints one line per check on the debug console, `MSIQ.EXE` (`0f095b390f27904ad113780f710fb6012a227525ab1462fb324e5d8764ffb0dc`)
opens the names with `NtOpenFile` from user mode. Rows: (1) the reply fields of both devices (Size, Magic, Version, Reserved; for the RDC device Returned,
Services, HelperMajor and Minor, ConnectEx, DisconnectEx, SetTimerResolution NULL, the V2.0 and V2.1 callers); (2) a hosted routine (`IoCreateDevice`) and a
system routine through `FindRoutine` equal the addresses the probe's own imports resolved, the same pointer from both devices, still valid after the file
references are released; (3) an unknown name, an empty one, an odd length, a non-ASCII one and a 64-character one return NULL; (4) the query at
DISPATCH_LEVEL works and `FindRoutine` at DISPATCH_LEVEL returns NULL, at PASSIVE_LEVEL the address; (5) residency: after the probe all three names (the two
helpers and the host's control device) still open; (6) startup rollback: `WDMHOSTF.SYS`
(`d6082615c6a1ee5ba57de11885f8e3b71a206eb410806a78beba9db96bef9ece`, a separate build of the host that fails its start after both helper devices were
created: `host: test failure after helper creation`; the default `WDMHOST.SYS` has no trace of the flag) registers, its start fails, and afterwards neither
helper name nor the control device opens (`0xc0000034`), and the normal host started in the same boot passes the 43 checks of rows 1 to 5; (7) collision: a native driver
(`WKMSICM.SYS` `f53f523db27adf7d1d9bcb127ada715f70dc7b00e78989fc02cc8e9521880a69` owns `\Device\Msi4Hlpr`; `WKMSICR.SYS`
`a88a282d2a4daca92c2f2708988f6db79ab4a7141acb804fddccdbfd4b042964` owns `\Device\RdcuHelper`) loaded at system start by a service key the rig writes offline
into a raw copy of the base (the FAT16 and registry-hive writer of the class rig's boot case), then the host: it logs `host: <name> already exists; skipping helper device`
and serves the other.

| Row | NT 3.1 | NT 3.50 | NT 3.51 | NT 4.0 |
|---|---|---|---|---|
| 1 to 5 (`msiq`, 43 checks) | `wwusb4-nt31-msiq-r2`: 43 of 43, then MSIQ opens all three names (status 0) | `wwusb4-nt35-msiq-r2`: the same | `wwusb4-nt351-msiq-r2`: the same | `wwusb4-nt40-msiq-r2`: the same |
| 6 rollback (`msiq-fail`) | `wwusb4-nt31-msiq-fail-r2`: before the failing host all three names `0xc0000034`; registered (0), start failed, the debug line; after: all three `0xc0000034`; the normal host then 43 of 43 and three opens | `wwusb4-nt35-msiq-fail-r2`: the same | `wwusb4-nt351-msiq-fail-r2`: the same | `wwusb4-nt40-msiq-fail-r2`: the same |
| 7 collision, MSI name owned (`msiq-coll-msi`) | not offered (the offline writer reads NT 3.50, 3.51 and 4.0) | `wwusb4-nt35-msiq-coll-msi-r2`: the owner opens before the host, the other two names absent; the host logged the skip; 33 of 33 checks; after the host all three open | `wwusb4-nt351-msiq-coll-msi-r2`: the same | `wwusb4-nt40-msiq-coll-msi-r2`: the same |
| 7 collision, RDC name owned (`msiq-coll-rdc`) | not offered | `wwusb4-nt35-msiq-coll-rdc-r2`: 21 of 21, the skip logged | `wwusb4-nt351-msiq-coll-rdc-r2`: the same | `wwusb4-nt40-msiq-coll-rdc-r2`: the same |

The first runs of rows 1 to 5 (`-r1`, the same host code and the test drivers before their review fixes: `WKMSIQ.SYS`
`d937c0cfe75460dd013738fa3c5143ffd564ccf146487154d6ba542ca3f6020f`) gave the same lines on NT 3.1, 3.50, 3.51 and 4.0, and the first run of row 6 the same on NT 3.1. Not read: the
standalone `MSI4HLPR.SYS` or `rdcuhlpr.sys` as the first owner (the fixtures stand for them; the earlier record read `MSI4HLPR.SYS` on NT 4.0), the rollback
at a real fallible startup step (the test host fails at the same step as the last real one, `WhCreateBusDriver`, so the real cleanup path runs), unload (the
host has none). Read, though the first run feared it might not work: `MSIQ.EXE`'s `NtOpenFile` on a device with no DOS link, on NT 3.1 as on the others (status 0 in every `-r2`).

### `rdcuxhci.sys` in mode 4 under the host

The class rig's `xhci-hid-m4n` leg (`rdcuxhci.inf` with every `RdcUsbInterruptMode` 4, no `rdcuhlpr.sys` installed) with the final host on NT 4.0 and NT 3.51 (`-r3`) and with the host before the review round's changes on NT 3.50 and NT 3.1 (`-r2`; the helper code is the same):

| Host | Job | The driver's own lines |
|---|---|---|
| NT 4.0 (`halapic.dll`) | `wwusb4-nt40-xhci-hid-m4n-r3` | `msg4.system=1`, `msg4.helper=00000001` (verdict 0, routine service accepted), `msg4.kernel=80070400`, `msg4.init=0`, `msg4.mode=1`, `msg4.claim=00000005`, `msg4.status=00000005`, then `rdcuxhci start device -> c0000182` |
| NT 3.51 | `wwusb4-nt351-xhci-hid-m4n-r3` | the same up to `msg4.helper=00000001`, `msg4.mode=0`, `msg4.claim=00000003`, `msg4.status=00000003`, `start device -> c0000182` |
| NT 3.50 | `wwusb4-nt35-xhci-hid-m4n-r2` | `msg4.helper=00000001`, `msg4.mode=1`, `msg4.claim=5`, `start device -> c0000182` (the host before the review round's changes, same helper code) |
| NT 3.1 | `wwusb4-nt31-xhci-hid-m4n-r2` | the same as NT 3.50 |

So the lookup the second run saw refused is satisfied on all four systems (`msg4.helper` 00000001 in the notation `(verdict << 8) | routine`; it read `C0000034` before), and
the start is then refused by a later step: the embedded msi4nt library's claim (`MsgIrqIsaClaim`, strategy 0) returns `MSGIRQ_STATUS_UNSUPPORTED` (5; `HAL_UNSUPPORTED` (3)
on NT 3.51's Standard PC HAL). Diagnosis (instruction-level, by reading the library's source against the driver's call; recorded in design record 0046, section 10):
the claim's preflight (`msi4nt.h` `MsgIrqpIsaClaimLocked`) needs `IoReportResourceForDetection` or `IoReportResourceUsage`; the first is absent on all four systems, the second
the host supplies (`ioReportResourceUsageShim`) but `hcdMsgNtResolve` in `rdcuxhci.sys` hides it by design (rdc-usb-windows design record 0009, section 13.4, strategy 0 refused
on older NT), so the library finds neither and returns 5 before any candidate is tried (`msg4.claim.irq=0`, no reasons). With the mode forced to 4 the refusal is
the specified outcome for the tested build. A hosted `rdcuxhci.sys` did not start in mode 4 on any of the four systems.
The maintainers chose option A in [question 671](wwusb5-usb-readings.md#forced-mode-4-question-671)
to make forced mode 4 work on hosted NT 3.x/4.0 in lane m4nt.

## Finding 3: no drive letter on NT 3.50 and NT 3.1 for a stick that starts after boot

The fix is in rdc-usb-function-drivers, not here. The binary reading (read-only, `pefile` and Capstone over the NT 3.50 and 3.51 `SCSIDISK.SYS`, `SCSIPORT.SYS`
and `NTOSKRNL.EXE`; hashes in the diagnosis) found the two class drivers equal where it matters: both probe `\Device\ScsiPort0, 1, ...` only inside `DriverEntry`, neither registers a
reinitialization routine, both rerun their entry when a class disk receives `IOCTL_DISK_FIND_NEW_DEVICES` (`0x74818`). The difference is in `rdcumsc.sys`'s
`NtLoadDiskClass`, which chooses the class service from the `CurrentVersion` string: `Disk` for 4.0, `Scsidisk` for 3.51, and for any other version fails before it
tries to load. The guest says it in the driver's own words (`wwusb4-nt35-xhci-msc-r3`, NT 3.50, debug console):

    rdcumsnp: SCSI port 0 created, 4 slot(s)
    rdcumsnp: Harddisk0 Partition0 skipped, owner \Driver\Atdisk
    rdcumsnp: no SCSI class disk to rescan
    rdcumsnp: unsupported NT version for disk class load: 3.50

and `ST DRIVE none`, as in the second run. On NT 3.51 the same leg reads `Harddisk1 Partition0 appeared after disk class load` and the letter (finding 1's table); on NT 4.0
`appeared after disk rescan`. The proposed change (an item for main; nothing of it is in this repository): accept the NT 3.50 and NT 3.1 version strings for the
`Scsidisk` service, first the IOCTL to an existing class disk, then the native load, then the existing alias path if the image is "already loaded"; NT 3.50 exports the
four routines the alias path uses, NT 3.1's are to be checked; the guest lines to match after the change are listed in the item written for main. The candidates that do not
work are recorded with the reasoning from the binaries: class reinitialization (no registered callback to run), `IoReportDetectedDevice` (not exported by either kernel), the registry
`DEVICEMAP` keys (the class driver finds ports by object name), calling `DriverInit` directly (no safe route). The boot-start route (a stick present before the class driver's
scan) is unread on both systems.

NT 3.1: the same leg on NT 3.1 (`wwusb4-nt31-xhci-msc-r3`) says `rdcumsnp: unsupported NT version for disk class load: 3.1` (the version string the change must accept is `3.1`, not `3.10`), and `ST DRIVE none`. The rest of the leg is as on NT 3.50 (port 0 made, the stick started).

Since this run: rdc-usb-function-drivers' change took the `Scsidisk` service for NT 3.50 and NT 3.1 (its record 0091), and the letter is read on both with the current host, with an NT 3.1 replug defect found and fixed there ([NT USB gap readings](nt-usb-gap-readings.md#item-1-the-drive-letter-of-a-stick-that-starts-after-boot)).

## Finding 4: the 3.5-R rows, rig rebuilt

The retail rows of 3.5-R needed the predecessor lane's rig (`swk95`: the APM option ROM, the WKCMPOW probe's registry staging, the shutdown triggers), which was
deleted with its lane. It is rebuilt (scratch, not tracked, in the lane's rig folder: `cm95.py`, which borrows the gate rig for the two floppies and the set-up start):

- **The APM BIOS** is an option ROM of its own (`apm.asm`, NASM, loaded with `-option-rom` on QEMU's `pc` machine beside SeaBIOS). It hooks INT 15h AH=53h: the real-mode
  installation check and connect, and the 32-bit protected-mode entry that Windows 95's `VPOWERD` calls (version, idle, busy, enable, engage, power status, set power state, get PM
  event). SeaBIOS's own APM never raises a standby or suspend request, so the ROM scripts them: after 120 s of polling it returns the case's request event (09h user standby, 08h
  critical suspend), logs every state call Windows makes (`APMROM: state 1` standby, `2` suspend, `4` request in process, `5` request rejected) and, once the state call comes (or 40 s pass),
  returns the resume event (0Bh standby resume, 04h critical resume). Its state is kept in the RTC's CMOS bytes 7Ch to 7Fh (the ROM is read-only once the BIOS has run); all its text is
  written as immediate bytes to port E9h. ROM hashes (`apm0.rom` to `apm3.rom`: no events, standby, user suspend (event 0Ah; no case uses it), critical suspend):
  `966c1655dcb5b2ee66530aaf0a235b045c5b55cb9d96dfb276f50a4b96289560`, `5d36a0c6ddf95b8ed7e7de871ece2962ea73d79e6d37d9fb4effc389168ef834`,
  `a8c9fb2b5a69fbadf04a4a19b9e05d8e679a7d896d04c5a652844107f9a744aa`, `8dff2e2f7aa89292f935b0f512bff68810d49da84b4b3632d668d349c9fa5cb3`. The first guest read with it stopped at
  `While initializing device VPOWERD: Windows protection error` (the connect call returned a segment whose low byte the log text had overwritten); fixed. The control without WINWDM
  (`cm-bare`: standby, state 1, resume event) passes on both editions, so the ROM is not what the later rows read.
- **The stacks**: two `WKCMPOW.SYS` stacks (`c16e6938a733aa526c8e8b4cce3006f043992ae9f8000d247f68b38b2699d37f`, built from this tree's `src/qa/cm_power.c`) on two `pci-testdev` devices at
  slots 5 and 6, hosted by the dev trace build of `WINWDM.386` (SHA-256 `03d28df5acb7b2825fedf300f76ae3e40f05af31a9e3bdfa8810535a1682c2e0`, the `cmtrace` output of the host build of this tree; the first runs of the rig used no other).
- **The registry**: the gate rig's set-up start imports it (Windows 95 retail through the disk's own MS-DOS, as the gate rig does): the VxD key, a `USB` class key, the class keys `USB\9901` (mode 0:
  the newer stack observes and answers) and `USB\9902` (the case's mode: 1 vetoes the standby query, 3 leaves the shutdown IRPs pending), and the Enum nodes of both slots under both
  spellings of the instance id.
- **The triggers**: the BIOS events above for the APM rows; the Start menu (Ctrl+Esc, `U`, Enter) for a shutdown; the same with two Down keys for "Restart in MS-DOS mode". The earlier lane's
  `CMSHUT.EXE` trigger was tried as a Run-key batch behind a `CHOICE` pause; that batch never reached `CMSHUT.EXE` in the guest (`wwusb4-osr2-cm-shutdownx-r1`, `-noanswerx-r1`: no
  `shutdown begun` line), so that comparison is not made.

All with the dev trace build of `WINWDM.386` (rdc-winwdm `c74cae0c`), QEMU `pc,usb=off -cpu pentium -icount shift=2`, jobs `wwusb4-<edition>-cm-<case>-r<n>`:

| Row (design record 0038) | OSR2 | Retail |
|---|---|---|
| control: standby and resume, no WINWDM | `osr2-cm-bare-r3`: state 1 and event B, 4 of 4 | `rtm-cm-bare-r1`: 4 of 4 |
| APM standby and its resume | `osr2-cm-standby-r3`: 13 of 13. `CONFIG_APM 0` at pass 0, thread 0, IRQL 0 after the BIOS event; the test queried the newer stack first, then the older, and returned 0; `CONFIG_APM 4` told the newer stack first at S1; the BIOS saw state 1; after resume event B `CONFIG_APM 6` told the older stack first (S0), then the newer; each stack's driver saw S0 again | `rtm-cm-standby-r3`: 13 of 13, the same lines |
| vetoed standby (the older stack vetoes) | `osr2-cm-veto-r4`: 11 of 11. `CONFIG_APM 0 returned 18 (status c0000001)`; the newer stack agreed (S1) and was returned to S0; the older stack refused; no sleep told; the BIOS saw state 5, never state 1 (`-r3`, run with both stacks vetoing, failed only the "newer stack agreed" check: a staging error of the rig, fixed) | `rtm-cm-veto-r3`: 11 of 11 |
| critical suspend and critical resume | `osr2-cm-critical-r3`: 9 of 9. Event 08h; the BIOS saw state 2 with no hosted query or sleep; resume event 04h; `CONFIG_APM 8` answered 0, nothing was asleep, nothing sent | `rtm-cm-critical-r3`: 9 of 9 (`-r1`, before the rig staged retail's registry file through the disk's DOS, read no stack: the host never loaded) |
| shutdown: every stack told, the pass ended, the clock | `osr2-cm-shutdown-r3`: both stacks told, newer first (`system power shutdown 00000000`), `shutdown pass ended: 2 stack(s) told, 0 passed over`, begin and end clock equal (nothing waited), `interrupt gate closed`, `containment finished`, then "It's now safe to turn off your computer." 10 of 10 when the job's own logs are scored again with the final evaluator (the job ran with an earlier one that asked for APM state 3, which this base never raises) | `rtm-cm-shutdown-r3`: 10 of 10 |
| "Restart in MS-DOS mode" | `osr2-cm-restart-r3`: the same lines, 10 of 10, and the guest reaches the MS-DOS prompt `C:\WINDOWS>` (its screenshot) | `rtm-cm-restart-r3`: 10 of 10 |
| a hosted driver that leaves its shutdown request pending (the older stack: `-noanswer`; both: `-noanswer2`) | **read, and it does not pass: the pass does not end.** `osr2-cm-noanswer-r3` (both held), `osr2-cm-noanswer-r4` (the older held), `osr2-cm-noanswer2-r4`: `shutdown begun: 2 started stack(s), waited for up to 55 s` (65 s with both held), `IRP_MJ_SHUTDOWN not answered in 10 s, passed over` for the first request, then the second 10 s bound and the whole-pass bound never fire: no `shutdown pass ended`, no gate, no containment; the guest stays at "Please wait while your computer shuts down." until the rig's limit (4 minutes) | `rtm-cm-noanswer-r3`, `rtm-cm-noanswer2-r3`: the same |

The last row is a finding, not a pass. The earlier lane read this row on OSR2 with an earlier trace image (SHA-256 prefix `b2575f36ac164218`) and it passed; with the current image it does not.
The debug console's last lines in `osr2-cm-noanswer-r4` are `IRP_MJ_SHUTDOWN not answered in 10 s, passed over`, `system power shutdown 00000000` for the newer stack and
`WKCMPOW: pending system power shutdown` for the older, and nothing after. With nothing pending (the two shutdown rows) every wait returns at once, so this is the first reading in which
the pass waits on a clock for a second time. A read-only analysis (`CONFIG_SHUTDOWN` handler, `shutdownAll`, `WkIoShutdown`, `waitShutdown`, `WkSchedRunUntil` in `src/kernel/vxd_pnp.c`,
`vxd_hio.c`, `vxd_sched.c`) places the stall inside the first `CONFIG_SHUTDOWN` callback, after the second bound is armed, and cannot tell a clock reading that stopped from a pass that
never returns; it finds no commit that changed those waits since the earlier passing image. Open for the lane that owns record 0038: a trace line in the waits (the clock value and the
deadline on every pass) and a rerun with the earlier trace image as the control.

Not read here: APM suspend (the earlier lane read that Windows 95 acknowledges event 0Ah with state 4 and never suspends, in the bare control as well, issue 0003), standby with a real `rdcuxhci.sys` stack and device (the stacks
here are the WKCMPOW test stacks, as the earlier lane's), the hosted reboot trace of record 0038 section 3.3.1.

## Decisions of this run (recommended option taken; no question was put to the maintainers in this run)

- The host serves `\Device\RdcuHelper` itself beside `\Device\Msi4Hlpr` (finding 2), with only the routine service; record 0046, section 9.
- The test host that fails startup after the helpers (`WDMHOSTF.SYS`) is a separate build by a compile-time flag, never part of the default or the whole build.
- The retail and OSR2 APM rig uses an option ROM of its own for QEMU's SeaBIOS (a scripted event source and a log on the debug console), because SeaBIOS's APM
  never raises a standby, suspend or critical-suspend event.
- Row 7 (collision) is read on NT 3.50, 3.51 and 4.0 only; the offline writer of the service key does not read the NT 3.1 base.
