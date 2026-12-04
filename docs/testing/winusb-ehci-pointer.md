# WINUSB EHCI pointer on the split controller boot

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

## QEMU readings

Task 4.4-R, design record [0026](../design/0026-winusb-beside-the-host.md).
The single QEMU mask 8 jobs `rel1r-4.4r-nt31-xhci-mask8-r3`,
`rel1r-4.4r-nt35-xhci-mask8-r3`, `rel1r-4.4r-nt351-xhci-mask8-r3`
and `rel1r-4.4r-nt40-xhci-mask8-r3` each logged WDMHOST leaving PCI
0:6.0 (EHCI) to WINUSB and starting the xHCI and HID stack. In the xHCI
leg each log says report 29,-17 reached the NT pointer class. The
completion summary in the subsequent EHCI leg shows one xHCI completion
with `injected report=False` and one EHCI completion with
`injected report=True`. The desktop probe timed out waiting for the
EHCI movement marker on all four guests. The per-guest debug, floppy
and registry captures were not retained.

## Boot order and repeat readings

The rig changed WINUSB to Start 1 in `port`, between WDMHOST in
`SCSI miniport` and Mouclass in `Pointer Class`. It also collected
WINUSB's UART input and boot diagnostics in the queue logs.
`ConnectMultiplePorts=1` lets Mouclass serve multiple ports present
when it starts.

The single QEMU readings `rel1r-4.4r-nt31-xhci-mask8-r4`,
`rel1r-4.4r-nt35-xhci-mask8-r4`, `rel1r-4.4r-nt351-xhci-mask8-r4`
and `rel1r-4.4r-nt40-xhci-mask8-r4` each passed the record 0026
controller ownership and WINUSB start-state check. Each xHCI injection
logged one new xHCI completion, zero new EHCI completions, and report
29,-17 reaching the NT pointer class. Each EHCI injection logged one
new EHCI completion, zero new xHCI completions, and report -21,31
reaching the NT pointer class. All four queue logs include WINUSB's
`pointer class driver connected` marker after the boot-order change.
