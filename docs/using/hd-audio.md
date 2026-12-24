# HD Audio with WDMHDA

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

WDMHDA is a sound driver for Intel HD Audio, written by Andrew Hoffman for Windows 98 and later. With RDC WinWDM the same driver file plays sound on Windows 95 and on Windows NT 3.1, 3.50, 3.51 and 4.0. RDC WinWDM does not include WDMHDA. Download it from its author: https://github.com/andrew-hoffman/WDMHDA. These steps were tested with version 0.27.

On Windows 98, 98 SE and Me, WDMHDA uses the sound support in Windows itself. Follow its author's instructions there.

What works: sound from Windows programs, through the normal wave output.

What to expect:
- Several programs can play at once. With the software mixer turned off, one program plays at a time and a second program is told that the device is in use.
- Windows' own Volume Control and the taskbar speaker set the volume of the sound device and of programs, and mute them. They change the sound Windows programs send to the device, not the device itself.
- DOS programs get no sound.
- It has been tested in an emulator only, not on a real computer.

## Windows 95

Setup turns the WDM sound driver on. To turn the sound driver off, run
`UNINST.EXE /SOUND95=off`; the rest of the kit stays.

1. Install RDC WinWDM and restart. When Windows reports a new PCI Card, close the window for now:
   - OSR2 (4.00.950 B or C): press Cancel.
   - First release (4.00.950): press Alt+F4. Do not choose "Do not install a driver".
2. Run RDC INF Converter. Choose the folder with WDMHDA's files, choose Windows 95 as the target system, and press Convert. Keep the proposed output folder, for example C:\INF95. If you choose another one, every folder name in the path must be at most 8 characters long, because Windows 95 cannot copy the driver from a longer one.
3. Restart Windows. When the window comes up again:
   - OSR2: press Next, then Other Locations, type C:\INF95, press OK, then Finish. When Windows asks for the disk "HD Audio WDM Driver Package", press OK, type C:\INF95 under "Copy files from" and press OK.
   - First release: choose "Driver from disk provided by hardware manufacturer", press OK, type C:\INF95 and press OK.
4. Answer Yes to restart.

If the window no longer comes up on OSR2: open Control Panel, System, Device Manager. Under Other devices, open PCI Card, choose Driver, Update Driver, Next, Other Locations, and go on as in step 3.

**A PC with its own sound card.** Windows 95 then lists HD Audio as the first
sound device and the card as the second. The card stays the preferred device
and keeps its mixer and volume. Programs that always use the first device,
such as some older 16-bit programs and games, play through HD Audio. To turn
the HD Audio sound driver off, run `UNINST.EXE /SOUND95=off`; the rest of the
kit stays. This was seen on Windows 95 OSR2 in one run.

## Windows NT 3.1, 3.50, 3.51 and 4.0

1. Install RDC WinWDM and restart. Log on as an administrator.
2. Run RDC INF Converter. Choose the folder with WDMHDA's files, leave the target system as it is, and press Convert.

   ![RDC INF Converter on Windows NT 3.51 after Convert](../images/usage/infconv-nt351.png)
3. Press Install... beside Convert. RDC WinWDM Info opens and shows the driver. Choose Install.
4. Restart Windows if Info asks. If it says that the driver is running, close programs that play sound and open them again.

   ![The driver is installed on Windows NT 3.51](../images/usage/install-drv-nt351-03-done.png)

   ![The Drivers tab of RDC WinWDM Info on Windows NT 3.51: the driver is running](../images/usage/info-drivers-nt351.png)

On Windows NT 3.1, if another sound driver is already set up, Info asks whether to use HD Audio instead. Windows' own sound driver, MMDRV.DLL, is replaced without a question if it has no sound device. Uninstall puts the earlier driver back.

![The Drivers tab of RDC WinWDM Info on Windows NT 3.1: the driver is running](../images/usage/info-drivers-nt31.png)

A sound driver you installed with an earlier RDC WinWDM keeps working after the upgrade: restart Windows when Setup asks. Only if programs then find no sound device: log on as an administrator, open a command prompt in the folder nt3-4\host of the new kit, type HOSTCTL wave install and then HOSTCTL midi install, and restart Windows.

To remove the sound driver on Windows NT, open RDC WinWDM Info, choose Drivers, select HDA, choose Uninstall..., and restart Windows. If you typed HOSTCTL wave install yourself, also type HOSTCTL wave remove once no other sound driver of RDC WinWDM is installed.
