# Realtek rtux86xp.sys on Windows 98 SE, Me and 2000: the three missing imports

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Realtek's NDIS 5.1 USB Ethernet miniport for Windows XP, `rtux86xp.sys` 5.23.0123.2018 (SHA-256 `7b275fcdab26749fecb10cd3cfb483585c455ca659df1627a0e93e26098e8adc`; the vendor's file is not tracked), registers 5.1 characteristics with no 5.0 retry, so on Windows 98 Second Edition, Me and 2000 it can run only through the NDIS 5.1 stubs of design record 0044. Its import table, read on the build host, names three things none of WINWDM's tables gave on those systems. This record says what was changed for each and what was run. The maintainers asked for all three to be closed, exact where possible.

| Import | Where it was missing | What answers it now | Records |
| --- | --- | --- | --- |
| `ntoskrnl.exe!_vsnwprintf` | 98 FE, 98 SE, Me and 2000: no system exports it | the NDIS 5.1 stubs' own kernel table on 98 SE, Me and 2000, with the shared formatter `src/kernel/wdmfmt.h` in its Windows XP mode; on the 98 family the WDM 1.20 supplement's default format replacement already answers it for any driver | [0109](../design/0109-wdm-120-98-family-exact-bindings.md) section 7.1; [0044](../design/0044-ndis-51-beside-ndis-50.md) sections 3.2.1 and 3.4 |
| `ndis.sys!NdisMRegisterUnloadHandler` | 98 FE and 98 SE: `NDIS.VXD` lacks it; the shared path's approximation keeps it and never calls it | the routed stub (`WKN51R.SYS`, 98 SE and Me): kept, called at the driver's unload after the system's unload routine and before the image is freed, once only when it is that routine itself | [0044](../design/0044-ndis-51-beside-ndis-50.md) section 3.2.1 |
| `usbd.sys!USBD_ParseConfigurationDescriptorEx` | 98 FE and 98 SE: the media's `usbd.sys` exports only `_USBD_ParseConfigurationDescriptorEx@28` | the supplement's `usbd.sys` alias table, beside the constructor's alias, with its own detector `WKDUSBP.SYS` | [0041](../design/0041-wdm-120-supplement-names.md) section 4.9 |

All three forms are meant to be exact: the formatter is the shared one in the Windows XP mode the supplement's own `_vsnwprintf` uses, read against XP's kernel in `xp-debug-print.md`, the unload handler is called at the point Windows XP's NDIS calls it, and the alias points at the system's own decorated routine. Two limits stay. On the shared path of 98 FE and 98 SE `NdisMRegisterUnloadHandler` is still the supplement's approximation (record 0044, section 3.3): the routine is kept and never called, since that path has no driver-wide unload hook; only the routed path calls it, and rtux86xp needs that path anyway. 98 FE has no routed path (record 0044, section 3.3.2), so rtux86xp does not load there. On 98 SE the parser alias needs the WDM 1.20 supplement installed, the routed stub giving only the NDIS and kernel names itself; Me exports both USBD spellings itself.

## Host tests

