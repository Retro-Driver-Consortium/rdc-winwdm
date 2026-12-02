# USB host controllers and drivers on the older hosts: guest readings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Release 2 lane C (roadmap tasks 3.2-R, 3.4-R, 3.5-R, 4.6-R, 4.7-R, 4.8-R, 4.9-R, 4.10-R and the USB
matrix of the release 2 plan). All readings are emulator readings on QEMU. Every
job id below is a guest queue job (owner `wwusb`, and `wwusb3` for the second run, from the
q35 stop section on); each job's own log carries the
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

The second run (owner `wwusb3`, the same wrapper with more cases) adds: NT systems with `BOOT.INI`, HAL and kernel files edited offline in
raw copies of the NT 3.50, 3.51 and 4.0 bases (a small FAT16 writer, `tools/fat16.py` and `tools/bootini.py`; the bases themselves are
only read, the run's overlay is backed by the copy): `/MAXMEM=100` for the q35 test, and for NT 4.0 `/HAL=HALMPS.DLL /KERNEL=NTKRNLMP.EXE`
(two sockets, the medium's `NTDLL.DLL`, `KERNEL32.DLL` and `WIN32K.SYS` put back as msi4nt's NT 4.0 recipe does, since Setup made the
base's copies for one processor and the multiprocessor kernel stops with `c0000249` otherwise) and `/HAL=HAL486C.DLL` (Standard PC); QEMU's `edu`
device and msi4nt's sample with its two programs; the tunnel legs on usb4-emu's QEMU with the dock added at power-on or over QMP; the class
rig's storage case with `HOSTCTL controllers` read; the Windows 95 hub (the keyboard behind a `usb-hub`, the hub's devnode keyed in the registry file as the INF's `Hub.Dev` section leaves it);
and the gate rig of record 0029 from the final round, run on both Windows 95 editions.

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
| `WINWDM.386` (Windows 95 legs after the start-pull fix) | `775c1aca8d92bd944b41c8b06a8a6f2bea59b01f5c05c3e0a13c9940c1f8e897` | `wt/wwusb-rtmstor` head `f8ea0e9f`, in the second run's gate and hub legs |
| `rdcucm.inf` (the NHI role) | `e9f623b8ca4cdecb09babe814ce092e8d32258ad019a6d37f11dc758459932fb` | the same dry-run build; with `rdcucm.sys` and `rdcucmf.inf` above, `rdcuxhci.sys` `e3890ef8...` in the tunnel legs |
| `rdcumsc.sys` hosted on NT (the 98/ME image holds the NT side) | `848310c18240de27f0fd9050d270fa3a30cc5a877aeab33ea271b18b701cd5ad` | the same file as above |
| `msgsmpl.sys` (x86 WDM) / `msgping.exe` / `msgsoak.exe` (subsystem 3.10) | `06e6933ddc6c925553d2caae42f1b52dc520e7bbef7aa9be8d5c33d3f0a63cec` / `7af6696e14338969bc8b9ecd91b7f1793269b3be75ffe8284edd189e42f57a21` / `48ec7109a610eca272ce0aec3dd7ea0841265a9bd5bcbe4a162f8f2d85b29b94` | msi4nt 1.0.0 (`9cf07c8`), built with MSVC 6.0 and the Windows 2000 DDK (x86) and the NT 4.0 and 3.1 kits (classic programs) by msi4nt's `build.cmd` files |
| `rdcuxhci.inf` with every `RdcUsbInterruptMode` 4, log level 4 and debug view on / the same with `RdcUsbMsiStrategy` 1 | `19977ac0e0a693fd4b63fe513f24981cdec1d2d972736f1e375414b582a93c2a` / `46dfb33b8a87173de5008c05d6dafc2a839bad1a7f2431b28c0b7b97ea06e3ac` | the rig's edits of the package's `rdcuxhci.inf` (`a6ccedc6...`), mode 4 legs only |
| `rdcuhlpr.sys` (0.1.1.0 release build) | `347d14191eb13f526f9b106cbed942b209a57193a801cde8e31e5b723723a99c` | rdc-usb-windows `releases/0.1.1.0/nt-x86` |
| NT 4.0 medium files: `HALMPS.DLL`, `NTKRNLMP.EXE`, `HAL486C.DLL`; `NTDLL.DLL`, `KERNEL32.DLL`, `WIN32K.SYS` | `5a7ed9e392628d5c4c0beb2ae3b5c14eb43c7625d9d98366e9ad4f5842b6d369`, `5b68d9e7810d531a43b93af66729f7ff5abd19e0b1ae83fea5da353a440c9ca1`, `41095a4ca7d12067234fe27a30be123374dd55e24356e8ff553e86ce87af42f3`; `7d8627fabc27178b02a2a9f633cbc3315b891dbdc0f2d1ea8ea5089a77f5d787`, `ed922bb99af6122322747e57aa5add26b7cb2573f851104e5e18e787a4e46ae4`, `8139a92164f339f532a16b1bbc5116c4569c6d87b3264a46947d9822e4fe4cc8` | the NT 4.0 CD (`nt40.iso`, `4b397a3d60cab870d0b27c4fe2fe1f2942343cda5494733dfd268ae0d3695f42`), `I386`, expanded with 7-Zip; put into raw copies of the base (disk copies `nt40-mps.img` `137f543815d01559029be201b3339de73293d33a08a675ebef5167a640665c87`, `nt40-std.img` `cad4b89ac3fb8ee9403275a9fda61f0ff643587b1b8df18f9fefd68faef263e5`) |
| Gate rig (second run): `GATETEST.EXE`, `WKGATE.SYS`, `rdcuxhci.sys`, boot floppy | `5592740aed5fddb743835963719d1aa601df9545e88df2d4e757c9ef616faee4`, `422368f16263ed118fc092f9c89825123400b6d10512893863ac6082d6e4b1c2`, `8c677e80bd4722c39431d179e71689ac26870301a318ffebacb249a1e0c7ad14`, `a003128d5d926cd06263a0459ceb6eb6b63bd2d33b9249a740f26651b6df75b9` | the final-round gate package (`WINWDM.386` of the branch's last build there, replaced by the line above) |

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
  `E:/rdc-usb-scratch/wwusb3/evidence/q35-ide-probe-excerpts.txt`.
- An empty `ide-cd` on the secondary channel makes the 0x172 probe read 0xAA
  (`-q35piixcd-trace-r5`) but NT 3.50 and 3.51 still stop (`-q35piixcd-r4`): after the secondary
  IDENTIFY (status 0x41) ATDISK sends nothing more. The cause is not in the driver
  host (it has not started).
- The blue screen's memory line reads 327,824 KB with `-m 64`, 393,360 KB with
  `-m 128`, 524,432 KB with `-m 256`: NT 3.50 sees 262,288 KB (256 MB of q35's PCIe
  configuration window plus 144 KB) as memory on q35. `hpet=off` and `sata=off`
  do not change the stop.

So the stop is the q35 machine against NT 3.50's loader and ATDISK, not
`rdcucm.sys` or `WDMHOST.SYS`. Second run (owner `wwusb3`; the rig of `E:/rdc-usb-scratch/wwusb3/q35exp`):

- **The phantom 256 MB is not the cause.** `BOOT.INI` of raw copies of the NT 3.50 and 3.51
  bases was edited offline (`/MAXMEM=100` on every line; the copies are the backing files of
  the run's overlay, the bases untouched) and the guests run with `-m 128`. The blue screen's
  memory line then reads 102,272 KB (NT 3.50) and 102,208 KB (NT 3.51), the 256 MB window
  gone from the guest's count, and the stop is unchanged: `STOP 0x7B (0xFD52DA9C, C0000034)`
  on NT 3.50 and `(0xFD52CBB0, C0000034)` on NT 3.51, with the disk on QEMU's default AHCI and
  on the `piix3-ide` with the empty CD (`wwusb3-nt35-q35-q35ahci-mm-r1`, `-q35piixcd-mm-r1`,
  `wwusb3-nt351-q35-q35ahci-mm-r1`, `-q35piixcd-mm-r1`). A q35 variant without the window
  is not built: QEMU 11.1.2's q35 has no switch for it (`q35-pcihost` has `MCFG`, which only
  moves it); `/MAXMEM` removes what the guest counts of it, which is what the variant
  would have done.
- **The ATDISK probe on the secondary channel, with the empty `ide-cd` and the PIC and
  I/O APIC lines traced** (`wwusb3-nt35-q35-q35piixcd-trace-r8`, `-pc-trace-r8`; 641 IDE
  command writes on q35, 1,614 on `pc`). Up to the first command to the secondary channel
  the two traces are the same: the boot loader's reads, then the probe writes 0xAA to
  0x1F2 and 0x172 and reads 0xAA back, the secondary IDENTIFY PACKET (0xA1, "QEMU DVD-ROM"
  read back from 0x170), then ATDISK's IDENTIFY (0xEC) to 0x177, IRQ 15 pulsed through the
  PIC and the I/O APIC, and Status read back as 0x41. On `pc` the next lines are a
  Device/Head write to 0x1F6 and an IDENTIFY to the primary master, 17 trace lines later,
  and then the 1,600 commands that read the system. On q35 the guest never touches the IDE again
  (the trace goes on with timer ticks to the end). The run-length list of the command writes and the lines around the secondary IDENTIFY of both traces: `E:/rdc-usb-scratch/wwusb3/evidence/q35-trace-r8-secondary-identify.txt`. So the device, the IRQ and the probe
  are not the difference; what ATDISK does after that status is not read (no source;
  no debugger in the rig), and the q35 stop stays open as a machine fact. It does not stop
  the tunnel guests, which do not need q35:
- **The tunnel guests of NT 3.50 and 3.51 run on the `pc` machine.** usb4-emu's QEMU
  accepts its whole device chain (`usb4-tunnel-port`, `usb4-tb3-usp`, the downstream
  ports, `usb4-host`, `usb4-tb3-xhci`) on the `pc` machine's PCI bus (`bus=pci.0`,
  `PIIX4_PM.acpi-pci-hotplug-with-bridge-support=off`, and `-cpu pentium` with its local APIC,
  which the model's MSI-X needs), and NT 3.50 and 3.51 boot there. The rig takes `pc` for
  those two systems and q35 for NT 3.1 and 4.0.

### Publish and withdraw on the four NT hosts

`WDMHOST.SYS` and `HOSTCTL.EXE` of the lane A build (hashes in Packages), `rdcucm.sys`
installed by one `HOSTCTL install` with both INFs (`/inf rdcucm.inf /inf rdcucmf.inf`: the
NHI role, matched on 8086:15BF, and the bridge filter role on the tunnel switch ports), `rdcuxhci.sys` for the dock's xHCI functions. The host
line of the model is the release-1 rig's: `usb4-host ... profile=tb3-alpine-ridge` with no
`preboot` and the default security level (the software approve of the connection manager).
Two ways to bring the TS3 Plus dock, both read:
`dockcm` (the dock on the command line at power-on, the connection manager builds the
tunnel after the host's start) and `hot` (the dock added over QMP 30 s after the host's
PCI walk, taken away 40 s after the publish). The earlier preboot runs (`preboot=on,security=none`,
`wwusb3-nt35-tunnel-dock-r1`, `-nt40-tunnel-hot-r1` and the predecessor's NT 3.1 and 4.0
dock jobs) have the dock enumerated by the model's firmware before the host starts and
publish nothing; so do the runs with only the filter INF (`-r2`: the filter is attached to the five bridges, the
NHI has no driver) and with both INFs named after one `/inf` (`-r3`: `HOSTCTL` reads the first only, the NHI
alone, one stack). The wrong install lines are why the first `-r1` to `-r3` readings are not in the table.

| Host | `dockcm` | `hot` | What the host log shows (each job) |
|---|---|---|---|
| NT 3.1 | `wwusb3-nt31-tunnel-dockcm-r4` pass | `wwusb3-nt31-tunnel-hot-r4` pass | walk 6 buses, 13 functions, 5 bridges, 7 stacks started; `PCI 6:0.0`, `7:0.0`, `8:0.0` `published behind 2:1.0: 1 memory BAR(s), rdcuxhci`, three xHCI nodes started; three `withdrawn (state 3)` and `departing` lines after `device_del` |
| NT 3.50 (`pc`) | `-nt35-tunnel-dockcm-r4` pass | `-nt35-tunnel-hot-r4` pass | walk 9 buses, 12 functions, 5 bridges; the same three published and withdrawn |
| NT 3.51 (`pc`) | `-nt351-tunnel-dockcm-r4` pass | `-nt351-tunnel-hot-r4` pass | the same |
| NT 4.0 (q35) | `-nt40-tunnel-dockcm-r4` pass | `-nt40-tunnel-hot-r4` pass | walk 42 buses, 13 functions, 5 bridges; the same |

Every job's exit code is 0 with both checks (`published behind`, `withdrawn`) passing. The
walk's own line is printed with all stacks started after it (record 0037, section 3.7:
the walk ends before any discovered stack starts); the published functions' configuration is read by the host (a function behind
`2:1.0` on a bus numbered after the host's start) and `rdcuxhci.sys` starts on each. The dock's stick behind
the published functions is not read in these jobs. The bridge filter reading of task 4.6-R is
the same logs: on each of the four hosts `rdcucm.sys` answers `upper filter ... AddDevice -> 0` on five bridge
nodes (the model's tunnel port, the switch's upstream port and its three downstream ports) and starts on the NHI.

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

## 4.8-R and 4.9-R: msi4nt's sample driver under the host

The rig (`read.py` case `msi`, owner `wwusb3`): msi4nt 1.0.0 (its commit `9cf07c8`, built from a copy of `src` with MSVC 6.0 and
the Windows 2000 DDK as its own `build.cmd` does) provides the sample `msgsmpl.sys` (the default x86 WDM image, which asks the helper
for the system's routines: here the host's `\Device\Msi4Hlpr`, no `MSI4HLPR.SYS` installed) and the classic `msgping.exe` and
`msgsoak.exe` (subsystem 3.10, so that NT 3.1 runs them). QEMU's `edu` (1234:11E8) at 00:05.0 on the `pc` machine with
`-cpu pentium` and its local APIC (`edu` refuses MSI without one). `HOSTCTL install msgsmpl a:\msgsmpl.sys "PCI\VEN_1234&DEV_11E8"`,
`HOSTCTL start`, then `msgping` three times (default, `/own`, `/isa`; 1,000 triggers each), and for the soak case `msgping /n:100000`,
`msgsoak /own /r:5 /n:10000 /second` and `msgsoak /own /r:3 /n:10000 /load` (a disk kept busy), then `HOSTCTL eject 0` and a
ping at the removed device. Each job ends with the guest's own `RESULT` lines in its log.

| System, HAL | Jobs | What the guest read |
|---|---|---|
| NT 3.1 (Standard PC) | `wwusb3-nt31-msi-r3`, `-msi-soak-r1` | all three pings PASS, 1,000 of 1,000 delivered, lost 0, duplicate 0, late 0, path msi4nt, mode fake IRQ, `MSI 1, MSI-X 0`; the line at vector 3Ah, IRQL 17; the default ping claims ISA IRQ 3 (vector 33h, IRQL 24, affinity 1, processor 0), `/own` connects on the device's own line (3Ah) and `/isa` claims IRQ 3 again; `msgping /n:100000` 100,000 of 100,000; `msgsoak` second connect refused with `IN_USE`, rounds PASS (5 of 10,000), and 3 rounds of 10,000 under disk load: 30,000 delivered, none lost, doubled or late |
| NT 3.50 (Standard PC) | `wwusb3-nt35-msi-r3`, `-msi-soak-r1` | the same, same vectors |
| NT 3.51 (Standard PC) | `wwusb3-nt351-msi-r3`, `-msi-soak-r1` | the same, same vectors |
| NT 4.0, `hal486c.dll` as `/HAL=` (Standard PC; PIC mode), one processor | `wwusb3-nt40std-msi-r3`, `-msi-soak-r1` | the same as the NT 3.x lines (3Ah, IRQL 17; ISA IRQ 3), the soak lines pass (100,000 of 100,000; 50,000 and 30,000 delivered, none lost, doubled or late) |
| NT 4.0, `halapic.dll` (the base's own), one processor | `wwusb3-nt40-msi-r3`, `-msi-r4`, `-msi-soak-r1` | all pass; the line at vector B2h, IRQL 10; the default ping claims ISA IRQ 7 (vector A2h, IRQL 9, affinity 1, processor 0); `/own` on B2h; the soak lines as above |
| NT 4.0, `halmps.dll` with `ntkrnlmp.exe`, two processors (`NUMBER_OF_PROCESSORS` 2 read in the guest) | `wwusb3-nt40mps-msi-mp-r5`, `-msi-mpsoak-r1` | ping lines PASS, 1,000 of 1,000, the line at B2h, IRQL 10, ISA IRQ 7 claimed (A2h, IRQL 9), affinity 1, processor 0 on every line; the soak lines pass (100,000 of 100,000; 50,000 and 30,000 delivered, none lost, doubled or late; `other processor 0` in the rounds) |

After the soak each leg ejects the node (`HOSTCTL eject 0`: status 0, the tree row `removed`) and
`msgping` then fails to open `\.\MSGSMPL0` to `7` with error 2 (`PING4`, `RC.TXT` `PING4-NONZERO`) on all four systems. The mode
the sample reports on every line is msi4nt's fake IRQ path (the `edu` model's MSI standing in for a device's), which on the Standard PC HAL is the PIC-mode
path of msi4nt's record 13 (the claimed ISA IRQ, the device's line private) and on `halapic.dll` the
APIC path.

What the lane did not read of 4.8-R and 4.9-R, said as unread:

- **`rdcuxhci.sys` in interrupt mode 4 under the host (4.8-R).** The package's `rdcuxhci.inf` with every
  `RdcUsbInterruptMode` value 4 (and the log level raised, the debug view on) on NT 4.0 `halapic.dll`: the
  controller does not start. The driver's log reads `intr.mode=4`, `intr.reason` 21 (mode 4 connected) and then 26 (the
  connect refused), `msg4.helper=C0000034`, `msg4.status=5`, `start.refused.delivery=1A`, and `rdcuxhci start device -> C0000182`
  (read from the guest's debug console log of `wwusb3-nt40-xhci-hid-m4-r2` and `-m4-r3`, run here; `-m4-r1` on NT 3.1, 3.50, 3.51 and 4.0
  and `-m4s1-r1` on NT 4.0, run on the second machine, fail the same checks, 3 pass and 4 fail, and their
  consoles were not kept). With the default mode the same leg passes (`wwusb3-nt40-xhci-hid-r1`, 7 checks). The driver's helper
  is the RDC one, `rdcuhlpr.sys` (the INF installs it beside the driver), not `MSI4HLPR`; the 0.1.1.0 build of it hosted
  under `WDMHOST.SYS` on NT 4.0 does not load (`rdcuhlpr.sys: unresolved ntoskrnl.exe!ZwSetSecurityObject`, `...!RtlGetSaclSecurityDescriptor`,
  image failed `C000007A`, in the console log of `wwusb3-nt40-xhci-hid-m4-r4`, and the controller still refuses to start). The reading
  is: mode 4 does not start under the host on NT 4.0 when the helper is not there (`msg4.helper=C0000034`), and the helper's
  two names are not served there; whether a helper that loads would let mode 4 start is not read. Lane A or
  the host's names task has it; nothing was changed here.
- **The target processor on two processors, the hosted test caller bound to each processor in turn, the handle use in a safe process context and
  the test build that does not clear `OBJ_KERNEL_HANDLE`** (design record 0045, section 5): the sample answers `affinity 00000001` and
  `run on processor 0` on every line and has no option for another target; a hosted test caller is not built. Not read.
- **4.9-R's own rows**: the reply fields, hosted and system routine addresses, an unknown name, the dispatch at both IRQLs,
  MSI teardown and residency while a client keeps a pointer, startup rollback, and the
  name collision with a standalone `MSI4HLPR.SYS` are not read as separate checks; what is read is that the sample
  found the helper on `\Device\Msi4Hlpr` with no helper installed and delivered through it on NT 3.1, 3.50, 3.51 and 4.0 (the earlier
  record gives NT 3.51 and 4.0 and the collision on NT 4.0 only).

## 3.4-R: the gateway readings of design record 0029, section 5, on both Windows 95 editions

The 12 readings (`gate-r1` to `gate-r6` on OSR2 and on retail) with the fixed `WINWDM.386` (SHA-256 `775c1aca8d92bd944b41c8b06a8a6f2bea59b01f5c05c3e0a13c9940c1f8e897`,
the final head of the start-pull fix) through the final-round gate rig (`ww95rig.py`, `GATETEST.EXE` `5592740aed5fddb743835963719d1aa601df9545e88df2d4e757c9ef616faee4`,
`WKGATE.SYS` `422368f16263ed118fc092f9c89825123400b6d10512893863ac6082d6e4b1c2`, `rdcuxhci.sys` `8c677e80bd4722c39431d179e71689ac26870301a318ffebacb249a1e0c7ad14` for
reading 6, the boot floppy `a003128d5d926cd06263a0459ceb6eb6b63bd2d33b9249a740f26651b6df75b9`; each job's `result.json` repeats them and the disk's:
OSR2 `61da28e6123dafedb79430a635afa5fd291c366306f51c5e0552beb2aea74d50`, retail `bde84ebf320c6aa289fda5997825e0f5d661740f63b20419cdae5f04639f6712`).
Jobs `wwusb3-gate-<edition>-r<n>-r1`, edition `osr2` or `rtm`:

| Reading | What it reads | OSR2 | Retail |
|---|---|---|---|
| 1 | the version, the link and the interface opened, the echoes | 11 checks pass | 11 pass |
| 2 | a control completed from a timer while the caller blocks (about 2 s) and the out-direct fill | 7 pass | 7 pass |
| 3 | cancel (the hold ended by the 30 s cancel, error 995) and CLEANUP from a close on a second thread | 8 pass | 8 pass |
| 4 | concurrent callers, two handles and two processes | 7 of 8 | 7 of 8 |
| 5 | handle number reuse, the child, the node list after a process ended without closing | 8 pass | 8 pass |
| 6 | the USB Tree controls on `HCD0` and the root hub, and the safe removal of the tablet (with `rdcuxhci.sys` on `qemu-xhci`) | 13 pass | 13 pass |

Reading 4's eighth check ("both held controls ended: two lines `hold on ... error 995`") fails on both editions (and
on a second OSR2 run, `wwusb3-gate-osr2-r4-r2`) because the rig counts lines that start with the text and the guest's two threads' output joins
on one line: `hold on 00000006: failed, error 995, after 30005 ms` and `hold on 00000005: failed, error 995, after 30006 ms` are both in `run-serial.log`
(`hold on 00000006 ... msh`). Both holds ended with error 995 at the 30 s bound and nothing hung; the other seven checks (the two names, the two
processes' echoes, no exception) pass. The rig's check is to be changed to count the text anywhere on a line; it is not
changed here.

## 3.5-R: not read in this lane

The retail rows (APM standby, resume, veto, critical suspend and the pending-shutdown bound, and "Restart in MS-DOS mode") need the
predecessor lane's `swk95` rig (the WKCMPOW probe, the trace images and the registry staging per record 0051); that rig's folder
was deleted with its lane and is not rebuilt here. The retail start-pull fix of this record is what its earlier retail failures
(the stacks that never reached their first start) wait on; the rows stay owed for a lane that rebuilds the rig.

## Windows 95 hub

The external hub on Windows 95 (the hub leg that the first run said needed the class rig extended): the class rig's `hid-keys` case with
the keyboard on a QEMU `usb-hub` on the controller's port 1 (the keyboard on port 1.1), the same keys, the same checks. Without a registry key
for the hub's devnode (`wwusb3-osr2-hub95-uhci-r1`, `-r2`, `wwusb3-rtm-hub95-uhci-r1`: 5 pass, 34 fail, the run ends at its 1,500 s
bound) the log stops at `USB\RDCUEHCI_HUB&VID_0409&PID_55AA\314159-0000:00:05.0-1: Register_Device_Driver 0`: the hub devnode is made and
never started, so the keyboard behind it (presented by `rdcuehci.sys` as `0627:0001 ... hub port 1, depth 1`) is never given to Windows. The rig
stages the controller's, the root hub's and the device's driver keys in place of the Add New Hardware wizard and had none for the hub; the keys are
added (the INF's `Hub.Dev` section: a class key `USB\NNNN` with `*WDMKIT` and `NTMPDriver=rdcuehci.sys`, the Enum entry of the hub
and the keyboard's instance id with `-1.1`). Then the hub starts (`AddDevice 0`, `START_DEVICE 0`), the keyboard starts behind it and the keys reach a program:

| Controller | OSR2 | Retail |
|---|---|---|
| UHCI | `wwusb3-osr2-hub95-uhci-r3`: 39 pass, 1 fail | `wwusb3-rtm-hub95-uhci-r4`: 38 pass, 2 fail (`-r3` on the second machine ran before its copy of the rig had the hub's keys: 5 pass, 34 fail) |
| OHCI | `wwusb3-osr2-hub95-ohci-r1`: 39 pass, 1 fail | `wwusb3-rtm-hub95-ohci-r1`: 39 pass, 1 fail |
| EHCI (ICH9 set; the hub on a companion UHCI) | `wwusb3-osr2-hub95-ehci-r1`: 44 pass, 2 fail | `wwusb3-rtm-hub95-ehci-r1`: 45 pass, 1 fail |

The failing checks are the two of 3.2-R: Ctrl+Alt+Del through forced keys (every row) and, on OSR2 with EHCI and on retail with UHCI, the MS-DOS box's Alt+Enter full screen.

## NT storage side of `rdcumsc.sys` under the host (tasks 5.2-R and 4.10-R)

The x86 `rdcumsc.sys` of the 98/ME release image (SHA-256 `848310c18240de27f0fd9050d270fa3a30cc5a877aeab33ea271b18b701cd5ad`) holds the NT side
(`rdcumsnp.c`, record 0029 section 11), so an NT build exists in this payload and the earlier note ("the NT build is not in the payload") is
withdrawn: the same file is hosted under `WDMHOST.SYS`. The class rig's `msc-stick` case (`xhci-msc`; `rdcuxhci.sys` on `qemu-xhci`, QEMU `usb-storage`
with a FAT16 volume) on NT 3.1 to 4.0:

| Host | Job | Result |
|---|---|---|
| NT 4.0 | `wwusb3-nt40-xhci-msc-r1` | 11 pass: `rdcumsc.sys` mapped, no unresolved import, `upper side nt`, SCSI port 2 made, the stick (46F4:0001) started, `ST DRIVE E`, the known file read, a file written and read back |
| NT 3.51 | `wwusb3-nt351-xhci-msc-r1` | 11 pass, SCSI port 1, `ST DRIVE E`, read and write |
| NT 3.50 | `wwusb3-nt35-xhci-msc-r1` | 8 pass, 3 fail: SCSI port 0 made, the stick started, `ST DRIVE none`, no read or write line |
| NT 3.1 | `wwusb3-nt31-xhci-msc-r1` | the same as NT 3.50 |

This is the answer of record 0029 section 11.3's question (whether `disk.sys` finds a port past the configuration's count): on NT 3.51 and
4.0 it does, on NT 3.50 and 3.1 it does not,, for a port made after the system started. The pull and plug again (`msc-replug`, `wwusb3-nt40-xhci-msc-replug-r1`, `wwusb3-nt351-xhci-msc-replug-r1`) passes 16 checks on NT 4.0 and on NT 3.51: slot removed, slot used again, `ST DRIVE2 E`, the medium changed with the volume marked for verification, the file read again. The boot-start case (`msc-boot`) is the way a port is there at start; it is not read here. Nothing
of the storage drivers was changed.

