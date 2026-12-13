# The own KMDF route on the Windows 98 family

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The WKW120 supplement selects a KMDF pair at boot from
`HKLM\System\CurrentControlSet\Control\WkWdf`. `Route` is a `REG_SZ`. The value
`own` selects the kit's pair. The value `microsoft` or a missing value selects
the WKWDFX registration when present. The selection applies to the whole
boot. The kit's pair serves `WkWdf01000` and reports its own service path
to the framework. The Microsoft pair serves `Wdf01000` through its existing
`ImagePath`. The bridge refuses and logs an invalid selection or unavailable
own build.

A KMDF USB network driver (a Windows 7 NDIS 6 driver for a USB adapter, such as the T2UB Nano's `rtwlanu.sys` or the RTL8157's `rtump62x86.sys`) works on Windows Me (the real T2UB Nano on kit 11) but does not work yet on Windows 98 SE: there, through route B adoption, it stopped a real computer at start-up with a fatal exception 0E ([Known limitations](known-limitations.md)). On Windows 98 Second Edition, network adapters with converted drivers do not work yet in v1.3.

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
the active build's folder directly. Leave Microsoft's `ImagePath` and
registration in place when keeping a fallback.

Use matching WKW120 VxD and SYS images. The Windows 98-family clients
that require the WDM 6.00 supply use `WdmApproximate` set to `REG_DWORD`
`2` under the kit's uninstall key. A stale `LevelsPending` there invokes
the WDM supplement's existing recovery boot. On the own route, the first
passive-level export call maps the loader when IFSMgr is ready, and the
first framework service load maps the library. Each map first compares
the active build's size and SHA-256 with the installed file. A call before
IFSMgr is ready is refused and a later call can retry.

The manual staging contract above is for kit and test builders. On
Windows 98 SE and Me, Setup's KMDF component, which a first interactive DESKTOP Setup
offers ticked and other runs offer unticked (tick it, or give `/KMDF=own`; see [The first window's defaults](install.md#the-first-windows-defaults)), installs the kit's pair, its
provider detector `WKDPROV.SYS`, the metadata and the selection, with the
WDM supplement at WDM 6.00 (design record
[0146](../design/0146-setup-own-kmdf-98-cold-payload.md)). The kit's
`WKW120.VXD` carries that build in its cold table, so a vendor KMDF driver
adopted through route B binds at its first start. The kit's folder must be
a path of 8.3 names of at most 200 characters; the default
`<Windows>\WINWDM` is. `Setup /REMOVE-KMDF` and the uninstaller take back
what Setup placed. Setup does not offer the route on 98 First Edition.

Setup flushes and checks the KMDF registration before offering a restart.
KITCHK warns "KMDF registration missing, re-run Setup" if Setup recorded
an installed own KMDF and the `WkWdf` key or its `Route` value is missing.
The warning leaves boot route selection unchanged. Run Setup again with
the KMDF component ticked (or use `/KMDF=own`).

Historical reading: on Windows 98 SE with a USB Wi-Fi adapter's vendor driver live through route B (a MediaTek MT7612U in the emulator reading), the system stalled at the shutdown logo when it was powered off ([issue 0014](../issues/0014-win98se-cold-kmdf-power-off-with-open-mt7612u.md)). On kit 11 the stall was also seen on Windows Me with the real T2UB Nano: there, power off rather than reset ([Known limitations](known-limitations.md)). On 98 SE, where USB adapters with Windows 7 drivers do not work yet, disable such an adapter in Device Manager, restart, run **Release network adapters** and remove it in Device Manager.
