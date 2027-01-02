# 0049 - Windows NT 4.0: after a power cut in Uninstall, Setup ends well but does not put the driver back

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Open. Read in a power cut on Windows NT 4.0 on NTFS in QEMU with 1.11.0.0. 1.10 was not read.

Uninstall removes the services `WDMHOST` and `WdmKit` and `WDMHOST.SYS` first, and the kit's own record and folder later. If the power fails in between, Windows starts, with the record and the folder there and the driver gone.

The Explorer Setup of the same version takes this for a repair. It compares the files in the kit's folder, ends with 0, and registers neither service.

**The way out**, read in the same guest: run Uninstall again, then Setup. Uninstall ended well, and the new installation had both the service and `WDMHOST.SYS`. Between the two a `WDMHOST` key with a few settings stayed, without a driver.
