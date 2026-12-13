# RDC INF Converter: parse-only guest readings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The guest readings of design record 0111, section 12 (task 7.9-R): on each family the command-line form converts the device makers' packages, the target's own INF reader reads what it wrote with no device created and no driver loaded, and the window is started once. Single readings under QEMU, no real hardware.

The readings were taken before the tool was renamed from Driver Porter: the kit, the commits and the hashes below are those of that time, where the programs were `DRVPORT.EXE` and `DRVPORTC.EXE` and the source folder was `src/qa/drvport/`; the names in this page are the current ones. They were not rerun under the new names.

## What ran

- The kit: the unsigned test kit `rdc-winwdm-TEST-127b3d42.zip`, SHA-256 `67d7c940d0f8c3db2071c12a8330b4717b9c2f16f2c8d7aea582e563a4db277a`. It was built from the tree of commit 0e017593 and named after 127b3d42; the two commits differ only in `src/installer/check_release.py` and `src/qa/infconv_test.c`, neither of which is in the kit.
- The programs, with SHA-256:
  - `INFCONV.EXE` `c06ba10a78ca219064aa6d665e55f0909e6617ec01bda37e97e2aa2ca4c89673` (kit)
  - `INFCONVC.EXE` `fb596e298ddd9fd6b147998e668dedf6d8a087e261466648cc6383f05906a73b` (kit)
  - `HOSTCTL.EXE` `8d470c2d61986bb4bfad23c191c33a3b39d02aa4ce6d9459e9f2feb4d5d0df14` (kit, `HOST`)
  - `INFREAD.EXE` `60b6ef018dfd924954f8929615e8377b7d6fd8bde2fec4cd2be62dd2d386c14e` and `INFREAD9.EXE` `af8566a6610595870db47a0e371325e40f087368284fb7af0665ad64b7b73f0e`, from the same build, not in the kit.
- The inputs, the makers' files, read only and not tracked here: Realtek USB Ethernet for XP (`rtuxp.inf`) and for Windows 7 (`rtump62x86sta.inf`), Realtek PCIe Ethernet for Windows 7 (`rt86win7.inf`) and 8 (`rt630x86.inf`), Realtek PCIe FE for 98 SE to XP (`Netrtle.inf`), ASIX AX88772 for 2000 to 7 (`Ax88772.inf`) and Realtek RTL8150 for 98 SE to XP (`NET8150.INF`). Each run records the SHA-256 of every input file and of every output file it read back.
- Each guest: one batch from a floppy over a FAT16 data disk holding the programs and the packages. `INFCONVC /?`, then each package converted for the running system; on XP, besides, AX772 for 2000 and 98 SE, RTL8150 for 98 SE and Me, and every package for NT 4.0. The reader of each family read each converted INF: `INFREAD` on 2000 and XP, `INFREAD9` on 98 SE and Me, `HOSTCTL install <service> <image> /inf <inf> /parse` on NT 3.1 and 4.0; Windows 95 has none (section 12). Then `INFCONV.EXE` was started and its window captured.

## Outcome

| System | Conversions (exit) | Reader | Window |
|---|---|---|---|
| NT 3.1 | 7 converted, all 0 | HOSTCTL `/parse` on 6; RTUMP7 none (below) | not part of the NT batch |
| NT 4.0 | 7 converted, all 0 | HOSTCTL `/parse` on all 7 | not part of the NT batch |
| 95 retail (4.00.950) | 7 converted, 6 with 1 (missing functions listed), RTL8150 3 (warnings) | none on 95 | opened |
| 98 SE (4.10.2222) | 7 converted, 6 with 1, RTLE 0 | `INFREAD9`: 3 listed, 4 refused by SETUPX (below) | opened |
| Me (4.90.3000) | 7 converted, 6 with 1, RTLE 0 | `INFREAD9`: 4 listed, 3 refused by SETUPX (below) | opened |
| 2000 (5.00.2195) | 7 converted, all 0 | `INFREAD`: all 7 listed, each driver's actual section and its queued copies | opened |
| XP (5.1.2600) | 18 converted, all 0 | `INFREAD`: all 7 listed, each driver's actual section and its queued copies | opened |

On 2000 and XP SetupAPI built a class driver list from each converted INF (1 to 64 drivers) and queued one or two files for each driver's actual install section; no read failed. On NT 3.1 and 4.0 `HOSTCTL /parse` printed the hardware IDs, the install section of each and the registry values it would write, and refused none. The two NT runs end with exit 3: every step of the batch ran and the output was read back, but the rig's shutdown check could not confirm the "safe to turn off" box (its reference images were not on the guest machine), a fault of the rig, not of the programs.

## Found by the readings