## 4.10-R: `HOSTCTL controllers` with the SCSI port and the disk

The class rig's storage leg with `HOSTCTL controllers` read twice after the stick's letter was found (`wwusb3-*-xhci-msc-inv-r2`; the answers of the two calls are equal):

| Host | Inventory |
|---|---|
| NT 4.0 | `USB controllers: 1, SCSI ports: 1, disks: 1`; the xHCI row (`PCI 0:5.0 1b36:000d class 0c0330 xHCI, started, node 0`); `\Device\ScsiPort2: controller association unavailable`; `\Device\Harddisk1: SCSI port 2, path 0, target 0, LUN 0, storage node 2, controller node 0`. The disk's own address is joined to the port and to the storage node; the letter `E:` is the stick's (read in the same job) |
| NT 3.51 | `SCSI ports: 1, disks: 0`: `\Device\ScsiPort1: controller association unavailable`, no disk row although the stick's letter, read and write passed in the leg: the disk is not listed |
| NT 3.50, 3.1 | `SCSI ports: 1, disks: 0` (port 0), as the storage leg: no disk exists |

What this reads of 4.10-R: the join works on NT 4.0 for one stick (path, target and LUN from the class disk's own
answer, with `ScsiPort2` itself marked "controller association unavailable"). Not read: two LUNs, shared ports under two controllers, port reuse
after a removal, ordinal gaps, the Partition0 open's side effects, the class drivers that refuse or forward the address query. On NT 3.51 the missing disk row
is a defect or a limit to be looked at in the host's inventory scan (record 0056, section 3: the class driver's answer to `IOCTL_SCSI_GET_ADDRESS`
or the `\Device\Harddisk` name); the leg does not say which.
