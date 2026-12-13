# Native Wi-Fi readings: the Windows 7 MT7612U driver on routes A, B and C

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

These readings cover routes A, B and C of design record 0122 (roadmap
task 6.30, reading task 6.30-R). The MediaTek MT7612U Windows 7 x86
driver `netr28u.sys` 5.01.29.0 (NETGEAR A6210 package, record 0115,
section 2.1, driver SHA-256
`ced3a6d673d4604629dfa1980a7493fda45a1d1320db183b4afbe1d427a2d4c6`)
ran through the NDIS 6 layer with the Native 802.11 face
(`WKN6_NATIVE_WIFI`). Routes A and B use the WINWDM supplicant (record
0036). Route C covers Wireless Zero Configuration (WZC) and the WINWDM
supplicant after handover.

Each Wi-Fi reading is a single QEMU emulator reading using the emulated
MT7612U (USB `0E8D:7612`) and its simulated access point in open or
WPA2-PSK (CCMP) mode. This record also includes Ethernet rereads.
Task 6.30-R stays open for the remaining cells in the acceptance matrix
(record 0122, section 6.5).

## 1. Earlier route A images

These step 1 readings (record 0122) used the opt-in route A build from `14608df6`.
Record 0122, section 6.7, lists the release targets with the face. The x86 proof and Ethernet readings below record the later builds.
Section 6.2 Wi-Fi runtime parity on the release images is owed.

The images were built with MSVC 6.0 from branch `wt/nwifi-all` after its merge of v1.3 (commit 14608df6; `src/installer/build_msvc.py`, groups `ndis` and `host`, and `ndis6` with `--native-wifi`), and pass `scripts/check-imports.py`:

| Image | SHA-256 |
|---|---|
| `WDMHOST.SYS` | `86c936ca2e8e98840a0c1771af4b656307629d06f9b6098578af1b7be2f3ea51` |
| `WKNDIS.SYS` | `f75befd725ed6e2db6537b990b93bdbe6330d4b23d0bfbbbace0399c53801aef` |
| `WKNDIS6.SYS`, with the face | `9dc687b5a2c5e477fb980e2cd90f69eaa041d2152f00b6507b070a072084751b` |
| `WKNDIS95.SYS` | `a1fbacc0ee2420075d3683d730328667082477c94ce2a1091dd7571d4832280a` |
| `WINWDM.386` (Windows 95; group `vmm`) | `5eb1d4b3aec70229ae320a8800519bed8a04402251599b987afa1d8a4506d762` |

KMDF 1.9 came from the vendor package's co-installer, laid and registered by the kit's tool; the `cng.sys` names were served by record 0116's `RDCCNG.SYS`. For the earlier NT readings below the adapter was installed through the Network control panel from the kit's `OEMSETUP.INF`, with TCP/IP and DHCP; the supplicant service `WKWPASVC.EXE` was started with `net start` and driven over its pipe.

## 2. Earlier route A readings

| System | Network | Result |
|---|---|---|
| NT 4.0 | open | 17 of 17 checks: the driver bound (no unresolved import; its `AddDevice` returned 0); the supplicant's door made (`wkndis: WKNWPA device and link ready`); the adapter ready; the supplicant answering and seeing the adapter as wireless; the access point in its scan; joined (`wpa_state=COMPLETED`); DHCP gave a 10.0.2.x address; pings of 32 and 1,400 bytes, 8 of 8 each; no blue screen |
| NT 4.0 | WPA2-PSK (CCMP) | 17 of 17 checks, the same with the WPA2-PSK join; the leg's script ended with exit 2 after its checks (its evidence step), all checks passing |
| NT 3.51 | open | 10 of 17: the driver bound and the adapter ready, no blue screen; the supplicant service did not answer and the leg timed out waiting for its unplug step |
| Windows 95 OSR2 | open | the leg read its 9 gating checks, all passing: KMDF 1.9 laid, `WINWDM.386` loaded, the controller started, `netr28u.sys` mapped with no unresolved import and its `DriverEntry` returning 0, the device configured with its firmware upload, the layer and host loaded, `wkndis: adapter ready, number 0`, no fatal exception; the leg has no join step yet |

Two driver defects were found and fixed on the way (both in this branch, with host tests): `NdisReadConfiguration` cleared the caller's parameter pointer on a failed read, which `netr28u.sys` writes through (`STOP 0x1E` on NT 4.0), and the kernel's section locks faulted on a host-mapped image (`MmLockPagableDataSection`, `STOP 0x1E`); `WDMHOST.SYS` now serves those names for hosted images (record 0005, section 3.3).

