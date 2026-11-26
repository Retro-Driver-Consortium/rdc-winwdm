# The imported tree's readings of the class modules, as they stand

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Roadmap task 5.2: what the imported tree, WINWDM 1.1-pre, records of its three optional class modules, `PORTCLS.SYS`, `KS.SYS` and `USBD.SYS`, brought here from `src/qa/RESULTS.md`, the results moved out of `README.md` ([readme-results.md](readme-results.md)) and the evidence under `src/qa/evidence/` as they stand. Nothing here was run again: each line says what those files say was read, and names its evidence. Every guest reading is on QEMU: `src/qa/RESULTS.md` says so of its tests, and so does each evidence file that records a guest. Where the record gives a count of runs the line repeats it, and where it gives none the reading is not known to be more than single. The First Edition class comparison in section 3 is a comparison of files, not a guest run. Host-only: a record of records, nothing a guest shows.

The driver host's PortCls and KS, which Phase 5's aim also names, were read through the hosted audio drivers; those lines are in [nt-imported-readings.md](nt-imported-readings.md), section 2.

## 1. PORTCLS.SYS

As `README.md`, "PortCls on native NT", gives it: the optional x86 driver `bin/AUDIO/PORTCLS.SYS` provides `PcGetTimeInterval`, `PcNewInterruptSync`, `PcNewResourceList` and `PcNewResourceSublist`; the resource objects copy raw and translated descriptors, preserve their association and support bounded sublists (design record 0001, section 3.2: `portcls.c` and `portcls_resources.c`, interrupt sync and resource lists).

`src/qa/RESULTS.md`, "Native PortCls interrupts": the standalone provider and a separate client SYS (`WKPCINT.SYS`) loaded through the native Service Control Manager on all four Microsoft NT guests, on QEMU 10.0.13 with TCG and QEMU's EDU device 1234:11e8 in slot 5, and each guest passed.

| What was read | NT 3.1 | NT 3.50 SP3 (build 807) | NT 3.51 (build 1057) | NT 4.0 (build 1381) | Evidence |
|---|---|---|---|---|---|
| The provider and its client started and stopped with the native Service Control Manager; `PASS` | read | read | read | read | `nt-portcls-interrupt.txt` |
| `PcNewResourceList` copied paired bus-relative and system resources, and the test overwrote the original descriptors; `PcNewResourceSublist` copied entries in a new order and kept the raw port of a translated memory descriptor; counts, interface references, an invalid index, capacity and parent release checked | read | read | read | read | the same file |
| `PcNewInterruptSync` dispatched Normal, All and Repeat on the EDU line; `PcGetTimeInterval` measured native 100 ns time | read | read | read | read | the same file |
| The interrupt: firmware line 10 (0x0A) on all four; NT 3.50 and 4.0's PCI HAL reported line 0x0A and NT 3.51's 0x14; the translated vector 0x3A on NT 3.1, 3.50 and 4.0 and 0x51 on NT 3.51; the three ISR orders 0x12, 0x123 and 0x123; two interrupts acknowledged | read | read | read | read | the same file |
| The common-buffer DMA check on the same device: 4,096 bytes each way, FNV-1a 0x103909C5, no mismatched byte | read | read | read | read | the same file |

The files read: `PORTCLS.SYS` SHA-256 `1be108c9de28f135f39b08661ddd24de4c700206764feb59081bd2a15a1fe399` and `WKPCINT.SYS` `a21a54caf9fd07207bc7c526916bd9c7413c4e2df691379b6b4f6d7c16e0c289` (`nt-portcls-interrupt.txt`).

`src/qa/RESULTS.md`, "Independent WDM driver binaries", reads the module from the other side, what a driver finds missing. Microsoft's unchanged `ICHAUD.SYS` 4.90.2509.1 imports eleven PortCls routines. The four stock NT guests' system and driver folders held no `PORTCLS.SYS` (`ich-audio-nt.txt`), and its native start failed with Windows error 193 on NT 3.1, 127 on NT 3.50 and 3.51, and 317 (NTSTATUS 0xC0000034) on NT 4.0. The separate NT 4.0 run with the optional PortCls provider stopped at its missing `PcRegisterSubdevice` export (`nt4-portcls-ichaud.png`). On the VMM backend the same driver was refused on Windows 95 and Windows 98 with all eleven of its `portcls.sys` imports missing, and `ES1370MP.SYS` with 31 names missing, 13 of them `portcls.sys` names (`vmm-pe-loader-readings.md`, section 2).

