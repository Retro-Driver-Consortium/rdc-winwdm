# 0048 - Windows 95: after a power cut in Uninstall, Setup refuses to repair the installation

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Fixed in 1.11.0.0. Read in a power cut on Windows 95 OSR2 in QEMU. 1.10 has the same code.

## How it is met

Uninstall on Windows 95 first takes back `StaticVxD`, the value from which Windows loads `WINWDM.386`, and flushes it. The kit's own record and its files go later. If the power fails in between, the record and the files are there and the value is not.

Windows starts, without the kit's driver. Setup run again found the record, looked for the value, and ended with 2. `WINWDM-SETUP.LOG` said "the Windows 95 driver registration is missing or belongs to another installation". Every further run did the same.

## The way out for 1.10

Uninstall accepts the missing value. By its source, running it again removes the kit, and Setup can then install it. This was not tried in a guest.

## What was changed

`CheckUpgrade95Registration` and `Upgrade95Vxd` (`src/installer/setup_upgrade95.nsh`): a value that is absent is written again. Where `WINWDM.386` is this kit's, byte for byte, it is registered; otherwise the new file is put in place under the other name first, as in an upgrade, and that one is registered. A value that names another file, or is not text, is another program's: Setup stops as before. After the same cut with this Setup, Setup run again ended with 0 and the kit was ready after the next start.
