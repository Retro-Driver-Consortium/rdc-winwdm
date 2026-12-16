# 0160 - The NDIS 6 layer accepts NULL message-interrupt disable and enable handlers

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed by independent review. The scope of v1.4, its first gate (adapters with converted Windows 7 drivers on Windows 98 Second Edition). Amends record 0112, section 3.5: the sentence on the handlers the layer requires, the sentence that scopes the compatibility behaviour to the two line callbacks, and the words "a route A compatibility behaviour". Replaced by record 0172: rdc-winwdm keeps only WDM and KMDF from v1.4.

## 1. What this record is

Realtek's Windows 7 driver for the RTL8111F (`rt86win7.sys` 7.154.1014.2022, SHA-256 `80bbf53b6fd29c92f2bf215c107d1786cec8d65dd180254019a847067aa0831f`), converted and installed through Device Manager on Windows Me with record 0159's converter and adopted through route B, stopped in `MiniportInitializeEx`: the layer refused its interrupt registration and the miniport failed its initialization with the same status. The debug port of the emulator reading `n6usb98-8111w7medm-a1` (single, QEMU's `rtl8168` model in its RTL8111F mode) carries:

```
wkndis6: NdisMRegisterInterruptEx refused (c000000d): characteristics
wkndis6: MiniportInitializeEx failed (c000000d)
WKN6R: lower initialize=c000000d
```

No other NDIS 6 call was refused before it. This record names the cause and changes the check.

## 2. What was read

The driver's own code that fills `NDIS_MINIPORT_INTERRUPT_CHARACTERISTICS` before its one call to `NdisMRegisterInterruptEx` (the call at image address `0x004056c9`, the structure at `[ebp-0x34]`), read from the image above:

- `Header`: type `0x84`, revision 1, size `0x30` (revision 1).
- `InterruptHandler` and `InterruptDpcHandler`: set.
- `DisableInterruptHandler` and `EnableInterruptHandler`: NULL (the case record 0112, section 3.5 already accepts).
- When the driver's own MSI flag is set (a byte of its adapter context that it sets per chip revision, in the function at `0x0046b21a`, without reading the device's MSI capability): `MsiSupported` TRUE, `MessageInterruptHandler` and `MessageInterruptDpcHandler` set, and `DisableMessageInterruptHandler` and `EnableMessageInterruptHandler` NULL. Without the flag every message field stays zero.
- After the call the driver keeps the returned `InterruptType` in its context and takes its line-based path unless the type is message based (the branches at `0x0040571e`, `0x0040598a` and `0x004029d7`), so a line interrupt given to it while it asked for MSI is served by its line handlers.
- The same flag sets `NDIS_RSS_CAPS_MESSAGE_SIGNALED_INTERRUPTS` in its receive-scale capabilities (`0x00414896`). The layer does not act on it: it drops the receive-scale capabilities pointer of the general attributes it keeps (`src/ndis/wkn6core.c`, `RecvScaleCapabilities = NULL`).

So the driver passes the line pair NULL always and the message pair NULL whenever it asks for MSI. The layer's check (`src/ndis/wkn6hw.c`, `NdisMRegisterInterruptEx`) requires all four message callbacks with `MsiSupported` and so answers `NDIS_STATUS_INVALID_PARAMETER`. The driver is Realtek's shipped Windows 7 driver for these chips; that Windows 7 connects it with the message pair NULL is an inference from the shipped driver, not a Windows 7 reading of this record (compare record 0112, sections 3.5 and 3.11, for `E1G60I32.SYS` and the line pair). Microsoft's page "Registering and Deregistering an MSI Interrupt" asks for all four message callbacks; the shipped driver shows Windows 7 does not enforce the two toggles.

## 3. The change

`NdisMRegisterInterruptEx` keeps every other check of record 0112, section 3.5 and accepts NULL `DisableMessageInterruptHandler` and `EnableMessageInterruptHandler` with `MsiSupported`: with `MsiSupported` it requires `MessageInterruptHandler` and `MessageInterruptDpcHandler` only. The reason is the one record 0112 gives for the line pair: no route assigns message-signalled interrupts, the layer always connects a line interrupt and keeps only the line service and DPC handlers, and it calls neither disable/enable pair, so the two message toggles are never called whatever they hold. The connection a miniport gets is unchanged: a line interrupt, `InterruptType = NDIS_CONNECT_LINE_BASED` and `MessageInfoTable = NULL`, and the line handlers serve it.

Record 0112, section 3.5 is amended in three places:

- "The layer requires the line service and DPC handlers and, with `MsiSupported`, all four message callbacks." becomes "The layer requires the line service and DPC handlers and, with `MsiSupported`, the message service and DPC handlers (record 0160)."
- "As a route A compatibility behaviour" becomes "As a compatibility behaviour of the layer, on every route that uses it,".
- "The behaviour is scoped to the two line callbacks; it does not extend to the message callbacks." becomes "The behaviour covers the two line callbacks and, with `MsiSupported`, the two message disable and enable callbacks (record 0160); the message service and DPC handlers stay required with `MsiSupported`."

The comment above the check in `NdisMRegisterInterruptEx` is updated to say the same.

## 4. What stays

- A miniport with `MsiSupported` and a NULL `MessageInterruptHandler` or `MessageInterruptDpcHandler` is still refused with `NDIS_STATUS_INVALID_PARAMETER` and the trace line "characteristics".
- The header, line service and DPC checks, the resource checks, the level check and the one-live-registration rule are unchanged.
- Every route that uses the layer (A, B and C) takes the change; none assigns message-signalled interrupts.

## 5. Tests

- Host test (`src/qa/wkn6pci_test.c`): the existing case that expects a refusal for `MsiSupported` with both message service handlers set and both message toggles NULL is inverted: it is accepted and connects a line interrupt (`InterruptType` line based, `MessageInfoTable` NULL), and its comment is rewritten. A new case takes Realtek's exact shape, `MsiSupported` with both message service handlers set and all four toggles NULL (line and message), and is accepted the same way. With `MessageInterruptHandler` NULL, and separately with `MessageInterruptDpcHandler` NULL, a registration is still refused with the "characteristics" line. The other existing cases stay.
- Emulator reading: the RTL8111F with `rt86win7.sys` on Windows Me and on Windows 98 Second Edition through Device Manager, **Adopt network adapters** and a restart; it passes when the debug port has no "NdisMRegisterInterruptEx refused" line, the adapter takes a DHCP address and the pings are answered.
