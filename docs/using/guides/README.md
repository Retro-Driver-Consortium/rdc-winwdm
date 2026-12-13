# User guides

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Step-by-step guides, with screenshots: installing RDC WinWDM with Setup, and joining a Wi-Fi network or installing an adapter on the systems whose steps differ most. Other adapters follow the same parts: [Install](../install.md), [RDC INF Converter](../inf-converter.md) and [Wireless networks](../wireless.md).

| System | Guide | Route |
|---|---|---|
| Every system (Setup, shown on Windows 95) | [setup.md](./setup.md) | Installing RDC WinWDM: every Setup page, the Start menu group and what differs on other systems |
| Windows 98 Second Edition (Realtek RTL8111F, wired; not supported yet) | [ethernet-rtl8111f-98se.md](./ethernet-rtl8111f-98se.md) | NDIS layer (WKN51, Realtek's Windows XP NDIS 5 driver `Rtenic.sys`), Device Manager with Adopt and Release; kept for reference |
| Windows Me (USB wireless adapter, read with the TP-Link Archer T2UB Nano) | [wifi-usb-me.md](./wifi-usb-me.md) | NDIS layer (route B), Device Manager with Adopt, RDC supplicant |
| Windows Me (Intel 4965AGN) | [wifi-intel4965-me.md](./wifi-intel4965-me.md) | NDIS layer (route B), RDC supplicant |
| Windows XP and Server 2003, x86 and x64 | [wifi-usb-xp.md](./wifi-usb-xp.md) | NDIS 6.20 layer (WKN6), RDC supplicant or Windows' own wireless settings |
