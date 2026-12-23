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

1. Install RDC WinWDM and restart.
2. Run RDC INF Converter. Choose the folder with WDMHDA's files, choose your version of Windows NT as the target system, and press Convert.
3. Log on as an administrator, open a command prompt, and go to the folder nt3-4\host in the unpacked RDC WinWDM kit.
4. Type (put your converted folder in place of C:\HDA):

       HOSTCTL install HDA C:\HDA\HDA.SYS /inf C:\HDA\HDA.INF
       HOSTCTL start

   The first command also connects the driver to Windows programs.
5. Close programs that play sound and open them again.

On Windows NT 3.1, if another sound driver is already set up, it is left as it
is and the command says so. Windows' own sound driver, MMDRV.DLL, is replaced
if it has no sound device, and put back when you remove HD Audio. To use HD Audio instead, type HOSTCTL wave install.
HOSTCTL wave remove puts the other driver back.

If you installed the sound driver with an earlier RDC WinWDM and programs do
not find it after the upgrade, run the HOSTCTL install command above again
from the new kit.

To remove the sound driver on Windows NT, type HOSTCTL remove HDA in the same folder and restart Windows. If you typed HOSTCTL wave install yourself, also type HOSTCTL wave remove once no other sound driver of RDC WinWDM is installed.
