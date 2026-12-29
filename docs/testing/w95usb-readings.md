# Windows 95 USB readings: storage, serial, keyboard restart and retail checks

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

These are QEMU emulator readings on Windows 95 retail (4.00.950) and
OSR2 (4.00.950B) for tasks 3.2-R and 3.3-R and for record 0059's
storage reading. Each job is a guest queue job and a single reading
unless a second job is named. No WINWDM source was changed for them.

## Rig and packages

The rig is rdc-usb-function-drivers' class guest rig
(`tests/guests/winwdm/run_clswdm.py`, `w95` cases) at that
repository's `0.1.3.0` commit `da5e4cdf`, with rdc-usb-windows's
`tests/guests/nt`, `tests/guests/winwdm-usbd` and
`tests/guests/qemuguest.py` at its `0.1.3.0` commit `e8318dc8`. The
lane changed a scratch copy of the rig, not the repository, in these
ways:

- **Retail registry import.** On Windows 95 retail the disk's
  `REGEDIT.EXE` refuses the set-up floppy's MS-DOS 7.1 ("Incorrect
  MS-DOS version"), so the rig's registry file was never imported on
  retail: the xHCI controller came up in the New Hardware wizard as
  "PCI Card" and `WINWDM.386` wrote nothing. On retail the registry
  file is now imported by the disk's own MS-DOS at the first start
  from the disk (`C:\AUTOEXEC.BAT`), as the earlier gate rig of
  [the lane C readings](wwusb-usb-readings.md) did.
- **`hid-cmkeys`**: the `hid-keys` machine with `WKCMSS.VXD` and
  `CMSS.EXE` (the [stop and start procedure](win95-configmg-stop-start.md)),
  keys before the stop and after the enable, then the fixture's status
  request, all checked by `src/qa/cmss_log.py`.
- **`msc-depth1`** runs on retail as well, and no longer asks for a
  trace line of the unmerged commit `55864d36` before it starts.
- **`ser-gone2`**: `ser-ftdi` with a `gone2` command in the serial
  session program (16 bytes sent and echoed into the receive queue
  before the removal, read and written after it) and a Windows
  shutdown through the Start menu at the end.
- **The storage batch's waits** use a Win32 `Sleep` helper started with
  `START /W` where the package carries it (`-sl` jobs), instead of
  `CHOICE /T`, which polls the keyboard in the foreground MS-DOS box.

| File | SHA-256 | From |
|---|---|---|
| `WINWDM.386` | `315e634035a55a701da9f9572c0d768c781cf72fa0a08a70b2471312f05c7f60` | `dev` `db916e98`, `build_msvc.py vmm` |
| `cmtrace/WINWDM.386` | `cd0c1340c8627c385f34d6fefca5199e3a1518148ba2be4e09faef68a9fa95b5` | the same build, CONFIGMG trace image |
| `WKCMSS.VXD`, `CMSS.EXE` (`-r3` jobs) | `92766cbd00029c3b88d272e150496057d93cb080ca700fbd4e360f2c60963bcf`, `b57de98e1d664cfa1ce4c2dc968cdfb1d984c1766acba3d3f5d71d7e88d7acf6` | this branch's commit `8288f9a1`, `vmm` and `w32` groups |
| `WKCMSS.VXD`, `CMSS.EXE` (`-r1`, `-r2` jobs) | `db061b72f9a1991b7f8748ea569af11a4ce314f52a2617561d113d97fdc01b42`, `30025b8e25d3d8d7bb7926db7584b7b366e2d35a6904b1992d1bb53e20a74e10` | `dev` `db916e98`, the same groups |
| `RSLEEP.EXE` (`-sl` storage jobs) | `d89a1360775e72edf097241ff48958a734c7a56c5f0c36de7e0d555c1f98ba76` | a scratch Win32 program calling `Sleep`, MSVC 6.0, no C run time |
| `rdcuxhci.sys` | `98041a05daa7b8fb4d04290effae50f1c1e0bea909df48945a341790967918b4` | rdc-usb-windows release 0.1.2.0 |
| `rdcumsc.sys`, `rdcumsio.pdr` | `5c145c58252d024f2ae396b9974fac831f101ce54156f6ba22f8f7da380f777b`, `ae7e1180a8e8d37b15727259b1349b886a1be7db5731766a7aee15e6e5ec5582` | rdc-usb-windows release 0.1.2.0 |
| `rdcuser.sys` | `265d533cf69a7821bf4cf3fd8ca867f2d4d608fbc5788c9834707a4f673b92c0` | rdc-usb-windows release 0.1.2.0 |
| `hidclass.sys`, `rdcuhdu.sys` | `0bd7ce75e40cc0db2c7302f6d4c8f152fa433d69ef7b5a9a0898adbe98df6e09`, `b036fd13c2080333a2896ac07479b485fcf41a97a4cdd4201a53682bcce8ffbc` | the class drivers' builds used by [the lane C readings](wwusb-usb-readings.md) |
| `rdcusrss.exe` (`ser-ftdi`, `ser-gone2`) | `4a5d4da9d9bb4bcd7527ef5a6e6f1af32c127498838d8225a00a2f4e9d8cf104`, `125fc9183daeca74ae01421f24bad5497d6e73bbb07c0f1aeaf58b10d73d7749` | the rig's `build-rdcusrss.cmd`, MSVC 6.0 |
| `rdcuhit.exe`, `rdcuh16.com` | `f4ef8207af384df52c49fa7e95ec47e1d7018436b91ad5f8d41d56ecdfecc4d6`, `5f96442374fbf15de61e957e418e0e33715b2036b039d8f5084eb256396970ba` | the rig's `build-rdcuhit.cmd` |
| `RST95.EXE` (storage letter helper) | `9ca70fe001d2e3c95d12fd127dd1064fb7eec5ebad688c2e1ff02e277615f1c8` | the rig's `build-st95.ps1` |
| Boot floppy | `a003128d5d926cd06263a0459ceb6eb6b63bd2d33b9249a740f26651b6df75b9` | the user's MS-DOS 7.1 floppy, as in the earlier readings |
| Disks | OSR2 `61da28e6123dafedb79430a635afa5fd291c366306f51c5e0552beb2aea74d50`, retail `bde84ebf320c6aa289fda5997825e0f5d661740f63b20419cdae5f04639f6712` | the installed bases, only read through overlays |

