# 0122 - Native Wi-Fi on every supported system: the 802.11 face on every route, the Wi-Fi client of each system, Intel PCIe Wi-Fi

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed in part, under the maintainers' blanket decision (maintainers: "Existing and future"): section 3.1 and everything route A (NT 3.1 to 4.0 and Windows 95) carries, with record 0005's paging amendment made for it, are agreed, independent reviews agreeing with those parts as built (the door's creation, its dispatch ahead of the wrapper and its withdrawal and re-registration, against `src/ndis/wkn6routea.c`, `src/ndis/wkndis.c` and their tests; the paging overrides against `src/host/hkernel.c` and `src/qa/hsection_test.py`). The sections of the other routes, Windows 98 and Me (route B), Windows 2000 (route B), XP and Server 2003 (route C) and Vista (route D), stay proposed: each becomes agreed with its own branch's independent review, and an independent review's findings on them are open notes in those sections for their branches. Independent reviews were held; the questions they disputed, 965, 967 and 968, were put to the maintainers, whose answers are recorded on those questions, and their remaining points are taken in. Questions 960 to 964, 966, 969 to 974 and 976 are decided by the recommended option under the maintainers' standing instruction and recorded as delegated, not as the maintainers' picks; question 975 is answered by the maintainers: v1.3 (maintainers: "All of it in v1.3"). The blanket decision covers the record once an independent review agrees (`AGENTS.md`, "How work is done"). User-visible strings are drafts. It extends record 0115 (on its own branch, not merged) from Windows XP to every system, extends record 0115's exception to record 0085's question 725 (the Native 802.11 image admitted behind the build option) to every route below Vista, and amends record 0036, sections 3.2, 3.11 and 3.12 and its question 385 (section 7 here). Replaced by record 0172: rdc-winwdm keeps only WDM and KMDF from v1.4.

**x86 reading status:** NT 4.0 SP6a, Windows 2000 SP4 and XP SP3 passed the USB gates on instrumented proof carriers. Server 2003 SP2 x86 remains open. Release-image Wi-Fi runtime parity remains owed on all four systems. See section 6.7.

**Roadmap:** tasks 6.30 and 6.30-R, numbered for this record, written as this branch's fragment of `docs/roadmap-release-2.md`. Question 975 records the original all-systems v1.3 scope. Section 6.5 records the current release scope.

## 1. What this record is

The maintainers' decision: (maintainers: "NDIS 6 USB and PCI Wi-Fi and Ethernet on all supported platforms other than Win 3.x"). Ethernet is carried by the NDIS 6 layer's own records and lanes (records 0085, 0089 and 0112, and the records of the route lanes: 0118 for PCI on route C, 0119 for route B on Windows 98 and Me, 0120 for PCI on Windows 95, 0121 for the 64-bit route C). This record carries Wi-Fi: a Windows 7 Native 802.11 driver (an NDIS 6.0 to 6.20 miniport whose medium is `NdisMediumNative802_11`), USB or PCI, made usable for Wi-Fi on Windows 95 RTM and OSR2, Windows 98 first edition and Second Edition, Windows Me, Windows NT 3.1, 3.5, 3.51 and 4.0, Windows 2000, Windows XP and Server 2003 (x86 and x64), and Windows Vista (x86 and x64). Windows 3.x is outside it (the maintainers' answer above).

For each system it says (a) how the Native 802.11 driver reaches the system, (b) which Wi-Fi client configures it, (c) what Intel's PCIe Wi-Fi drivers need, and (d) the order of the work and how each system is read. For v1.3, route B on Windows 98 Second Edition and Me builds the Native 802.11 face into `N51/WKN6R.SYS` (maintainers). The release claim on those systems is limited to the Intel 4965 with the Windows 7 `netw5v32.sys` image, based on the emulator readings of trace builds with the USB tap in record 0119, section 5. A reading of the v1.3 build is owed. The MT7612U and TP-Link T2UB readings on those systems are owed.

## 2. What it rests on

- **Record 0115** (branch `wt/nwifi`, proposed): the Native 802.11 face. The NDIS 6 layer presents a Native 802.11 miniport upward as an NDIS 5.1 802.11 adapter: an Ethernet miniport that also answers the `OID_802_11_*` set and indicates the 802.11 media-specific statuses. The pure parts (`src/ndis/wkn6wifi.c`, `src/ndis/wkn6wglue.c`) and the kernel hooks in the shared core (`src/ndis/wkn6core.c`, `src/ndis/wkn6nbl.c`) compile under `WKN6_NATIVE_WIFI`. The original qualification build used `build_msvc.py --native-wifi` to build a separate `WKNDIS6.SYS` for route A. Section 3.1 gives the current release targets. The Windows Driver Kit 7.1 route C qualification image took the same define. Its Windows 7 traces (the emulated Intel 4965AGN, the real TP-Link Archer T2UB Nano, and the emulated MT7612U joining an open and a WPA2-PSK network) set the face's forms. Record 0115, section 8, lists the XP qualification readings on integration images.
- **Records 0085 and 0089**: the four routes. A: `WKNDIS6.SYS` on `WKNDIS.SYS` and a translator (NT 3.1 to 4.0, Windows 95). B: the layer under the system's NDIS 5.0 (Windows 2000 by the `WKN6_NDIS50` build of `WKN6.SYS`; Windows 98 SE and Me by the layer of record 0119). B-FE: the routed stub of Windows 98 first edition (record 0085, section 3.9a). C: `WKN6.SYS` over NDIS 5.1 (XP and Server 2003). D: the adoption layer on Vista's own NDIS 6, whose glue (`src/ndis/wkn6vsys.c`) converts the revision 2 general attributes and passes every other attribute unchanged.
- **Record 0112** (route A PCI, merged) and the PCI lanes on their branches: 0118 (route C, XP and 2000), 0119 (route B, USB first, PCI after), 0120 (Windows 95: a DMA provider that maps MDL chains, shared level-triggered interrupts), 0121 (XP x64 and Server 2003 x64: an RDC carrier loaded by the system loader, whose vendor image WINWDM maps and binds).
- **Record 0036** (agreed; its XP amendment proposed): the supplicant. Its three doors are written and host-tested: the host's door in `WKNDIS.SYS` (`src/ndis/wkndwpa.c`, Windows 95 and NT 3.1 to 4.0), the protocol door `WKNWPAP.SYS` (`src/ndis/wknwpap.c`, Windows 2000 and the XP family) and the VxD protocol door `WKNWPA.VXD` (`src/ndis/wknwpav.c`, Windows 98 first edition, SE and Me); the programs `WKWPASVC.EXE` and `WKWPA.EXE` are written and host-tested; its guest readings are owed (task 6.9-R). Record 0076: the random fallback where `CryptGenRandom` is absent.
- **Record 0116** (branch `wt/wkcng`): the kernel CNG names the MT7612U image imports, served by the stand-in `RDCCNG.SYS` to loaders that resolve by file name (`WDMHOST.SYS`, the VMM loader) and by the binder table `WkCngExports` to loaders that bind by table (`wkn6load.c` on 2000 and the XP family, x86 and the x64 carrier of record 0121); on Vista by the system's own provider (section 3.4).
- **Record 0117** (branch `wt/ndis6opt`): NDIS 6.20 as a Setup option, routes per system.
- **The KMDF the USB images bind** (KMDF 1.9): records 0084 (Windows 95, 98, Me), 0086 (NT 3.1 to 4.0), 0071 and 0099 (2000 to Vista) and 0101 (the project's own framework); on Vista the project's own pair, whose readings gate route D (record 0089, section 6).
- **The interface facts**, read for layouts and values only, nothing copied: Windows Driver Kit 7.1 `inc/ddk/ndis.h` (SHA-256 `37ff0dc9b015978834936b8a5dd5b1d9551a66341da1cc85279e1d0ae190867c`), `NDIS_MINIPORT_ADAPTER_NATIVE_802_11_ATTRIBUTES` (lines 8632 to 8672: revision 1 ends at `ExtSTAAttributes`; revision 2, under `NDIS_SUPPORT_NDIS620`, adds `VWiFiAttributes` and `ExtAPAttributes`; `SupportedPhyAttributes` and the three attribute fields are pointers); `inc/api/windot11.h` (SHA-256 `a03f01b7643e0b74c47aa795e016acfddfd23746a102e8c2caf59d18a1074e61`): the operation modes (`DOT11_OPERATION_MODE_EXTENSIBLE_STATION` 4, `_EXTENSIBLE_AP` 8, `_NETWORK_MONITOR` 80000000h, lines 310 to 314), `DOT11_EXTSTA_ATTRIBUTES` revisions 1 and 2 (lines 1702 to 1760, its country, unicast and multicast pair lists pointers), `DOT11_EXTSTA_SEND_CONTEXT` and `DOT11_EXTSTA_RECV_CONTEXT` (lines 2252 to 2294: the send context's `PVOID pvMediaSpecificInfo` followed by `ULONG uSendFlags`, the receive context's by `ULONGLONG ullTimestamp`).

### 2.1 The target images

| Image (x86) | Bus | Measured in | What it needs beyond XP's served names |
|---|---|---|---|
| `netr28u.sys` 5.01.29.0, MT7612U (`ced3a6d6...`) | USB | record 0115, section 2.1 | the 8 `cng.sys` names (record 0116); KMDF 1.9 |
| `rtwlanu.sys` 1030.22.0202.2018, RTL8812BU family (`d969ceb6...`) | USB | record 0115, section 2.1 | `PoRegisterPowerSettingCallback`, `PoUnregisterPowerSettingCallback` (the WDM 6.00 supplement); KMDF 1.9 |
| `rtwlanu.sys` 1030.44.531.2021, RTL8821CU, TP-Link Archer T2UB Nano V1 package 220512, folder `Windows_7_32bit` (SHA-256 `2939cea2d2041c9b82fbe34463ecd061a9a828609363ac2f097f31b85cd891d0`) | USB | this record, by the import reader of `src/qa/check_nt_imports.py`: 45 `NDIS.SYS`, 62 `ntoskrnl.exe`, 7 `hal.dll`, 4 `wdfldr.sys` names | the two `Po` names above and `sscanf_s`, which both WDM 6.00 supplement tables hold (`src/kernel/wdm600.c`, `src/host/hwdm600.c`) but route C's binder does not reach (its kernel resolver asks `MmGetSystemRoutineAddress` only; the lane `wt/sscanfs`); KMDF 1.9. The XP reading of record 0115's lane refused this image at `sscanf_s` alone |
| `NETw4v32.sys` 11.5.0.32, Intel 4965AGN (`22427034...`) | PCI | record 0115, section 2.1 | record 0112's interrupt, scatter-gather and mapping names; `ntoskrnl.exe!_chkstk`; against the Windows 2000 SP4 catalog also `InterlockedPopEntrySList` and `InterlockedPushEntrySList` |
| `NETw4v64.sys` 11.5.0.32 (AMD64), Intel 4965AGN, the x64 control's and x64 rows' subject: Microsoft Update Catalog update `fe117103-3cb9-490e-9be5-79b7dbe7bcf6` (`net.cab`, SHA-256 `763529db10b86dc824420201f5ed7ee167dad04c9dced6e27e2a470c11857d69`), `NETw4v64.sys` SHA-256 `f770d9a2ef6c0abec4ca5237d959f173fb45731b9c146523d8ccbf0b34e7a363`, `NETw4v64.INF` SHA-256 `23f95b680caeaff01c4fd1233ddb6ba541228e87b3becaa88192a8525afaad40` (its `4229` entry selected) | PCI | this record | measured with the 64-bit face (section 3.3) |
| `netw5v32.sys` 12.4.1.4, Intel 4965AGN and 5000 series, Windows 7 inbox (`b76abb2a...`) | PCI | record 0115, section 2.1 | record 0112's names; `NdisCopyFromNetBufferToNetBuffer`; `NdisMAllocatePort`, which the layer always refuses; against the Windows 2000 SP4 catalog also `InterlockedPopEntrySList`, `InterlockedPushEntrySList`, `KeRegisterBugCheckReasonCallback`, `KeDeregisterBugCheckReasonCallback` and `_aulldvrm` |
| Intel Wireless-AC 7260, 3160 and 7265 (Intel's legacy Windows 7 package) and 8260 and 8265 (Wi-Fi driver 19.10.21.1 in PROSet/Wireless 21.40.5) | PCIe | 8260 and 8265 package: [0165](0165-intel-ac-8260-on-98-se.md); other AC images: section 5.2 | 8260 and 8265 package: x86 and x64 import and INF readings, firmware file requirements and x64 carrier finding in record 0165 |

## 3. How the Native 802.11 driver reaches each system (a)

### 3.1 What is already route-independent

The face is not route code. Its pure parts call nothing; its kernel hooks sit in the shared core, which every route below Vista binds through its beneath seam (`WK6_BENEATH`) and kernel table (`WK6_KERNEL`) (record 0089, section 2). The face's requests go through the core's single OID slot and the route's core-work hooks (an executive work item on route A, an I/O work item on the loader's device on routes B and C); its upward statuses go through the core's ordered status queue to the beneath's `NdisMIndicateStatus`; its send and receive conversions run inside the core's NBL paths. So the face reaches every route that carries the core, and the routes add nothing to the face itself (question 960).

What each route must still give it:

1. **The build.** The tracked release targets with a Native 802.11 face compile it with `WKN6_NATIVE_WIFI` (question 961). Section 6.7 lists the normal carriers, including route C on amd64 and route B on Windows 98 SE and Me. Native Wi-Fi on Windows 98 First Edition (route B-FE) is also next release (maintainers) and still needs its routed-stub entry points (record 0119, section 4.11, and record 0128). Route D uses Vista's native stack (section 3.4).
2. **The upper path.** The route's lower NDIS 5 query and set handlers pass every OID to the core (they do so for Ethernet already), and the beneath passes the core's `NDIS_STATUS_MEDIA_SPECIFIC_INDICATION` with its buffer to whatever listens: the host's door on route A, the system's protocols (the doors, and on XP Wireless Zero Configuration) on routes B and C.
3. **The image's other names.** `cng.sys` for the MT7612U on every loader (question 967); KMDF 1.9; the names of section 2.1.
4. **The layouts of the route's width.** The face writes x86 layouts only; route C x64 needs the 64-bit ones (question 966).
5. **The host's door on route A.** `WKNDIS.SYS` makes the door's device `\Device\WkNdisWpa` and its link only when a miniport that is not a route A wrapper registers (`src/ndis/wkndis.c`, `NdisMRegisterMiniport`: `makeAnchor` and `WkNdisDoorMake` under `if (!d->RouteA)`). A route A adapter is announced to the door like any other (`WkNdisDoorReady`), but on a system whose only hosted adapters are route A adapters, as on a system with only a Native 802.11 image, the door is never made and the supplicant finds no door. The host makes the door once, for its own lifetime (question 976): at the registration of an NDIS 5 miniport, as before, or, where only route A wrappers register, at a wrapper's first adapter, once that image's `DriverEntry` has succeeded (a registration happens inside the vendor's `DriverEntry`, which may still fail and take its driver object with it). The door is a device of the host on that wrapper's driver object, on no route's list of controls and refused to `NdisMDeregisterDevice`; the route's dispatch passes its requests to the host. That driver object is then never unloaded: `WDMHOST.SYS` unloads no hosted driver that still has a device object, and the Windows 95 backend keeps every image it hosts resident, as for the anchor `\Device\WkNdis` made at the same point. A wrapper withdrawn explicitly after its first adapter (an `NdisMDeregisterMiniportDriver` outside its unload, which NDIS documents only for a failed `DriverEntry` and which the host serves as an extension of that lifecycle; tested both ways, by the vendor's unload and by the call itself; while the wrapper is withdrawn every request on its driver object other than the door's is refused, none given to the vendor's entries, and a driver object that keeps the door is not registered again, its registration refused with a logged message so that the host never writes its entries over the kept dispatch) must not leave the door without the host's dispatch: the route A layer, which is resident (`WKNDIS6.SYS`), keeps its own dispatch entry for every major function on a driver object that holds the host's door when it withdraws that wrapper, and its dispatch asks the host for the door before anything of the wrapper (a host call answering whether a device is the door, needing no wrapper), so the door's requests, cleanup and close included, still reach the host's door routines. Since design record 0030, section 3.4f, the layer's dispatch stays on every driver object it withdraws and the vendor's entries are kept beside it, so the door's object is no special case there: its vendor devices are served from the kept entries, a host device of the withdrawn wrapper is answered by the host as one being deleted, and the door is asked for before the host's record of its devices is read, as the door is on that record. A driver object without the door may be registered again (record 0030); the one that holds the door may not. The other adapters stay listed through the door. It is a change of `WKNDIS.SYS` that serves route A Ethernet as well, with its host test.

### 3.2 System by system

| System | Route | Image carrying the face | What reaches the face's 802.11 OIDs | Owed for Wi-Fi |
|---|---|---|---|---|
| Windows 95 RTM, OSR2 | A | `WKNDIS6.SYS` on `WKNDIS.SYS` and `WKNDIS95.SYS` | the host's door (`\\.\WKNWPA` through the gateway `\\.\WDMKIT`, record 0036, section 3.3); no protocol of the system asks an 802.11 OID | section 6.2 readings with the route A host door (section 3.1, item 5), the VMM loader's `RDCCNG.SYS` binding and KMDF 1.9 on Windows 95 (record 0084) |
| NT 3.1, 3.5, 3.51, 4.0 | A | `WKNDIS6.SYS` on `WKNDIS.SYS` and `WKNDIS3.SYS` or `WKNDIS31.SYS` | the host's door; the NT translators answer the system's queries themselves (record 0030, section 3.7a), so the system sees an Ethernet adapter | section 6.2 readings with the route A host door (section 3.1, item 5), `WDMHOST.SYS`'s `RDCCNG.SYS` binding and KMDF 1.9 on NT (record 0086) |
| Windows 98 SE, Me | B | `N51/WKN6R.SYS`, built from the same core sources | `WKNWPA.VXD`, bound by `NDIS.VXD` 5.0 to an 802.3 adapter that answers an 802.11 OID | a reading of the v1.3 build with the Intel 4965 (section 6.5), MT7612U and T2UB readings, and the loader's `cng.sys` resolution for MT7612U |
| Windows 98 first edition | B-FE | the routed stub and the layer (record 0119) | `WKNWPA.VXD` over `NDIS.VXD` 4.1 | next release: the face's routed-stub entry points (record 0119, section 4.11); whether NDIS 4.1 passes the media-specific status to a protocol (question 971) |
| Windows 2000 | B | `WKN6.SYS`, its `WKN6_NDIS50` build | `WKNWPAP.SYS` | section 6.2 reading on the normal build. Section 6.6 records the earlier SP4 readings. Real hardware, other service packs and UHCI remain due |
| XP x86, Server 2003 x86 | C | `WKN6.SYS` | Wireless Zero Configuration through the system's NDIS; `WKNWPAP.SYS` after the handover | section 6.2 readings on the normal build with both clients and the handover (record 0115); the loader uses the WkCngExports resolver |
| XP x64, Server 2003 x64 | C | `WKN6.SYS` amd64, with the RDC carrier the system loader loads (record 0121), whose vendor image WINWDM maps and binds as on x86, so `cng.sys` there is `WkCngExports` in WINWDM's table, not `RDCCNG.SYS` by the system loader | Wireless Zero Configuration (64-bit); `WKNWPAP.SYS` amd64, from the 64-bit build group (record 0036, question 855) | both USB clients read with the test-only trace carrier (section 6.5); release-image and 64-bit PCI readings remain open |
| Vista x86, x64 | D | none: the adopted image talks to Vista's own Native Wi-Fi stack | Vista's WLAN AutoConfig service | the Native 802.11 attributes converted for Vista's NDIS; the `cng.sys` imports bound to Vista's own kernel BCrypt provider, `ksecdd.sys`, through `RDCBCRV.SYS` (section 3.4); on x64 an agreed load path (section 3.4) |

For Windows 2000, the normal `build_msvc.py wkn6` target defines
`WKN6_NATIVE_WIFI` alongside `WKN6_NDIS50` and `WKN6_XP_TABLE` and links
`wkn6wglue.c` and `wkn6wifi.c`. The face registers
through the existing NDIS 5.0 characteristics and uses their check-for-hang,
query and set handlers. The Windows 2000 DDK's `ndis.h` defines
`NDIS_ATTRIBUTE_IGNORE_REQUEST_TIMEOUT`, which the face requests for its
lower miniport. Status reaches the native NDIS through the existing
indication callback and the protocol door in `WKNWPAP.SYS`. The loader binds
the MT7612U's eight `cng.sys` names from `WkCngExports` in the stub.

The XP and Server 2003 x86 and amd64 builds link the same face sources
and use the built-in CNG resolver. Route A resolves the vendor's imports
through the host and VMM loaders' existing `RDCCNG.SYS` alias. The
Windows 98 SE and Me routed stub links the same face sources with
`WKN6_NDIS50`, `WKN6_ROUTE_9X` and `WKN6_NATIVE_WIFI`. Its loader and companion generator
still need the `cng.sys` binding path of section 5.1 for the MT7612U
(next release, record 0116).
Section 6.7 lists the normal builds under question 961 and records the Ethernet
rereads from the earlier builds.

### 3.3 The 64-bit face

**AMD64 door status:** agreed under the maintainers' blanket decision, an
independent design review agreeing to the question 855 amendment in record
0036. Section 6.5 records the WOW64 supplicant readings for the x64
MT7612U USB cell.

Every structure the face writes or reads is laid out for x86 (`src/ndis/wkn6wifi.h`). Most carry no pointer and are the same at 64 bits once their 8-byte fields are aligned: `DOT11_BYTE_ARRAY`, the DOT11 request bodies, `DOT11_BSS_ENTRY`, the cipher key values, the NDIS 5.1 `NDIS_802_11_*` structures (record 0036, section 3.11, reads `NDIS_802_11_KEY`'s `KeyRSC` at an offset aligned to 8 under both). `DOT11_SCAN_REQUEST_V2`, the association completion's parameters and `DOT11_PHY_ATTRIBUTES` carry no pointer; `DOT11_BSS_ENTRY` keeps its timestamps at 40 and 48 and its IE bytes at 64 under both. `DOT11_EXTSTA_RECV_CONTEXT` carries a pointer (`pvMediaSpecificInfo`) that widens into padding: it stays 48 bytes, and `lRSSI`, the one field the face reads, stays at 20. Three change layout: `DOT11_EXTSTA_SEND_CONTEXT` (24 bytes on x86, 32 on x64, its `pvMediaSpecificInfo` and `uSendFlags` moving), and the two attribute records the face reads at admission, `NDIS_MINIPORT_ADAPTER_NATIVE_802_11_ATTRIBUTES` (its PHY, ExtSTA, Virtual Wi-Fi and ExtAP pointers) and `DOT11_EXTSTA_ATTRIBUTES` (its list pointers). The NBL information slot and the status envelope already follow the width through `src/ndis/ndis6abi.h`. The face gains the 64-bit offsets of these three beside the x86 ones, chosen by the build's width as `src/ndis/ndis6abi.h` chooses the layer's, and the host tests check both against the i686 and x86_64 compilers' layouts (question 966). The x64 route's other gates (record 0121) are that lane's.

#### Route C x64 implementation amendment

**Status:** agreed by an independent design review.

Add an opt-in Native Wi-Fi build of the existing AMD64 route C stub. Use
the carrier and binder of record 0121, the shared Native 802.11 face of
section 3.3 and record 0115, and the built-in `WkCngExports` of record
0116. Bind named `cng.sys` imports only from that table and refuse the
vendor image if an import is absent. The carrier and the vendor image
continue to follow route C's existing file, bind and unload rules. The
qualification path retains its separate output. Question 961 also puts
the face and CNG table in the ordinary `wkn6x64` build.

Use the face's AMD64 send context size and natural pointer alignment in
its attribute readers. Verify both against the WDK layouts and exercise
admission, key setup and traffic conversion in host tests. Verify that
the carrier binds the eight MediaTek BCrypt names and rejects an unknown
name, then check the experimental stub's own PE imports against the
Server 2003 x64 catalog and the existing WDF loader allowance.

Read the two clients in order on XP x64 SP2 and Server 2003 x64 SP2.
Use the official Windows 7 AMD64 MT7612U driver (`netr28ux.sys`
5.01.29.0, section 6.1's x64 twin) and the QEMU model for both. Record
the actual driver and model hashes and the carrier's unwind lookup.

1. Read native Wireless Zero Configuration first. On each guest, read
   open and WPA2-PSK (CCMP) association, DHCP, 32- and 1,472-byte
   pings, and a 1 MiB transfer in each direction. Section 6.5 records
   this native-client part of the USB cell with the test-only trace
   carrier.
2. Once the AMD64 door is available, install and bind it
   through native Network Connections, as specified in record 0036,
   sections 3.11 and 3.13. After Wireless Zero Configuration has handed
   over the adapter, use the x86 service and window under WOW64 over
   the AMD64 door. Read both open and WPA2-PSK (CCMP) on each guest.
   Section 6.5 records these readings with the test-only trace carrier
   and the XP installation limits.

Each client must meet section 6.2 for its part of the cell. The existing
x86 and Ethernet tests still run.

### 3.4 Vista: adoption without a face

Vista's own NDIS 6.0 (RTM) or 6.1 (SP1) has Native Wi-Fi and its WLAN AutoConfig service, which configures a Native 802.11 miniport, WPA2 included. So no face is built into the route D image, and the Windows 7 image is adopted (question 964). What route D must add, beside what it does for Ethernet (record 0089, section 5):

- **The medium.** The route D glue passes `NdisMediumNative802_11` (it never admits by medium; the face's admission rules are routes A to C only).
- **The Native 802.11 attributes** (question 965). At every `NdisMSetMiniportAttributes` with the Native 802.11 attributes' type, whatever its outer revision, the glue converts the record into a block of its own and gives Vista that block; the image's own record is never changed. *Revisions, each checked on its own.* The outer record is revision 1 or 2 (`Header.Size` at least the revision's size, `NDIS_SIZEOF_MINIPORT_ADAPTER_NATIVE_802_11_ATTRIBUTES_REVISION_1` or `_2`); below native 6.20 Vista is given revision 1, its size through `ExtSTAAttributes`, the Virtual Wi-Fi and ExtAP pointers not passed. The ExtSTA record (`Header.Type` `NDIS_OBJECT_TYPE_DEFAULT`, revision 1 or 2, `Header.Size` at least the revision's size) is lowered on Vista RTM (native 6.0) whenever it is revision 2, under either outer revision: `Header.Revision` 1, `Header.Size` `sizeof(DOT11_EXTSTA_ATTRIBUTES)` at the build's width (WDK 7.1 declares one layout for both revisions and no revision size constant; the ExtSTA documentation gives that size), and the revision 2 safe-mode field, a bit field (bit 0: the safe-mode OID supported; bit 1: certified for safe mode; the rest reserved), given as revision 1's BOOLEAN `bSafeModeImplemented`, TRUE exactly when bit 0 is set, so certification alone or reserved bits do not claim the OID; on SP1 (6.1) it is passed at its own revision. *The capability mask.* `OpModeCapability` is given as the image's ExtSTA bit (`DOT11_OPERATION_MODE_EXTENSIBLE_STATION`, 4) alone: the legacy station bit (1), ExtAP (8) and network monitor (80000000h, outside this record, section 8) are cleared; an image without the ExtSTA bit is refused with `NDIS_STATUS_BAD_CHARACTERISTICS`, as no Vista client could use it. *Bounds.* The glue cannot learn the extent of the image's allocation; it relies on the documented contract of the call, that the record and every array it points to are the miniport's, readable for the call's duration, and reads no byte past a declared length: the outer `Header.Size`; `NumSupportedPhys` times `sizeof(DOT11_PHY_ATTRIBUTES)`, at least 1 and at most 64 entries, each entry's own header checked (`NDIS_OBJECT_TYPE_DEFAULT`, revision 1, `Header.Size` `sizeof(DOT11_PHY_ATTRIBUTES)`) as the PHY attributes' documentation gives it; a non-NULL `ExtSTAAttributes` whose header passes; the ExtSTA `Header.Size`; each list's count times its entry size, each count at most 256. A pointer is NULL exactly when its count is 0, each non-NULL pointer aligned to its type, every product and sum computed with overflow checks before anything is allocated or copied, and the nested headers checked before their fields are read; a record failing any check is refused with `NDIS_STATUS_BAD_CHARACTERISTICS` and nothing reaches Vista. *The one block.* The outer record, the PHY array, the ExtSTA record and its five lists (the country or region strings and the four cipher pairs lists: infrastructure unicast and multicast, ad hoc unicast and multicast) are copied into one allocation, the seven pointers rebased into it (`SupportedPhyAttributes`, `ExtSTAAttributes`, `pSupportedCountryOrRegionStrings` and the four `p...SupportedUcastAlgoPairs`/`McastAlgoPairs`), as the attributes' documentation asks for one block. *Ownership.* The block belongs to the adapter. Today `vistaRegister` (`src/ndis/wkn6vsys.c`) gives the vendor's handlers to the native NDIS unchanged; the route D build with the converter always registers two handlers of its own in their place for every image, `MiniportInitializeEx` and `MiniportHaltEx` (it cannot know at registration whether the image will set Native 802.11 attributes), which call the vendor's and change nothing else; every other handler stays the vendor's own. The glue keeps one record per adapter in a table under its lock, made by the wrapped `MiniportInitializeEx` before it calls the vendor's, keyed by the native miniport adapter handle (which `MiniportInitializeEx` and `NdisMSetMiniportAttributes` receive). When the image sets its registration attributes, the glue's `NdisMSetMiniportAttributes` passes them on unchanged and, only once the native NDIS has accepted them, records the image's `MiniportAdapterContext` in that adapter's record (a refused call leaves the record as it was), so the native NDIS still calls every vendor handler, halt included, with the vendor's own context; the wrapped `MiniportHaltEx` finds the record by that context (the record holding both values), calls the vendor's halt with it, then frees the block and the record. The block is allocated before the native call; freed at once when the native call fails, the earlier block (if any) staying the current one; when it succeeds it becomes the current block and the earlier one is freed; the wrapped `MiniportInitializeEx` frees the current block and the record when the vendor's returns a failure. Two adapters at once have two records, two contexts and two blocks. Every other attribute type a target image sets is listed from the Windows 7 control trace and converted or refused the same way (an NDIS 6.20 hardware-assist attribute among the candidates).
- **The other names** (question 967). The MT7612U's eight `cng.sys` imports bind to Vista's own kernel BCrypt provider through a resolver of route D's that answers only imports named from `cng.sys`: such an import is never passed to the generic kernel resolver, and an import it cannot bind refuses the image (the loader logs the name). Microsoft documents `Ksecdd.lib` as the kernel BCrypt library on Vista. *The provider, held by the system's loader.* The names are taken from a small export driver of the route D build, `RDCBCRV.SYS` (a draft name; an rdc prefix as new stand-ins take), linked with the WDK's Vista `ksecdd.lib`, so that the system loader resolves its eight imports from `ksecdd.sys` (forwarders included) and holds `ksecdd.sys` as its dependency for as long as `RDCBCRV.SYS` is loaded. `WKN6.SYS` does not import it, so a system on which it cannot load loses only the `cng.sys` images, never route D's Ethernet. For Native Wi-Fi on route D in the next release, one vendor image importing `cng.sys` is accepted per system (maintainers, question 967 and section 6.5). Each route D service maps its own copy of the loader: as on Windows 2000, where each adopted miniport service is given its own copy of its stub (record 0039, section 3.2; record 0044, "Adoption on Windows 2000"), Setup and the INF Converter's Vista path (records 0111 and 0117) install each vendor image's `WKN6.SYS` service with its own image file, named for the service, so that the system loader maps one copy per service and each copy's loader state and Vista registration (single per mapping: `src/ndis/wkn6load.c`, `src/ndis/wkn6vsys.c`) belong to that service alone; no two services share an image path, whichever is installed first and whether its vendor image imports `cng.sys` or not. The one-per-system limit is enforced at installation, on the target machine, by the one step every package path runs there: the kit's route D service step, which makes the service's own `WKN6.SYS` copy and is run on the target both by Setup and by the installation of a package the INF Converter wrote (a converted package's INF calls it, since the copy's name is the target's service name, which the converter cannot know, and a package may be converted on another machine or before the first `cng.sys` image is installed). Before it creates anything for a vendor image whose imports name `cng.sys`, that step reads and claims the single slot (a value naming the claiming service under the kit's key, written in the same step under the step's lock); if another service holds it, the installation is refused with a message naming the installed one (a draft string, the maintainers' wording) and leaves no service, copy or value behind; the slot is released when the claiming service is removed. Beside it, at run time, `RDCBCRV.SYS` admits one open of its device at a time (an exclusive device), so a second mapping's bind of a `cng.sys` image, should one ever be installed by other means, fails with a logged message and binds nothing, the first unaffected. *Open for route D's branch (an independent review):* the converted package's hook into Vista's device installation (the INF registration and its pre-install callback, when it runs relative to `AddService`, how the selected INF's service identity names the copy's `ServiceBinary`) and when the slot's claim is committed or rolled back, with a failure after the claim followed by a successful retry through the converted-package path. The reference is that instance's: when an instance maps an image importing `cng.sys`, it starts `RDCBCRV.SYS` (`ZwLoadDriver` on its service key, which its installer writes; an already loaded driver is used as it is), opens the driver's device with `IoGetDeviceObjectPointer`, checks the signature, version and table of the device's extension (the form of the host's anchor, record 0030, section 3.5) and keeps that file object in its own loader state. The device's one open is that mapping's; an opened device keeps its driver loaded, and the driver's import keeps `ksecdd.sys`. The resolver binds each `cng.sys` import to the table's entry of that name, the address `RDCBCRV.SYS`'s own import table holds, so no address is taken from a module the resolver has not itself made a dependency. An instance releases its file object after its image's last native callback has returned and the image is unmapped (the loader's teardown), or at once when its bind fails. *Verification first.* Before the code, each target Vista build and width (RTM 6.0 and SP2 6.1, x86 and x64; section 6.5) is read with a probe build of `RDCBCRV.SYS`: it loads, its eight imports bind, and the table's addresses lie in `ksecdd.sys`; the files' hashes kept in the testing record. A build where it does not load is named there, and the `cng.sys` images are not offered on it. *The x64 load path.* On Vista x64 the loader's 64-bit build refuses every mapped vendor image before binding (`src/ndis/wkn6load.c`: no unwind registration for a mapped image). Vista x64 Wi-Fi therefore needs an agreed extension of record 0121's carrier design to Vista: a load path signed for Vista x64, which keeps route D's resolver hooks (the NDIS, WDF, kernel and `cng.sys` resolvers above) and registers and checks the vendor image's unwind data before its entry runs. The attribute converter and the resolver are built and host-tested at both widths now; the Vista x64 readings wait for that extension. *Vista's missing kernel names.* The T2UB's `rtwlanu.sys` imports `ntoskrnl.exe!sscanf_s`, which the Vista x86 catalog lacks (`scripts/imports/systems`); route D's kernel resolver takes the WDM 6.00 table's `sscanf_s` (`src/kernel/wdm600.c`) as its second source for that name after Vista's own export, and every image read on Vista first passes a complete bind check against route D's resolver chain, kept in the testing record.
- **The OIDs and statuses.** Vista's WLAN service sends no ExtAP, Virtual Wi-Fi or Wi-Fi Direct OID, so the image's 6.20 extras are never asked for. The level the image is told stays the shared setting's (record 0089, section 5); the Vista reading records it and what the image does with it.
- **The gate.** The project's own KMDF pair must pass its Vista readings first (record 0089, section 6); the Vista Wi-Fi reading waits for it, and the x64 reading also for the extension of record 0121 above; the code does not.

## 4. Which Wi-Fi client configures it (b)

| System | Client | Door | Covered by |
|---|---|---|---|
| Windows 95 RTM, OSR2 | `WKWPA.EXE`, one program with the supplicant and its window, started by `RunServices` | the host's door through the gateway | record 0036 as written |
| Windows 98 first edition, SE, Me | `WKWPA.EXE`, as on Windows 95 | `WKNWPA.VXD` | record 0036 as written |
| NT 3.1, 3.5, 3.51, 4.0 | `WKWPASVC.EXE` (a service under LocalSystem) and `WKWPA.EXE` (its window) | the host's door | record 0036 as written |
| Windows 2000 | as on NT | `WKNWPAP.SYS` | record 0036 as written |
| XP x86, Server 2003 x86 | Wireless Zero Configuration by default; the supplicant for an adapter it does not manage (record 0036, section 3.11) | `WKNWPAP.SYS` | records 0115 (question 871) and 0036 |
| XP x64, Server 2003 x64 | native Wireless Zero Configuration first, then the x86 project service and window under WOW64 after handover | `WKNWPAP.SYS` AMD64, installed through native Network Connections | record 0036, question 855 and R11; section 6.5 records the MT7612U supplicant readings |
| Vista x86, x64 | Vista's own WLAN AutoConfig | none | nothing new |

So record 0036 already covers NT 3.x and 4.0 and Windows 95: its door there sits in the host that loads `WKNDIS6.SYS` as an NDIS 5 miniport, and the face makes that miniport answer the 802.11 OIDs of record 0036, section 3.5 (every one is in record 0115's OID map) and indicate the media-connect and media-specific statuses the door's session takes. The door's `List` control finds the adapter as an 802.11 one because it answers `OID_802_11_BSSID` or `OID_802_11_SSID`; the send fence holds the pairwise key behind message 4 above the face exactly as above an NDIS 5 miniport. No smaller client is needed (question 962): the supplicant already joins open, WEP, WPA-PSK and WPA2-PSK networks (through the face, CCMP unicast with CCMP multicast, or TKIP multicast for WPA2-PSK as described in record 0115, section 3.6), and a minimal client would duplicate its door, its window and its key storage for no system that lacks it. What the supplicant owes on these systems is owed whatever the driver: the random source on Windows 95 RTM and NT 3.1 to 3.51 (record 0076), the address after a join (record 0036, R5), and the readings of task 6.9-R.

Record 0036 is amended (section 7) only where it says that a Native 802.11 miniport is outside it.

## 5. Intel PCIe Wi-Fi (c)

### 5.1 What the PCI path needs, route by route

A PCI Native 802.11 image needs the hardware names of record 0112 (interrupt, scatter-gather DMA, shared memory, port and memory mapping, bus data) on the route concerned, and the face on that route. The face adds no hardware code. Route by route the hardware names come from:

| Route | Systems | Hardware names from | State |
|---|---|---|---|
| A | NT 3.1 to 4.0 | record 0112 | merged; NT 4.0 and 3.51 read with the Windows 7 Intel PRO/1000 driver |
| A | Windows 95 | record 0120 | branch, not started |
| B | Windows 98 SE, Me, first edition | record 0119 (USB first, PCI after) | branch, not started |
| B | Windows 2000 | record 0118 (route C's hardware code; the 2000 part on the same branch) | branch, first commit |
| C | XP x86, Server 2003 x86 | record 0118 | branch, first commit |
| C | XP x64, Server 2003 x64 | record 0121, then 0118 at 64 bits | branch, not started |
| D | Vista | Vista's own NDIS | nothing needed (record 0112, section 5) |

The USB subjects first: `netr28u.sys` and the T2UB's `rtwlanu.sys` both import `NdisMAllocatePort` and `NdisMFreePort`, which the layer refuses (record 0085, section 3.8). Before any row past step 0 reads them, the layer's trace of each USB image through initialization, a scan and the open and WPA2-PSK joins is read on XP SP3 (route C, step 0) and on Windows 7 as the control, showing whether either image asks for a port on its station path and survives the refusal; the refusal is in the host tests of the route fixtures (an image that calls `NdisMAllocatePort` at initialization and goes on without a port). If either needs a port, the port contract it needs becomes a v1.3 dependency of this record, put to main as a new question before the rows it affects read.

Beside those, the Intel images need:

- **The 4965AGN.** `NETw4v32.sys` imports `ntoskrnl.exe!_chkstk`, which Vista x86 exports and no catalog below Vista nor any supplement serves yet; `netw5v32.sys` imports `NdisCopyFromNetBufferToNetBuffer`, which `WKNDIS6.SYS` does not export yet. Each is served exactly where the system allows (`_chkstk` is the compiler's stack probe, written from its documented contract; `NdisCopyFromNetBufferToNetBuffer` over the layer's NET_BUFFER walk), with host tests, on every route below Vista. Against the Windows 2000 SP4 catalog both images also import `InterlockedPopEntrySList` and `InterlockedPushEntrySList`, and `netw5v32.sys` `KeRegisterBugCheckReasonCallback`, `KeDeregisterBugCheckReasonCallback` and `_aulldvrm`. `WDMHOST.SYS` already gives these on NT 3.1 to 4.0 (`src/host/hkernel.c`, `hkernel2.c`, `hwdm600.c`); on 2000 the `WKN6.SYS` loader looks past the native exports only when the build supplies `WKN6_KERNEL_LOOKUP` with the WDM 6.00 name table, and on XP its kernel resolver asks `MmGetSystemRoutineAddress` alone, so routes B (2000) and C gain that table as their second kernel source, which `sscanf_s` needs as well. The table alone does not serve the whole set: the SList names are in runtime tables of their own, `WDMHOST.SYS`'s exports do not reach `WKN6.SYS`, and Vista x86 already exports `_chkstk`. So each name has a provider named here, the system's own export always first: in the 2000 build of `WKN6.SYS`, `InterlockedPopEntrySList` and `InterlockedPushEntrySList` from the WDM 1.20 table's SList entries (`src/kernel/wkw120.c`, over `ExInterlocked...EntrySList` and its lock), compiled into that build; `_aulldvrm` from WDMHOST's implementation (`src/host/hkernel.c`), moved into a source file both `WDMHOST.SYS` and the 2000 build of `WKN6.SYS` compile; `KeRegisterBugCheckReasonCallback` answering FALSE, the documented failure (registration not made), and `KeDeregisterBugCheckReasonCallback` FALSE for a record never registered, since the 2000 build has no hook that would deliver a reason callback, both in that build's own name table after the native lookup; the 2000 reading shows the unchanged Intel image going on after the refused registration; `NdisCopyFromNetBufferToNetBuffer` exported by the layer itself (`WKNDIS6.SYS`, `WKN6.SYS`), found as an `ndis.sys` import; `_chkstk`, an `ntoskrnl.exe` import, served where each loader resolves kernel names: `WDMHOST.SYS`'s kernel table on NT 3.1 to 4.0 and the VMM backend's on Windows 95 (route A: both loaders ask the NDIS 6 library only for `ndis.sys` names), and the 2000 build's own table, after the native lookup, on 2000, XP and Server 2003, each written from the compiler's documented stack-probe contract. On XP and Server 2003 the native exports serve the SList and bug-check names and the table entries stay unreached, which the host tests check (native precedence). On NT 3.1 to 4.0 (route A) the pair is `WDMHOST.SYS`'s existing supplement (`src/host/hwdm600.c`), which records a registration and answers TRUE, the callback never delivered, since those kernels have no reason-callback delivery; that is the route A behaviour, unchanged, tested through `WDMHOST.SYS`'s resolver as TRUE, and the NT 4.0 reading shows the unchanged Intel image working with it. Before either Intel image is read on a route, both unchanged binaries pass a complete import-resolution check against that route's actual resolver chain, the report kept in the testing record. `netw5v32.sys` also imports `NdisMAllocatePort`, which the layer refuses (it hosts no port model, record 0085, section 3.8): the Windows 7 control trace and the first reading show whether its station path asks for a port and survives the refusal; if not, the port it asks is the record's next question, not assumed. Windows 95 PCI keeps its dependency on record 0120's DMA provider that maps MDL chains, and the VMM loader serves `KeRegisterBugCheckReasonCallback` and `KeDeregisterBugCheckReasonCallback` as `ntoskrnl.exe` names at WDM 6.00 through `Wk95ReasonExports` (`src/kernel/vxd_loader.c`). Both calls return FALSE and leave the record untouched, since Windows 95 has no reason-callback delivery. Host tests exercise the VMM resolver. The 95 RTM and OSR2 readings show the unchanged Intel image binding and going on. `_chkstk` is now in `WDMHOST.SYS`'s kernel table on NT 3.1 to 4.0 and in the VMM backend's on Windows 95 (`src/host/hmath.asm`, `_whChkstk`, the contract of `src/ndis/wkn6lmath.h`; its harness in `src/qa/hmath_test.c` runs with the MSVC build), beside `_aulldvrm`, which the VMM backend's table now gives as `WDMHOST.SYS`'s does, and in the `WKN51` stubs' kernel table (record 0044, section 3.2.1).
- **Windows 98 and Me** (route B, record 0119). The binding plan below includes the 98-family CNG integration for the next release (maintainers). Record 0119's layer opens its native companion before it binds the vendor image (`WKN6R.SYS`), and the companion's generator passes the image's imports it does not override through to the system's loader; a name the Wi-Fi images import that no provider serves would fail at the companion before the layer's resolvers run. The set is reconciled against what actually binds, not against the stock catalogs alone: each import of each subject image is matched, in this order, to the layer's own export table under `WKN6_ROUTE_9X` (`WkN6Exports`, which serves `NdisInitializeString`, `NdisFreeString`, `NdisStallExecution` and the NDIS 6 names), the route's local forms (`WkN6RLocal`, `src/ndis/wkn6load9x.c`: `_aulldvrm`, `_chkstk`, `KeFlushQueuedDpcs`, and `KeRegisterBugCheckReasonCallback` and `KeDeregisterBugCheckReasonCallback` answering FALSE), the layer's `WkCngExports` (the eight `cng.sys` names), the WDM 1.20 table's rows (`src/kernel/wkw120.c`, the SList pair among them), the exports `WKW120.VXD` registers at run time (the KMDF loader's `WdfVersionBind`, `WdfVersionBindClass`, `WdfVersionUnbind` and `WdfVersionUnbindClass`), and last the system's catalog (`scripts/imports/systems`) for what the companion passes through to the system's loader. Two binding paths follow from that order. The stub answers directly only the imports its own tables serve (`WkN6Exports`, `WkN6RLocal` and `WkCngExports`): the generator takes a module-qualified override for each of those and leaves it out of the companion. Every other import, whether the system's catalog or an export `WKW120.VXD` registers at run time serves it (the WDM 1.20 rows and the KMDF loader's names), stays in the companion, whose open `VXDLDR` binds against the system's and the registered exports, and the stub reads those addresses from the companion as record 0119 does (section 3, the binding chain); the generator never leaves such an import out. The route B lane's host check (`src/qa/wkn6r_wifi_imports_test.py`, over the pinned subject list `src/qa/wkn6r9x/wifi-imports.txt` with each image's SHA-256) prints each import with its provider and its binding path (the stub's own table, or the companion bound by `VXDLDR` against the system's or a registered export) for each of 98 first edition, 98 SE and Me and fails an import no provider serves; an import whose only provider is missing on one system is named for that system's step and not counted as served (first edition's NDIS lacks `NdisInitializeReadWriteLock`, `NdisAcquireReadWriteLock` and `NdisReleaseReadWriteLock`, which SE's and Me's export: the first-edition step adds the layer's own forms, record 0119). Host tests of that lane: that check over the MT7612U and both unchanged Intel images; the companion generated for each with exactly the overrides the check computes and nothing else changed; the companion's native open; the vendor binding of each image through the stub's resolvers, every import bound. The required readings are to show, separately on each of 98 first edition, 98 SE and Me, the companion generated, its native open and the vendor image bound. *Open for route B's 98 and Me branch (an independent review):* the effective export set written by `WKW120.VXD`'s registration rules (a supplement published only where the native name is absent, with its option and prerequisite checks) rather than the table's rows ahead of the catalog, and record 0119's native-forward allowlist for `ndis.sys` names applied, the generator and the check sharing one classification. Windows 95's VMM loader likewise serves `_aulldvrm` as an `ntoskrnl.exe` name from the shared source, beside the bug-check pair below, tested through its resolver. Section 6.5 gives the reading status and prerequisites.
- **The AC series (7260, 3160, 7265, 8260, 8265).** [Record 0165](0165-intel-ac-8260-on-98-se.md) records host readings for the 8260 and 8265 Windows 7 driver images in Wi-Fi driver 19.10.21.1. It gives the x86 and x64 import and INF results, identifies the firmware file and its expected path, and records the Windows 95 device-control binding pending a guest reading and the XP x64 and Server 2003 x64 carrier refusal. Firmware mapping and miniport start are still owed. The remaining AC work covers the other x86 and x64 Windows 7 images from Intel's legacy package (7260, 3160, 7265 Rev. C) and Wi-Fi driver 19.10.21.1 (7265 Rev. D), and the outstanding device checks for the 8260 and 8265. The import reader and OID scan of record 0115, section 2.1, guide the remaining checks: the NDIS level of their characteristics, every name not served, whether they ask message-signalled interrupts (a line is granted where the system has no MSI, as record 0112, section 3.5 does), whether they declare 64-bit DMA (lists past 4 GB fail without it, record 0112, section 7), what firmware they load and from where, and whether they need an IHV extension to connect (record 0115, question 877: not hosted). Each missing name is then served in the layer as the 4965's are. The packages stay outside the repository, cited by URL and hash.
- **Power.** The adapter stays at D0, as every route keeps an NDIS 6 adapter (record 0115, section 3.8); PCIe link power states are the system's.

### 5.2 How the PCI images are read

The emulated 4965AGN (the `iwl4965` model, section 6.1) is the only PCI Wi-Fi subject that runs without a card. Its Windows 7 reading with `netw5v32.sys` lists no network yet, and on XP its NDIS 5 driver lists the model's network but does not join it; the model's lane works on that, and the PCI Wi-Fi readings start once the model joins its own network under Windows 7 (question 968). Then NT 4.0 (route A PCI is merged), then each route as its PCI lane lands. No model of the AC series is built: their images are host-checked (registration, attributes, imports) and read on a real card only if the maintainers have one (question 969).

### 5.3 Windows 2000 USB pipe qualification

On Windows 2000 SP4 the OHCI driver enforces the per-pipe maximum supplied at
configuration or interface selection. The Windows 2000 DDK's `usbdi.h`
defines `MaximumTransferSize` as the maximum for one request and its
default as `PAGE_SIZE`. KMDF 1.9.7600.16385 can select that default on
Windows 2000. In `USBD.SYS` 5.00.2195.6658, RVA 0x3222 copies the pipe's
limit into the native open-endpoint request. In `OPENHCI.SYS` 5.00.2195.6675,
RVA 0xcd3 saves it in the endpoint and RVA 0x3bf5 compares the submitted
transfer length against it before queueing the request. A larger request
returns `STATUS_INVALID_PARAMETER` with `USBD_STATUS_INVALID_PARAMETER`.
OHCI's transfer descriptor segmentation takes effect after this check.

The Windows 2000 trace build records the submitted pipe caps, the completed
pipe handles and endpoint addresses, and outbound bulk lengths, flags and
buffer presence. Section 6.6 records the guest evidence.

The Windows 2000 route B build (`WKN6_NDIS50`) qualifies the MT7612U
(`USB\VID_0E8D&PID_7612`) by its PDO hardware IDs. Before forwarding a
select-configuration URB, `wkn6sys.c` raises the bulk OUT endpoint `0x08`
cap to at least 12 KiB. It matches the selected interface number and
alternate setting, then indexes the pipe in endpoint descriptor order.
The Windows 2000 DDK's usbdi.h declares the pipe cap as an input and
the endpoint address and pipe type as outputs. The select URB carries no
descriptor buffer length. KMDF reads the full descriptor into its
configuration buffer with GET_DESCRIPTOR_FROM_DEVICE and passes that
same pointer to select (fxusbdevicekm.cpp and usbutil.cpp in the
framework source identified in the provenance record). The tap takes a
snapshot on a successful configuration descriptor request and retains
it for selects using that buffer. The snapshot fits within both the
submitted and returned lengths and must contain all of wTotalLength.
Windows 2000 can complete GET_DESCRIPTOR_FROM_DEVICE as
URB_FUNCTION_CONTROL_TRANSFER. The tap identifies the read at submission
and uses the returned fields common to both records (the Windows 2000
DDK's usbdi.h). A descriptor completion must cover the full descriptor
request structure. A translated control completion must cover the
common transfer fields. The host test checks that a translated
completion captures the descriptor and that truncated completions
in either form leave no snapshot. It also reads the cap the select
passes to native USBD.
A new configuration descriptor request invalidates the previous
snapshot, and removing the tap drops its copy. A select without a
matching snapshot is forwarded without changing the cap.

The walk checks each interface's record length and pipe capacity.
Unmatched interfaces are skipped, and a populated target endpoint
address must agree with the descriptor. The trace records the old cap
and verifies the selected slot's endpoint address and bulk type on
successful completion. Effective use of the cap still requires a guest
transfer. The forwarding path holds the lower device through
completion, including when removal overlaps a pending request. The tap
refuses late IRPs once retired and refuses an IRP without a free lower
stack location. The original 8,200-byte bulk OUT stays whole for native
segmentation.

Host coverage exercises the 4 KiB default, larger caps, unrelated
pipes and devices, descriptor request lengths, unmatched and padded
interfaces, mismatched endpoint addresses, pending completion and
lower failure.
The fix11 OHCI trace records the firmware upload completing and the model
starting the firmware. The vendor adapter then starts and joins. The final
build with the completed descriptor checks passed the fix12b open and
WPA2-PSK readings (section 6.6).

The earlier RTL8153 UHCI trace showed native dispatch rejecting 48 KiB
bulk IN requests through WKN51U with `STATUS_INVALID_PARAMETER` while
small OUT requests pended. The WKN51U constructor wrappers now raise
bulk pipe caps below 65536 bytes to 65536 (record 0044, section 3.4.1).
In the single QEMU UHCI reading `rtuxgap-2000-r5`, the earlier trace
image submitted 65536-byte caps, logged pending bulk IN requests and
passed traffic on the adopted instance. Guest readings with the default
image and on OHCI remain due.

Every other USB device under route B on Windows 2000 gets the same
65536-byte ceiling through the WKN62K tap, with no list of devices
(maintainers: no support gated on a verified list). A PDO whose hardware
IDs include one on the USB bus (`USB\` prefix) and that is not the
MT7612U is qualified for the bulk raise; other buses get no tap in the
release image. At select configuration, against the same descriptor
snapshot as above, every bulk pipe still at the 4 KiB default is raised
to 65536 bytes; interrupt and isochronous pipes and any cap the client
chose keep theirs. Every interface in the URB must first match the
snapshot (number, alternate setting, pipe count), or no pipe changes.
A select-interface URB names no descriptor, so its one interface is
checked against the device's latest snapshot the same way before its
default-cap bulk pipes are raised; without a snapshot, or on a mismatch,
it is forwarded unchanged.
This supersedes the RTL8157-only raise of wt/rtlrx (record 0142 when
merged). The trigger was the
T2UB (RTL8821CU, `USB\VID_0BDA&PID_C820`) on Windows 2000 SP4: its image's
MiniportInitializeEx returned NDIS_STATUS_FAILURE while the same image
initializes on XP and Server 2003, whose USB stacks do not enforce the
field; the Realtek image's firmware download and receive aggregation
are expected to use bulk transfers above 4 KiB. The RTL8157 on Windows 2000 is proven for receive on the emulator only (QEMU `n6b`, UHCI; PENDING: reading record not yet in `docs/testing`); the real 2000 EHCI path ignores the bulk cap. The RTL8157 on NT 3.x and 4.0 route A has no reading yet (PENDING). The 2000 reading with
the trace kit, still due, will show whether the raised caps clear it
(section 6.6). Host coverage
adds the RTL8157 and RTL8821CU hardware IDs, a non-USB PDO, a longer
product ID, an unmatched or malformed interface, an interrupt pipe,
client-chosen caps, and select interface after a select configuration
at another alternate setting, without a snapshot and with malformed
lengths.

### 5.3.1 Windows 2000 memory warning

A USB NDIS 6 Wi-Fi image on the Windows 2000 route B build can need more than 120 MB of system memory when it starts. The Windows 2000 SP4 reading of the T2UB failed `MiniportInitializeEx` at 512 MB of guest memory (an 8.1 MB nonpaged-pool request refused after about 115 MB had been granted) and passed at 768 MB and at 1024 MB. Setup therefore warns when its NDIS 6.20 component is placed on the Windows 2000 target with less than 768 MB of physical memory (`Wkn6MemoryWarn` in `src/installer/setup_wkn6xp.nsh`). It is a warning, not a refusal: Continue is the default button, a silent run continues, and the text is appended to the Setup log. Windows 2000 reports a little less than the installed memory, so Setup rounds the reported figure up to a multiple of 16 MB before it compares and prints it. Setup does not know which adapter will be added later, so the warning belongs to the component for every USB NDIS 6 Wi-Fi image, not to one device. The text is a draft: "This computer has X MB of memory. On Windows 2000 the driver for this Wi-Fi adapter can need more than 120 MB of system memory when it starts, and with less than 768 MB of memory installed the adapter may not start. You can continue; if the adapter does not start, add memory and restart Windows." `src/installer/check_nsis.py` pins the text, the default button, the logging and the policy.

### 5.3.2 A removed USB device's URBs on every NT route

After the T2UB was pulled on Windows 2000 SP4 (native EHCI), the first
URBs completed at once with `STATUS_DEVICE_NOT_CONNECTED` and
`USBD_STATUS_DEVICE_GONE`. The 2000 stack then held each later
control URB until the image's own timeout cancelled it, about 3 seconds
each. The image's timers kept reading registers, so its
`MiniportHaltEx` (action surprise-removed) never returned and the
replugged adapter never started. The Server 2003 stacks, x86 and x64
(XP x64 is built on the latter), do the same with a shorter hold. With the MT7612U-class T2UB Nano on Server
2003 SP2 x86 (native EHCI, the device a `usbccgp` function), each
vendor control URB after the pull completed with
`STATUS_DEVICE_NOT_CONNECTED` and `USBD_STATUS_DEVICE_GONE` about 516 ms
after it was issued, and the image issued the next as soon as one
completed: 48 such reads between the pause and `MiniportHaltEx`
(action surprise-removed), then 188 more inside the halt, about 97
seconds, before it returned. In other runs the halt took up to 158
seconds. The `usbccgp` parent stayed stopped but not removed (status
`0x01806002`, problem 0) beyond the rig's 120-second wait. This came
and went on Server 2003 x86 and x64 and on XP x64, a few passes
against six to eight failures on each. A Windows 7 driver does not
expect that hold. The hub fails the requests of a port whose device
has left at once with `STATUS_DEVICE_NOT_CONNECTED`. ReactOS 0.4.16's
`usbhub` (`drivers/usb/usbhub/ioctl.c`, `USBH_PdoInternalControl`,
which tests `USBHUB_PDO_FLAG_NOT_CONNECTED` before anything else) shows
the same design, and so does `usbport`'s mapping of
`USBD_STATUS_DEVICE_GONE` to `STATUS_DEVICE_NOT_CONNECTED`
(`drivers/usb/usbport/usbport.c`). So on every NT route (the WKN62K,
WKN6XP and WKN6X64 carriers, release and trace) the carrier puts a tap
between the image and the native lower device of a USB device, one
whose hardware IDs carry the `USB\` bus prefix. A device on another
bus keeps its native lower device outside the trace builds. The tap
has a known cost: it takes one IRP stack location, so an IRP sized for
the native lower device, with no location left for the tap to forward
it, is refused with `STATUS_INVALID_DEVICE_REQUEST` (`sysDispatchDevice`).
An image that sizes its IRPs from the device `NdisMGetDeviceProperty`
gave it has the location, as the images read through the trace
carriers have. Every URB of the device passes the tap, so the dispatch
finds it by its signature with no lock and no list walk. A count on the
tap orders that lookup against the removal, which waits only for a
dispatch that is taking its references, never for an IRP. The tap
marks itself gone when a URB completes with either status, and clears
that mark when a URB completes with success. Separately it marks
itself surprised when the route sees the PDO's `IRP_MN_SURPRISE_REMOVAL`
at the FDO, before the native NDIS does. With both marks it completes
each later URB itself with those two statuses, without forwarding it.
A start clears both marks. The rule needs both marks so that it is no
stricter than Windows. A surprise removal alone forwards URBs while
the stack still answers them. A device-gone answer with no surprise
removal also forwards URBs, as can happen around a port reset on a
present device. The tap answers early only what the native stack has
already answered for this device. On 2000 the rule replaces the
earlier one, which refused on either mark alone. It is laxer, and the
2000 pull still arms it, since the stack's first answers there are
device-gone and the surprise removal follows. Host tests cover each
mark alone (forwarded), both marks in either order (refused at once
with the native statuses), a resubmit loop of 200 reads in which only
the first reaches the stack, the references and allocations drained
after the tap's removal, the clearing on success and on start, a
device on another bus, and a removal racing a dispatch that has counted
itself on the tap (the removal waits for its references, and the IRP it
then forwards completes after the removal). Each test runs for the
2000 and the XP builds, release and trace.

### 5.4 Windows 2000 protocol lookahead

Windows 2000 SP4's NDIS.SYS 5.00.2195.6655 validates a protocol's
OID_GEN_CURRENT_LOOKAHEAD set before calling the miniport. It checks
the request's four-byte ULONG and rejects a value above its cached
maximum with NDIS_STATUS_INVALID_LENGTH. The native miniport set, when
needed, receives a four-byte ULONG. The Windows 2000 DDK's ndis.h and
ntddndis.h give the NDIS_REQUEST members and OID numbers.

WKNWPAP queries OID_GEN_MAXIMUM_LOOKAHEAD at bind and requests the
smaller of its 512-byte preference and a complete, nonzero reply.
A failed query, incomplete reply or zero maximum leaves the preference
at 512. The set request decides whether that value is accepted. The
directed filter remains required before publishing the binding. WKN6
retains its existing OID translation. The protocol still accepts EAPOL
only when NDIS supplies the complete frame.

The protocol host test models the native range check before the
miniport. It checks the exact OID payload sizes, maxima below, at and
above 512, and the fallback for failed, short and zero replies. Each
fallback is tested with an accepted and rejected set. A rejected set
closes the binding without setting the filter or publishing it.
The fix11 open trace on Windows 2000 SP4 shows a 220-byte maximum,
a successful four-byte set requesting 220 bytes, a successful packet
filter set and LIST returning one adapter. The regular open and WPA2-PSK
readings passed association and traffic. The final build with that
lookahead policy passed the fix12b open and WPA2-PSK readings (section 6.6).

### 5.5 The kernel names of the Windows 7 Atheros AR9220 driver

`athr.sys` (x86, 9.2.0.458; SHA-256 `1e549ef760b9d5a1245e76ca936f96472973e1c306bc83abf28fe104e4be7370`; the vendor's file, not tracked) imports 76 kernel and HAL names. RDC INF Converter's import analysis of it listed names as missing, or under the wrong provider, on three routes. Each name was read against the code that serves it, and the converter's catalog (`src/qa/infconv/drvnames.h`, generated by `src/installer/mkdrvnames.py`) was made to agree with that code. Route C gains `_chkstk` and four Windows 2000 fallbacks for the Intel images. This section records what was found and what was changed; the readings are in `docs/testing/athr-import-analysis.md`.

| Name | Windows 95 (route A) | NT 3.51 and NT 4.0 (route A) | Windows 2000 (route C, `/WKN6`) | XP and Server 2003 x86 (route C, `/WKN6`) |
|---|---|---|---|---|
| `_allmul`, `_aulldiv`, `_aullrem`, `_allshl`, `_aullshr` | Served: `WINWDM.386`'s kernel table (`src/kernel/vxd_loader.c`, `kernelExports`, over `src/host/hmath.asm`, which `src/qa/hmath_test.c` runs). The catalog held no 95 cell for them. | `WDMHOST.SYS`'s table (`src/host/hkernel.c`) on 3.51; the kernel's own export on 4.0 | The kernel's own export | The kernel's own export |
| `_chkstk` | Served: the same table, `_whChkstk` | Served: `WDMHOST.SYS`'s table | Not exported by the kernel. Record 0122 section 5.1 named `WKN6.SYS`'s own table for it, but the table held no entry: nothing served it. Now served (below). | As 2000 |
| `KeInitializeGuardedMutex`, `KeAcquireGuardedMutex`, `KeReleaseGuardedMutex` | Served under the WDM 6.00 option from `kernel/wdm600.c`'s `Wk600Exports` (record 0083, section 3.3); the catalog gave no 95 cell for them | Served under the WDM 6.00 option by `WhWdm600Exports` (record 0086, section 3.5) | Served: `Wk600Exports`, through `WKN6.SYS`'s table | As 2000 |
| `DbgPrintEx` | Served: the stage tables (`src/kernel/vxd_obj.c`) | Served: `WDMHOST.SYS` (`src/host/hkernel.c`) | Not exported by 2000. Served by `WKN6.SYS`'s own table (`ndis/wkn6xp2.c`, `WkXpExports`, the forms of `kernel/wdxpdebug.h`). Route C without `/WKN6` and the 2000 WKW120 route do not serve it (record 0042's held row), and the converter still says so there. | The kernel's own export |
| `InterlockedPopEntrySList`, `InterlockedPushEntrySList` | Served: the stage tables | Served: `WDMHOST.SYS` | Not exported by 2000. Served by the 2000 build of `WKN6.SYS` from the runtime table (`kernel/wdmrtl.c`, `WkRtlExports`) | The kernel's own export |

**What changed in the converter's catalog.** The generator reads `kernelExports` as well as the three stage tables for Windows 95 retail and OSR2, and gives `Wk600Exports` the code V (WDM 6.00 level) there at the lowest priority, because `WINWDM.386` consults that table under the option (`kernel/vxd_lookup.c`, `WkLoaderLookupWdm`). In both profiles, 12 empty cells gained WinWDM and 96 gained the 6.00 option. Five changed from WinWDM to missing. They are `KeSaveFloatingPointState`, `KeRestoreFloatingPointState`, `MmPageEntireDriver`, `MmResetDriverPaging` and `RtlAssert` (issue 0030). `WkLoaderLookup` first answers the section names from `WkSectionExports` (including the previously uncatalogued `ZwCreateSection`) and the two video mapping names. `RtlWalkFrameChain` answers before the refusal. Its conditional cell lists the WDM 6.00 option and narrowed SEH. The conditional cells also include `ExfInterlockedCompareExchange64` (CMPXCHG8B) and `MmBadPointer` (WDM 6.00 and a successful address reservation). The additional runtime prerequisites are recorded in the import analysis. The complete cell comparison against v1.4 is in [the import analysis](../testing/athr-import-analysis.md#2-windows-95-cells-changed-since-v14).

With `/WKN6`, the converter checks the wrapped vendor image against Route C's resolver order and derives its name sets from the loader sources (record 0111, I9). The NDIS 6 registration import selects the layer's table, native allowlist and fallbacks. On x86, after its pre-native overrides, either the native kernel or HAL can satisfy either import module. A name the resolver cannot bind is missing. A USB binding needs USBD.SYS present, an x64 WDF binding needs the own KMDF route chosen, and the local compare-and-exchange fallback needs CMPXCHG8B. The installed loader supplies evidence through its `.wk6cap` PE section with magic `WK6CAPS1` and version 1. Bit 0 advertises `_chkstk` and bit 1 advertises the four Windows 2000 `Wk2kExports` names. If a native lookup misses and the relevant bit is clear or the marker is absent, the converter reports the name missing. Other images in the package use ordinary classification. The NDIS 5.1 adoption option requires a positive `ndis.sys!NdisMRegisterMiniport` import in the same image and is withheld if that image imports `ndis.sys!NdisMRegisterMiniportDriver`. An image importing neither registration name, including a companion driver, receives a missing result where adoption would otherwise supply the name.

**What changed in the kit.** `WKN6.SYS` for Windows 2000, XP and Server 2003 x86 serves `_chkstk` from its own table, after the system's own export (`ndis/wkn6xp2.c`, `WkXpExports`). The probe is the compiler's stack probe as `src/ndis/wkn6lmath.h` already holds it for route B, shared through `src/ndis/wkn6chkstk.h`. The frame size arrives in EAX and the probe returns with ESP lowered by that size, each page touched in order from the top and both ECX and EDX preserved. Both the shared probe and `_whChkstk` recover the return address and ECX before moving ESP. A single load moves ESP using the saved stack slot, so there is no live data below ESP at an instruction boundary. No import is added to either `WKN6.SYS` build (`scripts/imports/wkn62k-wkn6.sys.allow`, `wkn6xp-wkn6.sys.allow` unchanged). The Windows 2000 build also serves `_alldvrm`, `_aulldvrm`, `KeRegisterBugCheckReasonCallback` and `KeDeregisterBugCheckReasonCallback` from `Wk2kExports` after the system lookup. The divide helpers come from `src/host/hmath.asm`. Both bug-check routines return FALSE because Windows 2000 has no reason-callback delivery in this loader. The Windows XP and Server 2003 x86 catalogs under `scripts/imports/systems` list all four names from the WDK 7.1 import libraries. Microsoft documents [KeRegisterBugCheckReasonCallback](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-keregisterbugcheckreasoncallback) from XP SP1, so for XP without a service pack the catalog is the evidence for the name. The XP and Server 2003 builds leave `Wk2kExports` out of the lookup.

**NT 3.1 to 4.0.** The converter reads the four guarded mutex names, including `KeTryToAcquireGuardedMutex`, from `WhWdm600Exports` and reports them under the WDM 6.00 option. Record 0086, section 3.5 describes the host's fast-mutex implementation.

**How it is tested.** `src/qa/infconv_test.c` (`athr_import_names`: the nine names on 95 retail and OSR2, NT 4.0, and 2000 and XP with `/WKN6`, with altered copies that must still be refused); `src/qa/wkn6names_test.py` (who serves `DbgPrintEx`, the SList pair, `_chkstk` and a `WkExtExports` name on 2000, and that XP and Server 2003 x86 export what the table would otherwise supply); `src/qa/wkn6xp2_test.c` (table entry and native precedence); `src/qa/wkn6diff_test.c` (the converter and the real x86 resolvers against the Windows 2000 SP4, XP and Server 2003 x86 export catalogs, with and without the NDIS 6 marker, loaded USBD and CMPXCHG8B); `src/qa/hmath_test.c` (the stack probe the 2000, XP and Server 2003 build serves, run beside `_whChkstk` with MSVC on the build host); a guest test driver, `src/qa/wkathp.c` (`WKATHP.SYS`, build group `athprobe`), importing every name of the table statically and calling each, including two calls through a fastcall prologue with a 0x2200-byte buffer and distinct arguments in ECX and EDX. A system thread runs the stack check on the VMM backend's 16 KB stack (record 0040), signals completion and terminates before DriverEntry returns. The probe sets and restores the debug filter bits used to check enabled and suppressed `DbgPrintEx` calls. A synthetic NDIS 6 guest miniport that imports the route C names and is bound by `WKN6.SYS` can exercise that route independently of any adapter. That miniport is still to be written. Guest readings and what each shows are in `docs/testing/athr-import-analysis.md`.

The differential test links the work-item override and NT supplement
lookups from their backend sources. A synthetic kernel export exercises
both layouts selected by the presence of `IoSizeofWorkItem`, including
the distinct local `IoTryQueueWorkItem` addresses. The host models native
exports and NDIS forwarders with mapped PE fixtures, initializes the
kernel and HAL tables for each case, and supplies generated address
tokens for the portable WDM 6.00, RTL and service tables. It models
backend readiness, the loader capability marker, USBD presence and CPU
capability. The Server 2003 comparison uses the XP loader table and
the converter's `ws03` target.

## 6. The order of the work, and how each system is read (d)

### 6.1 Subjects

- **The emulated MT7612U** (the QEMU model at its commit `d5bac0e`), with NETGEAR's `netr28u.sys` 5.01.29.0, its simulated access point offering an open and a WPA2-PSK network. The subject on every system; the x64 twin for the 64-bit rows.
- **The real TP-Link Archer T2UB Nano** (RTL8821CU, USB `0BDA:C820`) with TP-Link's `rtwlanu.sys` 1030.44.531.2021, passed through by the local device jobs of the T2UB rig lane, which owns the device, and the maintainers' test access point. Extra evidence on the systems where the rig reaches it (question 973).
- **The emulated Intel 4965AGN** (model commit `385228a`) with `netw5v32.sys` and `NETw4v32.sys`, for PCI.
- Record 0036's test miniport `WKWLTEST.SYS` stays the supplicant's own subject (task 6.9-R); this record's readings are of the Native 802.11 path.

### 6.2 What each reading shows

Each reading, on the system's own client of section 4, records the package, vendor image, layer, stub or host, door and supplicant SHA-256s and the level the image was told, and shows: the image bound and started; a scan listing the access point; a join to the open network, DHCP, pings of 32 and 1,472 bytes and a 1 MiB transfer; the same on the WPA2-PSK network (CCMP), the keys the face gave the image matching the model's; a leave and a rejoin; for USB, an unplug with the vendor halt handler shown to have returned, followed by a replug; an orderly shutdown after adapter removal and `HaltEx`, then the system shutdown (maintainers); and a shutdown with the adapter attached, the image's shutdown handler shown to have returned with no halt and the started stack notified (the replacement stack after a USB replug), since records 0085 (section 3.4) and 0043 (section 3.2) specify `MiniportShutdownEx(NdisShutdownPowerOff)`, not a halt, for an attached shutdown on route A (maintainers). Because NT 3.1's inbox TCP/IP has no DHCP client, static IPv4 stands for the DHCP item on that system (maintainers' ruling). Emulator readings are called so, single readings single. The key check, on the emulated subjects: the key the image was given is compared byte for byte with the key the emulated device itself recorded as installed (the model's own log), not with anything the guest reports; pairwise installs matched by peer address and direction, group installs by slot, each within the same association (as the Vista observer below). Below Vista the observation point is the layer's trace build (a test build, never shipped), which logs the DOT11 key requests it sends the image. On Vista the native NDIS sends them to the vendor's OID handler directly, so the route D trace build (a test build, never shipped) registers an observer in place of `MiniportOidRequest` that logs, with the native adapter handle and the association instance, each key install. The association instance is a count per adapter that the trace build moves at each successful association completion the image indicates (`NDIS_STATUS_DOT11_ASSOCIATION_COMPLETION` with `uStatus` 0; the trace build also wraps `NdisMIndicateStatusEx` for this, passing every indication on unchanged) and closes at each disassociation indication, so a failed attempt moves nothing and a rejoin to the same BSSID is a new instance; the reading pairs the instances in order with the model's own association log. It logs each `OID_DOT11_CIPHER_KEY_MAPPING_KEY` and `OID_DOT11_CIPHER_DEFAULT_KEY` set that installs a key (`bDelete` clear; deletions logged apart and never matched): for a key-mapping key its peer address and direction, for a default key its slot, the algorithm, and for CCMP the 16 key bytes taken out of the `DOT11_KEY_ALGO_CCMP` record (its `ulCCMPKeyLength` and `ucCCMPKey`, record 0115, section 3.6), the payload walked within the request: the `DOT11_BYTE_ARRAY` header inside `InformationBufferLength`, the entries starting at `offsetof(DOT11_BYTE_ARRAY, ucBuffer)` (12; the header's own size field says 16, `sizeof`), its `uNumOfBytes` at most what follows offset 12; then entry after entry of the packed `DOT11_CIPHER_KEY_MAPPING_KEY_VALUE` records, each needing its 20-byte fixed part first; a delete entry (`bDelete` set) read for its peer and direction only, its `usKeyLength` ignored as the documentation says, the entry taken as its fixed part alone, and logged as a delete; an install entry then needing its `usKeyLength` bytes inside `uNumOfBytes`; the default-key OID's `DOT11_CIPHER_DEFAULT_KEY_VALUE` checked the same way (its 22-byte fixed part, then for an install its key bytes; a default-key delete, `bDelete` set, read for its slot only, its `usKeyLength` and any payload ignored, and logged as a delete) and each association status buffer checked for the fields read (`uStatus` at 12 of the association completion) before it is read; an install's CCMP record needing its fixed part and its `ulCCMPKeyLength` of 16 inside the entry; an entry failing a check ends the walk, it and the rest logged as malformed and never matched, the entries before it kept, and calls the vendor's handler unchanged. A pairwise install is matched with the model's by peer address and direction, a group install by slot, each within the same association. The real T2UB has no emulator-side log: its readings show the join, DHCP and traffic on the WPA2-PSK network, which cannot happen with a wrong key. On Vista (route D, no face) the reading also shows, from the trace, the outer and ExtSTA revisions and sizes and the capability mask delivered to the native NDIS, for the MT7612U the eight `cng.sys` imports bound to the provider the reading of section 3.4 found, and WLAN AutoConfig joining the open and the WPA2-PSK (CCMP) networks with traffic as above; the Ethernet readings of route D are run again on the same image. On the XP family both clients are read where both are offered: Wireless Zero Configuration joining, then the supplicant after the handover (record 0036, section 3.11).

### 6.3 The order

| Step | What | Reads on | Depends on |
|---|---|---|---|
| 0 | Record 0115's first XP reading and its merge | XP SP3 (T2UB, MT7612U) | record 0115's lane |
| 1 | The face on routes A and B (2000): the `ndis6` group and the `WKN6_NDIS50` build; the host's door made for route A (section 3.1, item 5); `WkCngExports` and the WDM 6.00 name table among `wkn6load.c`'s resolvers; the end-to-end host test of section 6.4 | NT 4.0 and 2000 SP4 with the supplicant, then 95 OSR2, NT 3.51, Server 2003 x86 under Wireless Zero Configuration, then NT 3.5, 3.1 and 95 RTM | step 0; record 0116 merged |
| 2 | Route D: the Native 802.11 attributes and the `cng.sys` resolver for Vista (section 3.4), host tests at both widths | Vista RTM (6.0) x86, Vista SP2 (6.1) x86, then RTM and SP2 x64 | the own KMDF pair's Vista readings; for x64, the extension of record 0121 for Vista (section 3.4), for the readings only |
| 3 | The 64-bit face (section 3.3), host tests | XP x64, Server 2003 x64 | record 0121 (for the reading only) |
| 4 | The face in record 0119's layer, and that layer's companion and stub taking the Wi-Fi images' module-qualified names (section 5.1, "Windows 98 and Me") | 98 SE and Me in v1.3; first edition next release | record 0119 |
| P1 | The 4965's names (section 5.1, provider by provider); the AC series measured and its names served | the 4965 model on each system of section 6.5's PCI column, in that table's order | the model joining under Windows 7; records 0118, 0119, 0120, 0121 for their systems |

Step 4 builds the face for Windows 98 SE and Me in v1.3. Section 6.5 lists the readings there and those still owed. Step 2 and the Native Wi-Fi work for Windows 98 First Edition and Vista are next-release work (maintainers).

Steps 1, 2, 3 and P1's code can run side by side once step 0 merges; the readings wait for the dependencies named.

*Open for route C's branch (an independent review):* step 0's XP SP3 reading needs route C's `sscanf_s` binding and the MT7612U's `WkCngExports` hook on route C, which this order places in step 1; that branch puts both in step 0, or makes them an explicit dependency of that reading.

### 6.4 Host tests

Each fails before its code exists (`src/qa`, `make check`):

- **Per route, with the face.** Route A uses `wkn6routea_wifi_test`. Routes B on Windows 2000 and C on x86 use the stub fixtures below. Record 0119 covers the 98 family. The route integration tests cover scan, connection, keys and media-specific status forwarding.
- **Release images.** `wkn6release_wifi_test.py` looks for a signature
  from the linked face's OID table in the five images listed in section
  6.7, including `N51/WKN6R.SYS`.
  The strict import audits require the five face images and audit their
  imports. The host check reports and skips unbuilt images. The signature
  shows the face's table is linked; the core's hooks are held by the same
  define in each builder's flag list.
- **XP and Server 2003 x86 registration.** `wkn6sys_wifi_test` runs the
  Ethernet cases and starts a fake ExtSTA adapter through the NDIS 5.1
  callbacks. It reads the medium and 802.11 capability and checks teardown.
- **Windows 2000 registration.** `wkn6sys50_wifi_test` runs the Ethernet cases
  and starts a fake ExtSTA adapter through the NDIS 5.0 callbacks. It checks
  the hang-check slot even without a vendor hang handler, the request-timeout
  flag, the 802.3 medium, the 802.11 capability query and teardown.
- **End to end, door over face.** The host's door (`wkndwpa.c`) and the protocol doors' shared part over the layer with the face over the fake image: the supplicant's association order (record 0036, section 2) as OID sets through the door, an EAPOL message 4 and the pairwise key set behind it by the send fence, the fake image receiving the CCMP key-mapping key the face builds, a media disconnect reaching the session.
- **Route A door.** The host's door made at an NDIS 5 miniport's registration, or at a route A wrapper's first adapter when only route A wrappers register, once, on that driver object; refused to `NdisMDeregisterDevice`; kept when the adapters go; a route A adapter listed through it (`wkn6routea_test`, variant `door`); the owning wrapper withdrawn with a door handle open and another wrapper's adapter present, the open handle's controls, cleanup and close still answered by the door and the other adapter still listed; end to end over the face (`wkn6routea_wifi_test`).
- **Route D.** The Native 802.11 attributes at outer revisions 1 and 2, each with ExtSTA revisions 1 and 2, on native 6.0 and 6.1: the outer record lowered below 6.20, the ExtSTA record lowered on 6.0 under either outer revision and passed on 6.1, the safe-mode field given as TRUE only for bit 0 (cases 0, bit 0, bit 1 alone, reserved bits, bit 0 with others); the capability mask given as exactly the ExtSTA bit (4) from images setting 4, 5, 0Dh and 80000005h, and an image setting the station bit (1) alone, or no ExtSTA bit, refused; short sizes, wrong nested types and revisions, a count with a NULL pointer and a pointer with a zero count, misaligned pointers, oversized counts and an overflowing product each refused with nothing given to Vista; the one block's seven rebased pointers each inside it with its own range; the lifecycle through the registered callbacks themselves (the route D fixture `wkn6vsys_test` calling the wrapped `MiniportInitializeEx` and `MiniportHaltEx` as the native NDIS would): two live adapters with distinct handles and contexts, registration attributes refused by the native NDIS leaving no context recorded, an initialization failing after a successful attribute call, a rejected replacement leaving the earlier block current, halt receiving the vendor's original context, and each step freeing only that adapter's block, none leaked; the image's own record unchanged; the medium passed; the trace build's observer over a failed connection attempt, a successful join and a rejoin to the same BSSID (three attempts, two association instances), and key requests with several entries: an install and a delete mixed in one request, a delete whose ignored `usKeyLength` is nonzero followed by a valid install (the install found at the delete's fixed size), a default-key delete with a nonzero ignored length, a request whose later entry is truncated (its earlier entries kept, the truncated one and after logged as malformed), a truncated default key and a short association indication (neither read past its end). The `cng.sys` resolver through the loader: the eight names bound from the provider's table; the provider started and its device opened at the mapping's bind and kept open while its image is mapped, released after it and at once on a failed bind; a provider that does not start, whose device cannot be opened, or whose extension's signature, version or table does not match refused without binding anything; a name missing from the table refusing the image without reaching the kernel resolver; each mapping holding its own reference from its bind, a failed bind releasing it at once, the provider already loaded before the mapping, the reference released only after that mapping's image's last callback and unmap, and a second mapping's bind of a `cng.sys` image refused by the exclusive open with the first unaffected; through the real installation path: a `cng.sys` image and an image without it installed in both orders, each service given its own `WKN6.SYS` copy and both bound, and a second `cng.sys` image refused on the target with its message and no service left behind, the first still bound, tested both through Setup and through two packages the INF Converter wrote independently (one of them before the first was installed) installed on the same Vista guest; read once on Vista; the Vista readings otherwise load the MT7612U alone. If the Vista probe below fails on a build, that build's MT7612U cell stays open until a qualified provider or a replacement subject is agreed.
- **64 bits.** The three structures of section 3.3 at both widths against the compilers' layouts; the face's converters run at both.
- **PCI names.** `_chkstk` and `NdisCopyFromNetBufferToNetBuffer` over chains, offsets and short destinations, as their documentation gives them; each name of section 5.1 resolved through the actual resolver of each loader from its named provider (`_chkstk` through `WDMHOST.SYS`'s and the VMM backend's kernel lookups and the 2000 build's table), and on the XP and Server 2003 builds from the native export first; each served function called through the address the resolver returned (`_aulldvrm` over its quotient and remainder cases, the bug-check pair answering FALSE through the 2000 build and the Windows 95 6.00 bindings, and TRUE on valid registration and deregistration through WDMHOST.SYS on NT 4.0 (record 0165, section 7), the SList pair over a list).

### 6.5 Acceptance, system by system

v1.3 Wi-Fi covers Windows NT 3.1 to 4.0, Windows 95, Windows 2000, Windows XP and Windows Server 2003, including XP and Server 2003 x64, and the NDIS 5 supplicant on Windows 98 First Edition, Second Edition and Me. On Windows 98 Second Edition and Me, v1.3 includes the Native 802.11 face and claims only the Intel 4965 with Windows 7 `netw5v32.sys`, on the emulator readings of trace builds with the USB tap in record 0119, section 5 (maintainers). A reading of the v1.3 build is owed. Native Wi-Fi on Windows 98 First Edition and Vista comes in the next release (maintainers).

The MT7612U reading on Windows 98 SE and Me is owed and needs the 98-family CNG integration, which comes in the next release (maintainers). The real T2UB reading on Windows 98 SE and Me is owed. Its driver has no `cng.sys` imports. On both editions of Windows 98 and on Me, the v1.2 WPA/WPA2 supplicant remains available for vendor NDIS 5 Wi-Fi cards. On First Edition it continues to require the NDIS 5.0 supplement. On Windows 98 Second Edition and Me, v1.3 keeps RTL8111E translation, route B Ethernet for e1000 and USB RTL8157, and the Me teardown fix (maintainers).

Each cell is one reading of its own, recorded with its result. USB: the emulated MT7612U with `netr28u.sys` 5.01.29.0, the x64 twin from the same package on the x64 rows. PCI: the emulated 4965AGN with `netw5v32.sys` 12.4.1.4 and `NETw4v32.sys` 11.5.0.32 on x86; on x64 their AMD64 counterparts of the same two versions: `netw5v64.sys` 12.4.1.4 with its INF `netw5v64.inf` from the Windows 7 SP1 x64 driver store, and `NETw4v64.sys` 11.5.0.32 with `NETw4v64.INF` (its `PCI\VEN_8086&DEV_4229&SUBSYS_11028086` entry) from Intel's Vista and Windows 7 AMD64 package; the XP x64 file `NETw4x64.sys` 11.5.0.36 is an NDIS 5 driver and not a subject. Before any x64 row, section 2.1 records for each its package (source and file SHA-256), INF, driver binary, version and SHA-256, and the INF line that matches the model's own hardware ID (`PCI\VEN_8086&DEV_4229&SUBSYS_11028086`, the id the model presents); a package whose version differs or whose INF does not match that id is not a subject (a catalog package for another device id, such as `8086:422D`, is not taken), and a row without a qualified subject stays open, not skipped. Each Intel image is qualified on the model before any downlevel row reads it: its Windows 7 control reading (x86 for the x86 files, x64 for the x64 ones) is one of two: for the inbox driver (`netw5v32.sys`, `netw5v64.sys`) a clean Windows 7 image that binds its own inbox package, nothing supplied; for Intel's package (`NETw4v32.sys`, `NETw4v64.sys`) a separate clean image on which the inbox package for the device is removed from the driver store first and Intel's is installed by selecting its own INF explicitly through the documented driver-installation path (`UpdateDriverForPlugAndPlayDevices`) (record 0115 saw Windows 7 choose the inbox driver over a supplied package); each records the SHA-256 of the binary the system actually loaded (from the loaded-module list), and joins both the model's open and its WPA2-PSK (CCMP) network; a control whose loaded binary is not the subject's does not qualify it. The guests' service levels: NT 4.0 SP6a, NT 3.51 SP5, NT 3.5 and 3.1 as installed, Windows 95 RTM and OSR2, 98 first edition and SE, Me, 2000 SP4, XP SP3, Server 2003 SP2 and XP Professional x64 Edition SP2, whose Wireless Zero Configuration includes WPA2 (security advisory 917021 gives the update for XP SP2 and describes this support as part of Server 2003 SP2 and its x64 editions, so no separate update is installed), Vista RTM and SP2. Before each XP-family native-client run the reading records that the Wireless Zero Configuration service is installed, running and enabled for the adapter. Each reading as section 6.2 says.

The table gives the readings required for Native Wi-Fi acceptance. Recorded results
appear in the readings below and in the cited records.

| System, width | Route | Client | USB prerequisite | PCI prerequisite |
|---|---|---|---|---|
| NT 4.0 x86 | A | `WKWPASVC.EXE` and `WKWPA.EXE` | step 1; record 0116 merged | step 1 (the route and client); step P1; record 0112 merged |
| NT 3.51, 3.5 x86 | A | `WKWPASVC.EXE` and `RDCWPA3.EXE` | Step 1; record 0116 merged. Cells open: single QEMU readings used `--native-wifi` with DHCP. Section 6.2 readings on the release image are owed (question 961). [Readings](../testing/native-wifi-readings.md#windows-nt-31-35-and-351) | step 1 (the route and client); step P1; record 0112 merged |
| NT 3.1 x86 | A | `WKWPASVC.EXE` and `RDCWPA3.EXE` | Step 1; record 0116 merged. Cell open: single QEMU readings used `--native-wifi` with static IPv4. The DHCP exception for section 6.2 accepts static IPv4 on NT 3.1 because its inbox TCP/IP has no DHCP client (maintainers). A section 6.2 reading on the release image is owed (question 961). [Readings](../testing/native-wifi-readings.md#windows-nt-31-35-and-351) | step 1 (the route and client); step P1; record 0112 merged |
| Windows 95 RTM, OSR2 | A | `WKWPA.EXE` | step 1; KMDF 1.9 on Windows 95 (record 0084) | step 1 (the route and client); step P1; record 0120 |
| Windows 98 first edition | B-FE | `WKWPA.EXE` over `WKNWPA.VXD` | Next release: step 4, record 0119 and question 971's reading | Next release: step 4, step P1 and record 0119's PCI part |
| Windows 98 SE, Me | B | `WKWPA.EXE` over `WKNWPA.VXD` | MT7612U and T2UB readings owed; MT7612U needs next-release 98-family CNG integration (maintainers) | Intel 4965 with Windows 7 `netw5v32.sys`, emulator readings of trace builds with the USB tap on both systems; a reading of the v1.3 build is owed (record 0119, section 5) |
| Windows 2000 x86 | B | `WKWPASVC.EXE` and `WKWPA.EXE` over `WKNWPAP.SYS` | step 1; the tracked `WKN6.SYS` 2000 build | step 1 and that build (the route and client); step P1; record 0118's 2000 part |
| XP SP3, Server 2003 SP2 x86 | C | Wireless Zero Configuration, then the supplicant after the handover | step 0; record 0115. XP proof runs cover both clients (section 6.7). Release-image readings are open on both systems | step 0 (the route and client); step P1; record 0118 |
| XP x64 SP2, Server 2003 SP2 x64 | C | Wireless Zero Configuration (64-bit), then the supplicant under WOW64 over `WKNWPAP.SYS` amd64, both read | Step 3, record 0121 and the AMD64 door (record 0036, R11); both clients read in open and WPA2-PSK mode through the TEST-ONLY trace carrier (below); release-image reading open | Step 3 and the AMD64 door for both clients, step P1 and records 0121 and 0118 at 64 bits; PCI readings owed |
| Vista RTM x86, Vista SP2 x86 | D | WLAN AutoConfig | Next release: step 2; the own KMDF pair's Vista readings | Next release: step 2 (the route); step P1 (Vista's own NDIS, no hardware code needed) |
| Vista RTM x64, Vista SP2 x64 | D | WLAN AutoConfig | Next release: step 2; the extension of record 0121 for Vista | Next release: step 2 (the route); step P1; the same extension |

#### XP x64 and Server 2003 x64 Wireless Zero Configuration readings

Each job below passed the applicable section 6.2 gates in one MT7612U
QEMU reading with native Wireless Zero Configuration. Each queue record
ended with exit 0. The installed `WKN6.SYS` in these readings was the
**test-only trace carrier** from `wkn6x64wifi`, built with `WKN6_TRACE=1`
and `x64-route-c-evidence.patch`. No release image carries that evidence
patch or trace build.

| Guest | Mode | Guest queue job |
|---|---|---|
| XP Professional x64 Edition SP2 | Open | `nwmt4-x64-xp64-open-r6` |
| XP Professional x64 Edition SP2 | WPA2-PSK (CCMP) | `nwmt4-x64-xp64-wpa2-r7` |
| Server 2003 x64 SP2 | Open | `wifi-2003x64-open-r2` |
| Server 2003 x64 SP2 | WPA2-PSK (CCMP) | `wifi-2003x64-wpa2-r2` |

The four job verdicts and staging logs identify the same SHA-256s.
These identify the staged image files, with the carrier unwind and
vendor bind/start recorded in the run:

| File | SHA-256 |
|---|---|
| AMD64 route C trace carrier `WKN6.SYS` | `a6e89c6ff2ca6300503f8725a3fa443e168b3eb00c513cdea7ca30b2f34c8f75` |
| Windows 7 AMD64 vendor driver `netr28ux.sys` 5.01.29.0 | `5d767bdd0442ca5f4b295c66e361a72dd27a8813b0a39d77462724e88f502687` |
| QEMU executable with the MT7612U model | `045af9c5d3fd1bcb306377a439090254ea2909e2ec7ee7bbbab9e66ef6c91606` |

Each guest recorded WZC running and enabled on the adapter, a visible
scan result, carrier unwind lookup, vendor start and NDIS level 6.20
as reported by the route C carrier to the vendor miniport. The guests'
own NDIS is 5.2.
The verdicts and audits show association, DHCP, 32- and 1,472-byte echo
replies, verified 1 MiB transfers in both directions, leave and rejoin,
USB withdrawal and replug with DHCP and 32-byte echo replies again, and
both adapter instances halted before orderly QEMU shutdown. Each WPA2
reading matched the layer's pairwise and group CCMP keys byte for byte
against the model's installs in all three associations.

The XP readings are recorded in the `nwifi-mt` run 4 report and each
job's `verdict.json` and `audit-x64-r5.json`. The Server 2003 readings
are in the `wifi-2003x64` report and each job's `verdict.json` and
`independent-audit.json`. The four readings satisfy the native-client
part of the USB cell with the trace carrier.

#### XP x64 and Server 2003 x64 WOW64 supplicant readings

The rigD report records one MT7612U QEMU reading per job. Each exited
0 and passed all applicable gates (41 for each open reading, 42 for
each WPA2-PSK reading). The R11 x86 supplicant service and window ran
under WOW64 over the AMD64 `WKNWPAP.SYS` after the Wireless Zero
Configuration handover. The rig verified that the supplicant marked
the adapter unserved and made no wireless writes while WZC was running.
It then stopped and disabled WZC through the native Service Control
Manager and verified that the supplicant served the same adapter.

| Guest | Mode | Guest queue job |
|---|---|---|
| XP Professional x64 Edition SP2 | Open | `wifi-amd64door-mt-xp64-open-r4` |
| XP Professional x64 Edition SP2 | WPA2-PSK (CCMP) | `wifi-amd64door-mt-xp64-wpa2-r4` |
| Server 2003 x64 SP2 | Open | `wifi-amd64door-mt-2003x64-open-r2` |
| Server 2003 x64 SP2 | WPA2-PSK (CCMP) | `wifi-amd64door-mt-2003x64-wpa2-r2` |

The earlier jobs record rig defects, with a Have Disk helper timeout
in `wifi-amd64door-mt-xp64-open-r1`, a leave-reply line-ending check
failure in `wifi-amd64door-mt-xp64-wpa2-r1`,
`wifi-amd64door-mt-2003x64-open-r1` and `wifi-amd64door-mt-2003x64-wpa2-r1`,
cancellation before boot in `wifi-amd64door-mt-xp64-open-r2` and
`wifi-amd64door-mt-xp64-wpa2-r2`, and a mishandled vendor prompt during
replug in `wifi-amd64door-mt-xp64-open-r3` and `wifi-amd64door-mt-xp64-wpa2-r3`.

The XP acceptance jobs installed the native protocol with the scripted
INetCfg helper after the Have Disk helper timeout. At replug the XP rig
selected Continue Anyway on the vendor's Hardware Installation prompt,
then verified automatic Plug and Play return, carrier and door rebinding
and traffic after replug. DHCP was checked by matching the model
adapter's MAC to its WMI configuration, with the packet verifier also
checking DHCP and ICMP. The runs used QEMU's restricted network and a
local transfer peer.

All four jobs used the same vendor driver, QEMU model build and
**TEST-ONLY route C trace carrier** as the native-client readings above.
No release image carries this trace carrier. The carrier reported
NDIS 6.20 to the vendor miniport. Each reading verified scan, association,
DHCP, 32- and 1,472-byte pings, byte-for-byte 1 MiB transfers in both
directions, leave and rejoin, USB withdrawal and return, carrier unwind,
and both adapter instances halting at orderly shutdown. Both WPA2-PSK
readings matched the layer and model CCMP keys in all three associations.

| File | SHA-256 |
|---|---|
| Windows 7 AMD64 vendor driver `netr28ux.sys` 5.01.29.0 | `5d767bdd0442ca5f4b295c66e361a72dd27a8813b0a39d77462724e88f502687` |
| TEST-ONLY AMD64 route C trace carrier `WKN6.SYS` | `a6e89c6ff2ca6300503f8725a3fa443e168b3eb00c513cdea7ca30b2f34c8f75` |
| QEMU executable with the MT7612U model | `045af9c5d3fd1bcb306377a439090254ea2909e2ec7ee7bbbab9e66ef6c91606` |
| R11 kit parent `SETUP.EXE` | `145d24e2bfd3e03055dc467a66a3086dac0e65004fd224ad39a8de0fbb2ee298` |
| R11 AMD64 door source `WKNWPA64.SYS` (installed as `WKNWPAP.SYS`) | `b789329ef3509d3039a0048d25529a326686bd611651ecbae4e662d5aba250d8` |
| R11 WOW64 `WKWPASVC.EXE` | `cc629a41bdf00fb28dea09cf72d12e35ff7f60f886e700fa340262b63e78c213` |
| R11 WOW64 `WKWPA.EXE` | `efad89f95aa737c2c21bca1dcdb4bfd36124935c4b5af7436eb53b1435e568cc` |
| Packet and key verifier | `46f03e63eb57ae87d11a35f0bcbb5c2ca080a12417189c4915bb0beb14df8161` |
| Transfer helper `transfer.vbs` in both source stages | `d535857d4bd81cebd907142e9dd45a8c8cba23f77cddbdbc9127036486f10c4d` |
| Staged `TRANSFER.VBS` in all four job verdicts | `bd444dee26758b03418759d00b509270c2c5b61db37d7b4e65d0da1c6578d367` |

The rigD report prints 63 hex digits for the transfer helper. The source
digest above was computed from both retained stage files.

The x64 MT7612U USB cell now has open and WPA2-PSK emulator readings
for both clients on both guests through the test-only trace carrier.
Readings of a release image and the 64-bit PCI readings under record
0118 remain open. The XP Have Disk installation path remains unread to
completion in this rig. xHCI readings and record 0036 section 6's R11
QEMU usb-net fixture readings with WKWLTEST are separate.

### 6.6 Windows 2000 SP4 MT7612U readings

Single QEMU readings on the local box with TCG, full-speed PCI OHCI and
Windows 2000 SP4 x86. Route B Native Wi-Fi works in this configuration
with the emulated MT7612U and its official Windows 7 driver,
`netr28u.sys` 5.01.29.0 (SHA-256
`ced3a6d673d4604629dfa1980a7493fda45a1d1320db183b4afbe1d427a2d4c6`).

| Reading | WKN6.SYS SHA-256 | debugcon-b1.log SHA-256 | Result |
|---|---|---|---|
| `nwifi2k-w2k-open` | `e950b3a6339269b075e5ea29ff4399a4a32d734f386cfc49479dd4494a08f463` | `bcdd9ed738fa4487a1ef9fab2ec7daab7aa5c2c7fc533d417e5047bb13f02df8` | Failed, timed out in a reboot loop. The open overlay yielded 38 kernel dumps (one `0x50`, 37 `0x1E`). The dumps implicated XP-only WMI/WPP callback registration, fixed in `3b71e5122`. |
| `nwifi2k-w2k-wpa2` | `e950b3a6339269b075e5ea29ff4399a4a32d734f386cfc49479dd4494a08f463` | `bcdd9ed738fa4487a1ef9fab2ec7daab7aa5c2c7fc533d417e5047bb13f02df8` | Failed, timed out before the supplicant phase in the same reboot loop (identical debugcon capture). |
| `nwifi2k-w2k-open-fix2-trace` | `f719d5c45895ff7c1490cea5db4ea67aa015491538728b2faa9a4fd2ef2314ab` | `d76112ea3cf5aac516b81dd01a50396212a187550f952c3f630fd04d7e9d5037` (15,509-byte capture) | Failed. With the WMI callback wrapper, install returned zero and the ROM patch reached endpoint 8. The native stack refused the 8,200-byte firmware ILM bulk OUT against its 4 KiB pipe limit. The model received no ILM transfer and the vendor's `MiniportInitializeEx` returned `0xc0000001`. The rig reached the supplicant phase and stopped at its `taskkill` step. |

The later `nwifi2k-w2k-open-fix4-trace` capture
(`debugcon-b1.log` SHA-256
`ef4b520a054e29cf2d2b54152bac0f3ba291c620b9bdb464f4f9679a88cbd4b1`,
33,310 bytes) records
`URB_FUNCTION_SELECT_CONFIGURATION` completing successfully. Both
8,200-byte outbound `URB_FUNCTION_BULK_OR_INTERRUPT_TRANSFER` submissions
complete with NTSTATUS `0xc000000d` and USBD status `0x80000300`. A
16-byte OUT succeeds and reaches the model between the firmware failure
and adapter teardown. The trace sees only the legacy functions
`0x0000`, `0x0008`, `0x0009`, `0x000b` and `0x0013` before the
adapter fails. Section 5.3 gives the native 4 KiB limit check that explains
the rejection. The trace does not print the selected pipe's limit.

The next attempts isolated the remaining bind failure and the pipe-limit
regression:

| Reading | Result |
|---|---|
| Fix6 (`nwifi2k-w2k-open-fix6`, `nwifi2k-w2k-open-fix6-trace`, `nwifi2k-w2k-wpa2-fix6`) | Raising the bulk OUT pipe limit to 12 KiB let the firmware run. The supplicant door found zero adapters. |
| Fix9 (`nwifi2k-w2k-open-fix9`, `nwifi2k-w2k-open-fix9-trace`, `nwifi2k-w2k-wpa2-fix9`) | The firmware ran and the supplicant door still found zero adapters. |
| `nwifi2k-w2k-open-fix10-trace` | `NDIS.SYS` rejected the 512-byte lookahead set above its cached maximum with `NDIS_STATUS_INVALID_LENGTH`. `WKNWPAP.SYS` rejected the bind. Fixed in `b6954dd63` (section 5.4). |
| Fix7 and fix8 (`nwifi2k-w2k-open-fix7-trace`, `nwifi2k-w2k-open-fix8`, `nwifi2k-w2k-open-fix8-trace`) | The descriptor-snapshot change regressed pipe qualification, so the raised cap was never applied. The jobs were cancelled after capturing the evidence. Fixed in `6e6a57a88` (section 5.3). |

The three fix11 jobs finished with queue state `done` and exit 0. They used
the `b6954dd63` images and rig-11's `leg-2000.ps1` (SHA-256
`9099ed3dbba9f83a9608d06bd0add9e9240bff31acd79675fe81fd4d0b9250b1`).

| Image | Regular SHA-256 | Trace SHA-256 |
|---|---|---|
| `WKN6.SYS` | `4b3ca401a58db7cca65a68bf0b04820ceb79255ad981a07151096f7f3f6234e1` | `ea2eb1c06233f71d06d29a5b45527fe8dda0568344a8b8f9b7ae157db036c967` |
| `WKNWPAP.SYS` | `27127ff5b4b79c84e3d333a2c170056c72053e509f7b7eddb0aafbcff306d7b8` | `3252849e37c62ec6b6ca21cea97f5844adef78d6b199aeb87511df57aaae9e8b` |

Each passed all five checks: join, DHCP, 32-byte ping, 1,400-byte ping
and a 1 MiB TFTP transfer matching the `1MIB.BIN` fixture (SHA-256
`c74f1c7fc026aff60001cd247285514184d758956028ae83813f3d108ee1f5fa`).
The evidence is under `nwifi2k/<reading>/2000` in the VM results root.

| Reading | Network and build | `host.log` SHA-256 |
|---|---|---|
| `nwifi2k-w2k-open-fix11` | Open, regular | `f101d188f196fa94cd054b0629a7210ce49338fe44c8a0f9b232d05492cff4d1` |
| `nwifi2k-w2k-wpa2-fix11` | WPA2-PSK, regular | `dbab9e759d218845421a1496b4c158da2bfb1f039bad056ea2197c201cf4bb1f` |
| `nwifi2k-w2k-open-fix11-trace` | Open, trace | `fd45595dd9f817746b990da9d64657e68d67eee56872049ca77cb6ae6ea19386` |

The two fix12b readings used the final-head (`fe86df581`) images and
rig-12's `leg-2000.ps1` (SHA-256
`17b37954bcd0eaf63e1c7198a30824ab4ede6e99c4af05f25dc8562c70c800bd`).
The images in both guest media match the regular rig-12 stage.

| Image | SHA-256 |
|---|---|
| `WKN6.SYS` | `237baaf5e0100f4756cf2645fbff0dffdb84eb9b1d1c19daa56c896f96756ccc` |
| `WKNWPAP.SYS` | `aab2d58219cf33e3718dba2ba1e0b5545d3d8c69e3d9eb47ad30c236a30b94fa` |

| Reading | Network and build | `host.log` SHA-256 |
|---|---|---|
| `nwifi2k-w2k-open-fix12b` | Open, regular | `27dd2e3a66665f102c536fce4b3065f0cb9d4b9e371fc4eff0804f232d9d684a` |
| `nwifi2k-w2k-wpa2-fix12b` | WPA2-PSK, regular | `706db86f41b728e4611a632348f24ca4c485d340f4ea2378f22d28c4ff547833` |

| Check | Open | WPA2-PSK |
|---|---|---|
| `door-install` | PASS | PASS |
| `supplicant-control` | PASS | PASS |
| `supplicant-door` | PASS | PASS |
| `supplicant-ping` | PASS | PASS |
| `scan` | PASS | PASS |
| `join` | PASS | PASS |
| `dhcp` | PASS (first try) | PASS (first try) |
| `ping-small` | PASS | PASS |
| `ping-1400` | PASS | PASS |
| `transfer-1mib` | PASS | PASS |

All logged verdicts were PASS in both readings.

The incomplete fix12 jobs were superseded by fix12b and are excluded from the results.

MT7612U readings on real hardware, on other Windows 2000 service packs
and with UHCI remain due. The full acceptance matrix in section 6.5
remains open.

For the RTL8153 48 KiB bulk IN case, the earlier WKN51U trace image
passed traffic on UHCI. Guest readings with the default image and on
OHCI remain due (record 0044, section 3.4.1).

### 6.7 x86 MT7612U proofs and Ethernet rereads

#### Release face builds

The normal builds under question 961 use `WKN6_NATIVE_WIFI` and link
`wkn6wglue.c` and `wkn6wifi.c`. The strict import audit requires all five
face images under `src/build`.

| Route | Image | Build group or target |
|---|---|---|
| A, Windows 95 and NT 3.1 through 4.0 | `WKNDIS6.SYS` | `build_msvc.py ndis6` |
| B, Windows 98 SE and Me | `N51/WKN6R.SYS` | `build_msvc.py ndis51vxd` or `build_msvc.py wkn6r` |
| B, Windows 2000 | `WKN62K/WKN6.SYS` | `build_msvc.py wkn6` |
| C, XP and Server 2003 x86 | `WKN6XP/WKN6.SYS` | `build_x64.py wkn6xp` |
| C, XP and Server 2003 amd64 | `WKN6X64/WKN6.SYS` | `build_x64.py wkn6x64` |

The amd64 `WKNWPAPX64/WKNWPAP.SYS` image is the supplicant protocol door.
The layer and face run in the amd64 carrier. Native Wi-Fi on Windows 98
First Edition is planned for the next release (maintainers) and still
needs its routed-stub entry points (record 0119, section 4.11). Vista
uses its own Native Wi-Fi stack.

Owed before the tag: the Ethernet reread on the amd64 release carrier
with the face, and the release-image rereads on the post-fold images
(each reading records the SHA-256 of the image it read), route by route.

#### Earlier x86 readings

These single QEMU emulator readings used the MT7612U model at `d5bac0e`
and NETGEAR's official A6210 Windows 7 x86 driver `netr28u.sys` 5.01.29.0.
The instrumented proof carriers were built from `fc9752838` with the
Native 802.11 face. The non-trace release images built from `789189009`
were read for Ethernet only. Wi-Fi runtime parity is still owed on the
release images.

NT 4.0 SP6a, Windows 2000 SP4 and XP SP3 x86 passed the USB gates on
their proof carriers. Server 2003 SP2 x86 remains **OPEN**. The Server
2003 RTM WPA2 supplicant run is superseded and excluded from the SP2
cell. The model has no x86 SP2 base available on either eligible host.

The passing legs observed vendor bind and start, scan and association,
DHCP, 32- and 1,472-byte pings, verified 1 MiB in each direction, leave
and rejoin, unplug and replug, and orderly guest shutdown after vendor
`HaltEx`. The passing WPA2 legs on NT 4.0, Windows 2000 and XP compared
the face's CCMP pairwise keys by peer and direction and group keys by
slot against the model log within each association. The XP supplicant
legs also verified refusal while WZC owned the adapter and acquisition
after handover. The vendor was told NDIS 6.20 in every passing leg.
NT 4.0 also recorded WDM 6.00 for the vendor.

| Route and image | Instrumented proof SHA-256 | Release SHA-256 |
|---|---|---|
| A, NT 4.0, `WKNDIS6.SYS` | `25abf6c464c5d5958f7ba06addd3aca71fc30080138aa73127b0a32b54e7ab0e` | `653e68880770d8f8fd093c38f011f95c73840a211874835e8aa22d11bcea702a` |
| B, Windows 2000, `WKN6.SYS` | `2494c2fc38a18ea0089f0485f31c20022e312535b12ad84dc3ddddb4fc0146ae` | `ec26a3914079086afc31bd47351547d3ec69d76855318d0fb83f3275e95b4aea` |
| C, XP and Server 2003 x86, `WKN6.SYS` | `321ed2c88d6c90c21fd3eb1adff67401e005c04017231cd35b2a17077de82cd1` | `9cdb776d58d5639d3f97f65c73496a7b57f439e04c473dc1f89ac6b76d585c8d` |

| Job | Queue exit | Checks | Guest and client | host.log SHA-256 |
|---|---:|---:|---|---|
| `wnt45-nt40-both-proof-rd` | 0 | 40/40 | NT 4.0 SP6a, supplicant, both | `1f3e5188429f80e63c75201b9fef15a4b1a61aab301d8c0c4828c7b10d046c35` |
| `wnt45-2000-open-proof-rc` | 0 | 17/17 | Windows 2000 SP4, supplicant, open | `c93640b3fc57eeec5fc8bcbd323815dd24c54814c2ea45fb44122083e1c91171` |
| `wnt45-2000-wpa2-proof-rc` | 0 | 18/18 | Windows 2000 SP4, supplicant, WPA2 | `fc05b757f5be0d5e11d01fcacc86feb75d089c50eb8c91a13734e9b2d37b7682` |
| `wnt45-xp-wzc-open-proof` | 0 | 18/18 | XP SP3, WZC, open | `3961d85cba3389bf27a9ac87ab1411437cf83e85baab50845fa6f665e16656c5` |
| `wnt45-xp-wzc-wpa2-proof` | 0 | 19/19 | XP SP3, WZC, WPA2 | `2685c9b51bc4e229c172c42b95d728f06857ce27672e435ce65adfc978ef2164` |
| `wnt45-xp-supp-open-proof` | 0 | 19/19 | XP SP3, supplicant after handover, open | `40b2ea11eadb5b1d3cd2c8f991e602560ae657dbda395946d9e45d38f3e57c92` |
| `wnt45-xp-supp-wpa2-proof` | 0 | 20/20 | XP SP3, supplicant after handover, WPA2 | `81d9f9818c5c87cd0ea709209609ba0f9806918f4b78fa6b2684bdb20f2fc615` |

- Server 2003 `wnt45-2003-supp-open-proof` exited 4 before boot because
  Python discovery returned two paths. Both wrappers now select one
  application. The queued `wnt45-2003-supp-open-proof-r2` was cancelled
  after the missing SP2 base was identified.
- `wnt45-2003-wzc-open-proof` and `wnt45-2003-wzc-wpa2-proof` each exited 1.
  The platform probe reported SP major version 0 and stopped both legs
  before WZC ownership or association. The wrappers now require a pinned
  SP2 base and both clients require the guest SP2 probe.
  `wnt45-2003-wzc-open-proof-r2` was refused at preflight. The superseded
  RTM job `wnt45-2003-supp-wpa2-proof` exited 0 with 20/20 checks under
  the earlier rig. The corrected platform gate requires SP2 and excludes
  that result. Its `host.log` SHA-256 is
  `4d510cf183afc89f366a6a4d4bc71c32e6542312a9d9d5eba1a7027e14362dfc`.
- Windows 2000 `wnt45-2000-open-proof` and `wnt45-2000-wpa2-proof` each
  exited 1. The open leg exhausted its rejoin probes before DHCP
  recovered. The retry paced the probes and allowed bounded renewal.
  Both `wnt45-2000-open-proof-rb` (16/17) and `wnt45-2000-wpa2-proof-rb`
  (17/18) exited 1 after OCR misread the safe-to-turn-off screen following
  `HaltEx`. The rc rig required two matching captures of that screen,
  a stable halted CPU state and the ordered shutdown markers.
- NT 4.0 `wnt45-nt40-both-proof` and `wnt45-nt40-both-proof-rb` each
  exited 2 at 28/40. The UI helper first expected the wrong WPA2 label,
  then posted key confirmation without checking dialog dismissal. The
  revised helper selects the matching scan row and verifies dismissal
  and connected status. `wnt45-nt40-both-proof-rc` exited 1 at 37/40.
  The rd verdict recognizes NT 4.0's shutdown screen, checks the matching
  `HaltEx` and node removal, and allows an automatic post-replug
  association before the explicit join when both traces agree. Every
  association still requires a complete handshake and matching keys.
- The XP WPA2 rig waits for complete CCMP writes before removing USB.
  An inherited run removed it during the second association's group-key
  write.

The testing record gives the vendor, host, door and supplicant hashes
and the Ethernet counts and host log hashes.
[Proof components](../testing/native-wifi-readings.md#x86-mt7612u-proof-readings)
and [Ethernet evidence](../testing/native-wifi-readings.md#ethernet-rereads-on-release-face-images-plus-one-face-off-control).

In the first OSR2 e1000 run, binding, initial traffic and the disabled
boot passed. Windows Networking rejected the blank username. The runner
timed out waiting for `GONEDONE.TXT` at the Microsoft Network setup
dialog and never called `EN.BAT`. The matched control and face-image
reruns each passed 21/21.

Windows 2000 Ethernet on the release face build remains **OPEN**.
`wnt45-ethBC-2000` exited 0 but recorded 0/1 checks. DHCP failed and the rig
recorded no subsequent traffic checks. This rig has no earlier passing
baseline. `ndis6read-w2k-r1` and `ndis6read-w2k-r2` stopped before traffic.
The face-off control `wnt45-ethBC-2000-ctl2` and the face rerun
`wnt45-ethBC-2000-face3` stalled alike: the RTL8157 started, DHCP offers
reached the emulator's network backend, the model recorded no bulk-IN
transfer on endpoint 1, and the queue stopped both at 9,000 seconds with
no DHCP verdict. The stall is shared with the face-off image and is not
attributed to the face. Windows 2000 Ethernet on the release face build
stays **OPEN** until the bounded rerun passes.
The bounded rerun is `eth2000-r4`.

The XP USB result records a failed 65,500-byte ping. Server 2003 USB and
XP PCI passed the five checks each rig emitted.

## 7. What changes, what stays

Changes, when the code comes: the build of every route's image below Vista with the face; the host's door made for route A adapters; the CNG table among `wkn6load.c`'s resolvers; route D's attribute conversion and its `cng.sys` resolver; the WDM 6.00 name table as the second kernel source of the 2000 and XP builds of `WKN6.SYS`; the face's 64-bit layouts; the PCI names of section 5.1 and those the AC series' measure finds. Record 0036 is amended: in its section 3.12 the line "NDIS 6 and Native 802.11 miniports (`OID_DOT11_`), which the NDIS 5 host does not load." reads that a Native 802.11 miniport hosted by the NDIS 6 layer with the face of record 0115 is served as an NDIS 5 802.11 miniport, the supplicant never issuing an `OID_DOT11_` request itself; the table of its section 3.2 gains a note that the miniport may be such an image; its section 3.11 and question 385, which describe the XP family's use through the card's own vendor NDIS 5.1 driver, are qualified to include a Native 802.11 image hosted by `WKN6.SYS` with the face, the Wireless Zero Configuration ownership gate unchanged (question 974). Record 0085's question 725 (Native 802.11 refused at the attributes) keeps its answer for an image built without the option; record 0115's exception behind `WKN6_NATIVE_WIFI` is extended to every route below Vista, and on route D the image is adopted, not refused. Record 0115's section 3.10 ("Routes and systems, in order") is carried on by this record's section 6.3.

Stays: the face's design (record 0115); the supplicant, its doors, fence, programs and installers (record 0036); every route's Ethernet path and readings; every system's own NDIS and Native Wi-Fi; every vendor image unchanged.

## 8. Limits

As record 0115, section 6 (ExtAP, network monitor, Virtual Wi-Fi and Wi-Fi Direct; IHV extensions; WPA-Enterprise beyond Wireless Zero Configuration on XP; power states other than D0; WDI drivers), and record 0036, section 3.12 (WPA3-only networks, ad hoc, fast roaming). Windows 3.x (the maintainers' answer). On Windows 98 first edition, if `NDIS.VXD` 4.1 does not pass the media-specific status to a protocol, the supplicant there has no TKIP MIC failure or PMKID candidate indication (question 971).

## 9. Questions

Each with its recommended option; 960 to 974 and 976 decided by it under the maintainers' standing instruction, delegated.

- **960. Where the face lives across the routes.** (a) In the shared core and its two pure files, compiled into every route image below Vista (`WKNDIS6.SYS`, `WKN6.SYS` x86 and amd64, its `WKN6_NDIS50` build, record 0119's layer), each route adding only its build and the upper path it already has; (b) a face image of its own per route, called through a private table. **Recommended: (a)**: the face already calls nothing and runs through the core's hooks, and (b) would add a loader path per route (record 0115, question 870, chose (a) for the first route for the same reason). **Decided**, delegated.
- **961. The build option in the release images.** (a) Off in the release images until the face's XP reading passes; then on in every route's image, inert for an 802.3 image, and the Ethernet readings of each route run once more on the image with the face; (b) a second image per route with the face, installed only when a Native 802.11 package is bound; (c) on now. **Recommended: (a)**: one image per route to install and keep, and the Ethernet readings re-run prove the face inert; (b) doubles the images and Setup's choices; (c) ships unread code. **Decided**, delegated.
- **962. The client where Wireless Zero Configuration is absent** (Windows 95, 98, Me, NT 3.1 to 4.0, 2000). (a) Record 0036's supplicant as written, through its existing doors; (b) a minimal open and WPA2-PSK client of its own; (c) the supplicant extended to issue `OID_DOT11_` requests itself. **Recommended: (a)** (section 4): the face makes the adapter an NDIS 5 802.11 adapter to the doors; (b) duplicates the door, window and key store; (c) duplicates the face in user mode on each system. **Decided**, delegated.
- **963. The XP family's client.** (a) Wireless Zero Configuration by default, the supplicant after record 0036's handover, on XP and Server 2003, x86 and x64, as record 0115's question 871 has it for XP; (b) the supplicant only. **Recommended: (a)**. **Decided**, delegated.
- **964. Vista.** (a) Adoption on route D, the face never built in, Vista's own WLAN service configuring the image; (b) the face on Vista too, the adapter shown as 802.3 with the supplicant. **Recommended: (a)**: Vista has Native Wi-Fi; (b) would hide it behind a translation built for systems without it. **Decided**, delegated.
- **965. The Native 802.11 attributes on Vista.** (a) Every Native 802.11 attributes record converted into one block owned by the adapter (section 3.4): the outer and ExtSTA revisions checked on their own, the outer record lowered to revision 1 below native 6.20, the ExtSTA record lowered on Vista RTM under either outer revision with its safe-mode field TRUE only for the OID-support bit and passed on SP1, the capability mask the ExtSTA bit alone, every length, PHY entry and pointer checked before anything is copied, the seven pointers rebased, the block owned per adapter through wrapped initialize and halt handlers, the record keyed by the adapter handle and the vendor's context and freed on a refusal (the earlier block kept), a failed initialization, halt or replacement; (b) passed unchanged; (c) the ExtSTA record lowered only after a refusal is read. **Recommended: (a)**: revision 2 is an NDIS 6.20 form (`NDIS_SUPPORT_NDIS620`), Vista RTM's revision 1 ExtSTA contract is documented, so (c) would wait for a failure already known, and Vista SP1 may be given outer revision 1 with ExtSTA revision 2, which RTM still needs lowered. Revised after the independent review (independent revision checks, bounds, rebased pointers, ownership, the mask). Disputed by the independent review and put to the maintainers as: Windows 7 Wi-Fi drivers describe their radio in a newer format that Vista's first release refuses; translate it into the format each Vista version accepts (first release, SP1, SP2). **Answered: (a)** (maintainers: "Convert for all Vista (Recommended)").
- **966. The 64-bit face.** (a) The three structures whose layout changes of section 3.3 at both widths, chosen by the build, host-tested against both compilers; (b) Wi-Fi on x86 only. **Recommended: (a)**: the maintainers' answer names every platform; XP x64 and Server 2003 x64 are among them. **Decided**, delegated.
- **967. The CNG names on every route.** (a) `RDCCNG.SYS` for the loaders that resolve by file name (`WDMHOST.SYS`, the VMM loader) and `WkCngExports` among the table resolvers of `wkn6load.c` (2000, XP, Server 2003, x86 and x64, the x64 carrier of record 0121 included, whose vendor image WINWDM binds) and of record 0119's loader; on Vista a resolver of its own for `cng.sys` imports only, binding them through `RDCBCRV.SYS`, an export driver linked with Vista's `ksecdd.lib` so the system loader holds `ksecdd.sys` for it, its device kept open while any such image is mapped, nothing passed to the kernel resolver; Vista x64 behind an agreed extension of record 0121 (section 3.4); (b) the MT7612U refused where no `cng.sys` exists. **Recommended: (a)**, record 0116's design carried to every route. Revised after the independent review (scope, residency, forwarders, the x64 carrier row). Disputed by the independent review and put to the maintainers as: rdc-winwdm supplies the missing cng functions to one such driver per Vista system in v1.3, and a second one is refused with a clear message. **Answered: (a)** (maintainers: "One per Vista machine (Recommended)"). The one-image limit applies to Vista's next-release Native Wi-Fi work (maintainers, section 6.5).
- **968. The Intel 4965AGN.** (a) Its missing names (section 5.1) served now, each with the provider section 5.1 names in the route's actual build, the system's export first, both unchanged Intel binaries passing a complete import-resolution check before they are read, and its `NdisMAllocatePort` refusal read before anything is assumed; read on the 4965 model with `netw5v32.sys` and `NETw4v32.sys` once the model joins its own network under Windows 7, on NT 4.0 first (route A PCI merged), then each route as its PCI lane lands; (b) wait for every PCI lane. **Recommended: (a)**. Disputed by the independent review (the Windows 98 and Me binding plan) and put to the maintainers as: check every import of the 98/ME Wi-Fi drivers against what the layer, the stub and each system provide now, name a provider for each, and test each step on all three. **Answered: (a)** (maintainers: "Plan it fully now (Recommended)"). Record 0119's lane provides the names section 5.1 lists. Record 0119, section 5, records the Windows 98 SE and Me emulator readings with `netw5v32.sys`. The 98 SE and Me claim is with `netw5v32.sys` only; `NETw4v32.sys` is not claimed there.
- **969. The Intel AC series.** (a) Measured now and their missing names served, host-checked, read on a real card only if the maintainers have one; (b) a QEMU model of the 7260 built now. **Recommended: (a)**: a second Intel model is a large lane for one family, and the 4965 model already reads the PCI path the AC drivers share. **Decided**, delegated.
- **970. The order of the work.** (a) Section 6.3; (b) every route's code before any reading past XP. **Recommended: (a)**: NT 4.0 and 2000 have every prerequisite merged or nearly so and read the face away from Wireless Zero Configuration first. **Decided**, delegated.
- **971. Windows 98 first edition's media-specific status.** (a) Read whether `NDIS.VXD` 4.1 passes `NDIS_STATUS_MEDIA_SPECIFIC_INDICATION` to `WKNWPA.VXD` (record 0036, R6); if not, the missing MIC failure and PMKID indications are a named limit there; (b) a side path from the layer to the door on that system. **Recommended: (a)**: (b) is a private channel around the system's NDIS for one system and two indications. **Decided**, delegated.
- **972. Setup.** (a) Where Setup offers NDIS 6.20 (record 0117), the supplicant's box is offered as it is with NDIS 5.1, unticked, its rules unchanged (record 0036, section 3.13), agreed with record 0117's lane through main; (b) a Wi-Fi option of its own. **Recommended: (a)**. **Decided**, delegated.
- **973. The real adapter.** (a) The T2UB Nano read on XP, 2000 and Vista (on Vista after its complete bind check, `sscanf_s` from the WDM 6.00 table, section 3.4), and on NT 4.0, Windows 95, Windows 98 SE and Me where the T2UB rig lane's local passthrough reaches the guest's USB stack, as extra evidence beside the model's emulator readings; (b) the model only. **Recommended: (a)**: it is a real Windows 7-class driver on a real radio, and the rig lane owns the device. **Decided**, delegated. The T2UB readings on Windows 98 SE and Me are owed. The Vista T2UB readings stay with the Vista Native Wi-Fi work (maintainers, section 6.5).
- **974. Record 0036's limit.** (a) Amended as section 7 says; (b) left, this record standing beside it. **Recommended: (a)**: a record must not say what no longer holds. **Decided**, delegated.
- **976. The host's door on route A.** (a) `WKNDIS.SYS` makes `\Device\WkNdisWpa` once, at the first registration of either kind, with the host's lifetime; (b) the door made by each route A wrapper's registration too, deleted with it. **Recommended: (a)** (section 3.1, item 5): the door is the host's, a route A wrapper's driver may be unloaded while a supplicant holds the door, and one door serves every adapter. **Decided**, delegated. Amended in the code's design (section 3.1, item 5): where only route A wrappers register, "the first registration" is a wrapper's first adapter, after its `DriverEntry` has succeeded, since a registration happens inside `DriverEntry`, which may fail and take the driver object with it; the door lives on that driver object, which no host unloads once it has a device, and the route A layer keeps the door's dispatch on it when it withdraws that wrapper explicitly.
- **975. The release.** Which release carries Native Wi-Fi beyond XP. **Answered: v1.3** (maintainers: "All of it in v1.3"), asked whether NDIS 6 USB and PCI, Wi-Fi and Ethernet, on every supported system but Windows 3.x goes into v1.3; it supersedes the earlier answer of roadmap task 6.23, a future release (maintainers: "Please add to future roadmap to support these"), and the task now says so. Section 6.5 records the current release scope, including the Windows 98 First Edition and Vista Native Wi-Fi rows moved to the next release (maintainers).
