# 0047 - Windows 98 and Me: after a power cut while Setup copies the KMDF framework, Setup does not install it

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Fixed in 1.11.0.0. Read in power cuts on Windows 98 second edition in QEMU, with the cure there and on Windows 95. 1.10 has it.

## How it is met

Setup with the KMDF framework wrote its record of the build (`Kmdf98Setup`, `Kmdf98Build`) into the registry, then copied the files into `WINWDM\KMDF\<build>` (`Kmdf98Install`, `src/installer/setup_kmdf98.nsh`). It flushed the registry only after the last step. If the power failed in between, the files were on the disk and the record was not. Setup run again took the folder for another's and left it: `WINWDM-SETUP.LOG` said "a KMDF selection, build or folder that this Setup did not record exists", and Setup ended with 2.

Three of four cuts five seconds after the supplement was registered gave this. Windows started each time, and the rest of the kit was whole.

## The way out for 1.10

Delete the folder `KMDF` in the `WINWDM` folder under Windows, and run Setup again. In the cut in which this was tried, Setup then ended with 0 and the framework was ready after the next start.

## What was changed

The record is flushed before the first file is copied. Windows 95 has the same step and the same change.

A run that is cut off before its record is on the disk, as 1.10 leaves it, is recognised by the folder: its name is the identity of this kit's build, and a driver file in it is this kit's, byte for byte. A file of the copy itself (`WDFLDR.N16`, `WDF01000.N16`) that is not whole moves to the Windows folder as `WDFLDR.B01`, `WDF01000.B01` or the next free number, since nothing says whose it is. Other files stay. A driver file with other bytes still stops this step, and the way out above holds; a cut of Setup does not leave one.

In three cuts during the copy, on Windows 98 second edition and on Windows 95 with this Setup and on Windows 98 second edition with the one before, Windows started, Setup run again ended with 0, and the framework was ready.
