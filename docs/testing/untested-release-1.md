# Untested in release 1

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

These parts were not tried in the systems named, or not tried at all, in this release.

### Names and files

- Whether a file this package installs has the same name as a file of Windows 95 or Windows NT 3.1, 3.50, 3.51 or 4.0 was not checked.
- Unchanged WDM 1.0 drivers from outside this project were not started on Windows 95 (retail or OSR2).
- Unchanged WDM 1.0 drivers from outside this project were not started on Windows NT 3.1, 3.50, 3.51 or 4.0.

### The programs

- The Setup and Uninstall of the NT 3 edition were tried on Windows NT 3.51 only, and so was KITCHK.EXE, whose PCI diagnostic passed in each of the six targets; the package's other programs, Windows 95 and Windows NT 3.1, 3.50 and 4.0 were not tried.

### Windows 95

- Reading a hosted driver's image was tried on Windows 95 OSR2 only; a file of the system's opened, read or written by a hosted driver was not tried, and Windows 95 retail was not tried.
- A hosted USB controller driver was tried on Windows 95 OSR2 with a device, and on that system a class driver on a USB keyboard was loaded and started; using the keyboard was not tried. Removing a device, stopping or restarting it, shutdown, and Windows 95 retail with a hosted driver were not tried.
- The gateway that lets a Windows program reach a hosted driver was not tried on Windows 95.
- The class module that stands in where a system has no PORTCLS of its own was not tried on Windows 95.

### Windows 3.1 and Windows for Workgroups 3.11 (experimental)

- The driver host on Windows 3.1 and Windows for Workgroups 3.11 is experimental. It was tried in an emulator only, where test drivers and the package's USB controller driver started and the controller driver found a USB device. No driver for a USB device was tried, and nothing in this release makes a USB device usable by Windows 3.x or its programs.
- The devices a driver is given are named by lines added to `SYSTEM.INI` by hand; Setup does not write them.
- The standard Windows 3.11 was not tried. Windows 3.0 ended by itself after its drivers had started, and is not part of this release.

### Windows NT 3.1 to 4.0

- The driver host with the package's audio driver was not tried on Windows NT 3.50 or 3.51.
- The setting that lowers the version of the driver interface a hosted driver is told was tried on Windows NT 3.1, 3.50, 3.51 and 4.0, but not on Windows 95; the mark left when a start is stopped while such a driver is loading, and the setting that ignores the level, were not tried.
- Whether a USB controller is left to WINUSB when WINUSB drives it was not tried on Windows NT 3.1 to 4.0.
- The driver host was tried on Windows NT 3.1, 3.50, 3.51 and 4.0. It was not tried with a usbd.sys file taking precedence over the host's own support, with the class name and class GUID a device's INF gives, with the two USB support routines that the usbd.sys of rdc-usb-windows imports, or with the USB controller driver and bridge filter of rdc-usb-windows on Windows NT 3.1, 3.50 and 3.51; a class driver on a USB device was not tried.

### NDIS

- The NDIS 5 network driver host was not tried on Windows 95 or Windows NT 3.1 to 4.0.
- The NDIS translators (WKNDIS95.SYS for Windows 95, WKNDIS3.SYS and WKNDIS31.SYS for Windows NT 3.1 to 4.0) were not tried on any system; they are host-tested only.
- Installing the NDIS layer with Setup, adding its network adapter from the kit's NDIS folder (OEMSETUP.INF on Windows NT 3.1 to 4.0, WKNDIS95.INF on Windows 95) and removing them were not tried on any system.