QEMU is 11.1.0 on the `pc` machine with `-icount shift=2` and QEMU's
`qemu-xhci` at 00:05.0; the storage cases keep the default IDE CD-ROM.

## Keyboard on xHCI, retail resources and interrupts (task 3.2-R)

`hid-keys` (record 0035's V1) on `qemu-xhci`:

| Edition | Job | Result |
|---|---|---|
| OSR2 | `w95usb-keys-95osr2-r1` | 41 of 41 checks pass |
| Retail | `w95usb-keys-95rtm-r1` | 41 of 41 checks pass |

Letters, the E0 keys, Pause and Ctrl+Pause, Print Screen, repeat, the
lock keys and the light's `SET_REPORT`, Ctrl+Esc, Alt+Tab, the Close
Program dialog, a PS/2 keyboard beside it and the MS-DOS box windowed
and full screen all reached Windows and INT 16h from the USB keyboard.

The retail job's debug console reads the xHCI resources and the hosted
interrupt: `memory febf0000 length 00004000` and `IRQ 10 attributes 01`
for `PCI\VEN_1B36&DEV_000D\BUS_00&DEV_05&FUNC_00` (lines 23 and 24),
then `WINWDM: hosted interrupt claimed` (line 33), which `vxd_irq.c`
prints when a VPICD-delivered interrupt on the line is claimed by the
hosted driver's service routine. OSR2 reads the same memory range, `IRQ
10 attributes 03` and the claimed line (lines 16, 17 and 27).

## Keyboard input after a CONFIGMG stop and enable (task 3.2-R)

`hid-cmkeys`, same devices, with `WKCMSS.VXD` and `CMSS.EXE` of this
branch (commit `8288f9a1`: the start verdict no longer asks for
`DN_STARTED` inside the enable's callback, and a status request reads it
afterwards):

| Edition | Job | Result |
|---|---|---|
| OSR2 | `w95usb-cmkeys-95osr2-r3` | 22 of 22 checks pass |
| Retail | `w95usb-cmkeys-95rtm-r3` | 22 of 22 checks pass |

On both editions the stop phase passed (`QUERY_STOP_DEVICE` and
`STOP_DEVICE` 00000000, `DN_STARTED` clear, problem 16h, the boot
instance id). `CM_Enable_DevNode` returned 0 and the status read in the
same callback was `00006a66` on retail and `00086a66` on OSR2, problem
0: `DN_STARTED` is still clear there, because CONFIGMG starts the
enabled devnode after the callback returns. WINWDM's `START_DEVICE
00000000` of the same instance followed (retail line 125, OSR2 line
116), and the status request then read `00006a4e` and `00086a4e`,
problem 0, `DN_STARTED` set (retail lines 163 to 170, OSR2 lines 154 to
161). d, e, f, Shift+G and the up arrow typed on the USB keyboard after
the restart reached the program as `WM_CHAR` 64 65 66 and 47 and a
`WM_KEYDOWN` of vk 26 with the extended bit; a, b and c before the stop
did as well. No removal of the keyboard's stack and no fault was logged;
`src/qa/cmss_log.py` passes the whole sequence.

The earlier jobs `w95usb-cmkeys-95osr2-r1`, `-r2`, `w95usb-cmkeys-95rtm-r1`
and `-r2`, with the fixture before that commit, read the same keys and
the same statuses; their fixture printed `CMSS: start FAIL` for the clear
`DN_STARTED` in the callback, and `-r2` read `DN_STARTED` set in a second
stop request's before-status.

## FTDI serial session, removal and shutdown (tasks 3.2-R and 3.3-R)

`rdcuser.sys` on QEMU's `usb-serial` (FTDI 0403:6001) behind
`qemu-xhci`, its VCOMM side registering COM3, the far end a socket that
echoes every byte:

| Case | Edition | Job | Result |
|---|---|---|---|
| `ser-ftdi` | OSR2 | `w95usb-ser-95osr2-r1` | 27 of 27 checks pass |
| `ser-ftdi` | Retail | `w95usb-ser-95rtm-r1` | 27 of 27 checks pass |
| `ser-gone2` | OSR2 | `w95usb-sergone2-95osr2-r1` | 35 of 35 checks pass |
| `ser-gone2` | Retail | `w95usb-sergone2-95rtm-r1` | 35 of 35 checks pass |
| `ser-ftdi`, host compare | OSR2 | `w95usb-ser-95osr2-b1` | 28 of 28 checks pass |
| `ser-ftdi`, host compare | Retail | `w95usb-ser-95rtm-b1` | 28 of 28 checks pass |
| `ser-gone2`, host compare | OSR2 | `w95usb-sergone2-95osr2-b1` | 36 of 36 checks pass |
| `ser-gone2`, host compare | Retail | `w95usb-sergone2-95rtm-b1` | 36 of 36 checks pass |

Both directions carried data: 4,096 bytes at 9600 8N1 and at 115200
8N1 written and read back, each byte checked by the session program
against what it sent, the rates on the device, DTR and RTS, the six line
requests and the modem status. In the `-b1` jobs the rig also kept every
byte the far end received (`echo.bin`) and compared it on the host: the
8,192 bytes of the two rates, and in `ser-gone2` the 16 bytes sent before
the removal, arrived in order and equal to the session program's pattern
on both editions. These jobs used `rdcusrss.exe`
`ece82c43a87b82ded6c06efd6abeac15cb0517dec4c1bac881b1fbb207ca073c`,
the same program with two commands added for the vendor case below. In `ser-ftdi`
the read left pending with no timeouts when the adapter was taken away
ended, the close succeeded, the name was refused and COM3 opened again
after the replug; this check had failed on UHCI in
[the lane C readings](wwusb-usb-readings.md).

In `ser-gone2` 16 bytes were sent and echoed before the removal and
`ClearCommError` counted all 16 in the receive queue. After the removal
a read with a 2,000 ms total timeout returned at once with those 16
bytes, equal to what was sent; a write with a 2,000 ms total timeout
returned after 2,005 ms with error 1121 and nothing written. After the
replug the port opened again. The Start menu's Shut Down then ran
WINWDM's shutdown pass: `system power shutdown 00000000` for the
adapter's devnode and `shutdown pass ended: 3 stack(s) told, 0 passed
over` (OSR2 lines 89 and 92, retail lines 94 and 97), with no fault.

**The vendor's own Windows 98 stack (`ser-vendor`).** FTDI's driver for
98 and Me as the tester supplied it: `ftserial.sys` as the device's
function driver, `ftsenum.sys` as its upper filter (the device's
hardware key, where record 0051 has WINWDM read it), and for the port it
enumerates `FTDIPORT.INF`'s `FtdiPort232` section: DevLoader `*vcomm`,
Enumerator `ftsenum.vxd`, PortDriver `ftcomms.vxd`. SHA-256:
`ftserial.sys` `34fb8339a3a460c8ed80903de77c3b4c894a46e4fe293bc3269325c6c5c32451`,
`ftsenum.sys` `b1f5ddc3f42a52c215a95c6c8b6de5ea644638e7532cbd039eb85f8459b63d01`,
`ftsenum.vxd` `13386c080f284606e3e93bb00c3920aa09f898e385bdeed128332685d47d4524`,
`ftcomms.vxd` `28ee8affe01f57a5475f8400daac8991c978f970fe476d22f4080c15343c420e`,
`FTDIPORT.INF` `dfef0b5a32f34b83bde00956fa3092f9e556ef332a74e7e7f125df97fc03a316`.

| Edition | Job | What was read |
|---|---|---|
| OSR2 | `w95usb-servendor-95osr2-b1`, `-b2` | both images mapped with no import missing, DriverEntry 0, the filter's and the device's AddDevice 0, START_DEVICE 0, the port child `FTDIBUS\VID_0403+PID_6001+1-0000:0A\0000` (hardware id `FTDIBUS\COMPORT&VID_0403&PID_6001`) published (`Create_DevNode 0`); no COM3 to COM9 port |
| Retail | `w95usb-servendor-95rtm-b1`, `-b2` | the same |

The registry read at the end of the `-b2` jobs shows the Device
Installer bound the port by `FTDIPORT.INF` (class key `Ports\0001`
with `ftsenum.vxd` and `ftcomms.vxd`) and named it `COM1`, the name the
rig's own logging uses: these installed bases have no devnode for the
machine's UARTs, so the name was free to Windows. With the port's keys
written before the start and `PortName` `COM5` (`-b3`, OSR2), the
device's `QUERY_DEVICE_RELATIONS` sent to `ftsenum.sys` after its start
was never completed (debug console line 331 has the dispatch and no
return), so no port came up. That leg changed the vendor's own binding
and is not counted as a reading of the stack.

A run with the vendor port left as COM1 and the rig logging on COM2
(`w95usb-servendor-95osr2-b4`, OSR2, box 2, 899 s, exit 1) read the
COM session and it did not pass. Everything up to the child port
devnode passed (`Create_DevNode 0`); `SR WAITANY COM1,COM3-COM9` then
returned `ok=0 error=2` (file not found), so the port was never
opened, no byte was echoed (`echo.bin` 0 bytes of the 8,192 expected)
and the session ran to `SR RUN-END` with nothing after the wait. The
registry dumps at the end show the Device Installer's work was
complete: `Enum\FTDIBUS\...\0000` with `PortName` `COM1`, driver
`Ports\0001` (`ftsenum.vxd`, `ftcomms.vxd`, `*vcomm`), and
`HARDWARE\DEVICEMAP\SERIALCOMM` `COM1`; yet `COM1` could not be opened,
and the debug console has no line from `ftcomms.vxd` or the VCOMM
loader. The port driver that the vendor's INF names is not reached:
Windows 95 OSR2 refuses to load it ([why](makers-serial-drivers.md#windows-95-osr2)).
Evidence kept in `E:/rdc-usb-scratch/w95usb/ev/servendor-95osr2-b4`
(`run-serial.log` SHA-256
`beeebcf5812f637a19ad819e4702b4b509dac486460ec753cda3d618850713b5`).
The retail leg (`-95rtm-b4`) was lost in a host restart and is not
rerun: the OSR2 result is a stack-level finding, and the vendor stack's
COM-port session stays a failed reading, not a pass. The maintainers
decided that the vendor COM session is not required for 3.3-R: the
Windows 95 reading of the vendor stack is that it loads and publishes
its port, and the COM session is a documented limitation
([untested-later-release](untested-later-release.md)).

## USB storage, record 0059 (tasks 3.2 / 3.3-R)

`msc-stick` on `qemu-xhci` with the stick present at boot and the
default IDE CD-ROM, `rdcumsc.sys` and `rdcumsio.pdr` of release
0.1.2.0, the rig's test child INF binding the `RDCUMS\GenDisk` child to
the port driver file, and the rig's native helper for the letter's
withdrawal and return.

| Edition | Job | Image | Result |
|---|---|---|---|
| OSR2 | `w95usb-msc-95osr2-stor-sl-h1` | shipping | all 16 checks pass, exit 0: the disk devnode, IOS, drive D:, listing, known-file read, 262,144-byte write read back in the guest and equal on the host, pull, letter withdrawn (`ST GONE ok`), replug, a fresh function start, the letter back (`ST DRIVE2 D ok`) |
| OSR2 | `w95usb-msc-95osr2-stor-h1` | shipping, `CHOICE` waits | all 16 pass, exit 0 |
| Retail | `w95usb-msc-95rtm-stor-sl-h1` | shipping | all 16 pass, exit 0 (`ST GONE ok`, `ST DRIVE2 D ok`) |
| OSR2 | `w95usb-msc-95osr2-stor-trace-s1` | trace | the same up to the letter lines, which the earlier helper build did not write (below) |
| Retail | `w95usb-msc-95rtm-stor-trace-s1` | trace | the same |

The trace image shows the publication protocol of record 0059 on both
editions. On OSR2 the storage function's `Register_Device_Driver` runs
inside the root hub's; its `CONFIG_ENUMERATE` creates the GenDisk
devnode (`Create_DevNode 0`, line 345), and both registrations return
(lines 376 and 378). At the pull WINWDM removes the disk before the
function (`gone`, then the disk's and the function's `REMOVE_DEVICE`,
lines 388 to 397); after the replug a depth-one registration of the
function with its image cached creates the disk again (line 559) and
returns (line 586). On retail the hub's registration returns first
(line 283); the storage registration creates the disk (line 370) and
returns (line 372); pull and replug follow the same order (lines 409
to 418 and 582 to 584).

**Late insertion at registration depth one, cold image.** `msc-depth1`
plugs the stick after the root hub has started and registered, so the
storage function's registration is the only one and `rdcumsc.sys` is not
loaded yet:

| Edition | Job | Result |
|---|---|---|
| OSR2 | `w95usb-depth1-95osr2-trace-r2` | drive E: (the CD-ROM is D:), listing, read, 262,144-byte copy and readback, equal on the host |
| Retail | `w95usb-depth1-95rtm-trace-r2` | the same |

`CONFIG_START` queued the start and answered 0 at once (OSR2 lines 298
to 302, retail lines 312 to 316) with no 30-second wait; the worker then
loaded `rdcumsc.sys` (lines 309 and 323), started the function (lines
327 and 341), and the disk devnode was created (lines 366 and 380)
before the registration returned 0 (lines 397 and 382). The rig's own
depth-one verdict failed on both because it asks for a line (`start
deferred for uncached image`) that only the unmerged commit `55864d36`
prints; dev queues the start through the path of `f8ea0e9f` instead.

The maintainers decided to retire this case's rig evaluator: the data
passes on both editions and the registration trace `stor-trace-s1`
covers the same ground, so the evaluator's marker sequence is not
fixed and the case is not rerun.

**What made the first runs fail, none of it in WINWDM:**

- The rig's 900-second run limit: under load the Device Installer's
  silent binding of the GenDisk child ("New Hardware Found", "locating
  the software") took longer than that on the second machine. With
  3,000 seconds the same image passed.
- `RST95.EXE` of the first stage was an older build without the
  withdrawal and return phases, so the letter lines never came; the
  helper rebuilt from the rig's `st95.c` writes them.
- On retail, CONFIGMG's appy-time callbacks (`Call_At_Appy_Time`, used
  to publish the root hub and the disk) arrived late while the rig's
  batch file ran in a foreground MS-DOS box: about 1,400 to 1,500 seconds
  for a whole run against about 330 to 750 on OSR2, with `CHOICE /T` or
  with the `Sleep` helper. The keyboard and serial cases, which start no
  MS-DOS box at the shell's start, published the same controller's root
  hub within their 220 to 360-second runs on retail. The delay is read
  as Windows 95 retail's appy-time scheduling with a busy MS-DOS box; it
  was not traced further.

## xHCI98

xHCI98 (`044021d01`, 3.6.0.0) supports Windows 98 SE and later only
(its `README.md`, line 3) and was read only. It publishes children
through the system's own Plug and Play manager
(`IoInvalidateDeviceRelations` with `BusRelations`, for example
`src/cm/cm_net.c`) and leaves USB storage to the system's `USBSTOR.SYS`
and its port mapper; it has no CONFIGMG enumerator, no IOS port driver
and no Windows 95 path, so nothing of its handling applies to these
readings.
