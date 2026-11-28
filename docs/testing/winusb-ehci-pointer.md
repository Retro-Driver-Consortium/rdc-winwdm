# WINUSB EHCI pointer on the split controller boot

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

## QEMU readings

Task 4.4-R, design record [0026](../design/0026-winusb-beside-the-host.md).
One mask 8 boot each on NT 3.1, 3.50, 3.51 and 4.0
(`rel1r-4.4r-nt{31,35,351,40}-xhci-mask8-r3`). Each queue log shows
WDMHOST leaving PCI 0:6.0 (EHCI) to WINUSB and starting its xHCI and HID
stack. The xHCI input moved the pointer. QEMU's EHCI usbmon capture
recorded the injected relative input as a successful interrupt-IN
completion. The desktop probe timed out without pointer motion on EHCI.
On NT 3.51, `guest/debugcon.log` also records zero hosted EHCI stacks
and `guest/floppy/WINUSB.TXT` records `PRESENT`.

## Boot order and the next reading

The NT 3.51 run's `REGISTRY.txt` puts WDMHOST at Start 1 in
`SCSI miniport` and WINUSB at Start 1 with an empty Group. The SYSTEM
hives from all four base images put the system-start Mouclass in
`Pointer Class` and order `SCSI miniport`, `port`, then
`Pointer Class`. In the original setup, WINUSB publishes its native
pointer port after the grouped Mouclass has connected to the ports
present at its start. `ConnectMultiplePorts=1` lets Mouclass serve
several ports present at that point. The native WINUSB connection
itself was absent from the r3 capture, so the load-order explanation
is pending confirmation in a guest.

The split rig now starts WINUSB at Start 1 in `port`, between WDMHOST
and Mouclass. It captures the staged WINUSB driver's level-2 boot and
input diagnostics on COM2 (`guest/winusb-com2.log`). The rerun requires
one fresh report and desktop motion for each controller and WINUSB's
`pointer class driver connected` marker. A report with no connection
marker in an otherwise populated UART trace points to native port
registration or the Mouclass connection. A connected port and a
successful wire completion without pointer motion would still need
vendor-side completion and callback tracing. No guest was booted for
this rig change.
