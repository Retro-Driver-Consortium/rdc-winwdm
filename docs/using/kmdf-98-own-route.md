# The own KMDF route on the Windows 98 family

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

See [KMDF support](kmdf.md) for the other systems. On Windows 98 First Edition, Second Edition and Me,
the WKW120 supplement selects the kit's KMDF pair at boot from
`HKLM\System\CurrentControlSet\Control\WkWdf`. `Route` is a `REG_SZ`. The value
`own` selects the kit's pair. With any other value or none, KMDF is off for
the boot. Microsoft's KMDF files are not used on these systems, so the value
`microsoft`, which selected them in earlier kits, also turns KMDF off. The
selection applies to the whole boot. The kit's pair serves `WkWdf01000` and
reports its own service path to the framework. The bridge refuses and logs
an invalid selection or unavailable own build.

For the own route, `ActiveBuild` is a `REG_SZ` that names one immutable
build. Use 1 to 32 ASCII letters, digits, periods, underscores or
hyphens, starting with a letter or digit and ending with any allowed
character except a period. Copy both final images from the 98-family
build to `<InstallLocation>\KMDF\<ActiveBuild>\` as `WDFLDR.SYS` and
`WDF01000.SYS`. `InstallLocation` is the drive-qualified kit path under
`HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit`.

Use MSVC 6.0's `wdfldr` build group for the kit loader. Pass that image to
`python -B src/installer/build_kmdf.py --peldr-loader PATH_TO_WDFLDR.SYS`
with the repository's WDK 7.1 kit. The `peldr-x86` output folder holds
both final images and `build-metadata.json`. The framework build matches
the file offsets to the section RVAs for PELDR and gives the final image
the native subsystem version 3.10. The metadata describes those final
bytes.

Write the following values under
`HKLM\System\CurrentControlSet\Control\WkWdf\Builds\<ActiveBuild>`.

| Loader value | Framework value | Registry type |
|---|---|---|
| `WdfLdrSize` | `Wdf01000Size` | `REG_DWORD`, bytes in the file |
| `WdfLdrSha256` | `Wdf01000Sha256` | `REG_BINARY`, 32 decoded digest bytes |
| `WdfLdrEntryRva` | `Wdf01000EntryRva` | `REG_DWORD`, entry RVA |
| `WdfLdrImageSize` | `Wdf01000ImageSize` | `REG_DWORD`, PE SizeOfImage |

Create `HKLM\System\CurrentControlSet\Services\WkWdf01000` for the framework
to write its version under `Parameters`. Under
`HKLM\System\CurrentControlSet\Control\WkWdf\Kmdf\KmdfLibrary\Versions\1`,
set `Service` to the `REG_SZ` `WkWdf01000`. The own loader also has that
service as its default if the value is absent. WKW120 opens the image in
the active build's folder directly.

Use matching WKW120 VxD and SYS images. The Windows 98-family clients
that require the WDM 6.00 supply use `WdmApproximate` set to `REG_DWORD`
`2` under the kit's uninstall key. A stale `LevelsPending` there invokes
the WDM supplement's existing recovery boot. On the own route, the first
passive-level export call maps the loader when IFSMgr is ready, and the
first framework service load maps the library. Before each PELDR map,
WKW120 verifies the installed file's size and SHA-256 against the active
build's metadata. A bind before IFSMgr is ready still returns
`WK_COLD_UNABLE`. At `Init_Complete`, WKW120 asks Windows to start the
device once if the refused driver key still uniquely identifies the same
device it identified at the start of the pass, Windows still reports
problem 2 for it, and IFSMgr is ready. WKW120 skips devices that have
already started or are being removed.

This covers devices such as PCI cards. A USB device left plugged in at
power-on may need unplugging and plugging in again after the desktop
appears.

To turn off the retry, run `KITCHK /STARTREFUSED=0` and restart Windows.
To turn it back on, run `KITCHK /STARTREFUSED=1` and restart. Run
`KITCHK /STARTREFUSED` to see the setting for the next start. KITCHK stores
the `StartRefused` DWORD under
`HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit\Diagnostics`.
The default is on. Setup does not write the setting. Uninstalling the kit
removes it with the Diagnostics key.

If Windows stops at its start-up screen because of such a driver, turn the
computer off and start it again normally. WKW120 then leaves KMDF off for
that one start, so the driver does not load. Run `KITCHK /STARTREFUSED=0`
during that recovery start or in Safe mode, or remove the device in Device
Manager before the next restart.

The manual staging contract above is for kit and test builders. On
Windows 98 First Edition (version 4.10.1998), 98 SE (version 4.10.2222) and Me (version 4.90.3000), Setup's KMDF component, which a first run of `98-me\SETUP.EXE`
offers unticked and a run over an installed kit offers as installed (tick it, or give `/KMDF=own`; see [The first window's defaults](install.md#the-first-windows-defaults)), installs the kit's pair,
metadata and selection with the WDM 6.00 supplement (design record
[0146](../design/0146-setup-own-kmdf-98-cold-payload.md)). The kit's
`WKW120.VXD` carries the qualified build's metadata in its cold table,
including the expected size and SHA-256 for each image. The kit's folder
must be a path of 8.3 names of at most 200 characters; the default
`<Windows>\WINWDM` is. `Setup /REMOVE-KMDF` and the uninstaller take back
what Setup placed. Setup does not offer the route on another build of
Windows 98 or Me, and names the build when `/KMDF=own` is refused there.

Setup flushes and checks the KMDF registration before offering a restart.
KITCHK warns "KMDF registration missing, re-run Setup" if Setup recorded
an installed own KMDF and the `WkWdf` key or its `Route` value is missing.
The warning leaves boot route selection unchanged. Run Setup again with
the KMDF component ticked (or use `/KMDF=own`).