A later reading, with `WKNDIS6.SYS` `ac7e95cf33863409c135a464d167382e5159a9c8a2fb116c700ea8c79b4ce0d0` built from commit 83081137 (`WDMHOST.SYS` `5639b1a2e1e329f8985a39d73dafcc2b63d549c83b1c991144f83f999e0fee3a`, `WKNDIS.SYS` `de7aea6bd60f423d1f82da700d55062df2df4c6bbdf4bb556081ecda59b5b153`, `WKNDIS3.SYS` `c1d23c8e9feed87bbedc5c883bce8773184ee602896058030b5e6fc54b51f310`), each leg through an unplug and a plug again: NT 3.51 open, 17 of 17, pings of 32 and 1,400 bytes 8 of 8 each; NT 4.0 open and WPA2-PSK, 17 of 17 each; NT 3.51 WPA2-PSK, 16 of 17, the 1,400-byte ping answered 3 of 8. The loss did not recur at 1,472 bytes on the later NT 3.51 build below and remains unexplained. An earlier NT 3.51 open reading stopped with `STOP 0x0A` at the unplug: `netr28u.sys` rewrites an MDL's header in place before `NdisFreeMdl`, and NT 3.51's `IoFreeMdl` then took its pool path for a zone block; route A now restores what it recorded (record 0085, section 3.5). Windows 95 OSR2 open and WPA2-PSK joined, got an address and answered both pings 8 of 8 (19 of 19 checks each) with a build of the layer made before that change; Windows 95 is not read on the image above.

## Windows NT 3.1, 3.5 and 3.51

These single QEMU readings used the emulated MT7612U behind xHCI and the
Windows 7 x86 A6210 driver above. `LEVEL.TXT` lists `netr28u.sys` at
WDM 6.00 (automatic). The observer in `debugcon.log` records
`NdisGetVersion` returning `0x00060014` (NDIS 6.20).
The production `RDCWPA3.EXE` window (record 0126) joined open and WPA2-PSK
(CCMP) in each run. Each network answered 8 of 8 pings at both 32 and
1,472 bytes, verified a 1 MiB transfer in each direction, and carried
traffic after leave and rejoin. The adapter restarted after USB unplug
and replug. The layer's pairwise and group key installs matched the
model byte for byte on the WPA2 join and rejoin in each run.

| System | Reading | Result | Staged package manifest SHA-256 |
|---|---|---|---|
| NT 3.1 | `nwnt3x-nt31-both-r2` | 35/35 rig checks, static IPv4 | `e2e9f29bc87ff00ff353e220094d1a45c47f420d5161ea9cbfb56ce24bd11a83` |
| NT 3.5 | `nwnt3x-nt35-both-r2` | 35/35 rig checks, DHCP | `14485f00fde4ffb5630fb18843809fef4de3dae56b04c794ca65a7de80c2bc3e` |
| NT 3.51 | `nwnt3x-nt351-both-r1` | 35/35 rig checks, DHCP | `242cb655967ba51e9ed6339801c510e8c936e12f1eefc988ec8bb396bdfb5c10` |

| Component | SHA-256 |
|---|---|
| NETGEAR A6210 archive | `96791a2ca4f3e4aa1ac1347778f905593680ac82987494c1eef76a1931649ea2` |
| `NETR28U.SYS` 5.01.29.0 | `ced3a6d673d4604629dfa1980a7493fda45a1d1320db183b4afbe1d427a2d4c6` |
| `WKNDIS6.SYS`, Native Wi-Fi and qualification observer | `25abf6c464c5d5958f7ba06addd3aca71fc30080138aa73127b0a32b54e7ab0e` |
| `WDMHOST.SYS` | `f748e81e30dfb95f9d25d49baf0b2ffec08058a515945866e44fa91e46ff070e` |
| `WKNDIS.SYS`, including the supplicant door | `3804bb732b51d430587d5facb5fca76f649dc2167416c227e37b232d2a2eb09d` |
| `WKNDIS31.SYS` (NT 3.1) | `aa84e206cd65e6b78d71fee2f472e8681a621991ffe669568ee2b1f54c80f0c6` |
| `WKNDIS3.SYS` (NT 3.5 and 3.51) | `8809bce80bad30dbe3a48881680760b8bb948a4cea03962ded08826c6f184d72` |
| `WKWPASVC.EXE` | `3b2ab7436ab1b70b8ffb191d3df63718f6660bc219f20603adae1a68bab9f6fd` |
| `RDCWPA3.EXE` | `c699267f429da5870c167d826a2de3f04b1956e03cf43c477f99721d1aef0168` |
| QEMU with the MT7612U model | `045af9c5d3fd1bcb306377a439090254ea2909e2ec7ee7bbbab9e66ef6c91606` |

