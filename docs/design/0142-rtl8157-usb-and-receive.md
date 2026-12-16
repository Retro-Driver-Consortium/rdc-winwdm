# 0142 - RTL8157 USB transfer size and Windows 98 SE receive ownership

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed by independent design review under the standing decision. Replaced by record 0172: rdc-winwdm keeps only WDM and KMDF from v1.4.

## Windows 2000 USB forwarding

The Windows 2000 USB core enforces the per-pipe MaximumTransferSize
(record 0044, section 3.4.1). The RTL8157 miniport submits 34816-byte
bulk reads after selecting bulk pipes with the 4096-byte DDK default.
Use the existing WKN62K forwarding device and its bounded copy of the
configuration descriptor. On the RTL8157 USB PDO, raise default-valued
bulk pipe limits to 65536 before forwarding SELECT_CONFIGURATION. Match
each interface and alternate setting in the descriptor and take pipe
types in endpoint order, since the URB's pipe types are outputs. Check the
entire selection and descriptor before writing to it. Leave explicit
limits, other pipe types, other hardware, and the MT7612U firmware pipe
qualification as they were. The 65536-byte ceiling is the one already
read on Windows 2000 UHCI for the NDIS 5 wrapper in record 0044.
Keep the vendor's request as a single URB with its short-transfer and
completion semantics. The Windows XP, Server 2003 and 9x limits stay as
they were.

## Windows 98 family receive indication

The 98 SE capture has correct TCP data on the host side. In the guest
file, one 1440-byte range contains the exact payload of a later TCP
segment, and a second range contains material from an earlier part of
the stream. A previous transfer stopped at the same end offset with an
MSTCP page fault. This makes stale guest receive data the leading
hypothesis. Record 0119, section 4.12, records a fault caused by MSTCP
reentry from an NTKERN.VXD DPC and identifies USB completion DPCs as
outside its event-time mechanism.

Prepare the existing independent Route B receive copies at the point of
indication. Defer their native publication using the existing NDIS.VXD
event-time timer when called at DISPATCH_LEVEL or while an earlier receive
for the adapter is queued. The timer can drain newly queued copies within
the same event. PASSIVE_LEVEL indications with no queued receives can
publish directly. Preserve the native packet loan status. For a vendor
RESOURCES indication, keep only translated copies past the original
call, without keeping the vendor NBL or returning it by callback. Packet
copies queued for publication count against the existing receive
reservation. At pause and halt, cancel queued publication and retire
the copies and any owed vendor returns before waiting for ownership to
drain. Other routes publish as before.

## Checks

Host fixtures exercise descriptor matching and rejection, preservation of
explicit limits and non-bulk pipes, and forwarding on Windows 2000.
The 9x fixture exercises event-time publication, ordering, cancellation,
and the two vendor NBL ownership cases. Rebuild the Windows 2000 and 9x
trace images.
Guest confirmation requires a successful large bulk read on Windows
2000 and a byte-for-byte download after disable and enable on 98 SE.
