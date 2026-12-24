# Hosted WinMM wave and MIDI

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Wording approval is recorded in roadmap question 566.

## Windows NT 3.1 to 4.0

With WDMHOST and a hosted driver that publishes a streaming MIDI pin installed,
run `HOSTCTL midi install` from `nt3-4\host\` in the unpacked kit. Open or restart the
MIDI application and select the hosted port in its MIDI input or output list.
The port uses the interface's friendly name, or its hosted reference if it
has no friendly name. Enumerating MIDI devices can start a demand-start
WDMHOST if the caller has permission to start the service.

The command copies WDMWAVE.DLL to the system directory. NT 3.50 through 4.0
use the first available `midi` or `midi1` through `midi9` value under
`HKLM\Software\Microsoft\Windows NT\CurrentVersion\Drivers32`. NT 3.1
uses `midi` when it is free and leaves an occupied primary slot in place.
The kit records the slot it owns in `wdmmidi.slot`. This registration is
independent of the wave registration for the same DLL.

Run `HOSTCTL midi remove` to remove the owned MIDI slot. Where a previous
primary value was backed up in `wdmmidi.prev`, removal restores it if the
slot still belongs to the kit. The command leaves the shared DLL in the
system directory. Run `HOSTCTL midi [reference]` to diagnose a KS MIDI
filter directly. The diagnostic defaults to `Uart`.

## Windows 95

WDMWAV16.DRV presents hosted Kernel Streaming wave and MIDI pins to Win16
and Win32 WinMM clients on Windows 95. It needs the static WINWDM.386 and
live hosted audio filters. Its four device lists have separate IDs. A pin
removed after enumeration keeps its slot until the registration is loaded
again or the devnode is re-enabled.

`95\SETUP.EXE` turns this driver on, in an ordinary run, with `/S` and in an
upgrade: it copies `WDMWAV16.DRV` to the Windows system folder and writes the
`Enabled` DWORD with value 1 under `HKLM\Software\WdmKit\Winmm95`. Restart
Windows afterwards.

To turn it off and keep the rest of the kit, run `UNINST.EXE /SOUND95=off`, or
`95\SETUP.EXE /SOUND95=off` (also with `/S`). Later runs of Setup and upgrades
keep it off until you run `95\SETUP.EXE /SOUND95=on`. Removing the whole kit
forgets the choice.

If Setup cannot put the driver in place (another product's `WDMWAV16.DRV` is
there, or a file is in use), it leaves things as they were, installs the rest
of the kit and says so in its log. With `/SOUND95=on` this is an error. An
upgrade that cannot replace the earlier kit's own driver also ends with an
error: restart Windows and run Setup again to finish it. The hosted sound
devices are off until then.

When an eligible hosted function starts, WDMKIT creates a MEDIA child
under it. Windows loads WDMWAV16.DRV through MMDEVLDR for that child. A
function that gains eligible pins later can acquire a presentation or
refresh it when its streams close. Each presentation supplies its own
wave and MIDI device counts.

Three values under `HKLM\Software\WdmKit\Winmm95` set how it plays. A change
applies after the next restart.

- `VolumeControl` (DWORD): 1, the default, gives Windows' own Volume Control and the taskbar speaker a volume and mute for each WDM sound device. 0 turns this off.
- `SoftwareMixer` (DWORD): 1, the default, mixes several programs for a sound device that plays one stream at a time. 2 mixes for every WDM sound device. 0 turns mixing off.
- `RateConversionQuality` (DWORD): 0 Good, 1 Better, 2 Best. Best: a Pentium or later processor is recommended. It takes far more computing than Good: if sound stutters, choose a lower quality.

WINWDM.386 keeps each device's levels under the `Levels` key below them. If a
device's saved levels are damaged, it starts silent; raise its master volume in
Volume Control.
[The WDMHOST registry keys](wdmhost-keys.md) has the same three values for
Windows NT.

On upgrade, Setup retires the old kit-owned MEDIA root device and removes
recorded SYSTEM.INI aliases that still point to the kit driver.
`UNINST.EXE /SOUND95=off` clears enablement and waits for
WDMKIT to retire the MEDIA children before removing the system copy.
If Windows still has the driver loaded, WININIT.INI schedules deletion
at restart. The kit records the exact pending short path in `Pending`
under the same registry key. Restart before reinstalling.
