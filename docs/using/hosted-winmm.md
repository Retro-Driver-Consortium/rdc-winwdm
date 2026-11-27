# Hosted WinMM on Windows 95

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Draft wording for maintainer approval.

WDMWAV16.DRV presents hosted Kernel Streaming wave and MIDI pins to Win16
and Win32 WinMM clients on Windows 95. It needs the static WINWDM.386 and
live hosted audio filters. Its four device lists have separate IDs. A pin
removed after enumeration keeps its slot until the registration is loaded
again or the devnode is re-enabled.

## Legacy registration

Desktop Setup stages WDMWAV16.DRV and WDMWAV16.INF in its AUDIO folder. For a
guest reading, run Desktop Setup with /Winmm95Test, then restart Windows.
Setup uses the software INF's copy layout and selects an unused wave or
wave1 through wave9 alias and an unused midi or midi1 through midi9 alias
in SYSTEM.INI [drivers]. Both aliases name WDMWAV16.DRV in the Windows
system folder. Setup saves the aliases and ownership under
HKLM\Software\WdmKit\Winmm95.

Use Add/Remove Programs to remove the kit. Setup removes its recorded
aliases if they still name its driver. If Windows still has the driver
loaded, removal is deferred to restart. WININIT.INI [rename] holds
NUL=<absolute short path> for the owned file and the ownership key holds
the same path in Pending. Restart before reinstalling. Setup clears the
ownership record after both the old file and its pending deletion are gone.

## MEDIA devnode

The separate MEDIA registration is staged for the MMDEVLDR binding reading.
On a Windows 95 guest with the static VxD already loaded, use Control
Panel, Add New Hardware, manual selection, Sound, video and game
controllers, Have Disk. Select WDMWAV16.INF in the kit's AUDIO folder and
the WINWDM hosted wave and MIDI model. Use a guest without the legacy
registration.

The ROOT\WDMWINMM instance has a Driver link to a
HKLM\System\CurrentControlSet\Services\Class\MEDIA key. The instance
carries the DevLoader value for mmdevldr.vxd. The linked key's Drivers
subkey has SubClasses set to wave,midi and Drivers\wave and Drivers\midi
each hold Driver=WDMWAV16.DRV. The INF copies the driver to the Windows
system folder. The static WDMKIT serves the PM audio API.

For a guest removal reading, close the clients and remove the kit through
Add/Remove Programs. Setup uses the INF's WkWinmm95 marker to identify its
MEDIA registration. It asks Windows to remove the presentation devnode,
checks that the devnode is gone, and clears the associated MEDIA class
and subclass keys before removing the driver. It saves the class link in
MediaClass under HKLM\Software\WdmKit\Winmm95 so a stopped removal can
resume. If the devnode is still in use, close the clients and retry. The
system copy follows the same restart procedure as the legacy path.
Check that the hosted hardware and static VxD remain present.
