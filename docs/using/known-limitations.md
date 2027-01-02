# Known limitations

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What RDC WinWDM v1.11.0.0 cannot do, and how to work around it. The [release notes](release-notes.md) say what has been fixed. [docs/issues/](../issues/README.md) has the details of each numbered issue.

## May be fixed in a later version

### All systems

- Full WDM 6.0 compatibility is not claimed. A driver that imports a missing function is refused. Some functions are approximate: see [Approximate WDM names](approximate-apis.md).
- Network drivers are not supported.
- Info installs drivers on NT 3.1, 3.50, 3.51 and 4.0 only. On other systems use Windows' own windows. It cannot install a driver that is inside a cabinet file: unpack it first.
- Do not give one controller to both RDC WinWDM and the WINUSB driver. The bridge to WINUSB has no selective suspend.
- Camera and capture: see [AVStream capture drivers](avstream.md).
  - NT 3.1 to 4.0 run only selected camera drivers made for Windows XP (32-bit).
  - Windows 95 has no video capture.
  - Windows 98 Second Edition and Me can crash when the camera is unplugged. On Me, a program may be unable to cancel a request from the same thread.
  - On NT 3.51, closing a camera's capture pin can hang.

### Windows NT 3.1 to 4.0

- NT 3.1: a driver that gives its mutex the level 0, as drivers for later Windows do, can stop Windows with 0x0000000D.
- The loose `PORTCLS.SYS` and `KS.SYS` in `nt3-4\audio\` have no packet queues, no Wave and Topology ports and no adapter registration. Use them on a test disk only, where Windows has no file of the same name. Sound drivers under the driver host do not need them.
- If the power fails while a driver is installed or starts for the first time, Windows may not start again ([0034](../issues/0034-nt31-power-cut-at-driver-host-first-start.md), [0038](../issues/0038-power-cut-while-setup-grows-system.md)). Keep the power on, and shut Windows down properly before you switch the computer off.
- On Windows NT 4.0, if a power cut stopped Uninstall, run Uninstall again, then Setup. Setup alone does not put the driver back. ([0049](../issues/0049-nt40-setup-does-not-restore-the-services-after-a-cut-in-uninstall.md))
- Windows on a USB disk with FAT: after a power cut during Setup, a start with Last Known Good can fail. Start Windows normally and run Setup again. ([0037](../issues/0037-last-known-good-can-name-a-host-that-is-not-there.md))
- NT 3.1 to 3.51: if the power went off early in a first installation by Setup 1.9 or earlier, Setup stops with "Setup needs an empty WINWDM folder under Windows." Rename the `WINWDM` folder in the Windows folder, for example to `WINWDM.OLD`, then run Setup again. Once RDC WinWDM works, you can delete the renamed folder.

### Windows 95

- Normal APM suspend can stall. In one test on the emulator it stalled with and without RDC WinWDM, and in a later one it worked both ways. The cause is not known. ([0003](../issues/0003-osr2-normal-apm-suspend-stalls.md))
- HD Audio is the first sound device and a sound card the second. The card stays the preferred device. Some older 16-bit programs and games always use the first device and play through HD Audio. To turn the HD Audio sound driver off and keep the rest, run `UNINST.EXE /SOUND95=off`.
- If an upgrade to 1.7 left you without sound, restart Windows and install 1.11.0.0 over it.

### Windows 95, 98 and Me

- Run one installer at a time. If another one is writing `WININIT.INI` while this Setup looks at it, Setup can miss what it adds. ([0043](../issues/0043-half-written-wininit-read-as-whole.md))
- After a power cut during Setup or Uninstall, Windows can say that it cannot find a device file. Press a key, and run Setup again. ([0044](../issues/0044-98-supplement-refresh-goes-on-after-failed-flush.md))

### Windows 98 First Edition

- Setup offers the own KMDF framework on version 4.10.1998 only. See [The own KMDF route on the Windows 98 family](kmdf-98-own-route.md).
- WDMHDA's Sound Blaster emulation for DOS programs gave no sound, and it has no DirectSound hardware buffers. Both are the same on Second Edition.
- The kit's USB audio INF, `98-me\fe\QEMUAUD.INF`, is for QEMU's USB audio device only. See [The package](package.md).

## Caused by Windows itself

RDC WinWDM cannot change these. Each has the workaround that is known.

- **Windows 95: shutdown can hang.** In rare cases Windows 95 stays on "Please wait while your computer shuts down" for good. It also happens without RDC WinWDM. If the screen stays for several minutes, switch the computer off and on again. Windows may then check the disk. ([0004](../issues/0004-osr2-shutdown-screen-without-callback.md))
- **Windows 95: a driver's file that is deleted when it is closed.** Windows 95 can delete a file only by its name. If another program renames the file in that moment and gives its name to another file, that other file is deleted. The log says when such a delete is made.
- **Windows 95: attributes and times of an open file.** Windows 95 sets them by the file's name too, so a driver can set them only on a local hard disk.
- **Windows 98, Me and 2000: the WDM level stays Windows' own.** The WDM 1.20 and 6.00 options add functions. A driver that asks for a higher level through `IoIsWdmVersionAvailable` still refuses to load on Windows 98 and Me.
- **Windows 98 and Me: power loss soon after Setup.** Windows writes its registry to the disk some minutes after a change. If the power fails before that, Windows restores the registry from before Setup. Run Setup again.
