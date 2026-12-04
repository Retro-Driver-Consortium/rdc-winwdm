# Design records

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

One numbered record per design, written and agreed before its code (`AGENTS.md`, "How work is done"). The records are agreed under the maintainers' blanket decision (maintainers: "Existing and future"), which covers this repository (maintainers: "Yes, covers rdc-winwdm (Recommended)") (roadmap question 11), once an independent review agrees them; until then each is proposed, and its status line says which.

## What a record contains

- **A number and a title,** `NNNN-short-name.md`, numbered in the order the records are opened; a number is never reused.
- **Its status:** proposed, agreed, or replaced (by which record). A record changes nothing until it is agreed.
- **What it is:** the roadmap task it answers, and what it decides or proposes.
- **What it rests on:** the decisions it follows (`docs/roadmap.md`, "Decided"), the records it builds on, and the sources it read, each named by version and commit or by file and SHA-256. What was not read is called not read.
- **The design:** for each point, what exists, what is asked, and what is proposed. Options are listed where the choice is the maintainers', and the record's proposal is marked as a proposal.
- **What changes, what stays, and how it will be tested,** with the readings named as on an emulator or on a machine.
- **The open points and the questions for the maintainers,** each also a numbered question of `docs/roadmap.md`.

A record carries no date, copies no code of another project, names no review tool, reviewer or review round and no development machine, and states no legal conclusion (`AGENTS.md`).

## The records

