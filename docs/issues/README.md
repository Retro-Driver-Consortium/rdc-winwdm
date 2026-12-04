# Issues

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Known issues and field reports, each with what was observed, on what, and its state. The limits the imported `README.md` states (for example the driver host's readings not taken on NT 3.50 and 3.51, QEMU's ES1370 model dropping byte writes) are carried by the roadmap's tasks, not repeated here.

- [0001](0001-osr2-stops-before-init-complete.md): Windows 95 OSR2, `WINWDM.386` with the file services of design record 0008 stops before `Init_Complete` (emulator; answered on OSR2 by design record 0021, read once; open for Windows 95 retail; cause inferred).
- [0002](0002-osr2-8000-byte-ping-loss.md) - Windows 95 OSR2 loses 8000-byte pings before replug (QEMU, open, cause undetermined).
- [0003](0003-osr2-normal-apm-suspend-stalls.md) - Windows 95 retail and OSR2 stall on normal APM suspend (QEMU, open, Windows behaviour reproduced without WINWDM).
- [0004](0004-osr2-shutdown-screen-without-callback.md) - Windows 95 OSR2 stalls on the shutdown screen before the WINWDM callback (QEMU, open, cause undetermined).
- [0005](0005-nt-host-second-remove-of-failed-child.md) - NT 4.0 and NT 3.51: the driver host blue-screens on a second REMOVE of a failed hosted child (QEMU, fixed in dev by WH_NODE.RemoveComplete, failed-start path proven by the host test only).
- [0006](0006-win98-ndis51-cold-boot-problem-02.md) - Windows 98 SE, Me and 98 FE: the USB NDIS 5.1 adapter gets Problem 02 at a cold boot (QEMU, fixed on SE and Me by early publication, A/B and final-build cold starts read; First Edition cold start loads the miniport, its traffic gates fail on a separate rig problem).
- [0007](0007-win98-wkwpa-illegal-operation-at-start.md) - Windows 98 SE: `WKWPA.EXE` "illegal operation" at the first start after install (QEMU, once, not reproduced, cause not confirmed; mitigated by design record 0078).
- [0008](0008-win98fe-wpa-install-stops-boot-at-splash.md) - Windows 98 First Edition: installing the WPA supplicant stops the boot at the splash screen (QEMU, open, cause not found; Setup still offers it, the user's choice).