The earlier readings in this section, including the attached runs below,
used kernel images built from `fc9752838` with the Native Wi-Fi option and a qualification-only observer in the layer, plus `WKWPASVC.EXE`, `WKWPA.EXE` and `RDCWPA3.EXE` built from `85c4210f2`, which carries the unquoted service path fix for NT 3.1 and 3.5. The
normal release build at the time omitted the face pending record 0122 question 961.

Static IPv4 satisfies section 6.2's DHCP item on NT 3.1 because its
inbox TCP/IP has no DHCP client (maintainers). All three runs recorded
`HaltEx` returning on final USB removal before NT reached the safe
shutdown screen. The maintainers ruled that section 6.2 calls for
removal and `HaltEx` followed by orderly shutdown. With the adapter
attached, the expected callback is
`MiniportShutdownEx(NdisShutdownPowerOff)` (records 0085, section 3.4,
and 0043, section 3.2).

The attached runs changed only `WKNDIS6.SYS` in the staged package for
each system, adding the callback return observer
(SHA-256 `e4f6e084751c27345bc0b389d23faa6d599cb8641cdb6213aba51428264bb147`).
Each reached the safe shutdown screen with the adapter still attached.
NT 3.1 and 3.5 logged one PowerOff callback return and a successful
host power IRP wait. On NT 3.51 the callback returned after the timeout.

| System | Attached reading | Rig checks | Adapter shutdown power IRP |
|---|---|---|---|
| NT 3.1 | `nwnt3x-nt31-attached-r2` | 35/36 | Success |
| NT 3.5 | `nwnt3x-nt35-attached-r2` | 35/36 | Success |
| NT 3.51 | `nwnt3x-nt351-attached-r2` | 34/36 | Host wait timed out (`0x102`) |
| NT 3.51 | `nwnt3x-nt351-attached-r3` | 35/36 | Host wait timed out (`0x102`) |

The earlier attached judge counted an expected `HaltEx` absence as a
failure. NT 3.51 r2 also failed its host-wait check. Its r3 repeat used
the same package and recorded the PowerOff return after the host timeout.
The revised judge checks one PowerOff return for the attached adapter and
orderly NT shutdown. It records the host-wait status separately.

The three USB cells remain open pending section 6.2 readings on the release images (record 0122).

Earlier helpers stalled by treating trailing whitespace as part of the
open security token or posting OK with empty WPA2 fields. The passing rig
parsed the token and typed into the production dialog with QEMU keyboard
input.

### Fold readings on NT 3.1 and 3.5

NT 3.51 and the attached-shutdown legs were not read again on the folded build. The single QEMU fold readings used binaries built from `52461847f` with
`--native-wifi` and the qualification observer. That commit contains
`85c4210f2`, so the fold build includes the same unquoted service path
fix as the earlier staged `WKWPASVC.EXE`. NT 3.1 passed the
open and WPA2-PSK checks, including traffic, key matching, USB replug,
and final removal with `HaltEx` before orderly shutdown.

The first two NT 3.5 attempts timed out at second logon. In each,
`29-logon-box-2.png` shows the Service Control Manager startup warning
active over the Administrator Welcome dialog. The pre-logon warning
check had recorded zero icon pixels. The rig's single Enter dismissed
the late warning, and both `30-logon-2.png` and the timeout capture show
Welcome still waiting for the password submission. The Run waiter can
only open Run from Program Manager. In the passing baseline
`nwnt3x-nt35-both-r2`, Welcome had focus when Enter was sent. The
baseline also displayed the warning, which the rig dismissed after logon.

Both failed fold runs reached the desktop logon screen after the QEMU
setup reset. The kernel and HAL were found, the vendor AddDevice
returned success, the hosted adapter reached ready, and the
`WKNWPA` device and link appeared. The floppy contains the first
setup's completion marker and lacks the second-logon marker and
`W1.TXT` and `W2.TXT`. The rig installs and starts the supplicant
after second logon. The baseline's `W1.TXT` records successful
registration and start and `W2.TXT` records PONG. The warning's
underlying service or driver was unidentified.

The failed fold packages match in all 23 file hashes. Six files
differ from the passing baseline. They are `WDMHOST.SYS`,
`WKNDIS.SYS`, `WKNDIS6.SYS`, `WKWPASVC.EXE`, `WKWPA.EXE`, and
`RDCWPA3.EXE`. The fold and earlier baseline copies of `WKWPASVC.EXE`
differ only in the PE rebuild timestamp. Both translators match the
baseline.
NT 3.5 uses `WKNDIS3.SYS`.

