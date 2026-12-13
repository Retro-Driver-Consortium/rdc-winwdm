# NDIS 6.20 route C on x64: the RTL8157 Windows 7 x64 driver behind WKN6.SYS

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Single QEMU emulator readings of design record 0121 (task 6.29-R): the vendor's x64 Windows 7 image, an NDIS 6.20 miniport on KMDF 1.9, running inside the carrier image that `WKN6.SYS` (amd64) has the system load. The usb-rtl8157 QEMU model on an EHCI controller behind QEMU's user network; the guest queue on the second machine; TCG. `WKN6.SYS` is the plain build (not a trace build) of `src/installer/build_x64.py` with WDK 7.1 (`wnet/amd64`), test-signed with the project's test key. The Setup box was not ticked, so the level the driver was told is the absent-setting default, 6.20 (record 0089, section 3).

Files common to every reading (SHA-256):

- vendor driver `rtump62x64.sys` 7.61.20.1102: 17c4c0d5e6fed432aa6fe030900c163fda46ee5ddc646bd62073db69b93f1d18
- vendor property page `RtNicProp64.dll`: 01560c83bc5ebd37e116e3a541c815e7e45b3b42d89f2ce807b2dc76cc40a885
- KMDF 1.9 x64 coinstaller `WdfCoInstaller01009.dll`: 18487b4ff94edccc98ed59d9fca662d4a1331c5f1e14df8db3093256dd9f1c3e
- derived INF `rtump62x64xp.inf` (the vendor's x64 section, its three RTL8157 lines commented out as shipped and made live here, `WKN6.SYS` as the service binary, the vendor image in `Parameters\WkNdis6Image`): 43d5732d517f77d37caface2ef1f01b7992f6f9998357dac4f327162b1a5f565
- QEMU build: 00ace5be5e357c1a50ca5c8008dc990ae7b3610f900ca279b90712518ae57776

## 1. Windows XP x64 (base `winxp64-base` 68a3c6049d0407e80db9e7e8f10b7a61d0e8f5ce6206d43be79fe1290a799f13, version 5.2.3790)

| `WKN6.SYS` SHA-256 and source | Result |
|---|---|
| 55c4a8871189a83e6264540bdb4428292a38a5dcfc824fde43d99e966410cb8d, source commit 2ea985ef | Passed as one emulator reading. Install exit 0; the debug console: `WKN6: entry`, `image read status=00000000`, `carrier plan status=00000000 image=000d4000`, `carrier load status=00000000`, `carrier unwind lookup ok`, `image DriverEntry status=00000000`. Adapter "Realtek(R) USB 5GbE Family Controller", DHCP 10.0.2.15 after one try; pings of the gateway 8 of 8, 20 of 20 at 1400 bytes, 4 of 4 at 8000 bytes; a disable and enable cycle (both exit 0), DHCP again after one try, 8 of 8 pings; services `rtump62x64` and `Wdf01000` running; exit 0. |
| eac0ba26ec55f2bb5d24c0b41ef4a38f0ed6e8fa83736fa08d9ee67d664e1cea, source commit 607f51b2 | Passed as one emulator reading, the same debug console lines; DHCP 10.0.2.15 after one try; pings 8 of 8, 20 of 20 at 1400 bytes, 4 of 4 at 8000 bytes; disable and enable (both exit 0), DHCP again after one try, 8 of 8 pings; exit 0. |
| c423eb3fc43c1487c0b5cc4a6310ea343de7c9757e71c0ac580cb91b6bcb17a0, source commit 88a055dc (the carrier found by its driver object, the code check on the carrier) | Passed as one emulator reading, the same debug console lines (the code check passes silently before `carrier unwind lookup ok`); DHCP 10.0.2.15 after one try; pings 8 of 8, 20 of 20 at 1400 bytes, 4 of 4 at 8000 bytes; disable and enable (both exit 0), DHCP again after one try, 8 of 8 pings; services `rtump62x64` and `Wdf01000` running; exit 0. |
| 2123990a833424ad0d328064a9c12b08585ff418dc0cda24f8abd83e66e1044e, source commit 0e6e4850 | Passed as one emulator reading, the same debug console lines and results (DHCP after one try; 8 of 8, 20 of 20 at 1400 bytes, 4 of 4 at 8000 bytes; disable and enable, 8 of 8); exit 0. |
| e012371fa4ffb673bc16dba166921ca818ba8e3a88442ec76f9b503709495c11, source commit a1249a1a (the code check before the copy, unwind codes decoded: the RTL8157 image's 509 entries pass) | Passed as one emulator reading: carrier plan, load status 0, unwind lookup ok, vendor `DriverEntry` status 0; DHCP 10.0.2.15 after one try; pings 8 of 8, 20 of 20 at 1400 bytes, 4 of 4 at 8000 bytes; disable and enable (both exit 0), DHCP again after one try, 8 of 8 pings; exit 0. |
| 254eb45cff581c9e46e6726f1eb71a718ff73a38d10c88c99a7503e6066bf0e8, source commit 18463662 (unwind codes 6 and 7 refused, frame register rules, the key's Type, the object held at the unload) | Passed as one emulator reading: carrier plan, load status 0, unwind lookup ok, vendor `DriverEntry` status 0; DHCP 10.0.2.15 after one try; pings 8 of 8, 20 of 20 at 1400 bytes, 4 of 4 at 8000 bytes; disable and enable (both exit 0), DHCP again after one try, 8 of 8 pings; exit 0. |
| b19ac8094988e9df90026f023216e646265e67682316184687647e1a28ee818f, source commit 2df6dc14 (the carrier written through to the disk, the chained frame register rule, the plan's first-section check) | Passed as one emulator reading: carrier plan, load status 0, unwind lookup ok, vendor `DriverEntry` status 0; DHCP 10.0.2.15 after one try; pings 8 of 8, 20 of 20 at 1400 bytes, 4 of 4 at 8000 bytes; disable and enable (both exit 0), DHCP again after one try, 8 of 8 pings; exit 0. |
| b2cbe3d18f3bdffafc7a928f4f87233ae9e9f3e1f4db4109748f84d88b13d11f, source commit d1281a7b (v1.3 d40276b9 merged in: the `wkn6x64` image of `build_x64.py` with wkn6build's entry save/restore), on the usb-rtl8157 model build with the large-ping fix (QEMU ce034425d3f650f4929b6f829e99f033e1e974acede58fe558eb447c93c6891c) | Passed as one emulator reading: carrier plan, load status 0, unwind lookup ok, vendor `DriverEntry` status 0; DHCP 10.0.2.15 after one try; pings 8 of 8, 20 of 20 at 1400 bytes, 4 of 4 at 8000 bytes; disable and enable (both exit 0), DHCP again after one try, 8 of 8 pings; exit 0. |

## 2. Server 2003 x64 (base `ws2003x64-base` 170b8b31cd45f89bed19d0722daaa8abb8d5758337fed63a130b2bddc0db09f3, version 5.2.3790)

| `WKN6.SYS` SHA-256 and source | Result |
|---|---|
| 55c4a8871189a83e6264540bdb4428292a38a5dcfc824fde43d99e966410cb8d, source commit 2ea985ef | Passed as one emulator reading, the same debug console lines as on XP x64 (carrier plan, load status 0, unwind lookup ok, vendor `DriverEntry` status 0). Install exit 0; DHCP 10.0.2.15 after one try; pings 8 of 8, 20 of 20 at 1400 bytes, 4 of 4 at 8000 bytes; disable and enable (both exit 0), DHCP again after one try, 8 of 8 pings; exit 0. |
| eac0ba26ec55f2bb5d24c0b41ef4a38f0ed6e8fa83736fa08d9ee67d664e1cea, source commit 607f51b2 | Passed as one emulator reading, the same lines and results as on XP x64 with this build; exit 0. |
| c423eb3fc43c1487c0b5cc4a6310ea343de7c9757e71c0ac580cb91b6bcb17a0, source commit 88a055dc | Passed as one emulator reading: carrier plan, load status 0, unwind lookup ok, vendor `DriverEntry` status 0; DHCP 10.0.2.15 after one try; pings 8 of 8, 20 of 20 at 1400 bytes, 4 of 4 at 8000 bytes; disable and enable (both exit 0), DHCP again after one try, 8 of 8 pings; exit 0. |
| 2123990a833424ad0d328064a9c12b08585ff418dc0cda24f8abd83e66e1044e, source commit 0e6e4850 | Passed as one emulator reading, the same lines and results; exit 0. |
| e012371fa4ffb673bc16dba166921ca818ba8e3a88442ec76f9b503709495c11, source commit a1249a1a | Passed as one emulator reading: carrier plan, load status 0, unwind lookup ok, vendor `DriverEntry` status 0; DHCP 10.0.2.15 after one try; pings 8 of 8, 20 of 20 at 1400 bytes, 4 of 4 at 8000 bytes; disable and enable (both exit 0), DHCP again after one try, 8 of 8 pings; exit 0. |
| 254eb45cff581c9e46e6726f1eb71a718ff73a38d10c88c99a7503e6066bf0e8, source commit 18463662 | Passed as one emulator reading: carrier plan, load status 0, unwind lookup ok, vendor `DriverEntry` status 0; DHCP 10.0.2.15 after one try; pings 8 of 8, 20 of 20 at 1400 bytes, 4 of 4 at 8000 bytes; disable and enable (both exit 0), DHCP again after one try, 8 of 8 pings; exit 0. |
| b2cbe3d18f3bdffafc7a928f4f87233ae9e9f3e1f4db4109748f84d88b13d11f, source commit d1281a7b (v1.3 d40276b9 merged in: the `wkn6x64` image of `build_x64.py` with wkn6build's entry save/restore), on the usb-rtl8157 model build with the large-ping fix (QEMU ce034425d3f650f4929b6f829e99f033e1e974acede58fe558eb447c93c6891c) | Passed as one emulator reading: carrier plan, load status 0, unwind lookup ok, vendor `DriverEntry` status 0; DHCP 10.0.2.15 after one try; pings 8 of 8, 20 of 20 at 1400 bytes, 4 of 4 at 8000 bytes; disable and enable (both exit 0), DHCP again after one try, 8 of 8 pings; exit 0. |

## 3. Through the KMDF pair the WPA child Setup placed (XP x64 and Server 2003 x64)

Single readings of design record 0117, sections 9.2, 9.3 and 11. `WKN6.SYS` 854c8ea268acbefc62703949b9c09a49bea341a447ab1c1f3c54282e5220b1cc, the `wkn6x64` image the WPA child Setup carries. The child `DESKTOP/WPA/SETUP.EXE` is 7d2d26b8b78b77015242b2b0624b623b4daa1e2a7afbec421f0c0b8bab12cb6c and the amd64 pair is `WDFLDR.SYS` 1d7d2726e332c9b95a70af2e41e6c6c4fe0dff795c2598df08778bc8106b8978 and `WDF01000.SYS` c128e47e0abcd5e107c5902405134bc514f06868669b65c5cf0502e91ea24f25. All are from one TEST kit built from source commit 3457d41e. On each system only the kit's Setup ran (`/S /NDISLEVEL=6.20`), on a system with no `WKN6.SYS`, no pair and no `Wdf01000` or `Control\Wdf` registration. Nothing was placed by hand.

| Reading | Result |
|---|---|
| Real TP-Link Archer T2UB Nano (USB 0BDA:C820), Windows 7 x64 `rtwlanu.sys` (e1836af5d4297c51ff7c0d25292d0ec172412f45de8b48fe14fc20c3efb99c7a), XP x64 SP2, job `x64bind-xp-x64-1` | Passed as one real-device reading on an emulator. Setup exited 0 before the adapter was attached. `WKN6.SYS`, `WDFLDR.SYS` and `WDF01000.SYS` in the native `System32\Drivers` were byte for byte the kit's, with nothing in `SysWOW64`. The receipt held `NdisLevelOwned`, `KmdfLoaderId`, `KmdfCoreId` and `KmdfService` 1, and WkWdf01000 was a demand-start kernel service for `System32\Drivers\WDF01000.SYS`. The vendor INF carried no Microsoft KMDF coinstaller (no `CoInstallers32`, no `.Wdf` section, no `KmdfLibraryVersion`, no DLL) and no copy of `WKN6.SYS`. Install exit 0 at the first try, the device started, WkWdf01000 running, no `Wdf01000` service or `Control\Wdf` key, and the adapter's service running `WKN6.SYS` with `WkNdis6Image` `rtwlanu.sys`. Native WZC phase: WPA2-PSK join, DHCP, 8 of 8 pings at 32 and at 1472 bytes with DF set, 1 MiB each way, gateway 36 of 36 over three minutes, leave, rejoin and unplug and replug with traffic each time. Then the handover to the RDC supplicant, and the same lifecycle passed there. Final removal and power-off. |
| usb-rtl8157 QEMU model, Windows 7 x64 `rtump62x64.sys` under its converted name, XP x64 SP2 (job `x64bind-xp64-install-r3`) and Server 2003 x64 SP2 (job `x64bind-2003x64-install-r3`) | The same Setup checks passed on both systems. The stand-in INF of section 9.3 without the Microsoft coinstaller rows installed at the first try (`UpdateDriverForPlugAndPlayDevices` done, no restart). The adapter started (problem 0), WkWdf01000 running, the carrier's load status and the vendor's `DriverEntry` status 0 on the debug console. DHCP 10.0.2.15 and 4 of 4 pings of the user network's gateway. Uninstall was refused while the adapter was bound, then the device was removed. With the coinstaller rows the same package failed on both systems: `UpdateDriverForPlugAndPlayDevices` error 0xF00D on each of four tries and the adapter at problem 28 (jobs `x64integ-xp64-install-r2` and `x64integ-2003x64-install-r2`). The later cleanup step failed. After a restart, Uninstall kept the adapter service and its renamed vendor copy and logged "ownership could not be established", because the stand-in INF is not the converter's and carries no `WkNdis6Conversion` mark (section 9.2, Removal). This comes from the stand-in INF, not from the product. |

Owed on x64: an unload of the vendor image and with it the carrier's unload. The disable and enable cycle restarts the device with the image kept loaded (one entry and one `DriverEntry` on the debug console), so the carrier's unload is host-tested only (`wkn6carrier_test`). The 1 MiB transfer is not in the rig.

## 4. Through the INF Converter's output and Uninstall (XP x64, Server 2003 x64, Server 2003 x86)

These converted-package readings were taken before record 0117's question 916
gave each `/WKN6` package its own loader copy. The readings used the shared
`WKN6.SYS`. Converted packages now carry a `W6` loader copy named by
`ServiceBinary`, and the service's `Parameters` record its name and SHA-256.

Single emulator readings of design record 0117, sections 9.4, 9.5 and 11, with the usb-rtl8157 QEMU model and the adapter package converted by the RDC INF Converter's `/WKN6` binding for the target (not a hand-made INF). The WPA child Setup placed the kit's KMDF pair on the x64 systems, and the hand-placed x86 pair was used on Server 2003 x86. No real adapter is in these readings; the real TP-Link Archer T2UB Nano was read with hand-made INFs (section 3 and `native-wifi-readings.md`), and a real-T2UB reading through the converter is not claimed.

| Reading (job, log SHA-256) | Result |
|---|---|
| XP x64 SP2, `x64conv-xp64-install-r2` (`b4d78b4dc89f0de4360b72e5ede43fb1b2191a25bb9573b3cdbcfbbbf654e268`) | Exit 0 after 1071 s. The checks install, kmdf-placed, binding, pair-running, traffic, bound-refusal, device-removal and cleanup passed. Uninstall exited 0 and so did its retry after the restart. |
| Server 2003 x64 SP2, `x64conv-2003x64-install-r2` (`647739a7a02b1623be9736a7e9f1a9cddb7be51c46a92465cb8f17539a1dc592`) | Exit 0 after 1092 s, with the same checks and exits. |
| Server 2003 SP2 x86, `ws03x86-2003x86-install-r8` (`3b6aa926e06bb49f75973e48211ad550ef7b03f50856c49c9ece5eb15c75f9d3`) | Exit 0 after 506 s. The checks install, kmdf-prereq, binding, pair-running, traffic, bound-refusal, device-removal and cleanup passed, with Uninstall refused while the adapter was bound (exit 2), then exit 0 after the device was removed and again after the restart. |
| Server 2003 x64 SP2, `x64conv-2003x64-gui-r1` (`bc230197cabcae619faca9513d97276acb561fae17f4048daf181fc6db802b3d`) | Exit 0 after 390 s. The converter window's output matched the command-line converter's for the x64 target (gui-x64 PASS) and for the x86 target (gui-x86 PASS). |

On XP x64 and Server 2003 x64, Uninstall kept the documented `_wkc.sys` carrier file and the Event Log source that Setup does not own (both reported as INFO) and removed everything else it had installed. On Server 2003 x86 the cleanup check passed.

## Planned readings

Sections 3 and 4 used the former child-placed pair. For the own-boot-pair
path in record 0117's amendment, run XP x64 SP2 and Server 2003 x64 SP2
on fresh overlays. Record kit, driver and adapter package identities and
identify each emulator reading.

- Use the top-level Setup once with /S /NDISLEVEL=6.20 (and /WPA for the
  supplicant). Repeat interactively, choosing NDIS 6.20 in DESKTOP and
  the supplicant in the child. Restart, then check WkWdfBoot, WkWdfH and
  Control\WkWdf\Boot for the own route. Check that the child placed
  neither native-name framework file nor a WkWdf01000 library service.
- Exercise WKX6 and a converted RTL8157 on the QEMU USB model while an
  adopted KMDF test client is running. Record adapter bind and traffic,
  exerciser results and the client and owner state.
- Install the own KMDF first on another overlay, then add NDIS 6.20.
  Compare with NDIS 6.20 selected on a fresh system. Check exit 2 and
  unchanged state on a direct child install without the prerequisite
  and on DESKTOP's /NDISLEVEL=6.20 /KMDF=none request. In both DESKTOP
  modes, repeat with a kit-managed Microsoft KMDF route installed or
  pending and verify exit 2 before installation. Repeat with a pending
  own receipt and check that Setup can resume it.
- Check that the child returns 3010 after successful x64 NDIS 6.20
  installation and DESKTOP flags the restart. With the supplicant also
  selected, provoke a supplicant failure after NDIS placement and
  check that DESKTOP receives the failure code.
- Refuse own KMDF removal while NDIS 6.20 is installed. Remove the
  adapter, supplicant and NDIS 6.20, finish any pending restart, then
  remove the own framework. Also check the whole-kit uninstall order.