## 2. KS.SYS

As `README.md`, "Kernel Streaming on native NT", gives it: the optional x86 module `bin/AUDIO/KS.SYS` implements seven static pin queries through `KsPinPropertyHandler` and three topology queries through `KsTopologyPropertyHandler`; `KsPinDataIntersection` matches a caller's ordered data ranges to the selected pin descriptor and calls the minidriver's x86 callback; `KsCreatePin` and `KsValidateConnectRequest` open a pin relative to a filter and validate the interface, medium, communication type and format. Attribute lists, localized names and dynamic pin queries remain unsupported (design record 0001, section 3.2: `ks_property.c`, `ks_connect.c` and `ks_intersection.c`).

`src/qa/RESULTS.md`, "Native Kernel Streaming properties and format negotiation": an independent x86 SYS (`WKKS.SYS`, importing five functions from `KS.SYS`) opened the native QA filter from Win32 on each of the four NT systems, on QEMU 10.0.13.

| What was read | NT 3.1 | NT 3.50 SP3 (build 807) | NT 3.51 (build 1057) | NT 4.0 (build 1381) | Evidence |
|---|---|---|---|---|---|
| The provider and its client started, the native QA filter was opened from Win32 and a pin round trip returned no error; `PASS` | read | read | read | read | `nt-ks-properties.txt` |
| Seven pin properties (pin count, dataflow, communication, category, interface, medium) and three topology queries (categories, node types, directed connections) | read | read | read | read | the same file |
| Extended data ranges: length query, eight-byte alignment, zero padding and short buffer; empty descriptors, an invalid pin, oversized and unsupported ranges, and ownership of completion | read | read | read | read | the same file |
| `KsPinDataIntersection`: ordered PCM ranges, 48,000 Hz 16-bit stereo and the separately linked minidriver's callback ABI; wildcards, a size query, a short buffer, no match and invalid packed input | read | read | read | read | the same file |
| `KsCreatePin`: real relative `IRP_MJ_CREATE` requests; 44.1 kHz and an invalid pin ID refused; two creates returned separate native render and capture handles; `KsValidateConnectRequest` returned a pool-owned copy of the negotiated format | read | read | read | read | the same file |
| A write while stopped, then `ACQUIRE`, `PAUSE` and `RUN`; `IOCTL_KS_WRITE_STREAM` and `IOCTL_KS_READ_STREAM`; 512 PCM bytes matched through the filter's software loopback, whose packet dispatch accepts kernel-mode callers | read | read | read | read | the same file |

The files read: `KS.SYS` SHA-256 `c6b4500848cd477e8588b0598d0d7cda5b7206f558544afc0e4b55950781f4b9` and `WKKS.SYS` `828268b26dd17e2ed09a21d76fbb7fe19c0428d87dd1ae24d706c3d66e998379` (`nt-ks-properties.txt`). `src/qa/RESULTS.md` adds that the NT 3.1 kernel has no public `memset` export, so the two images carry their own memory fill.

## 3. The modules against Windows 98 First Edition's class files

Host-only, a comparison of files: `win98fe-class-coverage.txt`, "Comparison against the original Windows 98 First Edition installation cabinets, build 4.10.1998", which `src/qa/RESULTS.md` cites as the "Original First Edition class inventory". The file notes that symbols from the installed development kit are x86 NT test providers, not installed over the Win9x system files; that the First Edition reference describes that release only; and that export counts are not a WDM conformance percentage.

- Native First Edition `KS.SYS` (41,728 bytes, SHA-256 `ee3656eed9045f0aa7b6de402e0c180922265f12be2342e7379e042e976fdb3b`) has 101 named exports; WINWDM provides 5 of them: `KsCreatePin`, `KsPinDataIntersection`, `KsPinPropertyHandler`, `KsTopologyPropertyHandler` and `KsValidateConnectRequest`.
- Native First Edition `PORTCLS.SYS` (106,928 bytes, SHA-256 `255e3ffba8704391078572cc099b56639e3e30e88b396b7dcedaea28154c0809`) has 39 named exports; WINWDM provides 4 of them: `PcGetTimeInterval`, `PcNewInterruptSync`, `PcNewResourceList` and `PcNewResourceSublist`.
- Native First Edition `PORTCLS.SYS` imports 29 names from `KS.SYS`; 25 of them lack a WINWDM KS export, listed in the file.

