# USB host controllers and drivers on the older hosts: guest readings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Release 2 lane C (roadmap tasks 3.2-R, 3.4-R, 3.5-R, 4.6-R, 4.7-R, 4.10-R and the USB
matrix of the release 2 plan). All readings are emulator readings on QEMU. Every
job id below is a guest queue job (owner `wwusb`); each job's own log carries the
`PKG-SHA256` lines of every file staged, so a result can be tied to its bytes.

## Rig

One wrapper (`read.ps1` and `read.py`) over the rdc-usb-windows class guest rig
(`tests/guests/winwdm/run_clswdm.py`, only read) and the rdc-winwdm NT harness
(`harness.py`, a floppy with `RUN.CMD`, `HOSTCTL` steps, debug console 0xE9).
The wrapper adds three things the rigs did not have: the controller as an
argument for every class case (`ohci-hid`, `ehci-hid`, `uhci-ser`, ...), NT legs
that read `HOSTCTL tree` and `HOSTCTL controllers` after a hosted start, and a
QMP hook in the harness (`WWUSB_HOT`). Two harness facts found on the way:

- QEMU's `sendkey` goes to the newest keyboard. An NT leg that has a `usb-kbd` at
  cold start never logs on; legs that need a hub, a controller list or a stick
  start with storage devices only and add HID devices after logon.
- NT 3.50 raises "Service Control Manager: at least one service or driver
  failed" after logon on some device sets and the dialog takes the rig's next
  keys. The harness answers it with Enter when it sees the dialog's title bar.

## Packages

| File | SHA-256 | From |
|---|---|---|
| `WINWDM.386` | `7193c30154e0f111fd712f8edd2a5fb461becde3ace51f539bf9c49b7ccc5a3b` | wt/wwnames head used by lane A for its step-1 guests (contains dev cd4da707) |
| `WDMHOST.SYS` | `35880f9259dc136d9e668112b92dd5b22fa33680819a23b42ff733dab82235b1` | the same build |
| `HOSTCTL.EXE` | `25cd2498fa34d0e1934202d9b3ad511173097490a028e5b9ed71a9ed96168e28` | the same build |
| `rdcuehci.sys` (qemu flavour) | `36ec61f194cd6ca24a2b0ac632893e0306d3580e7bdfe79d57cde6cfccca29d7` | rdc-usb-windows 0.1.2.0 line, as lane A staged it |
| `rdcuehcw.inf` | `c155f1fb68b5a5b1189b900f5a6ac873d174bc71e067e98fda70261619432269` | the same |
| `rdcuhdu.sys` / `hidclass.sys` | `b036fd13c2080333a2896ac07479b485fcf41a97a4cdd4201a53682bcce8ffbc` / `0bd7ce75e40cc0db2c7302f6d4c8f152fa433d69ef7b5a9a0898adbe98df6e09` | the same |
| `rdcuser.sys` (release flavour) | `76b429343435d98af50eddfa4b1840885b5bf4e2ee935bf52117bdf444059466` | rdc-usb-function-drivers dry-run build `verified-final` (not the signed release; its hash differs) |
| `rdcusrss.exe` | `00ac2d4c881798275e41037ef881aa5db6519f99af22bfa4445c7457ec236499` | the rig's `rdcusrss.c`, MSVC 6.0 |
| `rdcuxhci.sys` / `rdcuxhci.inf` (release flavour) | `e3890ef802695d2ad5f919969f482aaf85cad7bc4f0b57dd9982ea5072b9c4ff` / `a6ccedc615a5c8f56176bab223f7730d2e33ebb1edf65aafc27ac00eebcb1b6f` | the same dry-run build |
| `rdcucm.sys` / `rdcucmf.inx` used as `rdcucmf.inf` | `6ac9e61129f9b042f37c726a9eceedcacad8e16356ddfb57ac2f5f54194385c9` / `736e18ae712d3c7f829610570bb1c228d472e402aaa624dbce9f79e4bc3d1fdb` | the same |
| `rdcumsc.sys` (98/ME image) / `rdcumsio.pdr` | `848310c18240de27f0fd9050d270fa3a30cc5a877aeab33ea271b18b701cd5ad` / `05a3441b1ab9ba097deb7324e63c7136c76f8bb9baa8a5291829b2b8ddc3cf7e` | the same |
| `usbstor.sys` (Microsoft, unchanged) | `b92a6a1582287867d4950495c0a746f0f5d8831bc311061423f8645073e42d8c` | the lane A stage |

