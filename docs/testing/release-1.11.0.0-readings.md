# Readings of RDC WinWDM 1.11.0.0

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was run for the release package of 1.11.0.0 (`rdc-winwdm-1.11.0.0.zip`, SHA-256 `88173570657c57e36002c4c7133ff089b320c7ee3b0ebe2557aba0da6e9e72f8`, from commit 157ad4f62). Every guest reading is in the QEMU emulator and a single one, except the power cuts.

No driver has changed since 1.10. Every `.SYS`, `.386`, `.VXD` and `.DRV` file of the package, also those inside the five Explorer Setups, is byte for byte the one of 1.10. The [readings of 1.10](release-1.10-readings.md) hold for them, and no driver was read again. What differs is Setup, Uninstall, Info, `HOSTCTL`, RDC INF Converter, `readme.txt` and `SHA256SUMS`.

The readings were made on these builds.

- **Build A**, from commit aa0db6599 (SHA-256 `477a20c6db9e4c397d2adc96c2f897e62aad7ecc604a65b660e186c5997976c7`), still had the version 1.11.
- **Build B**, from commit d4a34ad34 (SHA-256 `1b1d0fa2a8db503a91ef9492a484a3d4433e8aa160b96e2cdbefa112d07b784f`), has the version 1.11.0.0, reads and compares it, and flushes two files of the WDM supplement of Windows 98 and Me before the registry names it.
- **Build C**, from commit d6594cffb (SHA-256 `b95bedbc3743765ad2a41a22d9d24738f9b0e19528677d46f19911f347abb7b3`), takes a `WININIT.INI` that was read and is then gone for good for none at all.
- **Build D**, from commit d78acf617 (SHA-256 `dd0dc59d92e451a0bcf0080d1f310e36a682cd83d4ce072c72cc9d83b792faba`), writes every file of that supplement to the disk before the registry names it.
- **Build E**, from commit 54e2c368c (SHA-256 `02da444008321c4067cde77bb355f6e10df383407f2abfbf07e5201e20de9665`), writes the record of the KMDF part before its files, keeps the files of others in the supplement's folder and compares the kit's folder in `/REDIST`.
- **Build F**, from the source of commit cb3b24c42 (SHA-256 `e87f3daf0601ae335a76abf8ac6b3984c68cbd32c170192b89571ee920ead9b7`), has Windows write a drive's renames to the disk, and gives Info its new colours.
- **Build G**, from commit 528cb3bb8 (SHA-256 `b6969a62f4e38f8aef60b83c284f367af7ba4e7cce499828fc3a72bcc83ee013`), never writes a VxD under a name that Windows may load at the next start.
- **The release** deletes a VxD that was given up only after the drive was flushed, names the file that is in the way of a new installation, and on Windows 95 repairs what a power cut in Uninstall leaves. Against build D the six `SETUP.EXE`, `INFO.EXE`, `SETUP.EXE` and `UNINST.EXE` of `nt3-4`, `readme.txt` and `SHA256SUMS` differ.

## Host tests

On the source of the release: the 243 tests and 180 self tests of `make check`, none failed. On Windows, the tests that need it: the upgrade from each of 1.5 to 1.10 with 12 altered copies of the code caught, the supplement (112 cases), the KMDF part of Setup on Windows 98 and Me (346) and on Windows 95 (323), an earlier kit's KMDF pair (359), and `/REDIST` (26). `setup_kmdf_legacy_test.py` was changed after the build, so that it takes one compiler warning that comes from the test itself. The reading of `WININIT.INI` while another program holds, writes, removes and replaces it (14 altered copies of the code caught) was run for build D; its code has not changed.

## Setup, upgrade and removal

| What | Builds A to E | The release |
|---|---|---|
| New installation and removal | Windows 95 OSR2, 98 second edition, Me, NT 4.0 on NTFS, XP | 98 second edition, NT 4.0 on NTFS, XP |
| Upgrade from 1.10, the same Setup again, removal | Windows 95 OSR2, 98 second edition, Me, NT 4.0 on NTFS, 2000, XP | Windows 95 OSR2, 98 second edition, Me, NT 4.0 on NTFS |
| Upgrade from 1.10, then removal | NT 3.51 | NT 3.51 |
| Upgrade from 1.8, which has another supplement, with WDM 6.00 and the KMDF framework; removal | 98 second edition, Me | 98 second edition, Me |
| `SETUP.EXE /REDIST` and `/STATUS` over an installed 1.10 | Windows 95 OSR2, NT 4.0 | Windows 95 OSR2, NT 4.0 with removal |

All passed on the release. On NT 4.0 with the RDC KMDF framework, Uninstall asks for a restart and is run again after it, as in 1.10.

Some readings on 98 second edition, Me, NT 3.51 and NT 4.0 were run again because the test machine failed: its DOS program stopped (once before any kit was there), or the keys that start the test were lost. In one reading on NT 4.0 the power went only after Uninstall had ended; it is not counted below.

