# 0027 - Windows 98 SE: the RTL8111F with Realtek's Windows XP NDIS 5 driver starts but TCP/IP never opens the adapter

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Open. Known issue of v1.3: converted NDIS 5 drivers do not work yet on Windows 98 Second Edition ([Known limitations](../using/known-limitations.md)).

## On what

Windows 98 Second Edition, an emulated RTL8111F PCIe Ethernet adapter, Realtek's Windows XP NDIS 5 driver `Rtenic.sys` with its INF `NETRTLE.INF`, converted with RDC INF Converter so that the NDIS layer adopts it through WKN51 ([NT-form NDIS 5 drivers](../using/ndis.md#nt-form-ndis-5-drivers-through-the-inf-converter)).

## What was observed

The adapter installs, is adopted and starts with no blue screen, and Device Manager says the device is working properly, but Windows' TCP/IP never opens the adapter: it gets no address, IP Configuration does not list it and no traffic passes. The [RTL8111F guide](../using/guides/ethernet-rtl8111f-98se.md) is kept for reference.

## Workaround

None in v1.3. Use a driver made for Windows 98 where one exists.
