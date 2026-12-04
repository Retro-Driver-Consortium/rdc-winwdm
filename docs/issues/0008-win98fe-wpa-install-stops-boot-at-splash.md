# 0008 - Windows 98 First Edition: the WPA supplicant install stops the boot at the splash screen

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Open, cause not found. Seen in QEMU only. Setup offers the WPA component on Windows 98 First Edition anyway: installing it is the user's choice. This is a known issue of the 1.2 release.

## On what

Windows 98 First Edition (4.10.1998) in QEMU (`-machine pc,acpi=off -cpu pentium3 -icount shift=1`), an overlay of a clean installation. The DESKTOP Setup run silently with the NDIS supplement and the WPA component (`/S /NDIS /NDISLEVEL=5.0 /WPA`).

## What was observed

- Before the install the guest reached the desktop (about 5 minutes). Setup finished in about a minute and the desktop then showed the "Wireless networks" shortcut; the install log listed `WKWPA.EXE`, `WKNWPA.VXD`, `WKNWPA.INF` and the WPA uninstaller under `WINWDM`, and the `RunServices` value `WINWDM WPA` for `WKWPA.EXE /background`.
- After Setup's restart, each of 6 further restarts stopped at the Windows 98 splash screen (the cloud and flag picture) and did not reach the desktop in the 13 minutes the run allowed for each boot. The same guest and base with only the NDIS layer installed by hand (its static VxD value and files placed as Setup places them) starts normally through all of the NDIS readings (cold starts, DHCP, ping, unplug and replug).
- A bisect of the install into its parts (without the `RunServices` value, without the door, the NDIS layer alone) and a boot log (`BOOTLOG.TXT`) were read in a separate lane. The pattern in the boot log was a termination after the USER module loaded. Those readings ruled out the `RunServices` start and the NDIS layer's registration (the `WKN51` key) as the cause. The cause was not found.
- Windows 98 Second Edition and Me start normally with the same WPA component (design record 0078; [readings](../testing/wpa-programs.md)).

## Not known

Which file or value of the WPA component stops the start. Whether the stop is permanent or only slow in the emulator. Whether a real machine does it.

## If it happens

Start Windows in Safe Mode (press F8 at the "Starting Windows 98" message and choose Safe mode), then remove "WINWDM WPA supplicant" in Add/Remove Programs, or run `C:\WINDOWS\WINWDM\WPA\UNINST.EXE`, and restart. This path is read from Setup's own removal (`src/installer/wpasetup.nsi`); it has not been run on a First Edition guest that is stopped at the splash screen.

## Next step

Take a boot log of the install, then add the WPA parts one at a time to a start that boots, to find the file or value that stops it.