## OHCI (task: OHCI on all six hosts)

`rdcuehci.sys` carries the OHCI core. QEMU `pci-ohci` (106B:003F, class 0C0310)
with a `usb-kbd` hot-plugged after logon; the class rig's `hid-kbd` case (NT) and
`hid-keys` case (Windows 95).

| Host | Job | Result |
|---|---|---|
| NT 3.1 | `wwusb-nt31-ohci-hid-r1` | controller started, root hub `USB\RDCUOHCI_ROOT_HUB` started, `rdcuhdu` HID child started (7 checks pass); keys to kbdclass not read (design 0032 section 8) |
| NT 3.50 | `wwusb-nt35-ohci-hid-r1` | the same, 7 pass |
| NT 3.51 | `wwusb-nt351-ohci-hid-r1` | the same, 7 pass |
| NT 4.0 | `wwusb-nt40-ohci-hid-r1` | the same, 7 pass; `HOSTCTL tree` shows controller, root hub and HID child started |
| 95 OSR2 | `wwusb-osr2-ohci-hid-r1` | 38 pass; the two UI checks that also fail on UHCI in 3.2-R fail (Ctrl+Alt+Del, MS-DOS box Alt+Enter) |
| 95 RTM | `wwusb-rtm-ohci-hid-r1`, `-r2`; with the fix `-r3`, `-r4` | `-r1`/`-r2`: controller, root hub and HID child start (14 pass) but every key check fails and the run does not finish; the UHCI control `wwusb-rtm-uhci-hid-r1` fails the same way: the retail regression below, not OHCI. With the fix `wwusb-rtm-ohci-hid-r3`: 39 pass, only the Ctrl+Alt+Del check fails, as on OSR2 |

## EHCI, hubs, serial, controller inventory

| Row | Hosts and jobs | Result |
|---|---|---|
| EHCI (ICH9 set), HID | NT 3.50 `wwusb-nt35-ehci-hid-r1`, NT 3.51 `wwusb-nt351-ehci-hid-r1` | the EHCI function and its three UHCI companions match and start, HID child starts (7 pass each) |
| EHCI, HID, 95 RTM | `wwusb-rtm-ehci-hid-r1` (before the fix: fails), `wwusb-rtm-ehci-hid-r3` (fix) | 45 pass; only the Ctrl+Alt+Del check fails |
| Serial (FTDI session, 4,096 bytes at 9600 and 115200, line requests, pull while open, replug) | NT 3.1 `wwusb-nt31-uhci-ser-r1`, 3.50 `-nt35-`, 3.51 `-nt351-`, 4.0 `-nt40-` | all 23 checks pass on each (release `rdcuser.sys` on `WDMHOST`) |
| Serial, 95 OSR2 | `wwusb-osr2-uhci-ser-r1` | 26 pass; the VCOMM side registers COM3, 9600 and 115200 echo; one check fails: the pending read did not end when the adapter was removed while open |
| Serial, 95 RTM | `wwusb-rtm-uhci-ser-r1` (before the fix: fails), `-r3` and `-r4` (fix) | 26 pass; the same one check fails as on OSR2 |
| Hubs, xHCI | NT 3.1 `wwusb-nt31-hub-xhci-r2`, 3.50 `-nt35-`, 3.51 `-nt351-`, 4.0 `-nt40-` | `HOSTCTL tree`: xHCI function, root hub, the external hub (`USB\RDCUXHCI_HUB&VID_0409&PID_55AA`, started) and both sticks behind it (no driver staged). The job's own PASS line was wrong for this tree shape (queue exit 1 on the first three); the trees are the reading |
| Hubs, OHCI and EHCI | NT 3.50 and 3.51 `wwusb-nt35-hub-ohci-r2`, `-hub-ehci-r2`, `wwusb-nt351-hub-ohci-r2`, `-hub-ehci-r2`; NT 4.0 `wwusb-nt40-hub-ohci-r2`; NT 3.1 UHCI `wwusb-nt31-hub-uhci-r2` | hub node (`USB\RDCUEHCI_HUB&VID_0409&PID_55AA`) started and the two sticks behind it listed; the EHCI hub is reached through a companion UHCI |
| `HOSTCTL controllers` (record 0056, task 4.10-R) | NT 3.1 `wwusb-nt31-inv-r2`, 3.50 `-nt35-`, 3.51 `-nt351-`, 4.0 `-nt40-`; with USBSTOR and two sticks `wwusb-*-invstor-r1` | three controllers (UHCI 8086:7020, OHCI 106B:003F, EHCI 8086:24CD) listed with class, PCI address, `started` and node, twice in a row with equal answers |

