# Hosted WinMM MIDI

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Draft user wording.

## Windows NT 3.1 to 4.0

With WDMHOST and a hosted driver that publishes a streaming MIDI pin installed,
run `HOSTCTL midi install` from the kit's HOST directory. Open or restart the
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
