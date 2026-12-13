# RDC INF Converter installed by Setup, and the XP and Server 2003 routing: guest readings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The guest readings of design record 0111, sections 14 and 15. Each leg runs the top-level `SETUP.EXE` of one unsigned test kit built from the branch head, under QEMU, single reading. None is read yet; this page names what each leg must show, and the results are added under each leg when it has run.

## What every leg checks

1. Setup finishes with exit 0 (unattended legs) or reaches its finish page (interactive legs).
2. `INFCONV.EXE` and `INFCONVC.EXE` are in the kit's folder, `WINWDM` in the Windows folder, with the SHA-256 of the kit's own copies.
3. The Start menu group **RDC WinWDM** of all users holds **RDC INF Converter**, and **RDC WinWDM Info** where Info is installed (Windows 95, NT 4.0 with Explorer); on NT 3.51 the Program Manager group holds **RDC INF Converter**. No `.lnk` is on any desktop.
4. **RDC INF Converter** starts from its item and shows its window (a screenshot); `INFCONVC /?` exits 0.
5. Removing the kit (Add/Remove Programs, or the uninstaller with `/S`) removes both programs, both items and the empty group, and exits 0.

## The legs

| Leg | System | Rig | What else it shows |
| --- | --- | --- | --- |
| 95 OSR2 | Windows 95 OSR2 | 9x | Info's item in the group; Info's desktop shortcut gone. |
| 98 SE | Windows 98 Second Edition | 9x, second machine | No component ticked: the base kit (`HOSTCTL.EXE`, the uninstaller, the Add/Remove Programs entry) and the converter are installed. |
| Me | Windows Me | 9x, second machine | As 98 SE. |
| NT 3.51 | Windows NT 3.51 | NT | The NT3 wizard copies both programs from the top of the kit; the Program Manager item; Uninstall removes them. |
| NT 4.0 | Windows NT 4.0 | NT | DESKTOP Setup: the group with Info and the converter. |
| 2000 | Windows 2000 SP4 | NT 5 | The converter and its item; no child is run. |
| XP x86 | Windows XP SP3 | NT 5 | The top `SETUP.EXE` runs DESKTOP Setup; **Reported levels** offers WDM 6.00 (a screenshot); with `/S /WPA` the child installs the supplicant after the kit, **Wireless networks** is in the group, and the kit's Uninstall removes the supplicant first. |
| XP x64 | Windows XP x64 SP2 | NT 5 | As XP x86 without the WDM 6.00 page; `/S /NDISLEVEL=6.20 /KMDF=none` is refused with exit 2 and nothing installed; `/S /NDISLEVEL=6.20` selects the own KMDF and the child installs NDIS 6.20 and reports 3010 to DESKTOP. Uninstall removes NDIS 6.20 before the framework. |
| Server 2003 x86 | Windows Server 2003 SP2 | NT 5 | As XP x86, the WDM 6.00 page included. |

## Planned x86 own-route refusal

On Windows 2000 SP4, XP SP3 x86 and Server 2003 SP2 x86, run the WPA
child with the matching native pair and WkWdf01000 service available.
With an own-route receipt, pending helper journal or live own service,
check for exit 2 and the own-route diagnostic before WKN6 placement,
uninstall registration or a level write. Repeat with an unreadable
own-route probe, then check successful placement with the own route
absent and the native prerequisite intact (record 0117, section 9.3).

## Results

None yet.