The SCSI-port join of task 4.10 is not read: the sticks sit behind Microsoft's
`USBSTOR.SYS` (which makes no SCSI port) and the NT build of `rdcumsc.sys`, the
driver that does, is not in the older-system payload.

## 4.7-R: NT 3.50 and 3.51 STOP 0x7B on the tunnel guests

The release 1 tunnel rig is gone; the guests stop with `STOP 0x7B (ptr, C0000034)` at
boot, before the driver host runs, on every NT 3.50 and 3.51 attempt. Readings on
q35 with usb4-emu's QEMU:

- The same stop comes with the disk on the default AHCI (`wwusb-nt35-q35-q35ahci-r2`), on a
  `piix3-ide` (`-q35piix-r2`), and with the host's trace (`-q35piix-trace-r3`); `isa-ide` is not bootable
  (SeaBIOS). NT 3.50 on `-machine pc` boots (`-pc-r2`, `-pc-trace-r3`).
- The IDE trace shows ATDISK's controller probe: it writes 0xAA to the sector count of
  0x1F2 and 0x172. On `pc` the secondary channel reads back 0xAA (QEMU puts its
  default CD-ROM there) and ATDISK goes on to IDENTIFY the primary master (1,605
  commands). On q35 the secondary of a `piix3-ide` has no drive, reads back 0x00, and
  no IDENTIFY follows (632 commands, all the boot loader's). Excerpts:
  `E:/rdc-usb-scratch/wwusb/evidence/q35-ide-probe-excerpts.txt`.
- An empty `ide-cd` on the secondary channel makes the 0x172 probe read 0xAA
  (`-q35piixcd-trace-r5`) but NT 3.50 and 3.51 still stop (`-q35piixcd-r4`): after the secondary
  IDENTIFY (status 0x41) ATDISK sends nothing more. The cause is not in the driver
  host (it has not started).
- The blue screen's memory line reads 327,824 KB with `-m 64`, 393,360 KB with
  `-m 128`, 524,432 KB with `-m 256`: NT 3.50 sees 262,288 KB (256 MB of q35's PCIe
  configuration window plus 144 KB) as memory on q35. `hpet=off` and `sata=off`
  do not change the stop.

So the stop is the q35 machine against NT 3.50's loader and ATDISK, not
`rdcucm.sys` or `WDMHOST.SYS`. Open: whether the phantom 256 MB is what stops ATDISK (a
`/MAXMEM` boot line on the overlay would test it) and a q35 variant without
the 256 MB window.

The tunnel rig itself is rebuilt (`tunnel.py`: q35, piix3-ide with an empty CD, a vvfat
disk, the Thunderbolt 3 host and a TS3 Plus dock at power-on): NT 3.1
`wwusb-nt31-tunnel-dock-r1` boots, `rdcucm.sys` attaches as upper filter to the five
tunnel switch ports and the NHI bridge, and the dock's three xHCI functions (ASM1142
1B21:1242, two FL1100 1B73:1100) and the Thunderbolt xHCI start under `rdcuxhci.sys` with
a stick behind the dock's FL1100. This is a preboot tunnel: nothing is published at
run time, so the publish and withdraw checks of 4.7-R are not read.