The cases of the first change were first built or run against the tree of its parent commit, `661f6e41`, with only the test files changed, and failed there (did not compile, or failed its checks, as each item says); the failed image entry after a registration and the parser alias without the option were added later for coverage and pass on the merge of v1.3, `914b3b51`, as well, which is the baseline of every case added after it (the log is kept with the lane's scratch, not tracked):

- `src/qa/wkn51_test.c`, built three ways (`wkn51_test`, the 2000 stub; `wkn51route_test`, the routed 98 SE and Me stub; `wkn51wdf_test`, the KMDF form): the resolver order with the kernel table after the system's lookup; `_vsnwprintf` through the table, its count, a text filling the buffer exactly with no terminator, a text one character too long answering -1 with the buffer filled, `%ws`, `%S`, `%hs`, `%Z`, `%wZ` with and without a precision, a NULL string, a NULL buffer and a zero count; the routed override of `NdisMRegisterUnloadHandler` called once after the system's unload and before the image is freed, the last registration winning, a registration made by the routine itself dropped, a restart of the stub forgetting the routine, a routine also put in the driver object's unload entry called once, and one it registers while it runs as that entry dropped (both fail on `914b3b51`), a failed image entry forgetting a routine it registered, no call where the system set no unload routine; on the 2000 stubs the name left to the system. On the parent the file does not compile (no kernel table, no `Wk51Vsnwprintf`).
- `src/qa/wkw120plat_test.c`: the parser alias alone, both aliases in one table with the constructor first, the parser's decorated export missing with the approximation option and without it (each a case of its own; no fallback for the parser), the parser's detector binding and answering indeterminately, the native module answering the parser plainly, a supplement mapped for the constructor's fallback that lacks its form freed while the parser's alias is registered, and a failed registration of both names releasing the native module with each name logged. On the parent, 12 checks fail.
- `src/qa/wkn51vxd_alter.py`: the companion generator leaves out `ntoskrnl.exe!_vsnwprintf` and `ndis.sys!NdisMRegisterUnloadHandler`, and drops a kernel-table name under `ntoskrnl.exe` only. On the parent it fails with "the companion binds a name the routed stub answers itself".
- `src/installer/mkdetect.py selftest`: `WKDUSBP.SYS` imports the parser's plain name. On the parent the file is not written.

`make check` passes with this change; the log is named in the lane's report.

## Windows 2000 USB diagnostic

The optional diagnostic WKN51U.SYS logs miniport timer initialization,
`NdisSetTimer` calls through its resolver override, and native USB dispatch
while investigating missing receive traffic on Windows 2000.
Build it with `python -B src/installer/build_msvc.py --out TRACE_DIRECTORY
--ndis51-usb-trace ndis51u`. This defines `WK51_TRACE_USB` for the USB
stub's main source only. Ordinary builds leave it off.

Capture `DbgPrint` from the NT kernel debugger. Match the timer address in
the set and initialization lines to locate the receive callback. The
timer initialization line records the callback and context. A debugger
breakpoint at the callback can check delivery after a zero set. The USB
lines record the first 32 bulk or interrupt submits per direction, with
the pipe, flags, length, MDL, buffer address, device and IRP. Match each submit
with its native dispatch status by direction and sequence number. The
Windows 2000 DDK's `ntddk.h`, `usbdi.h` and `usbioctl.h` define the
dispatch ABI and USB request fields.

The trace host fixture resolves the native dispatch import and checks
control, bulk OUT and bulk IN requests, including a pending return and a
synchronous rejection. Its fake lower driver makes the request storage
inaccessible before returning, as a check on inline completion.

## Windows 2000 receive limit

A single Windows 2000 SP4 QEMU reading with RTL8153, UHCI and the diagnostic
WKN51U.SYS (`62d128576193e06acc36177b37ec27f4100be5dc328c247bb66d34b4ddeb4434`)
logged eight 49152-byte bulk IN submissions. Native dispatch returned
`0xc000000d` (`STATUS_INVALID_PARAMETER`) for each. The 32 logged bulk OUT
submissions of 50, 118 or 350 bytes each returned `0x00000103`
(`STATUS_PENDING`). The trace did not include pipe caps. The leading
hypothesis is that the Windows 2000 stack enforces the constructor's
4096-byte default. See [0044, section 3.4.1](../design/0044-ndis-51-beside-ndis-50.md#341-usb-configuration-defaults-for-the-windows-2000-usb-stub).

The current stubs apply a 65536-byte floor to bulk pipes in valid
configurations returned by either native constructor. The caller can still
set an explicit cap before submitting the request. With `WK51_TRACE_USB`,
`USB config` logs the constructor cap and the cap WKN51U returns for each
endpoint, and `USB select` logs the requested cap for each interface,
alternate setting and pipe index before native dispatch. The two lines can
be matched by those three fields.

The WSL host tests `wkn51usb_test` and `wkn51usbtrace_test` passed. With the
original resolver the former reproduced the rejection of the 49152-byte IN
request in a fake lower stack. Both tests then exercised the increased cap,
a small OUT, a caller override, an adequate existing cap, malformed requests
and a null helper result. The trace test also checked the configured cap
logged at dispatch with the caller override in place.

The Windows 2000 UHCI reading below checks the submitted caps, native bulk
IN status, endpoint polling and receive traffic with the diagnostic image.

## Initial guest readings

Single QEMU emulator readings of the images built from `662f9666` (MSVC 6.0, groups `ndis`, `ndis51vxd`, `w120`, `wkw120vxd` and `w32`), with QEMU's `usb-rtl8157` model (USB 0BDA:8157) on the PIIX3 UHCI controller behind QEMU's user network, QEMU image SHA-256 `01e2272023105f021b9c60f9bcdef88b497205f03127715c057babaf3060b390`. On 98 SE and Me `rtux86xp.sys` (SHA-256 `7b275fcdab26749fecb10cd3cfb483585c455ca659df1627a0e93e26098e8adc`) was installed under a `$Chicago$` test INF for the model's identifiers, written for the reading and not tracked, and the adapter's Net instance was then adopted with `HOSTCTL ndis51 adopt` onto `WKN51R.SYS` with the companion `wkn51probe.py` made for it (`RTUX86XP.SYS.W51.SYS`, SHA-256 `f5f9beba28c293fd0bb873f17d54a73f95ea79292ece79f34b434b86f8c5ac43`). Package files: `WKN51R.SYS` `7036be8a1a5e8dfaa3868f8be4a13d6c49eded46838adc87406e3c11e2e2f6b0`, `WKN51.VXD` `e06cee904810c0412482ee63c979d751bfd3596e0210cd86552e8e2f3813f867`, `WKN51L.SYS` `3edcaf3e639e1406a9782e9a0127829ae1e25b6b8c393475428baef5d84a78f1`, `WKN51M.SYS` `78c82a56ce40962aaa1648a3458a84c6ad7e622011cb4c5d1e34022c7b934181`, `HOSTCTL.EXE` `6ad0a9547cd546a75aaccb9120eac9a4b1e344470dd52219dacaa98e6d709bfc`, `WKW120.VXD` `1a5b087ab6ff376bf81497281512fd21af26f9ba6339b3ece6bcf676fcbc4bac`, `WKW120.SYS` `1909d8ac709ab1a5888923f6262c70c0c38655f2c55262a0fa730c3daaa3ee40`, `WKDUSBP.SYS` `fc0161a62e180e32c44234df513b0a435038024967aa75ad4045954bbe1b7014`.

| System | What was read | Evidence (SHA-256) |
| --- | --- | --- |
| 98 SE (base `4fe54dfbb5df04cf8f3968e4a68a8279a503840b9df7f5c424ef1513d6e1c3c9`), WDM 1.20 supplement installed | `WKW120: USBD configuration alias registered`; the routed stub bound the image with no unresolved import (so `_vsnwprintf` from its kernel table, `NdisMRegisterUnloadHandler` from its override, and the parser's plain name through the companion and the alias); `WKN51R: image entry return 00000000`; the system lists the adapter (`ipconfig` lists "Realtek USB NIC" with the model's MAC address 00-E0-4C-77-00-02; the model's trace logs the driver's register writes and then its link up; whether the miniport's initialize handler returned success was not traced). No traffic: the model's trace counts no frame in either direction (`tx_frames 0`, `rx_transfers 0`), the adapter took an automatic private address (169.254.x.x) instead of a DHCP lease, pings 0 of 8; after an unplug and plug the final start's debug console holds one image entry, and neither the unload of the miniport nor the call of its unload routine was observed. Failed as a whole reading. | result `b5e1a9e164ac438a761ada02010a0dd541b7112fce5646cca6f3fdc0faa2000b`; host log `cf038132d01f8d961285783fda2f1a7bd66db4273f75abda434eb1bea58f6c19`; serial log `44e0a4063bb831559ef263e4be9435c54d8d75af31c935bddc9a3bdbb18de8fe`; debug console `1ac8e7ee77415905a11c20339caf09e5da3bfb03194fd7204c2961691b4ac816`; model trace `fe3d1730c0b5e70c108142b8d858e8f6774d9d6699bc31b949d47674d93f548e` |
| Me (base `4578c938fb42e9732727039984d4c86ac80d044517e2d1b5afd4a5787749b7b2`) | The same as on 98 SE up to the adapter's listing, except that the supplement logged both USBD aliases unavailable (with no unresolved import, the parser's plain name was then bound from the system's own `usbd.sys`, which Me exports; inferred from the resolver, not logged by name); `ipconfig` shows the adapter with media status Disconnected and address 0.0.0.0; no frame counted in the model's trace, pings 0 of 8; the final start's debug console holds one image entry after the unplug and plug. Failed as a whole reading. | result `59f724581b78a88216252418d7ebc7b5669dc4144cb84a0950c677a0fd41d927`; host log `09a9db15296f99e3b99b0d680063ddbd5007ce75ac617c356d4ceca26538589d`; serial log `b8e74514605c1fd23845e8af43b68ce29d9018375ec133ff7605eb341b0b6f68`; debug console `0f7f251ac9e74a5d52c23e63b98ec17ce64f9a383e77a4534e76583731ea8ac9`; model trace `280ef5acaffdde9447086d7767ffbf9d0fbe78c9bdca0be0e43d98fffe96070b` |
| 2000 SP4 | Not read: the model on the 2000 base's UHCI controller was not enumerated as a present device (RDCUDEV's driver update answered `0xE000020B`, and the device tree it listed shows no device under the UHCI root hub), so neither the native install nor the adoption onto `WKN51U.SYS` ran. The run was blocked before any stub was exercised; why the model does not enumerate there is not known. | driver update output `9707047995c478396a8dadb85436a0a25a1818154ef725ce9aaba345e8c5e9ef`; device tree `d1973f5653710a8211bbd10f627723a599b502bb91458772f73ebfabc196c41f`; host log `af26ebd6e5fb3a85f1c11b36c2727e23dab921ac0970bee4079807c4edea4531` |

What the initial readings settle: on 98 SE and Me all three imports of this record bind and the image's entry returns success; the system then lists the adapter, and the driver programs the device's registers. What they leave open: the model's trace counted no frame in either direction on either system, so the data path of `rtux86xp.sys` through the routed stub is not shown working, and the cause is not yet found: Me reports the medium disconnected although the model's link is up, and on both systems the model's trace logs two reads of PHY register 0xA410 that the model does not answer ("phy-read a410 ?"), so the driver may judge the link from a register this model lacks; the stub, the system's USB stack and the model all remain candidates; the unload of the routed miniport and the call of its unload routine were not observed; and Windows 2000 needs a base or controller on which the model enumerates. The follow-up readings below use the RTL8153 identity and a newer QEMU build.

## RTL8153 follow-up readings

Each row is a single QEMU emulator run on UHCI. The QEMU SHA-256 column
identifies the executable containing the model. Image and base labels in
the run table refer to the SHA-256 tables below. The vendor image is the
same in every row. The two kit labels for 98 SE and Me identify the staged
stub and bridge; those hashes alone do not establish that either one ran.

| Image label | File | SHA-256 |
| --- | --- | --- |
| Vendor | RTUX86XP.SYS | `7b275fcdab26749fecb10cd3cfb483585c455ca659df1627a0e93e26098e8adc` |
| Initial 9x | WKN51R.SYS | `7036be8a1a5e8dfaa3868f8be4a13d6c49eded46838adc87406e3c11e2e2f6b0` |
| Initial 9x | WKW120.SYS | `1909d8ac709ab1a5888923f6262c70c0c38655f2c55262a0fa730c3daaa3ee40` |
| Fix 1 9x | WKN51R.SYS | `c6d150c1b3154fcd542d1682094ae9af18a057ecebd63dc0581ee4a3b6ec2b89` |
| Fix 1 9x | WKW120.SYS | `a546e842d3b8b27bfff074c5530025962f20168061fd62fa8fd731ac321be7b1` |
| Fix 1 trace | WKN51U.SYS | `62d128576193e06acc36177b37ec27f4100be5dc328c247bb66d34b4ddeb4434` |
| Fix 3 9x | WKN51R.SYS | `f4f32a634fa26e6a4e602241493436894a7a0af265026b74a8cdf430855b9dc4` |
| Fix 3 9x | WKW120.SYS | `28e3306be7b741265e1a9026fe2f71d4eec83fc106b6943b2a9dad512b6bd18f` |
| Fix 3 default | WKN51U.SYS | `da16eb7448f8183e8cd934bae49a694a76c6315d8361030797d3d6c85526ee5e` |
| Fix 3 trace | WKN51U.SYS | `1abc9a7fe60d9161c0e24b84db9ce5eef40b513c2b5a4640dd1245d799cfe3c6` |
| 2000 control | WKN51U.SYS | `a027470845465d52916138679727937838729bd151c52d53277d37809c9fc9d9` |

| Guest base | SHA-256 |
| --- | --- |
| 98 SE | `4fe54dfbb5df04cf8f3968e4a68a8279a503840b9df7f5c424ef1513d6e1c3c9` |
| Me | `4578c938fb42e9732727039984d4c86ac80d044517e2d1b5afd4a5787749b7b2` |
| 2000 SP4 | `40ef2c187851f1d9009c506867fb40553bf468224d0032982a45c32c39105851` |
| XP SP3 x86 | `64ada103fcdc03215e38f7a6fb407536a9c92280d20468cda0af0a12ffabd5f0` |

| Job | Guest base and queue machine | QEMU SHA-256 | Images, in addition to Vendor | Observation and limit |
| --- | --- | --- | --- | --- |
| `rtuxgap-98se-r5` | 98 SE, Box 3 | `7a65660b578c7ce374f6da73c41cb1b682d882199be0cf164955386539716a95` | Fix 1 9x, pre-fold | Image entry returned zero. Periodic PHYSTATUS polling resumed: b3 had 49 reads at a median gap of 500 ms and b4 had 645 at 501 ms. The two traces show no bulk IN. The b3 capture contains two transmitted 342-byte frames whose bytes are all zero. DHCP, ping and TFTP failed, including after replug. |
| `rtuxgap-me-r2` | Me, Box 2 | `01e2272023105f021b9c60f9bcdef88b497205f03127715c057babaf3060b390` | Initial 9x, pre-fold | The earlier RTL8157-identity run reached the IP commands and attempted replug. Traffic failed and the screenshot after unplug shows exception `0E:0028:C0012D2C`. This was a different address and phase from the r5 fault. |
| `rtuxgap-me-r3` | Me, Box 2 | `7a65660b578c7ce374f6da73c41cb1b682d882199be0cf164955386539716a95` | Fix 1 9x | The b2 serial capture records adoption and power-off. b3 emitted no BOOT marker. The rig misread ScanDisk during retries and timed out. The cause of the initial b3 stall and traffic behavior were unobserved. |
| `rtuxgap-98se-r6` | 98 SE, Box 3 | `7a65660b578c7ce374f6da73c41cb1b682d882199be0cf164955386539716a95` | Fix 3 9x | Rig fault. The stage omitted NDIS detector 28, so publication stopped before the routed stub bound the vendor image. No miniport reading. |
| `rtuxgap-me-r4` | Me, Box 2 | `7a65660b578c7ce374f6da73c41cb1b682d882199be0cf164955386539716a95` | Fix 3 9x | The same missing detector stopped publication and the vendor image was never entered. No miniport reading. |
| `rtuxgap-98se-r7` | 98 SE, Box 3 | `7a65660b578c7ce374f6da73c41cb1b682d882199be0cf164955386539716a95` | Fix 3 9x | Rig fault. The exact-pixel desktop gate rejected the wallpaper and withheld Win+R, so setup never started the poller. No miniport reading. |
| `rtuxgap-me-r5` | Me, Box 2 | `7a65660b578c7ce374f6da73c41cb1b682d882199be0cf164955386539716a95` | Fix 3 9x | With the corrected stage and watcher, the layer published, image entry returned zero and the model logged three PHYSTATUS reads. Me displayed protected-mode page fault `0E:0028:C1523912` during the cold-attach leg. COM1 continued through registry exports and then stalled at the first `ipconfig /all` boundary. The faulting module and its relation to the later stall are unknown. No traffic reading. |
| `rtuxgap-98se-r8` | 98 SE, Box 3 | `7a65660b578c7ce374f6da73c41cb1b682d882199be0cf164955386539716a95` | Fix 3 9x | The layer registered, the USBD parser alias registered and the image entry returned zero. PHYSTATUS check PASS: b3 and b4 had 47 and 637 reads, median gaps of 500 and 501 ms, and 45/46 and 620/636 gaps in the 450-550 ms band. b3 missed BOOT and the b4 retry reached traffic. DHCP, all ping checks and TFTP failed, including the attempted replug checks. No successful data path or unload callback was observed. |
| `rtuxgap-2000-r4` | 2000 SP4, Box 3 | `7a65660b578c7ce374f6da73c41cb1b682d882199be0cf164955386539716a95` | Fix 1 trace | Native dispatch rejected all eight sampled 49152-byte bulk IN requests with `0xc000000d` (`STATUS_INVALID_PARAMETER`). The 32 logged small bulk OUT requests returned `0x00000103` (`STATUS_PENDING`). No pipe cap was captured and receive did not pass. |
| `rtuxgap-2000-r5` | 2000 SP4, Box 2 | `7a65660b578c7ce374f6da73c41cb1b682d882199be0cf164955386539716a95` | Fix 3 trace | The trace logged constructor caps of 4096 raised to 65536 and the same 65536 caps in the submitted configuration. DHCP, the eight default-size pings and the 1400-, 8000- and 65500-byte ping checks, the byte-for-byte 1 MiB TFTP comparison, and DHCP and ping after disable/enable passed. The trace logged 52 sampled bulk IN dispatches returning `0x00000103`; the first attachment, including disable/enable, recorded 40417 endpoint-1 IN polls, 2863 RX transfers, 2965 TX frames and 2880 RX frames. Replug DHCP failed on port 2 and the adopted stub was not exercised there. No unload callback was traced. |
| `rtl8153id-2000-r3` | 2000 SP4, Box 2 | `7a65660b578c7ce374f6da73c41cb1b682d882199be0cf164955386539716a95` | 2000 control | The first attachment sent 59 frames with zero RX transfers and failed DHCP. The port-2 replug reproduced the native vendor load failure with missing `_vsnwprintf` and Code 31 before the receive cap change. |
| `rtl8153id-xpctl-r3` | XP SP3 x86, Box 3 | `7a65660b578c7ce374f6da73c41cb1b682d882199be0cf164955386539716a95` | Native vendor only | The second instance started with problem 0 and configured the USB device. DHCP, ping and the 1 MiB TFTP comparison passed before and after the cross-port replug, including the 65500-byte ping. |

On 2000 r5 the port-1 instance was adopted. Windows created a second
instance when the rig moved the device to port 2. The loader dialog names
the native `RTUX86XP.SYS` and missing `_vsnwprintf`, and the device reports
Code 31. The new instance had no observed adoption and made no USB
configuration request or endpoint-1 polls. This leaves per-instance
adoption and same-port replug open. The default WKN51U image differs from
the trace build only by the trace code. The default image was read later, as job
`fu13b-2000-g-default-r3` in docs/testing/followups13-emulator-readings.md.

The 98 SE r8 queue stdout (SHA-256 `f5186f9c5387908c28e9d7cfbe0ebefc09c93e4b10a305955d2d5f66adf8cb6e`) supplies the
publication, entry and polling checks and the traffic verdicts. The
per-guest result, debug console and model traces were no longer available
for that run. The two zero-filled frames and the absence of bulk IN above
are observations from r5.

On 98 SE the captured TX frames and static analysis point to the NT MDL
buffer layout used by this miniport. It reads TX buffers inline as MDLs.
Its RX completion writes the length at MDL offset 0x14, beyond the native
0x14-byte NDIS buffer descriptor. That write was found by static analysis
and was not observed in a guest. The native WKN51R adoption path supplies
native descriptors, so it cannot provide the required ABI. A USB
extension of the hosted route in [0113](../design/0113-nt-only-ndis-miniports-on-98.md)
needs its own agreed design. The 98 SE RX one-shot arm, callback and
native bulk IN dispatch status were not traced. The Me page fault remains
unlocated. The fault address has page offset 0x912. In the vendor image the `rep
movsd` of the inline buffer copy is at RVA 0x912 (image base 0x10000),
on the path that takes offset +0x0C of the buffer descriptor for a
mapped address when byte +6 has bit 0 or bit 2 set; a native descriptor
holds its length there. The stub did not log the image's mapped base and
no fault frame was kept, so the match is an inference and the fault is
not located; a reading that logs the mapped base settles it. Before the
periodic timer change the medium stayed disconnected on Me and no frame
was sent, so this path was not reached; with the change an adopted
`rtux86xp.sys` can show this fault on Me once the link comes up. Until
this issue is closed the image should not be adopted on 98 SE or Me.
These readings used the native buffer path. Record
[0129](../design/0129-wkn51r-mdl-buffers.md) adds NT-form translation.
The translated USB data path remains unread on 98 SE and Me.
See [issue 0011](../issues/0011-rtux-nt-mdl-data-path.md).