The rig correction handles the warning in the second-logon screen
loop and submits the empty password only with the Welcome caption
active. A host replay using the captured screens reproduced the
timeout with the old rig and reached Run with the corrected rig. In
the single `nwnt3x-nt35-fold-r3` QEMU reading, the warning appeared
over Welcome again. The corrected rig dismissed it, logged on, and
reached Run. The staged package matched both failed fold runs in all
23 file hashes. The service registered and started, and the supplicant
answered PING. Both open and WPA2 phases passed DHCP, traffic, and
rejoin. The capture and logs verified the four 1 MiB streams, both
key installs on the WPA2 join and rejoin, and `HaltEx` after final
USB removal and before orderly shutdown.

| System | Reading | Result | Staged package manifest SHA-256 |
|---|---|---|---|
| NT 3.1 | `nwnt3x-nt31-fold-r1` | 35/35, exit 0, static IPv4 | `af3ad766e8ab97807f275d8fbfbaf8a979f31ac0e23dbcfc82625d40b187c42f` |
| NT 3.5 | `nwnt3x-nt35-fold-r1` | 13/35, exit 2, second-logon timeout | `3ca55464635232a16af9852ab9b770897091e62bd405ef0b4b336e66ecfd95c9` |
| NT 3.5 | `nwnt3x-nt35-fold-r2` | 13/35, exit 2, second-logon timeout | `3ca55464635232a16af9852ab9b770897091e62bd405ef0b4b336e66ecfd95c9` |
| NT 3.5 | `nwnt3x-nt35-fold-r3` | 35/35, exit 0, both phases used DHCP | `3ca55464635232a16af9852ab9b770897091e62bd405ef0b4b336e66ecfd95c9` |

| Image | SHA-256 |
|---|---|
| `WKNDIS6.SYS` | `cb52b8c66f8dc71ed29b718b4ea82e8c8d9fc9c8fc39a7c0283a198e93768f89` |
| `WDMHOST.SYS` | `07efe147135a2e0c3fdd8252c462dbb84663d44b7b778d7abbca0640b12d933f` |
| `WKNDIS.SYS` | `e277390ebb6800fa1d5479a51f6a96ed1bb1aedfb1d5030315fbab1be45771de` |
| `WKNDIS31.SYS` | `aa84e206cd65e6b78d71fee2f472e8681a621991ffe669568ee2b1f54c80f0c6` |
| `WKNDIS3.SYS` | `8809bce80bad30dbe3a48881680760b8bb948a4cea03962ded08826c6f184d72` |
| `RDCCNG.SYS` | `3cb86eef49e7276505425ba889332f8a8e7e8dedf10e65be1ab039c28553dd5b` |
| `WKWPASVC.EXE` | `c41e2a28099e6b090ad55be8b5b4dff02630a78a45f60e6ceb9fec16d1f93f72` |
| `RDCWPA3.EXE` | `bf1e8a1b9efe08243aeffac07f3c0aa62f72a2fb627fd12cf75c0a239376e861` |

## 3. Windows 2000 SP4, route B

