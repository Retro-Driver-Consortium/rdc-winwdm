# Known limitations and issues

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The [release notes](release-notes.md#release-15) describe what changed in v1.5.

- **Compatibility:** full WDM 6.0 compatibility remains open. Which DDIs and external drivers work depends on the implemented services (see [Approximate APIs](approximate-apis.md)).
- **Optional class modules** (`PORTCLS.SYS` and `KS.SYS` in `nt3-4\audio\` on native NT). These remain open:
  - general packet capture and queuing;
  - the PortCls Wave and Topology ports and adapter registration;
  - hardware playback on pre-WDM NT;
  - a Win3.x/Win95 PE loader equivalent to NTKERN.

  Use them on a native NT test disk without an existing provider of the same name ([docs/using/source-interface.md](source-interface.md)).
- **Hosted PortCls on Windows 95/98:** the host's PortCls and KS helpers are built as the library `build/WIN95/PORTCLS.SYS` for the VMM backend. The loader's second stage that they need is listed in `docs/roadmap.md`, task 3.2.
- **Windows 3.0 and plain 3.1:** the WDM hosts are planned for a later release.
- **Windows NT 3.1: drivers that use a mutex of level 0.** Drivers written for later Windows give `KeInitializeMutex` the level 0. NT 3.1 can stop with 0x0000000D when such a driver uses the mutex.
- **Windows NT 3.1 to 3.51: a first installation cut by a power failure.** If the power goes off early in a first installation, Setup can stop with "Setup needs an empty WINWDM folder under Windows." Rename the `WINWDM` folder in the Windows folder, for example to `WINWDM.OLD`, then run Setup again. Once RDC WinWDM works, you can delete the renamed folder. ([Issue 0039](../issues/0039-nt3-unfinished-first-install-not-recognised.md))
- **Installing drivers from Info** works on NT 3.1, 3.50, 3.51 and 4.0. On other systems use Windows' own windows. Network drivers are not supported. Info cannot install a driver that is inside a cabinet file: unpack it first.
- **Camera and capture:**
  - Hosted KS provides AVStream capture services only for selected x86 Windows XP minidrivers on NT.
  - Windows 95 release images refuse WDMKIT video operations.
  - Camera detach can fault on Windows 98 Second Edition and Me. Cancellation from the issuing thread can fail on Me.
  - See [AVStream capture drivers](avstream.md).
- **Windows 98 and Me:** both WDM supplement options supply additional exports and keep the native WDM level. The version helpers still report the selected tier with the required bindings in place: 5.1.2600 at option 1 and 6.1.7601 Service Pack 1 at option 2, with NTDDI_WIN7SP1 available at option 2.
- **Windows 95: WDM sound.** Setup turns the WDM sound driver on. To turn the driver off and keep the rest of the kit, run `UNINST.EXE /SOUND95=off` ([Hosted WinMM](hosted-winmm.md)).
- Windows 95: if an upgrade to 1.7 left you without sound, restart Windows and install 1.8 over it; the WDM sound driver is turned on again.
- **Windows 95 with a sound card and HD Audio.** Windows 95 lists HD Audio as the first sound device and the card as the second. The card stays the preferred device and keeps its mixer and volume. Programs that always use the first device, such as some older 16-bit programs and games, play through HD Audio. To turn the HD Audio sound driver off and keep the rest of the kit, run `UNINST.EXE /SOUND95=off`. This was seen on Windows 95 OSR2 in one run.
- **Windows 95 and 98:** the stage-1 driver image loader control is available in the test build of `WINWDM.386`.
- **Windows 95: deleting a file when it is closed (maintainers' decision).** A driver that opens a file with `FILE_DELETE_ON_CLOSE`, or marks it for deletion, has it deleted by its name after its last handle is closed, because Windows 95 can delete a file only by its name. If another program renames the file and gives its name to another file in the moment between the close and the delete, that other file is deleted instead. The log says when such a delete is made. A file that another program still has open is not deleted, and the log says so.
- **Windows 95: uncached file opens.** A file opened with `FILE_NO_INTERMEDIATE_BUFFERING` is read and written past the disk cache. On a local hard disk, transfers must be whole sectors and start at a whole sector, as on Windows NT; this holds for a write of no bytes too. On floppy, CD-ROM, network and substituted drives the sector rule is not applied.
- **Windows 95: attributes and times of an open file.** A driver can set the attributes and times of a file it has open only on a local hard disk. On floppy, CD-ROM, network and substituted drives `ZwSetInformationFile` refuses this with `STATUS_NOT_SUPPORTED`, because Windows 95 sets them by the file's name, which another program or computer may have given to another file.
- **Windows 95: shutdown can hang.** In rare cases Windows 95 stays on "Please wait while your computer shuts down" for good. This is a fault in Windows 95 itself and also happens without RDC WinWDM. If the screen stays for several minutes, switch the computer off and on again. Windows may then check the disk.
- **Windows 98 Second Edition and Me: power loss soon after Setup (maintainers' decision).** Windows writes its registry cache to disk some minutes after it has changed the registry. If the power is lost in that time, after Setup finished and before Windows wrote the cache, Windows restores the registry as it was before Setup, and the own KMDF registration can be undone with it. Run Setup again to register it. Setup flushes and reads back its registrations before it offers a restart; that does not help when the power fails before Windows writes the cache itself (design record 0146).
- **WINUSB bridge:** controller selective suspend remains outside its scope.
- **Issues and field reports:** [docs/issues/](../issues/README.md) lists known issues and field reports.
  - 0005 (a second REMOVE of a failed hosted child on NT) is fixed. The failed-start path is proven by the host test only.
  - 0001 (Windows 95, stop before `Init_Complete`) is fixed by design record 0021 on OSR2 and retail (emulator readings).
  - 0003 (normal APM suspend) and 0004 (stall at the shutdown screen) remain on Windows 95 under QEMU. 0004 is a fault in Windows 95 itself, except that the cause of its first stall is not known.
  - 0002 (large ping loss) was removed with networking in v1.4.
  - 0009 (Windows 2000 module list) and 0012 (Windows 98 Second Edition option 1 version helpers) are fixed.
  - 0025 (Windows 98 Second Edition on a real PC stopping at start-up in `WKW120.VXD`, a known issue of the first v1.3 kit) is fixed in the recut v1.3 kit: `WKW120.SYS` and `WKDPROV.SYS` are laid out for the 98 family's PE loader, read on a real ThinkPad E460 and on the emulator with filled memory on 98 Second Edition and Me ([issue 0025](../issues/0025-win98se-real-pc-wkw120-start-stop.md)).
  - [0028](../issues/0028-infconv-aspm-opt-in-machine-inf-needs.md), the converter's handling of the inbox PciASPMOptIn Need, is fixed in v1.4 and host-tested.
  - [0029](../issues/0029-infconv-legacy-same-inf-opt-out.md), the converter dropping a same-INF PciASPMOptOut Need on pre-Vista targets, remains open.
- **Readings:** see [Later-release reading matrix](../testing/release-1-readings.md) and [Later-release coverage gaps](../testing/untested-later-release.md). The release notes are [docs/using/release-notes.md](release-notes.md).

## Windows 98 First Edition

The [support matrix](../../README.md#support-matrix) has a Windows 98 First Edition column.
- Setup offers the own KMDF route on 98 FE as on 98 SE and Me, for version 4.10.1998; it serves KMDF 1.9 and 1.11 drivers. See [The own KMDF route on the Windows 98 family](kmdf-98-own-route.md).
- Microsoft's KMDF files, which an earlier kit's WKWDFX could install, are not used on Windows 95, 98 and Me. Use the own KMDF route in Setup.
- Sound drivers written for Windows 98 SE run on 98 FE through Microsoft's own sound stack, not through WinWDM. WinWDM's hosted wave and MIDI front end is for Windows 95 and NT 3.1 to 4.0 only. Under QEMU, WDMHDA 0.27 on 98 FE played every WinMM format we tried, and DirectSound with software buffers, as it does on 98 SE. The driver offers no DirectSound hardware buffers on 98 FE or 98 SE. Its Sound Blaster emulation for DOS programs gave no sound on either.
- The WDM level a driver is told is always the system's own (1.00). The Setup options add WDM 1.20 or 6.00 services only.
- The kit's optional USB audio INF, `98-me\fe\QEMUAUD.INF`, binds only QEMU's USB audio device (VID 46F4, PID 0002) on 98 FE; see [The package](package.md).
