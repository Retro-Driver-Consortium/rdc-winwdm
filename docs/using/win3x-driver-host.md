# The driver host on Windows 3.1 and Windows for Workgroups 3.11 (experimental)

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The wording is a draft until the maintainers approve it (`AGENTS.md`: user-visible texts are the maintainers' wording). The host is in the first release as an experimental driver host (roadmap question 304); what was tried, and where, is in `docs/testing/vmm-win3x.md`, section 9, and `docs/testing/untested-release-1.md`.

## What it does

In 386 enhanced mode, `WINWDM.386` starts WDM drivers for PCI devices. Windows 3.x has no registry and no Configuration Manager, so the devices and their drivers are named in a section `[WINWDM]` of `SYSTEM.INI`, which `WINWDM.386` reads when Windows starts (design record 0009, section 3.4). When Windows has finished starting, `WINWDM.386` looks at the PCI devices, reads the driver files named for them from `<Windows folder>\SYSTEM`, and starts them. A driver's writes to its settings are kept until Windows ends; nothing is written back to `SYSTEM.INI`.

It does not make a USB device usable by Windows 3.x or its programs: nothing in this release connects a hosted driver to Windows 3.x's keyboard, mouse, disks or network, and no program can open a hosted driver. Setup does not write the `[WINWDM]` section. Windows 3.0 and the standard Windows 3.11 are not part of this release.

## The settings

`WINWDM.386` must be named in `[386Enh]` (`device=<folder>\WINWDM.386`). Every line of `[WINWDM]` that gives a device or a driver its settings has the name `Entry` and the form

`Entry=<key path>\<value name>=<type>:<data>`

with the type `sz` (text), `dword` (hexadecimal) or `binary` (hexadecimal bytes). A line that does not have this form is skipped, and its text is written to the debug port.

Two lines of the section are not `Entry` lines: `WdmMaxLevel=` and `NdisMaxLevel=`, which lower the WDM and NDIS versions reported (`docs/using/maximum-level.md`).

A PCI device is given a driver by two lines: its hardware key, `Enum\<hardware ID>\BUS_<bb>&DEV_<dd>&FUNC_<ff>` (bus, device and function in two hexadecimal digits), with `Driver` naming a software key; and that software key, under `System\CurrentControlSet\Services\Class`, with `NTMPDriver` naming the driver's file in `<Windows folder>\SYSTEM`. The hardware ID is tried as `PCI\VEN_xxxx&DEV_xxxx&SUBSYS_xxxxxxxx&REV_xx`, then with `SUBSYS` alone, then with `REV` alone, then as `PCI\VEN_xxxx&DEV_xxxx`. A device a driver reports (a USB controller's root hub, for instance) is given a driver the same way, its hardware key `Enum\<its device ID>`; a driver file that only such a device uses is named by `Preload\<n>\NTMPDriver`, so that it is read when Windows starts.

A file a driver imports from is read the same way, since no file is read after Windows has started: a USB class driver's `USBD.SYS` (for instance rdc-usb-windows' `rdcuusbd.sys`, copied there under that name) is put in `<Windows folder>\SYSTEM` and named by a `Preload\<n>\NTMPDriver` line of its own (`docs/using/vmm-libraries.md` names the folders it is looked for in). Nothing installs it there in this release.

For example, rdc-usb-windows' xHCI driver on a controller at bus 0, device 5, function 0, with its root hub:

```
[WINWDM]
Entry=Enum\PCI\VEN_1B36&DEV_000D\BUS_00&DEV_05&FUNC_00\Driver=sz:USB\0000
Entry=System\CurrentControlSet\Services\Class\USB\0000\NTMPDriver=sz:RDCUXHCI.SYS
Entry=Enum\USB\RDCUXHCI_ROOT_HUB\0\Driver=sz:USB\0001
Entry=System\CurrentControlSet\Services\Class\USB\0001\NTMPDriver=sz:RDCUXHCI.SYS
```

## Limits

- Only PCI devices are found; their resources are those the BIOS gave them.
- A driver that opens files, maps scattered pages of memory, or uses structured exceptions does not start, or fails where it does so (`docs/design/0022-wdm-10-surface.md`, section 4.3).
- Devices are not removed when Windows ends; drivers are told the system is shutting down.
- What `WINWDM.386` does is written to the debug port, 0E9h.
