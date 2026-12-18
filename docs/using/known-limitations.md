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
- **Camera and capture:**
  - Hosted KS provides AVStream capture services only for selected x86 Windows XP minidrivers on NT.
  - Windows 95 release images refuse WDMKIT video operations.
  - Camera detach can fault on Windows 98 Second Edition and Me. Cancellation from the issuing thread can fail on Me.
  - See [AVStream capture drivers](avstream.md).
- **Windows 98 and Me:** both WDM supplement options supply additional exports and keep the native WDM level. The version helpers still report the selected tier with the required bindings in place: 5.1.2600 at option 1 and 6.1.7601 Service Pack 1 at option 2, with NTDDI_WIN7SP1 available at option 2.
- **Windows 95 and 98:** the stage-1 driver image loader control is available in the test build of `WINWDM.386`.
- **Windows 98 Second Edition and Me: power loss soon after Setup (maintainers' decision).** Windows writes its registry cache to disk some minutes after it has changed the registry. If the power is lost in that time, after Setup finished and before Windows wrote the cache, Windows restores the registry as it was before Setup, and the own KMDF registration can be undone with it. Run Setup again to register it. Setup flushes and reads back its registrations before it offers a restart; that does not help when the power fails before Windows writes the cache itself (design record 0146).
- **WINUSB bridge:** controller selective suspend remains outside its scope.
- **Issues and field reports:** [docs/issues/](../issues/README.md) lists known issues and field reports.
  - 0005 (a second REMOVE of a failed hosted child on NT) is fixed. The failed-start path is proven by the host test only.
  - 0001 (Windows 95, stop before `Init_Complete`) is fixed by design record 0021 on OSR2 and retail (emulator readings).
  - 0003 (normal APM suspend) and 0004 (stall at the shutdown screen) remain open on Windows 95 under QEMU.
  - 0002 (large ping loss) was removed with networking in v1.4.
  - 0009 (Windows 2000 module list) and 0012 (Windows 98 Second Edition option 1 version helpers) are fixed.
  - 0025 (Windows 98 Second Edition on a real PC stopping at start-up in `WKW120.VXD`, a known issue of the first v1.3 kit) is fixed in the recut v1.3 kit: `WKW120.SYS` and `WKDPROV.SYS` are laid out for the 98 family's PE loader, read on a real ThinkPad E460 and on the emulator with filled memory on 98 Second Edition and Me ([issue 0025](../issues/0025-win98se-real-pc-wkw120-start-stop.md)).
  - [0028](../issues/0028-infconv-aspm-opt-in-machine-inf-needs.md), the converter's handling of the inbox PciASPMOptIn Need, is fixed in v1.4 and host-tested.
  - [0029](../issues/0029-infconv-legacy-same-inf-opt-out.md), the converter dropping a same-INF PciASPMOptOut Need on pre-Vista targets, remains open.
- **Readings:** see [Later-release reading matrix](../testing/release-1-readings.md) and [Later-release coverage gaps](../testing/untested-later-release.md). The release notes are [docs/using/release-notes.md](release-notes.md).

## Windows 98 First Edition

The [support matrix](../../README.md#support-matrix) has a Windows 98 First Edition column.
- The own KMDF route is refused on 98 FE: Setup does not offer it. Microsoft's KMDF 1.9 pair can be used; KMDF 1.11 cannot. [The own KMDF route on the Windows 98 family](kmdf-98-own-route.md) covers 98 SE and Me.
- The WDM level a driver is told is always the system's own (1.00). The Setup options add WDM 1.20 or 6.00 services only.
- The kit's optional USB audio INF, `98-me\fe\QEMUAUD.INF`, binds only QEMU's USB audio device (VID 46F4, PID 0002) on 98 FE; see [The package](package.md).
