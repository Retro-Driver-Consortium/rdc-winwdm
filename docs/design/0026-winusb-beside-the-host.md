# 0026 - WINUSB's NT driver beside the driver host: one controller, one stack

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed. It is agreed once an independent review agrees it (`AGENTS.md`, "How work is done"). Questions 157 to 159 are decided by the recommended option under the maintainers' standing instruction and recorded as delegated (section 6), not as the maintainers' pick.

## 1. What this record is

Roadmap task 4.4: the WINUSB bridge kept beside hosted host controller drivers, either one on a controller, never both (maintainers: "Either, never both on one controller (Recommended)"); how the host keeps a controller to one stack. Design record 0003, section 3.11, made the first rule, and question 23 took its option (a): with WINUSB's `\Device\WinUsbDev` present as the host starts, no hosted driver is started on any PCI function of class 0C03. That keeps never both, but not either one: with WINUSB present no controller can go to a hosted driver, whatever WINUSB itself leaves out. This record replaces that rule with one that follows WINUSB's own settings.

## 2. What it rests on

- **The maintainers' rule** above (`AGENTS.md`, "One stack per controller").
- **WINUSB 1.4's NT driver, read as source** (`src/nt/src` of the WINUSB 1.4-pre tree the maintainers placed; GPL-2.0-or-later, maintainers: "Yes, USBNT too (Recommended)"; nothing of it is taken here, it is read for what it drives). File hashes (SHA-256): `ntos.c` `0a1d86b88564e52ea0982d616292ea9a25d8cf0f9835605b3487f0cddd2db714`, `usbcore.c` `92e0cac5dd3257e11d874dde074620d1eb092773315bea0e6868d4528734f668`, `tbt.c` `957fbbdf84b751f798f166f1168053be50fe5e0ec67f36ad70bd812e9f64b330`, `MANUAL-NT.md` `d966bd100cd98760e1d6772806beacfe4879eabfb8f6b0c2971099208afcbf1f`. What they say:
  - Its settings are read once at its start from `Parameters` under its service key, else from the service key itself, each a REG_DWORD, a value of all ones taken as absent (`ntos.c`, `ReadConfig` and `QueryDword`). Its service on NT 3.1 to 4.0 is `winusbnt` (`MANUAL-NT.md`, "Configuration").
  - At its start it scans PCI and takes a USB host controller of programming interface 00, 10, 20 or 30 unless that kind's bit of `DisableControllers` is set: 1 UHCI, 2 OHCI, 4 EHCI, 8 xHCI (`usbcore.c`, `UsbInit`; `MANUAL-NT.md`, "Configuration").
  - In the same scan it takes a Thunderbolt or USB4 host interface: any function of class 0C0340, and Intel functions its table of device IDs names, unless `DisableTbt` is set (`tbt.c`, `TbtProbe`, called from `usbcore.c`'s `NoteRouter`).
  - It claims no resources the host could see (record 0003, section 3.11).
- **rdc-usb-windows' drivers the host starts on such functions:** `rdcuxhci.sys` and `rdcuehci.sys` on USB host controllers, `rdcucm.sys` on Thunderbolt and USB4 host interfaces (its INF lists Intel's, `PCI\VEN_8086&DEV_15BF` among them) and as a bridge's upper filter (record 0003, section 1).

## 3. The design

### 3.1 Whether WINUSB is there

The host reads it once, before its PCI walk (`src/host/husb.c`, `WhWinUsbRead`): WINUSB is present when `\Device\WinUsbDev` exists, as before, or when its service key `Services\winusbnt` exists with a `Start` other than 4 (disabled), or with none (`src/host/htree.c`, `WhWinUsbPresent`). The second part is new: a WINUSB installed to start after the host, or by hand, would otherwise find the host on its controllers. Question 158.

### 3.2 Which controllers are WINUSB's

With WINUSB present, the host reads its `DisableControllers` and `DisableTbt` as WINUSB reads them (section 2), and holds a PCI function to be WINUSB's (`WhWinUsbTakes`) when it is:

- a USB host controller (class 0C03) of programming interface 00, 10, 20 or 30 whose bit of `DisableControllers` is clear;
- a USB4 host interface (0C0340), or any Intel function of class 0880, unless `DisableTbt` is set. WINUSB knows Intel's Thunderbolt host interfaces by a table of device IDs; the host does not copy it and takes every Intel function of class 0880 for one, so the error, where there is one, leaves a function to neither rather than to both. Question 159.