`README.md`'s result, moved to `readme-results.md` word for word, states the same comparison in one sentence: "The original First Edition KS module exports 101 names. Its PortCls module imports 29, of which the current KS provider supplies four."

## 4. USBD.SYS

As `README.md`, "Native USB descriptor helpers", gives it: `bin/USB/USBD.SYS` is an experimental x86 NT module for parsing USB configuration descriptors and constructing select-configuration requests; Setup leaves it in the optional USB directory of the distribution (design record 0001, section 3.2: `usbd_legacy.c`).

The imported records name no run of `USBD.SYS` itself in a guest and no host test of it. `README.md`'s result, moved to `readme-results.md` word for word, says: "Its build and export names have been checked. Live hardware transfers through this module are unverified." The evidence files name no build or export check of this module; the clean-build sentence in `src/qa/RESULTS.md`, "Host and build checks", says the twelve target kernel images, "the two optional native class modules" and both SDK archives reproduced byte for byte, and that the PortCls and KS clients did too, without naming `USBD.SYS` or the two modules themselves.

The readings that reach the module's routines are through the driver host's own table. In `host-usb-urb.txt` the test driver `WKUSBT.SYS` (`src/qa/usb_test_drv.c`) "imports USBD.SYS (`USBD_ParseConfigurationDescriptorEx`, `USBD_CreateConfigurationRequestEx`) from the host"; on NT 4.0 with QEMU's xhci, a `usb-bulkperf` device and WINUSB's client interface version 3, the run passed all 14 checks (`readme-results.md` says so too). Its notes say that the first run failed `RESET_PIPE` until QEMU's device model answered `CLEAR_FEATURE(ENDPOINT_HALT)`, that one output label was wrong (the run made two 4,096-byte reads and four of 512, 10,240 bytes in all), that the cancel path was built but not exercised because the model answered the 64 KB read at once, and that with that interface version isochronous URBs are not translated. A second file, `host-usb-iso.txt`, reads the same client on NT 4.0 with WINUSB's client interface version 4 and a `usb-audio` device: 125 isochronous OUT URBs of 16 packets (2,000 ms of a 1 kHz sine), all 125 completed with no packet error, and QEMU's recording held the 1 kHz tone for 1.98 s at 81.9 dB SNR with no glitch. The host builds these routines from the class modules' own source (`docs/design/0001-winwdm-as-found.md`, section 3.3: "It reuses the class modules' sources (`HOST_REUSED`)"); the evidence does not load the standalone `USBD.SYS`.

The Windows 98 First Edition USB reading is of Microsoft's module, not this one: `win98fe-usb-native.txt` identifies the guest's installed `USBD.SYS` as First Edition's own, matching BASE5.CAB, SHA-256 `25e843c95221cf5a6a464f2373e7f99f7164a1a451e2e1ee670ff81e1a4a9c59`; `src/qa/RESULTS.md` records that the First Edition guest used its original USB.INF, NTKERN, UHCD, USBD and USBHUB with WINWDM 6.0 loaded.

## 5. What is not read

- The standalone `USBD.SYS`: the imported records name no guest run and no host test of it; the result moved out of `README.md` ([readme-results.md](readme-results.md)) calls its live transfers unverified.
- `PORTCLS.SYS` and `KS.SYS` on any system other than NT 3.1, 3.50, 3.51 and 4.0, and on no real machine; where the record gives no count of runs, the reading is not known to be more than single.
- The modules on Windows 95 and Windows 98: the VMM loader's reading is of two drivers refused for their missing `portcls.sys` names, not of a module running (`vmm-pe-loader-readings.md`, section 2).
- The modules' own recorded limits: `README.md` leaves open general packet capture and queuing, the PortCls Wave and Topology ports, adapter registration, hardware playback on pre-WDM NT and a Win3.x/Win95 PE loader equivalent to NTKERN; `win98fe-class-coverage.txt` leaves open hardware playback on pre-WDM NT, the PortCls wave port and general streaming transport.
- A build or export check of `USBD.SYS` that `README.md`'s sentence might name: the evidence and `src/qa/RESULTS.md` name none.

Later work on the modules in this repository is not repeated here and is not an imported reading: the Windows 95 `PORTCLS.SYS`, the host's two added `usbd.sys` names and the host test of those routines ([class-standins.md](class-standins.md)), the modules rebuilt with MSVC 6.0 ([kernel-images-msvc.md](kernel-images-msvc.md)), and the build reproduction ([build-reproduction.md](build-reproduction.md), section 2).