## Windows 95 retail: the default-load leg fails on dev

Reported by main: `ww2-rtm-usbstor-b1` (dev cd4da707's own `WINWDM.386`,
SHA-256 `01ff600163127d5a02da6ffa13ab80d948f0efaa09380e1d4c0045a2380fcee0`, which
this lane's build of the same commit reproduces) never loads USBSTOR on Windows 95
RTM. Bisect, same leg, `WINWDM.386` built per commit with
`build_msvc.py vmm` (jobs `wwusb-rtm-usbstor-<x>-r1`):

| Commit | Result |
|---|---|
| 5ad1b1de / e40ef01c, 86efc060, 7ebe8dea, bd121a3c | pass, about 220 s |
| 9bbfb334 (record 0059, CONFIGMG child enumeration) | passes after "request 9 not served within 30 s, withdrawn" (561 s run) |
| 460f492a | passes with the same 30 s stall (`-b6-r2`) |
| d5218d7f (record 0064, resource reports) | fails: no stall line, the child never starts |
| cd4da707 | fails |

The same failure takes every Windows 95 retail leg of this lane (HID on OHCI, EHCI and UHCI, serial,
storage) to the 600 s limit. Cause (from the logs and the two diffs): Windows 95 retail's CONFIGMG
delivers `CONFIG_START` for a newly created child from inside the PnP thread's own enumeration, so
the synchronous `REQUEST_START_PULL` that record 0059 added waits for a thread that is blocked in that
call; with record 0064's change the wait ends in no start at all. The fix on `wt/wwusb-rtmstor` queues an
ordinary start in those cases. Readings with that `WINWDM.386` (first commit of the branch, SHA-256
`3b35cbbf7c9bbafb5dabbde0...`; the final head `f8ea0e9f` limits the rule to Windows 95 and has
SHA-256 `775c1aca8d92bd944b41c8b06a8a6f2bea59b01f5c05c3e0a13c9940c1f8e897`):

| Job | Result |
|---|---|
| `wwusb-rtm-usbstor-x1-r2`, `wwusb-osr2-usbstor-x1-r2` (first commit); `wwusb-rtm-usbstor-x2-r1`, `wwusb-osr2-usbstor-x2-r1` (final) | pass; no 30 s stall line; RTM run boot 159 s (220 s before record 0059) |
| `wwusb-rtm-uhci-hid-r3`, `-ohci-hid-r3`, `-ehci-hid-r3` (first commit) | controller, root hub and HID child start; 39, 39 and 45 checks pass; the Ctrl+Alt+Del check fails as on OSR2 and in 3.2-R |
| `wwusb-rtm-uhci-hid-r4`, `wwusb-osr2-ohci-hid-r2`, `wwusb-osr2-uhci-hid-r1` (final) | 39 pass each, the same one check fails |
| `wwusb-rtm-uhci-ser-r3`, `-r4` | 26 pass; the "removed while open: the pending read ended" check fails as on OSR2 |

Windows 98 SE and Me are unchanged by the fix (host test of the same nested case under their version
setting; no guest reading in this lane). The usb-net child that wwlan2 saw stall in the same way is
for that lane to read with this image.
| `wwusb-rtm-uhci-msc-r3`, `wwusb-osr2-uhci-msc-r1` | storage (rdcumsc IOS side): 10 and 4..10 checks pass; the drive-letter withdrawal and return checks fail on both ("no ST GONE line", "no ST DRIVE2 line"), a known open row (FD 5.5-R, order rerun owed); not changed by the fix |