## What 1.11.0.0 changed, with 1.10 beside it

Read on build A, unless another is named.

| What | Systems | 1.10 | 1.11.0.0 |
|---|---|---|---|
| A 16-bit program writes a line to `WININIT.INI` and opens the file every 1.5 seconds for 80 seconds, while Setup runs twice | Windows 95 OSR2, 98 second edition | Windows' box "The file you are trying to open is already in use by another program." stops both programs | no line lost, no open refused, both Setups end with 0; read again on Windows 95 with the release |
| Another program's change of a kit file waits for the next start: the upgrade asks for a restart, changes nothing, and goes through after it | Windows 95 OSR2, 98 second edition | read for 1.10 | passed |
| Another program's `WDMHOST.SYS` under the service's name, then Setup | NT 4.0 | overwritten | kept as `WDMHOST.B01`; the kit's file is in place |
| The state of a Setup cut off before it placed its second stub, another program's `WKW120L.SYS` in that place, then Uninstall | 2000 | the other program's file is deleted | the file stays; the kit's own are gone |
| The texts at the top of Info | 98 second edition, XP | on white | on the window's own colour; build G, whose Info has the same source |

## Power cuts

The disk is read after the cut, before any start: the registry and its copies, `SYSTEM.INI`, and each VxD that one of them names, by its checksum. Then Windows starts, Setup runs again, Windows starts again, and `/STATUS` is asked.

### On the release

One cut in each, as soon as Setup's or Uninstall's change of the VxD's registration is on the disk. Another program keeps the processor busy, so that Windows is never idle. All files that were named were whole, Windows started each time, and Setup run again ended with 0 and left a kit that `/STATUS` calls ready.

| Cut in | Windows 95 OSR2 | 98 second edition | Me |
|---|---|---|---|
| A new installation | passed | passed | passed |
| An upgrade from 1.8 | passed | passed | passed |
| Uninstall | passed | passed | passed |

On 98 second edition and Me with WDM 6.00 and the RDC KMDF framework, and all 519 files of the supplement were there and whole.

Windows NT 4.0 on NTFS, a cut in Uninstall after both services were gone: the kit's record and folder were there. Setup run again ended with 0 and did not put the driver back (issue [0049](../issues/0049-nt40-setup-does-not-restore-the-services-after-a-cut-in-uninstall.md)). Uninstall run again ended well, and a new installation after it was complete.

### On the earlier builds

- Builds A to D: 18 cuts of a new installation on Windows 95 OSR2, at once and up to 10 seconds later, and 27 on 98 second edition with WDM 6.00. The VxD that the registry named was there and whole each time. In the first cuts with build C in which all 519 files of the supplement were read, 24 and 10 were missing; with build D none in 11.
- Builds A to D, upgrades from 1.8 on 98 second edition: 8 cuts. The registry named the old supplement, whole, or the new one, whole.
- Build E, cuts while Setup copies the KMDF framework, at two places on 98 second edition and at one on Windows 95: Setup run again installed it. Before, Setup refused it after such a cut (issue [0047](../issues/0047-98-power-cut-in-the-kmdf-step-blocks-the-own-kmdf.md)). In four more cuts on 98 second edition, one in a new installation and three in an upgrade from 1.8, the VxD named was whole.
- Builds F and G: 11 and 7 cuts of new installations and upgrades, on Windows 95, 98 second edition and Me, also while the registry names the supplement's second VxD. Every file named was whole. Windows started each time, but for one cut whose next start was not read. Setup run again ended with 0 wherever it was run.
- Build G, a cut in Uninstall on Windows 95: Windows started, and Setup run again refused with 2 (issue [0048](../issues/0048-95-setup-refuses-after-a-cut-in-uninstall.md)). The release repairs it.

### Renames and the disk

Windows 95, 98 and Me write a file's new name only when they are idle. Read with a small program that renames a folder, makes one call and loses the power at once: without a call, and with the two calls that reset a drive, the new name was not on the disk. With the lock that Setup takes for a moment it was, on Windows 95, 98, 98 second edition and Me, and on 98 second edition on a FAT16 and a FAT32 drive while another program held a file open there.

An upgrade on 98 second edition while another program kept that lock for itself (build G): Setup ended with 0 and left the second VxD registered and the old folder there, Windows started, and the next run of Setup registered the supplement's own VxD again and removed the old folder.

## What these readings do not show

- No reading is on a real PC.
- Windows 95 retail, 98 first edition, NT 3.1, NT 3.5, Server 2003 and the 64-bit systems were not read again, but for the lock on 98 first edition and the pictures of the programs on NT 3.1.
- The upgrades from 1.5, 1.6, 1.7 and 1.9 were run as host tests only.
- The change in RDC INF Converter has host tests only.
- The power cuts of issues 0034, 0035, 0036, 0037 and 0038 were not read.