| Record | Title | Status | Roadmap task |
|---|---|---|---|
| [0001](0001-winwdm-as-found.md) | WINWDM as found | agreed | 0.2 |
| [0002](0002-ndis-beside-the-system.md) | NDIS 5 miniports beside each system's NDIS | agreed (its decisions the maintainers') | 6.1, 6.8 |
| [0003](0003-wdmhost-bus-drivers.md) | WDMHOST.SYS as the host of bus drivers on NT 3.1 to 4.0 | agreed | 4.4, 4.5, 4.6 |
| [0004](0004-vmm-stage-2.md) | The VMM backend's second stage: WDM driver binaries on Windows 95 | agreed, including the resident devloader amendment | 3.2 |
| [0005](0005-wdm-110-surface.md) | The WDM 1.10 import surface on both backends | agreed | 1.4 |
| [0006](0006-reported-levels.md) | The WDM and NDIS levels WINWDM reports, and an override of them | agreed, including the ceiling in section 13; NT implementation and readings in section 12 | 1.6 |
| [0007](0007-vmm-structured-exceptions.md) | Structured exceptions in hosted drivers on the VMM backend | agreed | 1.4 |
| [0008](0008-vmm-file-services.md) | Files for hosted drivers on Windows 95 | agreed | 1.3, 1.4 |
| [0009](0009-vmm-windows-3x.md) | The VMM backend on Windows 3.0, 3.1 and Windows for Workgroups 3.11 | agreed (its merge condition the maintainers', question 107) | 2.2, 2.3 |
| [0020](0020-vmm-module-lookup.md) | Libraries for hosted drivers: WINWDM.386 finding a module by name | agreed | 1.4, 3.2 |
| [0021](0021-file-worker-at-kernel32.md) | The file worker made once the Win32 kernel is up | proposed | 1.3 |
| [0022](0022-wdm-10-surface.md) | The WDM 1.0 surface, and each backend's coverage of it | agreed | 1.1, 1.2 |
| [0023](0023-programs-without-the-open-watcom-runtime.md) | The Win16 and Win32 programs without Open Watcom's runtime | proposed | 0.10 |
| [0024](0024-usbd-file-before-table.md) | usbd.sys from a file before the host's own table, on both backends | agreed | 3.2, 4.6 |
| [0025](0025-vmm-stage-2-names.md) | The second stage's names beyond WDM 1.0: what Windows 98 Second Edition gives, in task 3.2's groups | proposed | 3.2 |
| [0026](0026-winusb-beside-the-host.md) | WINUSB's NT driver beside the driver host: one controller, one stack | agreed | 4.4 |
| [0027](0027-no-distribution-floppy.md) | No distribution floppy: the release is plain files to copy | agreed | 0.7 |
| [0028](0028-kernel-images-with-msvc.md) | The kernel images built with MSVC 6.0 and the DDKs | agreed | 0.4, 0.7 |
| [0029](0029-vmm-win32-gateway.md) | The gateway: Win32 programs reaching hosted drivers on Windows 95 | agreed (questions 181, 182, 187 and 188 the maintainers') | 3.4 |
| [0030](0030-ndis-host-and-translators.md) | The NDIS 5 miniport host and its translators for Windows 95 and NT 3.1 to 4.0 | agreed | 6.2, 6.3, 6.4, 6.5 |
| [0031](0031-desktop-installer-components.md) | The Explorer installer's components: WDM, and the optional NDIS layer | agreed | 7.4 |
| [0032](0032-shared-list-fragments.md) | The shared lists' fragments | agreed | none; how work is done |
| [0033](0033-stream-class-library.md) | STREAM.SYS: the stream class as a library for hosted minidrivers on Windows 95 and NT 3.1 to 4.0 | agreed, including the completion, teardown, admission and power amendments | 5.3 |
| [0034](0034-device-list-class-and-capabilities.md) | The device lists' class and capabilities: the driver host's tree and the gateway's nodes | agreed | 3.4, 4.6 |
| [0035](0035-host-at-the-system-start.md) | The driver host at the system's start: hosted images from a boot provider where no file opens, a request to host the drivers not yet hosted, a bounded wait for the tree, a boot start | agreed | 4.6 |
| [0036](0036-wpa-supplicant.md) | The WPA and WPA2 supplicant | agreed | 6.9 (6.6, 6.8 in part) |
| [0037](0037-published-pci-functions.md) | Published PCI functions and the buses behind a walked bridge: the driver host's side of PCI hot plug on NT 3.1 to 4.0 | agreed | 4.7 |
| [0038](0038-windows-95-sleep-and-shutdown-pass.md) | APM standby and suspend on Windows 95, and a shutdown pass that ends | agreed | 3.5, 3.5-R, 4.6, 6.10-R |
| [0039](0039-wdm-120-beside-a-native-wdm.md) | WDM 1.20 beside a system's own WDM: Windows 98, 98 Second Edition, Millennium Edition and 2000 | agreed | 1.5 |
| [0040](0040-wdm-120-remaining-names.md) | WDM 1.20: the remaining names on WINWDM.386 and WDMHOST.SYS | agreed | 1.5 |
| [0041](0041-wdm-120-supplement-names.md) | WDM 1.20 supplement names: what WKW120.SYS gives on Windows 98, 98 Second Edition, Millennium Edition and 2000 | agreed | 1.5 |
| [0042](0042-wdm-120-opt-in.md) | The WDM 1.20 opt-in on Windows 95 and beside the system's own WDM on Windows 98, 98 Second Edition, Millennium Edition and 2000 | agreed | 1.5 |
| [0043](0043-ndis-51-level.md) | NDIS 5.1, the level of Windows XP, in the NDIS 5 miniport host on Windows 95 and NT 3.1 to 4.0 | agreed | 6.10 |
| [0044](0044-ndis-51-beside-ndis-50.md) | NDIS 5.1 miniports on Windows 98, Me and 2000, beside the systems' own NDIS | agreed | 6.10 |
| [0045](0045-msi4nt-affinity-under-the-host.md) | The processor affinity a hosted msi4nt image needs on NT 3.1 to 4.0, and the host's word for it | agreed | 4.8 |
| [0046](0046-msi4nt-helper-device.md) | The host answers the MSI4HLPR device protocol with its hosted routine resolver | agreed | 4.9 |
| [0047](0047-hosted-driver-unload.md) | Hosted driver unload after final removal | proposed | 544 to 549 |
| [0048](0048-host-shutdown-order.md) | Keep hosted storage live and notify other stacks early | agreed | 541 to 543, 550 to 551 |
| [0049](0049-hosted-winmm-wave-and-midi.md) | WinMM wave and MIDI over hosted KS filters | proposed | 5.4 |
| [0050](0050-avstream.md) | AVStream for XP capture minidrivers | agreed | 5.5 |
| [0051](0051-vmm-device-filters.md) | Windows 95 hosted WDM device filters | agreed | 3.3-R |
| [0052](0052-dispatcher-zeroed-objects.md) | Dispatcher objects in zeroed memory | agreed | 3.3-R |
| [0053](0053-gateway-stream-pins.md) | Stream pins through the Windows 95 gateway | agreed | 5.3-R |
| [0054](0054-nt-wizard-add-remove-programs.md) | Add/Remove Programs entry for the NT wizard | agreed | 0.10-R |
| [0055](0055-hosted-zwloaddriver.md) | Native driver loading from hosted images | agreed | none; a storage front-end fix in rdc-usb-function-drivers |
| [0056](0056-host-controller-inventory.md) | Hosted PCI USB controller inventory | agreed | 4.10 |
| [0057](0057-async-start-problem.md) | Report deferred CONFIG_START failures to CONFIGMG | proposed | none |
| [0058](0058-avstream-pin-stop-on-close.md) | Stop AVStream pins during close | agreed | 5.5-R |
| [0059](0059-hosted-child-publication.md) | Enumerate hosted children through CONFIGMG | proposed | none; storage guest reading is task 5.3-R in rdc-usb-function-drivers |
| [0060](0060-nt3-wizard-import-variants.md) | Import lists for the NT 3.x wizard builds | agreed | 0.4 |
| [0061](0061-windows-95-receive-batches.md) | Bound Windows 95 receive indications per timer firing | agreed | 6.3-R |
| [0062](0062-nt-wizard-group-retry.md) | Retry NT wizard group creation | agreed | 0.10-R |
| [0063](0063-wdm-120-xp-standard.md) | WDM 1.20 to the XP standard | agreed | 1.8, 1.8-R |
| [0064](0064-windows-95-resource-reports.md) | Windows 95 resource reports, exact | proposed | 1.8 |
| [0065](0065-windows-95-pci-bus-data.md) | Windows 95 PCI bus data, exact | agreed | 1.8, 1.8-R |
| [0066](0066-nt-host-registry-query-and-cache-pair.md) | NT host: RtlQueryRegistryValues and the SpecifyCache pair | proposed | 1.8, 1.8-R |
| [0067](0067-nt40-uncached-contiguous-large-pages.md) | NT 4.0 uncached contiguous blocks under 4 MB pages | proposed | 1.8, 1.8-R |
| [0068](0068-nt-host-wc-uswc-mp-pae.md) | NT host SpecifyCache on WC, USWC, multiprocessor and PAE profiles | proposed | 1.8, 1.8-R |
| [0069](0069-pci-nic-hardware-names.md) | Hardware names of NDIS 5.1 miniports for PCI network adapters | proposed | 6.14, 6.14-R |
| [0070](0070-ndis-vxd-full-table-lookup.md) | Full NDIS.VXD table lookup on Windows 98 and Me | proposed | 6.12, 6.12-R |
| [0075](0075-wpa-pipe-and-service-lifecycle.md) | WPA pipe authentication and service lifecycle | agreed | 6.9 |
| [0076](0076-wpa-legacy-random.md) | WPA random fallback on legacy Win32 | agreed | 6.9 |
| [0077](0077-nt-common-buffer-above-16mb.md) | Early NT host common-buffer reserve | agreed | 4.6, 4.6-R |
| [0078](0078-wpa-startup-and-shutdown.md) | WPA start-up and shutdown hazards on Windows 95, 98 and Me | agreed | 6.9 |
| [0081](0081-parent-setup-launcher.md) | The parent SETUP.EXE of the release zip | proposed | 0.11 |
