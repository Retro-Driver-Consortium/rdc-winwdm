# Windows 95 CONFIGMG stop and start reading

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Task 3.2-R uses a disposable Windows 95 retail or OSR2 overlay with a QEMU
xHCI controller at PCI 00:05.0, its WINWDM-hosted root hub, and a hosted USB
keyboard. These bases lack the Win32 CONFIGMG interface. The QA fixture
registers WKCMSS.VXD as a StaticVxD in its own Services\VxD key and copies
CMSS.EXE beside it. Both files are QA fixtures.

The Windows 95 DDK's INC32/CONFIGMG.H supplies the CONFIGMG service table,
cdecl signatures, CM_DISABLE_POLITE flag and DN_STARTED bit. INC32/VMM.H
and INC32/VWIN32.H give the VxD descriptor and W32_DEVICEIOCONTROL layout.
See [reference inventory](../references/README.md). The probe uses
separate IOCTLs for disable and enable. The static VxD stays resident
while each callback runs at CONFIGMG appy time. It finds the keyboard
beneath the fixture's controller and root hub and logs its full CONFIGMG
instance ID, status and each service result to the debug console.

Start with USB keyboard input. Run CMSS.EXE stop from the emulated PS/2
keyboard. Require a successful STOP_DEVICE for that exact instance and a
successful polite disable with DN_STARTED clear. Run CMSS.EXE start via
PS/2 and require a successful enable and a new START_DEVICE for the same
instance, followed by fresh USB keyboard input. Leave the QEMU USB device
attached throughout. A veto, reboot request, removal, fault or missing
marker fails the reading. The guest result is pending.
