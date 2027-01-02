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
| [0002](0002-ndis-beside-the-system.md) | NDIS 5 miniports beside each system's NDIS | replaced by 0172 | 6.1, 6.8 |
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
| [0030](0030-ndis-host-and-translators.md) | The NDIS 5 miniport host and its translators for Windows 95 and NT 3.1 to 4.0 | replaced by 0172 | 6.2, 6.3, 6.4, 6.5 |
| [0031](0031-desktop-installer-components.md) | The Explorer installer's components: WDM, and the optional NDIS layer | agreed | 7.4 |
| [0032](0032-shared-list-fragments.md) | The shared lists' fragments | agreed | none; how work is done |
| [0033](0033-stream-class-library.md) | STREAM.SYS: the stream class as a library for hosted minidrivers on Windows 95 and NT 3.1 to 4.0 | agreed, including the completion, teardown, admission and power amendments | 5.3 |
| [0034](0034-device-list-class-and-capabilities.md) | The device lists' class and capabilities: the driver host's tree and the gateway's nodes | agreed | 3.4, 4.6 |
| [0035](0035-host-at-the-system-start.md) | The driver host at the system's start: hosted images from a boot provider where no file opens, a request to host the drivers not yet hosted, a bounded wait for the tree, a boot start | agreed | 4.6 |
| [0036](0036-wpa-supplicant.md) | The WPA and WPA2 supplicant | replaced by 0172 | 6.9 (6.6, 6.8 in part) |
| [0037](0037-published-pci-functions.md) | Published PCI functions and the buses behind a walked bridge: the driver host's side of PCI hot plug on NT 3.1 to 4.0 | agreed | 4.7 |
| [0038](0038-windows-95-sleep-and-shutdown-pass.md) | APM standby and suspend on Windows 95, and a shutdown pass that ends | agreed | 3.5, 3.5-R, 4.6, 6.10-R |
| [0039](0039-wdm-120-beside-a-native-wdm.md) | WDM 1.20 beside a system's own WDM: Windows 98, 98 Second Edition, Millennium Edition and 2000 | agreed | 1.5 |
| [0040](0040-wdm-120-remaining-names.md) | WDM 1.20: the remaining names on WINWDM.386 and WDMHOST.SYS | agreed | 1.5 |
| [0041](0041-wdm-120-supplement-names.md) | WDM 1.20 supplement names: what WKW120.SYS gives on Windows 98, 98 Second Edition, Millennium Edition and 2000 | agreed | 1.5 |
| [0042](0042-wdm-120-opt-in.md) | The WDM 1.20 opt-in on Windows 95 and beside the system's own WDM on Windows 98, 98 Second Edition, Millennium Edition and 2000 | agreed | 1.5 |
| [0043](0043-ndis-51-level.md) | NDIS 5.1, the level of Windows XP, in the NDIS 5 miniport host on Windows 95 and NT 3.1 to 4.0 | replaced by 0172 | 6.10 |
| [0044](0044-ndis-51-beside-ndis-50.md) | NDIS 5.1 miniports on Windows 98, Me and 2000, beside the systems' own NDIS | replaced by 0172 | 6.10 |
| [0045](0045-msi4nt-affinity-under-the-host.md) | The processor affinity a hosted msi4nt image needs on NT 3.1 to 4.0, and the host's word for it | agreed | 4.8 |
| [0046](0046-msi4nt-helper-device.md) | The host answers the MSI4HLPR device protocol with its hosted routine resolver | agreed | 4.9 |
| [0047](0047-hosted-driver-unload.md) | Hosted driver unload after final removal | proposed | 544 to 549 |
| [0048](0048-host-shutdown-order.md) | Keep hosted storage live and notify other stacks early | agreed | 541 to 543, 550 to 551 |
| [0049](0049-hosted-winmm-wave-and-midi.md) | WinMM wave and MIDI over hosted KS filters | agreed under the maintainers' blanket decision, with independent review advising agreement | 5.4 |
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
| [0061](0061-windows-95-receive-batches.md) | Bound Windows 95 receive indications per timer firing | replaced by 0172 | 6.3-R |
| [0062](0062-nt-wizard-group-retry.md) | Retry NT wizard group creation | agreed | 0.10-R |
| [0063](0063-wdm-120-xp-standard.md) | WDM 1.20 to the XP standard | agreed | 1.8, 1.8-R |
| [0064](0064-windows-95-resource-reports.md) | Windows 95 resource reports, exact | proposed | 1.8 |
| [0065](0065-windows-95-pci-bus-data.md) | Windows 95 PCI bus data, exact | agreed | 1.8, 1.8-R |
| [0066](0066-nt-host-registry-query-and-cache-pair.md) | NT host: RtlQueryRegistryValues and the SpecifyCache pair | proposed | 1.8, 1.8-R |
| [0067](0067-nt40-uncached-contiguous-large-pages.md) | NT 4.0 uncached contiguous blocks under 4 MB pages | proposed | 1.8, 1.8-R |
| [0068](0068-nt-host-wc-uswc-mp-pae.md) | NT host SpecifyCache on WC, USWC, multiprocessor and PAE profiles | proposed | 1.8, 1.8-R |
| [0069](0069-pci-nic-hardware-names.md) | Hardware names of NDIS 5.1 miniports for PCI network adapters | replaced by 0172 | 6.14, 6.14-R |
| [0070](0070-ndis-vxd-full-table-lookup.md) | Full NDIS.VXD table lookup on Windows 98 and Me | replaced by 0172 | 6.12, 6.12-R |
| [0071](0071-kmdf-on-windows-2000.md) | KMDF 1.9 and 1.7 NDIS drivers on Windows 2000 under WinWDM | proposed; its questions decided by the recommended option under the maintainers' standing instruction (delegated) | see the record |
| [0072](0072-win95-system-file-read-eof.md) | Windows 95 system file reads at end of file | proposed; agreement pending | see the record |
| [0073](0073-win95-usbd-names.md) | Windows 95 USBD names | proposed; agreement pending | see the record |
| [0075](0075-wpa-pipe-and-service-lifecycle.md) | WPA pipe authentication and service lifecycle | replaced by 0172 | 6.9 |
| [0076](0076-wpa-legacy-random.md) | WPA random fallback on legacy Win32 | replaced by 0172 | 6.9 |
| [0077](0077-nt-common-buffer-above-16mb.md) | Early NT host common-buffer reserve | agreed | 4.6, 4.6-R |
| [0078](0078-wpa-startup-and-shutdown.md) | WPA start-up and shutdown hazards on Windows 95, 98 and Me | replaced by 0172 | 6.9 |
| [0080](0080-wkn51-cold-start-load-order.md) | Publish the NDIS.SYS table before NDIS registers its devloader | replaced by 0172 | see the record |
| [0081](0081-parent-setup-launcher.md) | The parent SETUP.EXE of the release zip | proposed | 0.11 |
| [0082](0082-wkn51-adopted-image-read.md) | Carry the adopted 9x miniport image in the PE-loader companion | replaced by 0172 | see the record |
| [0083](0083-wdm-600-on-windows-9x.md) | WDM 6.0 at the Windows 7 level (approximate) on Windows 95, 98 First Edition, 98 Second Edition and Millennium Edition | proposed; its questions decided by the recommended option under the standing instruction (delegated) | see the record |
| [0084](0084-kmdf-on-windows-9x.md) | KMDF 1.7, 1.9 and 1.11 drivers on Windows 95, 98 First Edition, 98 Second Edition and Millennium Edition under WinWDM | proposed; implemented, readings under way | see the record |
| [0085](0085-ndis-620-miniports.md) | NDIS 6.20 miniports on every system below Windows 7, over the NDIS 5 hosts | replaced by 0172 | see the record |
| [0086](0086-nt-wdm600-and-kmdf.md) | WDM 6.00 (the Windows 7 level) and KMDF 1.9 and 1.11 under WDMHOST.SYS on NT 3.1, 3.50, 3.51 and 4.0 | agreed under the maintainers' blanket decision | see the record |
| [0087](0087-wdm-600-adopted-drivers-2000-to-vista.md) | WDM 6.00 (the Windows 7 level) and KMDF 1.9 and 1.11 for adopted drivers on Windows 2000, Windows XP, Server 2003 and Windows Vista, x86 and x64 | proposed; its questions decided by the recommended option under the standing instruction (delegated) | see the record |
| [0088](0088-wdm-600-adopted-stub-implementation.md) | The loader stub for WDM 6.00 on Windows 2000, XP, Server 2003 and Vista, x86 and x64: what each system exports, the 64-bit build path, the steps | proposed; its questions decided by the recommended option under the standing instruction (delegated) | see the record |
| [0089](0089-ndis6-stubs-routes-b-c-d.md) | The NDIS 6.20 stubs: routes B, C and D of record 0085 | replaced by 0172 | see the record |
| [0090](0090-approximate-names-triage.md) | Making the approximate names exact in v1.3 | proposed | - |
| [0091](0091-windows-95-receive-through-ndis-interrupt.md) | Windows 95 receive through a virtual NDIS interrupt | replaced by 0172 | 6.3-R |
| [0092](0092-nt35-volatile-services-key.md) | NT 3.50 and 3.51: a volatile key under Services stops the next start | agreed under the maintainers' blanket decision | see the record |
| [0093](0093-windows-9x-log-file-and-trace-switch.md) | Windows 95, 98 and Me: a log file and a run-time trace switch | implemented; the automatic save is off by default | see the record |
| [0094](0094-win95-dispatch-stall-and-mappings.md) | Windows 95 dispatcher releases, stalls and I/O mappings | agreed under the maintainers' blanket decision | see the record |
| [0095](0095-wkwdfx-install-recovery.md) | Recovering a standalone WKWDFX installation | agreed under the maintainers' blanket decision | see the record |
| [0096](0096-nt31-executive-resources.md) | NT 3.1 hosted executive resources | agreed under the maintainers' blanket decision | see the record |
| [0097](0097-nt-host-audit-services.md) | NT host executive and dispatcher audit fixes | agreed under the maintainers' blanket decision | see the record |
| [0098](0098-nt-host-registry-and-native-bindings.md) | NT host registry operations and native bindings | agreed under the maintainers' blanket decision | see the record |
| [0099](0099-kmdf-111-adopted-framework.md) | KMDF 1.11 on Windows 2000, XP, Server 2003 and Vista, x86 and x64: the framework loaded by the adopted-driver stubs | agreed under the maintainers' blanket decision | see the record |
| [0100](0100-kmdf-setup-and-cabinet-reader.md) | KMDF 1.9 in DESKTOP Setup, with Microsoft's licence terms, and WKWDFX's own cabinet reader | proposed pending agreement under the maintainers' blanket decision | see the record |
| [0101](0101-own-kmdf-framework.md) | rdc-winwdm's own KMDF: own wdfldr and a framework from Microsoft's MIT WDF source, KMDF 1.9 and 1.11 clients | agreed | 6.20, 6.20-R |
| [0103](0103-nt-host-requested-user-mappings.md) | Requested user addresses for NT host locked-page mappings (class C) | agreed (recommended option, adopted as a delegated decision) | 1.3 |
| [0104](0104-i386-and-ndis-safe-mapping.md) | Intel386 interlocked operations and safe NDIS buffer mapping | agreed | 1.8, 6.10 |
| [0105](0105-nt-host-dangerous-services.md) | NT host stack, callback, power, handle and PCI services | agreed | 1.5 |
| [0106](0106-hosted-portcls-contracts.md) | Hosted PortCls dispatch, DMA and stream contracts | agreed | 1.5 |
| [0107](0107-nt-host-security-and-synch-timer.md) | NT host security services and synchronization timers | agreed under the maintainers' blanket decision | see the record |
| [0108](0108-xp-debug-print.md) | XP diagnostic formatting and startup filter masks | agreed | 1.5 |
| [0109](0109-wdm-120-98-family-exact-bindings.md) | WDM 1.20 supplement on Windows 98 First Edition, Second Edition and Me: the bindings made exact, the refusals and their reasons | agreed | - |
| [0110](0110-pci-nic-hosting-as-built.md) | PCI NIC hosting in WKNDIS.SYS as built and its NT 4.0 readings | replaced by 0172 | 6.14, 6.14-R |
| [0111](0111-inf-converter.md) | RDC INF Converter: a newer system's driver package rewritten for the running or chosen system | agreed | 7.9, 7.9-R |
| [0112](0112-pci-ndis6-miniports-route-a.md) | PCI NDIS 6 miniports under the NDIS 6 layer, route A first | replaced by 0172 | 6.22, 6.22-R |
| [0113](0113-nt-only-ndis-miniports-on-98.md) | NT-only NDIS 5 miniports on Windows 98 Second Edition and Me: hosted by WKNDIS.SYS behind an NDIS 5 translator | replaced by 0172 | - |
| [0114](0114-wpa-window-icons.md) | The icons of the Wireless networks window and the tray icon by state | replaced by 0172 | 6.9, 6.9-R |
| [0115](0115-native-wifi-through-the-ndis-6-layer.md) | Native 802.11 miniports through the NDIS 6 layer: the NDIS 5.1 802.11 face | replaced by 0172 | 6.23, 6.23-R |
| [0116](0116-kernel-cng-stand-in.md) | Kernel-mode CNG for Windows 7 drivers: the BCrypt names, served by RDCCNG.SYS | agreed under the maintainers' blanket decision, an independent review agreeing | 6.24, 6.24-R |
| [0117](0117-ndis-620-setup-choice.md) | NDIS 6.20 as a choice of Setup: route A placed and recorded, route C staged | replaced by 0172 | 6.25, 6.25-R |
| [0118](0118-pci-ndis6-miniports-route-c.md) | PCI NDIS 6 miniports on route C (XP and 2000) | replaced by 0172 | see the record |
| [0119](0119-ndis6-route-b-98-family.md) | NDIS 6.20 miniports on Windows 98 Second Edition, Me and 98 first edition: route B in the 98 family's own driver world | replaced by 0172 | 6.27, 6.27-R |
| [0120](0120-windows-95-chain-dma-and-shared-interrupts.md) | Windows 95: a chain-capable DMA provider and shared interrupts for PCI NDIS 6 miniports on route A | replaced by 0172 | 6.28, 6.28-R |
| [0121](0121-route-c-x64-carrier.md) | Route C on Windows XP x64 and Server 2003 x64: the vendor image inside a carrier the system loads, with an [unwind version 2 finding](0121-route-c-x64-carrier.md#8-amendment-version-2-unwind-information-in-route-c) | replaced by 0172 | 6.29, 6.29-R |
| [0122](0122-native-wifi-on-every-system.md) | Native Wi-Fi on every supported system: the 802.11 face on every route, the Wi-Fi client of each system, Intel PCIe Wi-Fi | replaced by 0172 | 6.30, 6.30-R |
| [0123](0123-windows-95-own-kmdf-route.md) | Windows 95: the own KMDF pair on WINWDM.386's loader, for route A USB NDIS 6 miniports | agreed (questions 986 and 987 with the maintainers) | 6.32, 6.32-R |
| [0124](0124-module-list-reading.md) | Reading the system's module list on every NT: the size from a buffer that holds the count, bounded re-reads (issue 0009) | agreed | - |
| [0125](0125-windows-95-sends-done-when-copied.md) | Windows 95: each send completed to the system once the host holds its copy (the 8000-byte ping loss of route A) | replaced by 0172 | 6.33, 6.33-R |
| [0126](0126-wpa-native-client-windows.md) | The Wi-Fi client windows below XP: a new-shell client and a Program Manager client | replaced by 0172 | - |
| [0127](0127-kmdf-111-x64-carriers.md) | KMDF 1.11 on Windows XP x64 and Server 2003 x64: the framework and its clients in carriers with a translated unwind table | agreed | 6.35, 6.35-R |
| [0128](0128-ndis6-route-b-98-first-edition.md) | NDIS 6.20 miniports on Windows 98 first edition: the first edition step of route B | replaced by 0172 | 6.36, 6.36-R |
| [0129](0129-wkn51r-mdl-buffers.md) | NT-form NDIS buffers in the routed Windows 98 SE and Me stub | replaced by 0172 | - |
| [0130](0130-open-association-auth-omitted.md) | Open association with an omitted authentication algorithm | replaced by 0172 | - |
| [0132](0132-windows-95-child-start-registration.md) | Queue Windows 95 child START during driver registration | agreed | - |
| [0133](0133-count-rtm-wpa-timing-deltas.md) | Count WPA timing deltas across both delays on Windows 95 RTM | replaced by 0172 | - |
| [0134](0134-route-b-tagged-allocation-reserve.md) | Route B tagged allocation reserve capacity | replaced by 0172 | - |
| [0135](0135-route-b-automatic-adoption.md) | Automatic Route B adoption on Windows 98 SE and Me | replaced by 0172 | - |
| [0136](0136-route-b-firmware-filenames.md) | Route B native firmware filenames | replaced by 0172 | - |
| [0137](0137-exact-system-thread-waits-98.md) | Exact system-thread waits on Windows 98 Second Edition and Me | agreed | - |
| [0138](0138-wkn51r-intel4965-ndis5-additions.md) | WKN51R additions for the Intel 4965AGN NDIS 5 miniport | replaced by 0172 | see the record |
| [0140](0140-common-event-log.md) | Common event log | agreed | - |
| [0141](0141-native-wifi-scan-completion.md) | Native Wi-Fi scan completion | replaced by 0172 | - |
| [0142](0142-rtl8157-usb-and-receive.md) | RTL8157 USB transfer size and Windows 98 SE receive ownership | replaced by 0172 | - |
| [0143](0143-no-scan-while-connected.md) | Native Wi-Fi scans while connected | replaced by 0172 | - |
| [0144](0144-ndis6-failed-initialize-rundown.md) | NDIS 6 timer and work-item rundown after failed initialize | replaced by 0172 | - |
| [0145](0145-shipped-log-collector.md) | Shipped log collector | agreed | - |
| [0146](0146-setup-own-kmdf-98-cold-payload.md) | Setup stages the own KMDF cold payload on Windows 98 SE and Me | agreed | - |
| [0148](0148-converter-ndis5-nt-form-on-98.md) | NT-form NDIS 5 miniports on Windows 98 SE and Me through the INF Converter and Have Disk | replaced by 0172 | - |
| [0149](0149-ndis6-shared-memory-async.md) | NdisMAllocateSharedMemoryAsync for NDIS 6 miniports on routes A, B and C | replaced by 0172 | - |
| [0150](0150-route-b-vendor-thread-joins-98.md) | Route B vendor system threads and their joins on Windows 98 Second Edition and Me | replaced by 0172 | 6.27 |
| [0151](0151-windows-95-ndis-time-stub.md) | NdisGetCurrentSystemTime for native Windows 95 NDIS miniports | replaced by 0172 | - |
| [0152](0152-wkwpa-window-opening.md) | Opening the Wireless Networks window | replaced by 0172 | - |
| [0153](0153-release-kit-by-windows-level.md) | The release kit by Windows level | agreed | 7.18 |
| [0158](0158-route-b-98se-files-before-init-complete.md) | Route B on Windows 98 Second Edition and Me: the vendor's file maps before Init_Complete | replaced by 0172 | - |
| [0159](0159-inf-converter-9x-source-disks-catalog.md) | RDC INF Converter for Windows 95, 98 and Me: source disk entries, the catalog line and NT copy flags | agreed | 7.17 |
| [0160](0160-ndis6-null-message-interrupt-toggles.md) | The NDIS 6 layer accepts NULL message-interrupt disable and enable handlers | replaced by 0172 | - |
| [0161](0161-asd-skipped-tcpip-start-98se.md) | A TCP/IP start skipped by Automatic Skip Driver on Windows 98 Second Edition, and Adopt clearing the mark | replaced by 0172 | - |
| [0165](0165-intel-ac-8260-on-98-se.md) | Intel Wireless-AC 8260 and 8265 on NT 4.0 (route A, Windows 95 pending the 8260 guest reading), 98 SE and Me (route B), and 2000, XP and Server 2003 x86 (route C, XP x64 and Server 2003 x64 held pending the unwind reading) | replaced by 0172 | - |
| [0170](0170-info-on-every-system.md) | RDC WinWDM Info on every system the kit installs on | agreed as revised (independent review of the four-tab revision, with its findings addressed); implemented on `wt/infoall`; [guest readings partly recorded](../testing/info-every-system-readings.md) | - |
| [0171](0171-wdm-kernel-names-95.md) | Windows 95 WDM kernel names | proposed | - |
| [0156](0156-route-b-requests-answered-at-shutdown-98.md) | Route B on Windows 98 Second Edition and Me: requests answered at once after CONFIG_PRESHUTDOWN | replaced by 0172 | 7.14 |
| [0163](0163-ndis6-repeat-registration.md) | Repeat NDIS 6 registration attributes during initialize | replaced by 0172 | - |
| [0172](0172-wdm-and-kmdf-only.md) | rdc-winwdm keeps only WDM and KMDF: networking and the supplicant removed | agreed | - |
| [0173](0173-native-kmdf-removal-pass.md) | Retire native KMDF services in one removal pass | agreed | - |
| [0174](0174-w95-pci-functions-behind-bridges.md) | Windows 95: hosted drivers of PCI functions behind a bridge | agreed under the maintainers' blanket decision, an independent review agreeing; host-tested and read on QEMU (issue 0032) | - |
| [0175](0175-kmdf-starts-refused-before-ifsmgr-98.md) | Windows 98 Second Edition and Me: a KMDF driver refused before IFSMgr is ready is started at Init_Complete | agreed as revised (independent reviews of the design and its implementation, their findings written in); implemented on `wt/kmdffix` | - |
| [0176](0176-child-properties-after-publication.md) | Refresh child properties after CONFIGMG publication, with one Setup_DevNode retry | agreed | - |
| [0177](0177-upgrade-in-place.md) | Setup installs over the previous public kit in place, 1.7 over 1.5 and 1.6 | agreed | - |
| [0178](0178-wdmhda-below-98.md) | An unchanged HD Audio PortCls driver below Windows 98: WDMHDA on Windows 95 and NT 3.1 to 4.0 | agreed | 7.23 |
| [0179](0179-own-kmdf-98-first-edition.md) | The own KMDF route on Windows 98 First Edition | agreed under the maintainers' blanket decision, an independent review agreeing | - |
| [0180](0180-microsoft-kmdf-pair-ends-on-9x.md) | Microsoft's KMDF pair is no longer used on Windows 95, 98 and Me | agreed under the maintainers' blanket decision | see the record |
| [0181](0181-software-mixer-and-volume-control.md) | A software mixer and a mixer driver for hosted WinMM on Windows 95 and NT 3.1 to 4.0 | proposed | - |
| [0183](0183-floating-point-and-timer-resolution-nt3.md) | NT 3.1 to 3.51: the floating-point state saved under the kernel's lazy switching; the timer resolution set on NT 3.5 to 4.0 | agreed under the maintainers' blanket decision, an independent review agreeing | - |
| [0184](0184-floating-point-and-timer-resolution-95.md) | Windows 95: the floating-point state at DISPATCH_LEVEL; the timer resolution through VTD | agreed under the maintainers' blanket decision, an independent review agreeing | 1.20 |
| [0185](0185-wdm-robustness-gaps.md) | Five robustness gaps of the WDM 1.0 surface: idle detection, object types and raises on NT 3.x, hardware profile notifications and physical views on Windows 95 | agreed under the maintainers' blanket decision, an independent review agreeing | 1.22 |
| [0186](0186-windows-95-file-open-options.md) | Windows 95: the file-open options of a file of the system's | agreed under the maintainers' blanket decision, an independent review agreeing | - |
| [0187](0187-windows-95-paging-names-served.md) | Windows 95: the image paging names served | agreed under the maintainers' blanket decision, an independent review agreeing | - |
| [0188](0188-host-addreg-noclobber-and-driver-key-query.md) | NT 3.1 to 4.0: the values an INF marks no-clobber kept across the host's replay, and a request for a node's driver key | agreed under the maintainers' blanket decision, an independent review agreeing | 4.11, 4.12 |
| [0189](0189-nt-driver-key-name.md) | NT 3.1 to 4.0: `DevicePropertyDriverKeyName` of a PCI function is the key its values are kept under | agreed | 4.10 |
| [0190](0190-host-before-keyboard-and-pointer-classes.md) | NT 3.1 to 4.0: the driver host started before the keyboard and pointer class drivers wherever the kit is set up | agreed under the maintainers' blanket decision, an independent review agreeing | 4.13 |
| [0191](0191-exact-thread-waits-98-evidence.md) | What exact system-thread waits on Windows 98 First Edition, Second Edition and Me still need | proposed | 1.16 |
| [0192](0192-wdm-600-names-in-use-nt.md) | WDM 6.00 names that drivers use, exact on NT 3.1 to 4.0 | agreed under the maintainers' blanket decision, an independent review agreeing | 1.10 |
| [0194](0194-last-four-wdm-names-in-use-nt.md) | The last four WDM names in use, exact on NT 3.1 to 4.0 | agreed under the maintainers' blanket decision, an independent review agreeing | 1.10 |
| [0197](0197-install-and-uninstall-drivers.md) | Install and uninstall drivers from RDC WinWDM Info and RDC INF Converter | accepted, its texts drafts | 7.11, 7.24 |
| [0199](0199-silence-past-outstanding-data.md) | Hosted PortCls cyclic buffers: the underrun silence gives way to data that comes in time | agreed under the maintainers' blanket decision, an independent review agreeing | - |
| [0200](0200-driver-mutexes-on-nt-31.md) | A hosted driver's kernel mutexes on NT 3.1 | agreed under the maintainers' blanket decision, an independent review agreeing | 1.25 |
| [0201](0201-nt3-setup-registers-the-driver-host.md) | The Program Manager wizard installs the driver host | agreed | 1.8 |
| [0202](0202-one-command-removes-a-hosted-sound-driver.md) | NT 3.1 to 4.0: one HOSTCTL command that removes a hosted sound driver | proposed | - |
| [0203](0203-the-host-started-by-a-program-of-its-own.md) | NT 3.1 to 4.0: the demand-start driver host started by a program of its own | agreed under the maintainers' blanket decision, an independent review agreeing | - |
| [0204](0204-kernel-stack-for-registry-writes.md) | Kernel stack for the host's registry writes | agreed under the maintainers' blanket decision, an independent review agreeing | - |
| [0211](0211-driver-import-lists.md) | The lists of driver imports, and a hosted direct transfer's MDL | agreed under the maintainers' blanket decision, an independent review agreeing | - |
| [0212](0212-small-differences-from-wdm-10.md) | Small differences from WDM 1.0 that third-party drivers meet | agreed under the maintainers' blanket decision, an independent review agreeing | - |
| [0213](0213-wmilib-where-the-system-has-none.md) | WMILIB.SYS where the system has none | agreed under the maintainers' blanket decision, an independent review agreeing | - |
| [0216](0216-makers-serial-port-on-nt.md) | A maker's USB serial driver gets its port and its COM name (NT 3.1 to 4.0) | approved | - |
| [0218](0218-small-wdm-600-names-nt.md) | The small WDM 6.00 names, exact on NT 3.1 to 4.0 | decided | - |
| [0219](0219-converter-beside-setup.md) | RDC INF Converter beside Setup, not inside it | approved | - |
| [0220](0220-setup-as-a-redistributable.md) | RDC WinWDM as a redistributable | approved | - |
| [0221](0221-wininit-read-beside-other-programs.md) | Setup reads WININIT.INI beside other programs | in 1.11.0.0 | - |
