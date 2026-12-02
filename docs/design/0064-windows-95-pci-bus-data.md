# 0064 - Windows 95 PCI bus data, exact

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"; (maintainers: "Yes, covers rdc-winwdm (Recommended)"), roadmap question 11), an independent review agreeing. It carries out the first step of record 0063's exact-first order and asks the maintainers nothing new.

**Roadmap:** 1.8 and 1.8-R, step 2 of record 0063, section 5 (question 592, maintainers: "Make `HalGetBusData` and `HalSetBusDataByOffset` exact for PCI on Windows 95 before gating partial bindings. Both names always bind by default.").

## 1. What this record is

Record 0063, section 3.1, says the four bus-data calls of `src/kernel/vxd_pci.c` serve PCI only and that `HalGetBusData` and `HalSetBusDataByOffset` become exact for PCI on Windows 95 retail and OSR2 before any partial binding is gated; question 592 says `rdcuxhci.sys` and `rdcuehci.sys` must load by default on both at every step. This record states what exact means for the four calls (`HalGetBusData`, `HalGetBusDataByOffset`, `HalSetBusData`, `HalSetBusDataByOffset`) with bus type `PCIConfiguration`, what the code did before, and how the change is tested. Other bus types are dispatched separately by a later step of record 0063 and still return 0 here.

## 2. What it rests on

- Record 0004, section 3.3 (the configuration mechanism 1 access, narrow aligned accesses with interrupts masked for the address and data cycles) and record 0063, section 3.1 and section 5, step 2.
- The behaviour of the NT and XP HAL's PCI bus handler: `HalpValidPCISlot`, `HalpGetPCIData` and `HalpSetPCIData`, as the XP DDK documents the calls (`HalGetBusData` returns the bytes transferred, 0 when the bus or slot is not valid, and two bytes of `PCI_INVALID_VENDORID` for an empty slot of a bus that exists). No XP binary was disassembled and no XP guest was read for this record: the rules below are those of the documented contract, and section 6 names what a reading on an XP guest would settle.
- WINWDM 1.1-pre (`WINWDM-1.1-pre-20261123b.zip`, SHA-256 `7e59513f2b1e7967ee9f527f871929118a85a5b430085da6041003dacafeb631`) and WINUSB 1.4-pre (`WINUSB-1.4-pre-20261123b.zip`, SHA-256 `85d362e9413a0ec8b0910a1dcce116162b80a3064b040764b2ee474f162d4a1a`), read-only: WINUSB 1.4-pre's built files import the NT HAL's `HalGetBusData` and carry no Windows 95 implementation of it; WINWDM 1.1-pre's `vxd_pci.c` is this repository's starting point.

## 3. What it was and what changes

Before, the calls read and wrote through ports CF8h and CFCh for any bus number 0 to 255 and any slot value and answered an empty slot with the invalid vendor id at offset zero. They differed from the HAL in three ways:

1. A slot number with bits above the function field set (bits 31:8 of `PCI_SLOT_NUMBER`) addressed a real device, as the low byte only; the HAL refuses the slot.
2. A function number above 0 was read wherever the chipset answered; chipsets and devices that answer every function of a single-function device returned the device again as functions 1 to 7. The HAL accepts functions 1 to 7 only when function 0 is present and its header type has the multifunction bit (0x80).
3. A bus number with no bridge behind it was read as 0xFFFF and answered as an empty slot (two bytes); the HAL has no handler for such a bus and returns 0.

After, for `PCIConfiguration`:

- The slot's reserved bits are zero, else 0 is returned.
- A function above 0 requires a present function 0 with the multifunction bit, else 0 (reads and writes).
- Bus 0 always exists. Bus N above 0 exists only when a PCI-to-PCI bridge or CardBus bridge (header type 1 or 2) found by walking down from bus 0 has its secondary bus number at or below N and its subordinate bus number at or above N; the walk is bounded (eight bridges deep, each bus scanned once) and repeated for every call, so a bus that appears later is found and one that goes away is lost at once. For a bus that does not exist every call returns 0.
- An empty slot of an existing bus is answered as before: a read at offset 0 of two bytes or more gives the two bytes 0xFFFF, any other read gives 0, a write gives 0.
- A request of length 0, an offset at or beyond 256, or an offset plus length beyond 256 (clipped) is as before; the accesses are the narrowest naturally aligned width, never a wider read-modify-write; `HalGetBusData` and `HalSetBusData` are the offset-zero forms.
- `WkPciRead` and `WkPciWrite`, which the Plug and Play code and the tree builder call with an address they already hold, keep their behaviour; the rules sit only in the four HAL calls.

Not handled, and said in the file: chipsets that offer only configuration mechanism 2 (no Windows 95 target needs them in the test fleet; they still get 0 or wrong data as before, and a later record may detect the mechanism through CONFIGMG's PCI services). A name that cannot be exact stays unsupplied or option-only under question 316(b); nothing here supplies a partial answer.

The default binder still carries all four names at every step, with the option off (question 592).

## 4. How it is tested

- Host: `src/qa/vmm_pci_test.c`, now with a bridge (buses 2 to 3), a multifunction and a single-function device, a single-function device that answers function 1 too, reserved slot bits, the empty slot, a missing bus below, inside and beyond the subordinate number, a bus that appears when the bridge's subordinate number grows, writes refused on an invalid slot, and every earlier case. The host suite (`make check`) and the MSVC 6 build of `WINWDM.386` pass.
- Guest, Windows 95 OSR2 on QEMU: `rdcuxhci.sys` and `rdcuehci.sys` load by default (no `WdmApproximate`), a USB stick is read and written, and a USB keyboard's device starts (its input was not read), with the rebuilt `WINWDM.386`; the readings and their hashes are in [../testing/ww95-pci-bus-data.md](../testing/ww95-pci-bus-data.md). The EHCI case is the one that reads a multifunction device (QEMU's ICH9 EHCI at 1D.7 with its UHCI companions) through the new rule.

## 5. What stays

The import lists, the level reported, the other partial bindings, the NT and Windows 98 paths, and the rest of record 0063's steps.

## 6. Open points

No question for the maintainers. Three readings are owed and do not block the step: the same call matrix on a Windows XP guest (the native HAL) compared with Windows 95's, which would confirm the invalid-vendor offset rule and the clipping at 256 against the real HAL, a Windows 95 machine whose chipset uses mechanism 2, and the retail edition: its stick case showed no started device on either the rebuilt or the original image in the rig used, so retail loading by default is not read here.
