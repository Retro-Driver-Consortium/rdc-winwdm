# 0027 - Windows 98 SE: the RTL8111F with Realtek's Windows XP NDIS 5 driver starts but TCP/IP never opens the adapter

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Cause found ([design record 0161](../design/0161-asd-skipped-tcpip-start-98se.md)); the recovery through **Adopt network adapters** is in the kit and read; the stop at the first restart that leaves the mark is open (known issue). Known issue of v1.3 ([Known limitations](../using/known-limitations.md)); removed with networking in v1.4 (record 0172).

## On what

Windows 98 Second Edition, an emulated RTL8111F PCIe Ethernet adapter, Realtek's Windows XP NDIS 5 driver `Rtenic.sys` with its INF `NETRTLE.INF`, converted with RDC INF Converter so that the NDIS layer adopts it through WKN51 (NT-form NDIS 5 drivers).

## What was observed

The adapter installs, is adopted and starts with no blue screen, and Device Manager says the device is working properly, but Windows' TCP/IP never opens the adapter: it gets no address, IP Configuration does not list it and no traffic passes. The v1.3 RTL8111F guide (removed in v1.4) shows the route that works on Windows 98 Second Edition, with Realtek's Windows 7 driver.

## Cause

The immediate cause is not the NDIS layer. In the failing readings Windows' Automatic Skip Driver had marked the start of the TCP/IP instance bound to the adapter (`NETWORK\MSTCP\0002`, category "Starting a device") as failed, so Windows skipped that start at every boot; with only that mark cleared, the same installation took a DHCP address and answered pings. The mark is inferred to come from switching the computer off at a stalled "Windows is shutting down" (issue 0014) while that start was still outstanding; why the start was outstanding is open ([design record 0161](../design/0161-asd-skipped-tcpip-start-98se.md), sections 3 and 6).

## Recovery

Run **Adopt network adapters** from the Start menu and restart: with this kit it re-enables the skipped start of the protocols bound to the adapters it adopts or finds adopted. The Automatic Skip Driver Agent (Start, **Run**, `asd`) can also re-enable the entry for TCP/IP.

## Workaround

Use Realtek's Windows 7 driver for the adapter through route B, as the v1.3 RTL8111F guide (removed in v1.4) shows, or a driver made for Windows 98 where one exists.