Route B Native Wi-Fi passed on Windows 2000 SP4 x86 with the official
Windows 7 MT7612U driver and the emulated adapter. These are single
emulator readings on QEMU with PCI OHCI and TCG on the local box.
The early open job timed out in a reboot loop. Its 38 kernel dumps
(one `0x50`, 37 `0x1E`) implicated XP-only WMI/WPP callback registration.
The early WPA2 job timed out in the same reboot loop (identical debugcon
capture). Fix2 and fix4 hit the 4 KiB pipe limit on the 8,200-byte
firmware ILM transfer (fix4 USBD status `0x80000300`). Fix6 and fix9 ran
the firmware with the 12 KiB limit and found zero adapters through the
supplicant door. Fix10 traced that bind failure to NDIS rejecting the
512-byte lookahead set above its cached maximum. Fix7 and fix8 lost the
raised cap because of a descriptor-snapshot regression and were
cancelled after evidence was captured. The full job IDs, fixes and
evidence for these attempts are in
[design record 0122, section 6.6](../design/0122-native-wifi-on-every-system.md#66-windows-2000-sp4-mt7612u-readings).

The fix11 jobs used the `b6954dd63` images and rig-11. Each finished
with queue state `done`, exit 0, and all five checks passing: join, DHCP,
32-byte ping, 1,400-byte ping and a 1 MiB TFTP transfer matching the
hashed fixture.

| Reading | Network and build | `host.log` SHA-256 |
|---|---|---|
| `nwifi2k-w2k-open-fix11` | Open, regular | `f101d188f196fa94cd054b0629a7210ce49338fe44c8a0f9b232d05492cff4d1` |
| `nwifi2k-w2k-wpa2-fix11` | WPA2-PSK, regular | `dbab9e759d218845421a1496b4c158da2bfb1f039bad056ea2197c201cf4bb1f` |
| `nwifi2k-w2k-open-fix11-trace` | Open, trace | `fd45595dd9f817746b990da9d64657e68d67eee56872049ca77cb6ae6ea19386` |

The image, launcher and fixture hashes are in section 6.6. Each result
directory is `nwifi2k/<reading>/2000` under the VM results root.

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
and comparing OHCI with UHCI remain due.

For the RTL8153 48 KiB bulk IN case, the earlier WKN51U trace image
passed traffic on UHCI. Guest readings with the default image and on
OHCI remain due (record 0044, section 3.4.1).

## 4. Server 2003, route C configuration reads

Single QEMU readings on Windows Server 2003 x86 with the MT7612U driver `netr28u.sys` (SHA-256 `ced3a6d673d4604629dfa1980a7493fda45a1d1320db183b4afbe1d427a2d4c6`). Design record 0085, section 3.2, describes the configuration parameter contract.

- Before the fix (`w2k3-r7`), the last traced call was `NdisReadConfiguration` returning `c0000001`. The guest showed `STOP 0x7E`. Debug console SHA-256 `b3dbe0b99ad65905e30f67afc6cafe7b9ca366bc61bf56ad29fe0fb6038d0f38`.
- Traced rerun (`w2k3-r8`), with a test `WKN6.SYS` that preserves the caller's pointer on failure. The trace records 48 successful reads and 136 failures (`c0000001`), then further USB activity. No stop was recorded. The last line reports `MiniportInitializeEx failed (c0010019)`. The binary hash is unavailable in the saved capture. Debug console SHA-256 `f585e88a822d08d2f7f0ae8e495b8187a6a4e1a426eb16817d9927aefc37cfe3`.
- Follow-up (`nwifirig-w2k3-pre-r9`), `WKN6.SYS` SHA-256 `6af6ad532ac6598542c65fa225a5fa197cbc9e10b34847fdf9eb3c7ce68c2fbf`. The vendor's `DriverEntry` returned success, `MiniportInitializeEx` again returned `c0010019` and DHCP failed to obtain an address. The rig reached its end and requested power-off. This build did not trace individual configuration reads. Debug console SHA-256 `bf5741bbccb71d66f7c653aa895f9e556dbf130f8cd0129d403e8535b47522ce`.

## x86 MT7612U proof readings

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

The loaded vendor image SHA-256 is
`ced3a6d673d4604629dfa1980a7493fda45a1d1320db183b4afbe1d427a2d4c6`.
The NT 4.0 vendor archive is
`96791a2ca4f3e4aa1ac1347778f905593680ac82987494c1eef76a1931649ea2`.
The NT 5 vendor MSI is
`49a6b3a3bc9423d528cc92c48e1e321baba4684a61593a76c189f83cff460137`.

| Proof component | SHA-256 |
|---|---|
| NT 4.0 `WDMHOST.SYS` | `f748e81e30dfb95f9d25d49baf0b2ffec08058a515945866e44fa91e46ff070e` |
| NT 4.0 `WKNDIS.SYS` (host door) | `3804bb732b51d430587d5facb5fca76f649dc2167416c227e37b232d2a2eb09d` |
| NT 4.0 `WKNDIS3.SYS` | `8809bce80bad30dbe3a48881680760b8bb948a4cea03962ded08826c6f184d72` |
| NT 4.0 `RDCCNG.SYS` | `3cb86eef49e7276505425ba889332f8a8e7e8dedf10e65be1ab039c28553dd5b` |
| NT 5 `WKNWPAP.SYS` (supplicant legs) | `aab2d58219cf33e3718dba2ba1e0b5545d3d8c69e3d9eb47ad30c236a30b94fa` |
| `WKWPASVC.EXE` | `fc8106704c0045c46ebf60cfb6c76d59c00dea9e1865cc9fc8a8f86313e91686` |
| `WKWPA.EXE` | `aff2e448d8a5b8da4c40c6a9578fecf721a46b93f9d3e0ae503bf19866964e9d` |

### Rig corrections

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

The two failed Server 2003 WZC legs used the same Route C proof
carrier as the superseded RTM supplicant run.

| Job | Queue exit | Checks | host.log SHA-256 |
|---|---:|---:|---|
| `wnt45-2003-wzc-open-proof` | 1 | 2/20 | `cfad6978090976e6be4d796b60a5af17a69058adb1f25f25ae776dacdcf96116` |
| `wnt45-2003-wzc-wpa2-proof` | 1 | 2/22 | `465fa2e1718b7b14e0eaa79d0bec7948009b46708f50ecd1999815837348f4e1` |

## Real TP-Link T2UB Nano roam override readings

These readings use the real adapter (RTL8821CU, `rtwlanu.sys` with its vendor's unmodified Windows 7 package) on 2.4 GHz with a WPA2-PSK network, through route C. These runs use a build with the Native Wi-Fi face's answer of 127 to `RegROAMSensitiveLevel` (record 0143), so the image runs no RSSI roam scan of its own. The measurement of the image's scan time and of how often WZC scans stays owed. Each run reports an overall pass for the native connection, the handover, the RDC supplicant, final removal and shutdown. The host log hashes are the SHA-256 of each run's guest queue log. They record no network name or key.

| Run | System | Route | Overall | Log SHA-256 |
|---|---|---|---|---|
| `homewifi2-2003-x86-130` | Server 2003 x86 | C32 | pass | `00f9740167dfda0875c556c23be47c5620617f8ddcbed41fb5870d8b960e9d12` |
| `homewifi2-2003-x64-132` | Server 2003 x64 | C64 | pass | `8eaa3ff407b9608f86fa59490a0fd537bc9b0c3b39b92798eedb07f2faeb4037` |
| `homewifi2-2003-x64-133` | Server 2003 x64 | C64 | pass | `4a352e5da5bd75fa0dfaa75e9f9b613397ccceada6571fc75779e708dfa6c631` |
| `homewifi2-xp-x64-134` | XP x64 | C64 | pass | `18416daf46f9052d2fd3f35d7a47af0eb544434669266bf2312e3b2071165417` |

Windows 2000, XP x86 and the 98 family have no reading of this override yet.

## Ethernet rereads on release face images plus one face-off control

Owed before the tag: the Ethernet reread on the amd64 release carrier
with the face, and the release-image rereads on the post-fold images
(each reading records the SHA-256 of the image it read), route by route.

The Ethernet readings used release face images plus one face-off
control. `wnt45-ethA-w95osr2-ctl` used `WKNDIS6.SYS` from `fc9752838`
with the face disabled (SHA-256
`1fce062b7814c19cf81fb78e0455b692e0abb8cdda1a007b8433bc28fe8d773d`).
Route A counts come from the queue's captured verdict, checked against
`result.json` where present. Routes B and C counts are the guest
`E0 CHECK` verdicts in the queued runs' `result.json` files. For those
runners exit 0 signals that the reading reached its end.

| Job | Queue exit | Checks | host.log SHA-256 |
|---|---:|---:|---|
| `wnt45-ethA-nt31` | 0 | 16/16 | `64c450218eaf19f3ed00992b0fa66a61b01aaed79c9889f504d7048e2ddda57e` |
| `wnt45-ethA-nt35-rb` | 0 | 18/18 | `850c993e819aa17248c10926efb79ea82abd724bce22a0d4565a49478a3525c3` |
| `wnt45-ethA-nt351` | 0 | 18/18 | `3fb0016491dbacfb393194c302c9389d4974c281fc905a6a503143588cae5162` |
| `wnt45-ethA-nt40` | 0 | 20/20 | `bf1a266f4b95f3b014c2cd1870f4751984fb7d6152a5d7c3428a5267accda761` |
| `wnt45-ethA-w95rtm` | 0 | 21/21 | `9cad5daad8d1260adb0ddd7d16abd2678c38209c3c9af56bc3d5bec86aaea223` |
| `wnt45-ethA-w95osr2-usb` | 0 | 24/24 | `f6e3abe94a8490897bf753a7ceaadded788f5b1b0f37cd4b3ad34cbc46d06887` |
| `wnt45-ethA-w95osr2` | 2 | 15/21 | `901bc62db36e33a4fe902787f01509911144a2b29b4da65f1aa258ae84132888` |
| `wnt45-ethA-w95osr2-ctl` | 0 | 21/21 | `40ba8db0714f172ca21895cae350460c82f23c0a077d685751cbc8e3849d997b` |
| `wnt45-ethA-w95osr2-face2` | 0 | 21/21 | `4ba162f6f20b618085c8db62dacf3d1f982dbbbb6eef8968541652e020e1d6b0` |
| `wnt45-ethBC-2000` | 0 | 0/1 | `a6297c636ba2f960b2a1a6d892a693fd4ec0b54f66495a1ce2ed69d9c555aba0` |
| `wnt45-ethBC-xp` | 0 | 10/11 | `57fcaf492086fd6fa603e9cec8804c3f4cc89c6923c9a8a109f11a6c121cdee5` |
| `wnt45-ethBC-2003` | 0 | 5/5 | `78f0c4b49c2b5d1af15c2216f58325718d57d38b357be483c575ec48f72e45bc` |
| `wnt45-ethBC-xp-pci` | 0 | 5/5 | `ef83e4ef1bdae00867b8fc6b6a6429ba15433c850db5ab4fce977dbab3eb6e31` |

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

## Allocation reserve, Intel 4965 and Realtek readings on Windows 98 Second Edition and Me

Single QEMU emulator readings with the tagged allocation reserve of record 0134.

| Run | System | Overall |
|---|---|---|
| `i51a-me-wpa2-alloc` | Me, Intel 4965, WPA2-PSK | exit 1; the workload passes, the trace-only key comparison is not read |
| `i51a-me-open-alloc`, `i51a-me-w8-alloc` | Me, Intel 4965, open and a second profile | exit 1, not a pass |
| `i51a-98se-open-alloc-b`, `i51a-98se-wpa2-alloc-b` | 98 SE, Intel 4965 | fail: no association before the reserve fix (issue 0015); the fixed build's workload passes in `i98w-98se-wpa2-fix` (exit 1: the trace-only key comparison is not read), and the open-network readings pass the first join, lease and traffic |
| `wkn51xlat-98se-rtenic5780-k10-alloc`, `wkn51xlat-98se-rtenic5836-k10-alloc`, `wkn51xlat-me-rtenic5780-k10-alloc-b`, `wkn51xlat-me-rtenic5836-k10-alloc-b` | 98 SE and Me, Realtek PCI NIC reruns | exit 0 |

Hashes of these runs. The log hash is the SHA-256 of the job's guest queue log; the other values are those the log prints, and "not printed" means the log holds no such line.

| Run | Overall | Log SHA-256 | Images and bases the log prints |
|---|---|---|---|
| `homewifi2-2003-x64-140` | pass | `6305b6f0559d6dec70dea3f23d2ab74937fb493edb2b4967a26ae54279bce6e2` | `WKN6.SYS` `21c12fcf3b6c63b9d63659f8d739268099749d8380732e3f5a7f4de76d6603cf`; `rtwlanu.sys` `e1836af5d4297c51ff7c0d25292d0ec172412f45de8b48fe14fc20c3efb99c7a`; `netrtwlanu.inf` `984f21f5e40d33c2b95d3a42281d96dfa9029fb31d09d50d98829cc68b3e8419`; `WdfCoInstaller01009.dll` `18487b4ff94edccc98ed59d9fca662d4a1331c5f1e14df8db3093256dd9f1c3e`; `WKNWPA64.SYS` `d80a326e69dafcd77cc594d1f49d9c1ad9efb1b62e3486f1a6fe4a9e6d6c475c` |
| `homewifi2-xp-x64-140` | pass | `626374880b14abd751dca91e185751d92f4805a2c498479df771284662e1bd01` | the same five images as `homewifi2-2003-x64-140` |
| `homewifi2-2003-x86-101` | fail (native replug probe; handover, RDC supplicant and removal pass) | `9727e26231259c45479582508db0dcfb1f64cface8f8ad4205c8f127d3c61efa` | `WKN6.SYS` `d95e83b4f18bf8c115409e9dbcf7656c0aea6388d54a29af26e8e5c4988c2d08`; `rtwlanu.sys` `2939cea2d2041c9b82fbe34463ecd061a9a828609363ac2f097f31b85cd891d0`; `netrtwlanu.inf` `b5b9a27d881e62fcb1ddfaf12006a6b36072e367a8b01448a38dc222b6c95311`; `WdfCoInstaller01009.dll` `7a6bf1f950684381205c717a51af2d9c81b203cb1f3db0006a4602e2df675c77`; `WKNWPAP.SYS` `aab2d58219cf33e3718dba2ba1e0b5545d3d8c69e3d9eb47ad30c236a30b94fa` |
| `wkn51xlat-98se-rtenic5780-k10-alloc` | exit 0 | `6f348e58b2410cdc18685a384b5c8bfac634565a43e11f91366fc74c7ca7dd36` | base `a7e3e5967a84d47e2e457af7f48a919c675287611c68e27070c03bd8d1389ed6`; QEMU `113901a920db106620f5248d0db60ad9cbb2104029ab786a071dabd7edaeea05` |
| `wkn51xlat-98se-rtenic5836-k10-alloc` | exit 0 | `001d4cae22cbee860d388dc7ec7acf40741cc13789f992659ed94dcfe678d263` | the same base and QEMU as the 5780 run |
| `wkn51xlat-me-rtenic5780-k10-alloc-b` | exit 0 | `682c134caa3b34d70cf470cd4f490c99acf9c85fd3305ccc9d13d79c83a3943a` | base `4578c938fb42e9732727039984d4c86ac80d044517e2d1b5afd4a5787749b7b2`; CD `aa7b36e0249e3fe4f100a976a98d2e06f94635cbd6b247610001a4f37ccb67c4`; `WKN51R.SYS` `176fa64a64d9f6ebbea501648f9b307b51177e6cc5d84c43271bb4686aaaafff` (a working-tree build of `wt/iwl51alloc`, as the log says); QEMU `113901a920db106620f5248d0db60ad9cbb2104029ab786a071dabd7edaeea05` |
| `wkn51xlat-me-rtenic5836-k10-alloc-b` | exit 0 | `ed95d7a1c81c171e90646f86c31bfd57a97e03183a177ef6b2664c72b578615c` | the same base, CD, `WKN51R.SYS` and QEMU as the 5780 Me run |
| `i98w-98se-wpa2-fix` | exit 1 (the WPA2-PSK workload passes; the trace-only CCMP key comparison is incomplete and not read, record 0122, section 6.2) | `19ddae94473e9356a75ef786efa13b332974c3a32085ab873965734371777201` | base `4fe54dfbb5df04cf8f3968e4a68a8279a503840b9df7f5c424ef1513d6e1c3c9`; QEMU `64e7a175797ea74a5336e786092558ea8c248dd6c3f9264055dea0265dfbb976`; kit `WKN51R.SYS` `1d2af87ce02a2ea739796564bf69527929e425b37462fe2ffeb26384641e8f2f`; driver `NETW4K32.SYS` `7130926a03d6da5f16bab4643abddfd51eea13e808b83521ed4f1fa126de7331`; the other printed files (`HOSTCTL.EXE`, `WKNWPA.VXD`, the `WKD*.SYS` images, the INF and CAT files): printed in the log, not tabulated |
| `i51a-me-wpa2-alloc` | exit 1 (the same trace-only comparison) | `103735b04be246b68d1c4ba0ed894e8968c2ee1d5873c1b2b1c28e50f1f67237` | base `4578c938fb42e9732727039984d4c86ac80d044517e2d1b5afd4a5787749b7b2`; QEMU `64e7a175797ea74a5336e786092558ea8c248dd6c3f9264055dea0265dfbb976`; kit `WKN51R.SYS` `176fa64a64d9f6ebbea501648f9b307b51177e6cc5d84c43271bb4686aaaafff` (the working-tree build); driver `NETW4K32.SYS` `7130926a03d6da5f16bab4643abddfd51eea13e808b83521ed4f1fa126de7331`; the other printed files: printed in the log, not tabulated |

The Me adapter-name check passes in `wpame-me-trace-r3` ("WKWPA lists the A6210") after the `DriverDesc` fix (issue 0020). The T2UB roam readings `homewifi2-2003-x86-101`, `homewifi2-xp-x64-140` and `homewifi2-2003-x64-140` each hold 36 RTT samples over the 36-round probe window with the supplicant's state completed in the last round. The overall verdict of `homewifi2-2003-x86-101` is still fail, on its native replug probe; its samples count only for the start-up window.

## Real TP-Link T2UB Nano release readings on Windows 98 Second Edition and Me

Real-adapter runs of the release build on real hardware: the real TP-Link T2UB Nano with its vendor's unmodified Windows 7 driver (`RTWLANU.SYS`), route B with route 0150, the RDC supplicant, WPA2-PSK on a real access point. The kit tested is the build whose zip has SHA-256 `7bee3be764e0d739b731fb5dac4f94c368014710eef1bf04dfa15354b357c26c`; the release zip `rdc-winwdm-1.3.zip`, SHA-256 `2ca85964773ea8c71e9e67b16b92070899e0c147adf7fba38bf253c22ca93114`, holds the same driver binaries and differs only in `readme.txt` and `SHA256SUMS` ([release entry](../../releases/rdc-winwdm-1.3.md)).

| Job | System | Result |
|---|---|---|
| `t2ub98final-98se-3` | Windows 98 Second Edition | Initial join, DHCP, pings, a 1 MiB transfer and the 180-second hold pass. The helper reported its event monitor incomplete (a gap in the event ring); the maintainers accepted the run as the release reading. |
| `t2ub98final-me-1` | Windows Me | Initial join, DHCP, pings 8 of 8 at 32 and 1472 bytes with Don't Fragment set, the 1 MiB transfer without resends and the 180-second hold (36 of 36 samples, monitor complete, no disconnect) pass. The helper reported a failure only because its clean-up after the hold sends a PMKSA_FLUSH command that the supplicant's command list refuses by design; the helper is corrected for later runs. The supplicant clears the profile and keys through `REMOVE_NETWORK` (design record 0126, section 5.3). The maintainers accepted the run as the release reading. |

Emulator readings of the same driver binaries, each exit 0: `int8-se-mt7612-1`, `int8-se-mt7612-2` and `int8-me-mt7612-1` (MT7612U model, full run), `int8-iwl98-se-1` and `int8-iwl98-me-1` (Intel 4965, WPA2-PSK), `int8-n6b-98se-1` and `int8-n6b-me-1` (route B wired Ethernet, emulated RTL8157 USB adapter).
