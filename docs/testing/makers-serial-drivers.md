# The makers' own USB serial drivers under RDC WinWDM

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What FTDI's and WCH's own drivers did under `WINWDM.386` on Windows 95 OSR2 and under `WDMHOST.SYS` on Windows NT 3.51 and 4.0. Every reading is in the QEMU emulator, with QEMU's `usb-serial` model for FTDI and a CH341 model of the project's; none is on a real adapter. Each is a single one unless it says otherwise. "Released" is RDC WinWDM 1.8 as published; "new" is that installation with `WINWDM.386`, `WDMHOST.SYS` and the INF converter built from this branch: `WINWDM.386` at commit 20236552e or before, and the FTDI unplug once more at a34edae6c, after the scheduler's last change for record 0214 (unplugged, plugged in again, unplugged, Windows restarted). Two adapters unplugged together were not read: the second one was never started in the emulator. The USB controller drivers are those of rdc-usb-windows 0.2.2.0.

| Package | Files read |
|---|---|
| FTDI for Windows 98 (INF version 1.00.2162, port 1.09.06) | `ftserial.sys` `34fb8339a3a460c8ed80903de77c3b4c894a46e4fe293bc3269325c6c5c32451`, `ftcomms.vxd` `28ee8affe01f57a5475f8400daac8991c978f970fe476d22f4080c15343c420e` |
| FTDI for Windows 2000 and later (2.06.00) | `ftdibus.sys` `648d93bcbec0ce98d4f7e899f276a72f107a87c4215e07399961511da3c39fde`, `ftser2k.sys` `1b84f909a462cfa5435c3a0c385a397744e9971415a192d62fa31e3a9b0fc445` |
| WCH CH341 (3.7.2022.01) | `CH341S98.SYS` `d042a487bff57145dfb4555137a87300bc05a8a2c4e3327feec88a215cf0b684`, `CH341SER.VXD` `2a946f316edd7e1185deeafdc2de52b2d2843198be098a724233c12f9ccd0dae`, `CH341SER.SYS` `2f8e8f74675c6149e92080118940f05833cc82784516d733a6491682d7e6d547` |

## Windows 95 OSR2

| Adapter | Files | COM port | Unplugged |
|---|---|---|---|
| FTDI | released | no port | Windows hangs |
| FTDI | new | port listed as COM1, opening it fails (error 2) | Windows goes on; port and adapter get REMOVE_DEVICE |
| FTDI, installed with the released files, then the new `WINWDM.386` | new | the same | the same |
| CH341 | released | no port | Windows goes on |
| CH341 | new | port listed without a COM name; given COM5 by hand, opening it fails (error 2) | Windows goes on; port and adapter get REMOVE_DEVICE |

For the CH341 with the released files the box that asks for `CH341S98.SYS` a second time was not answered, so that row does not compare the two releases.

**The hang.** Two causes: the released sound inventory opened the serial interface of the adapter, and the driver's reading thread never waited once the adapter was gone (record 0214).

With design record 0215, FTDI's driver was unplugged and plugged in again 14 times in each of four runs on Windows 95 OSR2 and four on the first edition, with no fault and no hang. WINWDM 1.8 stopped answering in the second round in one run on each.

**Why FTDI's port does not open.** `ftcomms.vxd`, the port driver that VCOMM loads when the port is opened, never loads. OSR2's VXDLDR checks the word at offset 0xC2 of the LE header, the version the VxD was made for, and refuses less than 3.00 or more than 4.00. That was read from VXDLDR's code in the guest's memory; the first edition of Windows 95 was not looked at. FTDI's three VxDs carry 4.10, Windows 98's; `CH341SER.VXD` carries 4.00 and loads. VCOMM's record of `ftcomms.vxd` held no registration after the open failed; its record of `CH341SER.VXD` did. FTDI's files are not changed by this project, so this package gives no COM port on Windows 95 OSR2.