The kit read here has the first three; the converter's rules W19, W20 and W21 (design record 0111) answer them, and their readings on the kit that carries them are owed.

- **98 SE: section names too long.** SETUPX on 98 SE refuses the converted XP USB INF (`IpOpen`, `ERR_IP_INVALID_SECT_NAME`); Me opens the same file. Of its 24 names over 31 characters, 22 were the converter's own `<section>.INFCONV.Reg` and `.INFCONV.Ndi` (rule W9) and 2 the maker's. Rule W19: the converter's own names are kept to 31 characters as written, apart from every other section's written name, and each of the maker's longer names is reported.
- **98 SE and Me: three large INFs refused.** SETUPX refuses the converted Windows 7 USB INF (153 KB) and the Windows 7 and 8 PCIe INFs (about 1.1 MB each) with `ERR_IP_INVALID_INFFILE`. Rule W21 reports an INF over the bounds the probe below found.
- **Several `AddReg` lines in one install section.** The converted XP USB INF's install sections carry several `AddReg` lines, and the converter added the W9 loader section to the last; on Me `INFREAD9` lists only the first line of each key. That is the 9x setup engine's own reading: "Only one of each type of item can be used in any one Install section. More than one section name can be listed in an item, but each additional name must be preceded with a comma." (Windows 95 DDK, `DOCS/PROGUIDE/DEVINST.DOC`). So the loader values were not read. Rule W20 folds an item's lines into its first line, which carries the loader section. The first fold made lines of about 360 characters, which Me's SETUPX read wrongly (the interim readings on the test kit of commit c6e03fb1); the line-length probe below found the bound, and W20 now keeps each item line within 250 characters, joining the sections of the rest into one added section.
- **NT 3.1: long input names.** NT 3.1's FAT shows no long names, so the Windows 7 USB package's files with long names were unreadable there (`P5`), and no `HOSTCTL` output was written for it. This is a limit of the system's file system, not of the converter.
- **98 SE and Me: long source names never found (a later reading).** In the route B automatic adoption readings (`autoadopt-r1-98se-usb`, `autoadopt-r1-me-usb`), Setup installing the converted Windows 7 RTL8157 INF asked for `rtump62x86.cat` on 98 SE and for `RtNicProp32.dll` on Me, and refused `C:\RBDRV` and `C:\WINDOWS\INF`, both of which held the files under those names. SETUPX, the 16-bit setup engine, opens a source by its 8.3 name only, as the KMDF readings found before (`kmdf-9x-net-98se-1` to 4). Rule W23 (design record 0111) gives every long file name an 8.3 name on the 9x targets and writes the file under it; its reading on a kit that carries it is owed.
- **NT exit 3: a gap in the rig.** Both NT runs ran every step and their output was read back; exit 3 comes from the rig's shutdown check, which had no reference images of the "safe to turn off" box on the guest machine that ran them.

## The SETUPX limits probe

`INFREAD9` over small valid INFs that each vary one thing, on 98 SE and Me (the rig's probe mode; single readings):

| Probe | 98 SE | Me |
|---|---|---|
| section name of 31 characters | read | read |
| section name of 32, 33, 40 characters | refused, `ERR_IP_INVALID_SECT_NAME` | read |
| file of 32, 48, 60 and 63 KB (64,512 bytes), lines of 64 bytes | read | read |
| file of 65,535 bytes | refused, `ERR_IP_ALLOC_ERR` | refused, `ERR_IP_ALLOC_ERR` |
| file of 65,537 bytes to 160 KB | refused, `ERR_IP_INVALID_INFFILE` | refused, `ERR_IP_INVALID_INFFILE` |
| 1,000 to 5,000 short lines (up to 30 KB) | read | read |
| 8,000 short lines (48 KB) | refused, `ERR_IP_ALLOC_ERR` | refused, `ERR_IP_ALLOC_ERR` |
| 100 to 512 sections | read | read (and 700) |
| 1,000 sections (13 KB) | read | did not return in 70 minutes (first run); left out of the second |
| one `AddReg` line of 200 to 270 characters naming 12 sections | read whole | read whole |
| one `AddReg` line of 290 to 400 characters | names run together, read wrongly | names run together, read wrongly |
| one `AddReg` line of 512 characters | did not return in 70 minutes | did not return in 70 minutes |

Neither a file size nor a count of lines alone tells what SETUPX reads: 8,000 short lines in 48 KB were refused where a 63 KB file of longer lines was read. Rule W21 reports an INF that exceeds the conservative bounds of 60 KB or 5,000 lines, and on Me one with more than 700 sections.

## Not covered

No reading created a device, installed a driver or compared `INFREAD9`'s listing with what the 98 SE and Me device installer copies; that comparison, the Windows 95 class question (record 0111, question 834) and the findings above are owed.