No hosted driver is started on a function that is WINUSB's, and the host's log names it with its class (`... is WINUSB's by its settings: <driver> not started on it`); every other function is the host's as before. A setting absent, or not a REG_DWORD, counts as not set, which leaves the controllers to WINUSB. With WINUSB absent the host takes every function, as before. Question 157.

What changes against record 0003, section 3.11: a USB host controller of a kind WINUSB's `DisableControllers` leaves out, and a USB function of another programming interface (80, unspecified; FE, a USB device), are now the host's with WINUSB present; Intel's Thunderbolt host interfaces of class 0880 were the host's and are now WINUSB's unless its `DisableTbt` is set.

### 3.3 What it does not cover

- WINUSB's `MaxPciBus`: its scan stops there, so it leaves controllers on later buses. The host does not follow it: its hot plug (`PciHotPlug`) may find later functions, and that path is not read here; a controller past `MaxPciBus` stays WINUSB's for the host.
- Settings changed while the system runs: both read them at their start, so a change holds for both from the next start of the system.
- Controllers that share ports: an EHCI controller and its UHCI or OHCI companions, and Intel's EHCI and xHCI pair whose ports WINUSB routes by its `IntelRouteToXhci` (it does so in `UsbInit` for an Intel xHCI whether or not it drives it), may be split between the two, each controller to one stack. Whether a device then reaches the stack its port is routed to is not read.
- Other functions WINUSB drives (SD card readers, I2C controllers, NVMe): no hosted driver of rdc-usb-windows is for them; the rule names USB host controllers.
- The WINUSB bridge itself is unchanged: its devices are WINUSB's as before (record 0003, question 25).

## 4. What changes, what stays

Changes: `src/host/htree.c` and `htree.h` (`WH_WINUSB`, `WhWinUsbPresent`, `WhWinUsbTakes`), `src/host/husb.c` (`WhWinUsbRead` in place of `WhUsbBridgePresent`), `src/host/hpnp.c` (the walk asks `WhWinUsbTakes`), `src/host/host.h`, `src/qa/htree_test.c`. Stays: the bridge, the walk, every function WINUSB's settings do not make its.

## 5. How it is tested

- **Host tests:** `htree_test`'s WINUSB checks: presence by the device, by a service with each `Start` value and with none, absence; each kind of controller against each bit of `DisableControllers` alone and all together; USB4 and Intel 0880 against `DisableTbt` not set, 0 and 1; functions WINUSB does not take (a device controller, an unspecified interface, another vendor's 0880, an Intel bridge). Altered copies of each rule fail the test (`docs/testing/winusb-beside-the-host.md`).
- **Guest readings, not taken:** NT 4.0 with WINUSB 1.4's `winusbnt.sys` installed and `qemu-xhci` with `usb-ehci`: with no setting both controllers are WINUSB's and the host logs each; with `DisableControllers` 8 the xHCI controller is `rdcuxhci.sys`'s and the EHCI WINUSB's, a mouse on each read through its own stack; with WINUSB's service set to `Start` 3 and not loaded, the host still leaves them. Listed for the release rounds.

## 6. Questions

157. **How the host knows which controllers WINUSB drives** (section 3.2; question 23 took (a) of its own options). (a) WINUSB's own settings read as it reads them, its rules for what it takes followed; (b) as record 0003 made it, no USB host controller while WINUSB is present; (c) a setting of the host's naming the controllers it may take. **Recommended: (a)**: either one on a controller as the maintainers' rule asks, by a setting WINUSB already has and documents, with nothing new to keep in step; (c) could give a controller to both. **Decided** under the maintainers' standing instruction: (a); delegated.
158. **A WINUSB that is installed but not loaded when the host starts** (section 3.1). (a) Present when its service is installed to start (any `Start` but 4); (b) present only when its device is there, as before. **Recommended: (a)**: the order the two start in is not the host's to know, and (b) gives a controller to both when WINUSB starts later. **Decided** under the maintainers' standing instruction: (a); delegated.
159. **Thunderbolt and USB4 host interfaces** (section 3.2). (a) Every USB4 host interface and every Intel function of class 0880 WINUSB's unless its `DisableTbt`; (b) WINUSB's table of Intel device IDs copied; (c) as before: only 0C0340, by its class. **Recommended: (a)**: it never gives one function to both, and copies no table that would have to follow WINUSB's; (c) gives Intel's Thunderbolt 3 host interfaces to both. **Decided** under the maintainers' standing instruction: (a); delegated.