**Why the CH341's port does not open.** Two things are missing. Nothing gives the port a COM name: VCOMM of Windows 95 names a port only by its I/O address, which a USB port has not (read from its code in memory). And `CH341SER.VXD` asks VXDLDR's `_PELDR_GetModuleHandle` for `CH341S98.SYS` and calls its `CH341S98_StartRequest` (read from the VxD's code). `WINWDM.386` maps the driver itself, so VXDLDR does not know it. Not tried: answering these two calls for hosted images, and what the driver then does in the caller's thread.

RDC USB's own serial driver drives an FTDI adapter on Windows 95 ([its readings](w95usb-readings.md)); use it there.

## Windows NT 3.51 and 4.0

Both adapters connected at once, each package converted by the INF converter and installed with the `HOSTCTL install` lines of its report; then a restart, four rounds of opening both ports and sending 2,059 bytes each way.

| System | Result |
|---|---|
| NT 3.51 | two ports of two in four rounds, all bytes both ways |
| NT 4.0 | the same |

`WMILIB.SYS`, which `CH341SER.SYS` and `ftser2k.sys` import, was answered by the host itself on both systems (record 0213). NT 3.1 and 3.50 were not read then; for 1.10 they were, see below.

**Setup 1.9 over the released 1.8.** The published 1.8 and rdc-usb-windows 0.2.2.0 were installed, then the 1.9 Setup built at commit 5b20113fd was run over them with `/S`, once each on NT 3.51 (Program Manager Setup) and NT 4.0 (Explorer Setup); no file was copied by hand. `WDMHOST.SYS` was compared with both kits before, right after Setup, after the restart, after three `HOSTCTL install` lines and after the next restart: from Setup on it was 1.9's in `System32\drivers` and in `WINWDM\HOST` each time. The two adapters then passed the four rounds above on both systems.

**FTDI 2.06 needs two more settings.** `ftdibus.sys` makes its port only when `ConfigData` of the adapter has bit 2 set, or on Windows 2000 and later (read from its code; NT 3.1 and 3.50 would be the same); and nothing on NT 3.51 and 4.0 gives the port a name. In these readings the INFs were given both by hand before the conversion: `HKR,,ConfigData,0x00010001,0x14` in `[FtdiBus.HW.AddReg]` of `ftdibus.inf`, with a `[FtdiBus.NT.HW]` section that names it, and `HKR,,PortName,,"COM9"` in `[FtdiPort232.NT.HW.AddReg]` of `ftdiport.inf`. Without them there was no FTDI port on NT 3.51. The CH341 needs nothing.

**Two FTDI adapters at once, neither has a port.** NT 3.51 and 4.0, one run on each, with `WDMHOST.SYS`, `HOSTCTL` and the converter built at commit 1c1cbc5db (record 0216 before its change for `SymbolicName`), FTDI's INFs converted as they are, two adapters with the serial numbers FTA00001 and FTB00002 and one CH341. Both adapters and both ports were started, both ports with the ID `FTDIBUS\VID_0403+PID_6001+` and one key. The first port got the name COM4 and registered its device interface; the second one did not. Opening COM4 gave "file not found" (error 2) for 90 seconds, on both systems. The CH341's COM3 passed 2,059 bytes each way. The cause is in [design record 0216](../design/0216-makers-serial-port-on-nt.md), section 1. The changed host is read in the next part.

## RDC WinWDM 1.10 on NT 3.1 to 4.0

1.10's kit as built from commit 1408d9d7e; the released one has the same `HOSTCTL.EXE`, `WDMHOST.SYS`, converter and Explorer Setup. The USB controller drivers are those of rdc-usb-windows 0.2.3.0. FTDI's 2.06.00 package and WCH's, both as the makers wrote them, were converted by the kit's converter and installed with the `HOSTCTL install` lines of its report. Two FTDI adapters have the serial numbers FTA00001 and FTB00002. QEMU's `usb-serial` stands for them, because it answers every request that FTDI's driver sends.

| System | Adapters | Result |
|---|---|---|
| NT 3.51 on FAT | two FTDI and one CH341 | three ports, COM3 to COM5; 2,059 bytes each way on each |
| NT 4.0 on FAT and on NTFS | the same | the same |
| NT 3.1 and 3.50 on FAT, NT 3.51 and 4.0 once more | two FTDI | two ports, COM3 and COM4; 2,059 bytes each way on each |

In the runs with three adapters each port was opened again after all of them had been unplugged and plugged in again, the first time in the other order and with one of them in another port of the hub, and after a restart: every adapter kept its name each time. In the runs with two, one of the unplugs came while both ports were open: reads then ended with error 5, Windows ran on, and the ports were back after the adapters were. The divisors for 9600, 14400, 57600, 115200 and 921600 baud, read from the USB traffic, were the ones that FTDI's chip needs. `HOSTCTL remove` of FTDI's two drivers left the CH341's port alone, and installing them again gave both adapters their old names.

The runs with two adapters on NT 3.1, 3.50 and 3.51 were made on an earlier build of 1.10; the host's code for these ports is the same in both. Not read: an adapter without a serial number, two with the same one, and the FT2232 with its two ports.
