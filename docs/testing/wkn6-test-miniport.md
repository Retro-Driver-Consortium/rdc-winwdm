# The NDIS 6.20 Ethernet test miniport

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

`WKN6TEST.SYS` is the WDM miniport fixture for design record 0085, including route A on Windows NT 4.0. It uses the WDK 7.1 declarations and has no KMDF dependency. Attach QEMU's `usb-net` (0525:A4A2) to a USB controller hosted by WINWDM. For route A, register the image and its matching hardware ID with `HOSTCTL install WKN6TEST WKN6TEST.SYS /inf wkn6test.inf` and add the adapter presented by the lower NDIS host.

The sources and INF are in `src/qa/wkn6test/`. The fixture selects CDC Ethernet, configures the idle data interface, then selects the alternate with the bulk pipes. Four bulk IN slots stay available while running. An indicated receive either holds its slot until return or uses a separately allocated copy. A send can borrow a single MDL or a partial MDL for the frame's byte window. Frames spanning MDLs or requiring padding use a copy. Frames under 60 bytes are padded to 60, and a 64-byte multiple gets one additional zero byte to terminate the transfer on `usb-net`.

## Adapter configuration

All knobs default to zero and are read at initialize. For a hosted device the configuration name refers to its driver key, where HOSTCTL's INF AddReg settings are applied.

| Value | Effect when nonzero |
|---|---|
| `PendPause`, `PendRestart`, `PendOid`, `PendReset` | Complete the named callback from an I/O work item after about 100 ms. Work-item allocation failure uses the synchronous path. |
| `HangAfterSends` | Report a hang once after this many send NBL completions. The injected reset keeps USB settings and packet filters and reports addressing reset as false. |
| `CopyReceive` | Indicate over an independent nonpaged copy. |
| `ResourcesReceive` | Use `NDIS_RECEIVE_FLAGS_RESOURCES` and reclaim the receive storage when the indication returns. |

## Evidence

The `WKN6TEST:` debug lines include the NDIS version, init, restart and pause mode, OID operation and status, send list and frame counts, receive and return list counts, reset begin and done with the addressing flag, PnP event and halt reason, shutdown and unload. Pause and halt print adapter totals and write them to that adapter's configuration key as `Init`, `Restart`, `Pause`, `Sends`, `Recvs`, `Returns`, `Resets`, `Oids`, `Halts`, `LastHaltReason` and `LastPnPEvent`. Sends count completed lists, including failed lists. Recvs count indicated lists. Returns count the lists handed to the return callback. Unload prints the driver-wide totals. Initialize logs the effective knob settings, receive indications log the mode (resources takes precedence over copy), pending resets log the completion status before the callback and the done marker after it returns, synchronous resets log their mode, and halt logs a done marker after cleanup.

Exercise ordinary traffic, each pending knob, and all four combinations of the two receive knobs. Compare orderly teardown with unplugging the device while traffic is active. For injected reset, send at least `HangAfterSends` lists and let the next hang check run.

## Build

Set `KITS_WDK71` to the kit root or pass it with `--kit`, then run `python src/qa/wkn6test/build_wdk71.py`. The x86 release image and objects go to `src/build/wkn6test/`. The script prints the image SHA-256 and its imports. The Makefile fragment `qa/wkn6test/wkn6test.mk` adds the CDC descriptor and frame-size test to `make check` when included from `src/Makefile`.

## Results

Route A of the layer (`WKNDIS6.SYS`) with this fixture, over the NDIS 5 host, read in QEMU with `usb-net` (an emulator reading). Package hashes: `WKN6TEST.SYS` `8e4c99582866bd001cdb01d3da1119f42badd8cf9d5446e545030665740483bc`, `WKNDIS.SYS` `7df50e68e438676e4de75947ee59abe05b4234d8a7814642588575bfe210f771`, `WKNDIS3.SYS` `69495bd56bd0e46abd214f094148784ac8191e1b515f1bd1f2cb2f1b12828064`, `WKNDIS31.SYS` `7f6b551033a06ff140f31b5913efe7b00eec7fb74199ce92f0f8801bfdc9eb22`, `WDMHOST.SYS` `5a2325306e96ab1f7fc7d9429714fc0802cf07bcac0cafb73a3bee8121b2e01c`, `rdcuxhci.sys` `73f0191af20d51806b17b4fe0a01b17c293e65fc8d1f67a29dd727f900665ae4`.

| Job | System | Leg | `WKNDIS6.SYS` SHA-256 (commit) | Result |
|---|---|---|---|---|
| ndis6b-nt40-basic-r4 | NT 4.0 | basic | `09d929b52871a201c0d0271fe13c96e784fa2efb752d4a3bfd4450cf4944c621` (aa18b471) | 33 of 33 |
| ndis6b-nt40-basic-r5 | NT 4.0 | basic | `bbf73f400edca270dda586730d43eacf5fdd3cb989fba3d6b3f6b0cfdd5968ee` (bb3d5671) | 33 of 33 |
| ndis6b-nt40-pend-r3 | NT 4.0 | pend | same as r5 | 35 of 35 |
| ndis6b-nt40-hang-r3 | NT 4.0 | hang | same as r5 | 35 of 35 |
| ndis6b-nt40-copyrx-r3 | NT 4.0 | copyrx | same as r5 | 33 of 33 |
| ndis6b-nt40-resrx-r3 | NT 4.0 | resrx | same as r5 | not a layer result: the rig sent Ctrl+Alt+Delete before the second logon screen existed, the batch never ran (the rig's logon wait is fixed) |
| ndis6b-nt40-resrx-r4 | NT 4.0 | resrx | same as r5 | 33 of 33 (receive with the resources flag: no return call expected) |
| ndis6b-nt351-basic-r1 | NT 3.51 | basic | same as r5 | 30 of 30 |
| ndis6b-nt35-basic-r1 | NT 3.5 | basic | same as r5 | 27 of 27 |
| ndis6b-nt31-basic-r1 | NT 3.1 | basic | same as r5 | 26 of 27: the guest's floppy was full ("There is not enough space on the disk"); the host logs now stay on the guest disk on the NT 3.x systems |
| ndis6b-nt31-basic-r2 | NT 3.1 | basic | same as r5 | 27 of 27 |
| ndis6c-nt40-basic | NT 4.0 | basic | `049dd3c9e9a88b2c2424542a1f5c99a2284ec9c2ac02d52b7fcb6a01e7d2fa2e` (5ebd6c3b) | 33 of 33 |
| ndis6c-nt40-resrx | NT 4.0 | resrx | same as ndis6c-nt40-basic | 33 of 33 |
| ndis6c-nt351-basic | NT 3.51 | basic | same as ndis6c-nt40-basic | 30 of 30 |
| ndis6d-nt40-basic | NT 4.0 | basic | `6a7a5b6f2d1b8c3d1f45c46e095b0a2a174393312b6171ce348e17eaa9b73c82` (f4a81452) | 33 of 33 |
| ndis6d-nt40-resrx | NT 4.0 | resrx | same as ndis6d-nt40-basic | 33 of 33 |
| ndis6d-nt40-pend | NT 4.0 | pend | same as ndis6d-nt40-basic | 35 of 35 |
| ndis6d-nt40-hang | NT 4.0 | hang | same as ndis6d-nt40-basic | 35 of 35 |
| ndis6d-nt351-basic | NT 3.51 | basic | same as ndis6d-nt40-basic | 30 of 30 |
| ndis6e-nt40-basic | NT 4.0 | basic | `f60675326bc72c8a9139b0bdef8223752f376ed3474f978fbb68d7e13480cf3a` (8312338f) | 33 of 33 |
| ndis6g-nt40-basic | NT 4.0 | basic | `f60675326bc72c8a9139b0bdef8223752f376ed3474f978fbb68d7e13480cf3a` (0e164be2) | 30 of 33. The 1,472-byte ping text recorded 245 replies and zero failures. The 8,000-byte and post-replug ping texts were empty. Every other check passed. |
| ndis6g-nt40-basic-r3, -r4, -r5 (-r3 ran with the old rig, which did not wait for the texts) | NT 4.0 | basic | same as ndis6g-nt40-basic | `-r3`: 30 of 33, exit 1, with incomplete ping texts. `-r4`: 26 of 33, exit 2, after the rig stopped before unplug when the floppy texts stayed incomplete. `-r5`: 30 of 33, exit 2, with incomplete ping texts on a full floppy. |
| ndis6g-nt40-basic-r6 | NT 4.0 | basic | same as ndis6g-nt40-basic | 33 of 33 (the host's log copies kept on the guest disk on every system, so the floppy has room) |
| ndis6g-nt351-basic | NT 3.51 | basic | same as ndis6g-nt40-basic | 29 of 30. The post-replug ping text recorded 40 replies and zero failures. Every other check passed. |
| ndis6g-nt351-basic-r3, -r4, -r5 | NT 3.51 | basic | same as ndis6g-nt40-basic | 29 of 30 each time (-r4 and -r5 ended as a rig error, exit 2), the same full floppy: not a layer result |
| ndis6g-nt351-basic-r6 | NT 3.51 | basic | same as ndis6g-nt40-basic | 30 of 30 |
| ndis6g-nt40-basic-r8 | NT 4.0 | basic | `f60675326bc72c8a9139b0bdef8223752f376ed3474f978fbb68d7e13480cf3a` (665358eb) | 33 of 33 (box 3) |
| ndis6g-nt351-basic-r8 | NT 3.51 | basic | same as ndis6g-nt40-basic-r8 | 30 of 30 (box 2) |
| ndis6g-nt40-basic-r9 | NT 4.0 | basic | `74fddfe4011f89fad443b113c4a1562bdbcad4e728c0c056d33d314daa970a6f` (22d1049f) | 33 of 33 (box 2) |
| ndis6g-nt351-basic-r9 | NT 3.51 | basic | same as ndis6g-nt40-basic-r9 | 30 of 30 (box 3) |

The `ndis6c` rows are readings of the layer at commit 5ebd6c3b (the reset-request, status-conversion and version-table changes of record 0085 section 3.11; the fixture registers as 6.20 and does not itself call the 6.30 names, which the host tests cover) with `WKNDIS.SYS` `15f933e3dbfc2b7572ac9a67aac1839143affa80963ec6f34e3e805f70f2d846`, built from the same commit (it carries the request-reset entry); the other files of the NT package are those above; the Windows 95 row below names its two images and uses the Windows 95 package files listed there.

The `ndis6d` rows are readings of the layer at commit f4a81452 (vendor OID requests issued only at `PASSIVE_LEVEL`, the request-reset entry as its own `WKNDIS.SYS` export, `NdisMNetPnPEvent` port rules, `OID_GEN_RCV_NO_BUFFER` as receive discards less receive errors) with `WKNDIS.SYS` `dfe11363f0ded0c105e8d716d5c07d9161d2da87aafa8ce75a483f38a5bf2e0b`, built from the same commit; `WKNDIS3.SYS`, `WKNDIS31.SYS` and `WKNDIS95.SYS` rebuilt byte-identical to the `ndis6c` package and the other files of the NT package are those above. The pend and hang legs are read again here because the code they exercise (the hang check, OID completion and the reset request) changed after their earlier readings. The fixture registers as 6.20 and does not send port events or query `OID_GEN_RCV_NO_BUFFER`; the host tests cover those.

The `ndis6e` rows are readings of the layer at commit 8312338f (a port-activation payload too short for the port number refused before it is read, the hang-check allocation skipped while a check is queued; the fixture registers `CheckForHangHandlerEx`, so the changed hang path runs in every leg) with `WKNDIS.SYS` `dfe11363f0ded0c105e8d716d5c07d9161d2da87aafa8ce75a483f38a5bf2e0b` and `WKNDIS3.SYS`, `WKNDIS31.SYS` and `WKNDIS95.SYS` rebuilt byte-identical to the `ndis6d` package; only `WKNDIS6.SYS` changed. The fixture does not send port events; the host tests cover the payload check.

The `ndis6g` rows are readings of the layer at commit 0e164be2, the head on the v1.3 base, with `WKNDIS.SYS` `45dcf94ab1cd18954956e94f301622104b465d610dfa3cd5a5a336e4e63a4a9e`, `WKN6TEST.SYS` `bcd3086e59e5cfa1cd9e2b18986af90553cb5a4cdf16c2d44ae280d47a5b948b`, `WINWDM.386` `31935123aa273011e68635b1c81584dd810481e5638a889d3b6635ca7bb6da3a` and `WKNDIS95.SYS` `a1fbacc0ee2420075d3683d730328667082477c94ce2a1091dd7571d4832280a`; `WKNDIS6.SYS` is the same as in the `ndis6e` rows. The earlier `ndis6c`, `ndis6d` and `ndis6e` rows are readings made before the layer was rebased onto v1.3, at commits 5ebd6c3b, f4a81452 and 8312338f; those commits are reachable only through the backup ref `wt/ndis6-pre-v13` (d51e29e1), and the `WKNDIS6.SYS` of the `ndis6e` rows is the one of the `ndis6g` rows. Both `-r2` jobs were cancelled before reporting check counts. The saved `-r5` floppy images for both NT systems had zero free clusters and contained incomplete ping texts. The `-r6` rig kept the guest's copies of the host logs on the guest disk and waited for the floppy texts after shutdown. Both readings completed.

The `-r8` rows (job ids `ndis6g-*-r8`, `ndis6g-w95-basic-r2`) are readings of the layer at commit 665358eb, the layer rebased onto v1.3 at 80234d28 (v1.3 moved on from 222c2db9 while the `ndis6g` rows above were read; those rows and every earlier row stay as read, at the commits named there, reachable through the backup refs `wt/ndis6-pre-v13` and `wt/ndis6-pre-80234`). The host and NDIS drivers were rebuilt from that commit with MSVC 6.0, and `HOSTCTL.EXE` was rebuilt from it with Open Watcom. The readings used `WKN6TEST.SYS` built from `0e164be2` with WDK 7.1. The eight host and NDIS package images passed the import check: `WDMHOST.SYS` `fd3f78f672bb8048b09901a38dff3a3afc224c8dc6a2cf035fd776a35d07f322`, `HOSTCTL.EXE` `ca0fd6286f4b1c602777fd151fab8f8a4bd07dadf965faf5de48bffbb51a192f`, `WINWDM.386` `7e56c28bced7594c04e4e2f52abd13e11ab387f9cec3fd2de68ee489c8ac943f`, `WKNDIS.SYS` `45dcf94ab1cd18954956e94f301622104b465d610dfa3cd5a5a336e4e63a4a9e`, `WKNDIS3.SYS` `69495bd56bd0e46abd214f094148784ac8191e1b515f1bd1f2cb2f1b12828064`, `WKNDIS31.SYS` `7f6b551033a06ff140f31b5913efe7b00eec7fb74199ce92f0f8801bfdc9eb22`, `WKNDIS95.SYS` `a1fbacc0ee2420075d3683d730328667082477c94ce2a1091dd7571d4832280a`, `WKNDIS6.SYS` `f60675326bc72c8a9139b0bdef8223752f376ed3474f978fbb68d7e13480cf3a`; `WKN6TEST.SYS` `bcd3086e59e5cfa1cd9e2b18986af90553cb5a4cdf16c2d44ae280d47a5b948b` is unchanged. Only `WDMHOST.SYS`, `HOSTCTL.EXE` and `WINWDM.386` differ from the `ndis6g` package; the NDIS images are byte-identical to it. The v1.3 `WDMHOST.SYS` and `HOSTCTL.EXE` no longer left room on the NT guests' A: floppy beside the 665 KB xHCI driver (1,451,520 bytes against 1,392,128 usable, a first job ended at once with that message), so the rig carries the xHCI driver and its INF on a second floppy, B:; nothing else in the NT legs changed. The NT 4.0 reading ran on box 3 and the NT 3.51 reading on box 2.

The `-r9` rows (job ids `ndis6g-*-r9`, `ndis6g-w95-basic-r3` and `-r4`) are readings of the layer at commit 22d1049f, rebased again onto v1.3 at 6f72f17d (v1.3 moved on after the `-r8` rows, which stay as read; the earlier commits are reachable through the backup refs `wt/ndis6-pre-80234` and `wt/ndis6-pre-6f72`). The host and NDIS drivers were rebuilt from that commit with MSVC 6.0, and `HOSTCTL.EXE` was rebuilt from it with Open Watcom. The readings used `WKN6TEST.SYS` built from `0e164be2` with WDK 7.1. The eight host and NDIS package images passed the import check: `WDMHOST.SYS` `ebbca7444e15eb637bbfb72b3ee19fcba23e4ba9a1259e1f6c65687f28b9fd02`, `HOSTCTL.EXE` `c3c3075506629652108eb62bc6c13b8c50dfa4b8e8b8a3d1f3b8186e9eadc532`, `WINWDM.386` `50b4aba6a32908286983c6865192371e085e48c599ec9bd6d656e95dede99c4f`, `WKNDIS.SYS` `954867f7984fa49dc7f19f05375b86126305e5dc7342897ac8446b4fafb081cd`, `WKNDIS6.SYS` `74fddfe4011f89fad443b113c4a1562bdbcad4e728c0c056d33d314daa970a6f`; `WKNDIS3.SYS`, `WKNDIS31.SYS` and `WKNDIS95.SYS` came out byte-identical to the `-r8` package, and `WKN6TEST.SYS` is the `-r8` image (its source is unchanged at 22d1049f). The rig is the `-r8` rig (xHCI driver and INF on a second floppy).

Windows 95 OSR2 (route A with `WKNDIS.SYS` and `WKNDIS95.SYS`): `WINWDM.386` `aa2e0ac7abcbbb37e12586a3688b5dda7190f5cbb8c2461ee88b0478dcc976fd`, `WKNDIS95.SYS` `0f290afd3ddc4601918c8cf27ffefc3c432d85d77841c24a8f041b205933c8f4` (the `ndis6g` row: `WINWDM.386` `31935123aa273011e68635b1c81584dd810481e5638a889d3b6635ca7bb6da3a`, `WKNDIS95.SYS` `a1fbacc0ee2420075d3683d730328667082477c94ce2a1091dd7571d4832280a`), `WKNDIS95.INF` `70d97d131473a7a350da7fb73b6bda59ddf55029204cfe8ff3e7f0b7a1410ab9`, `WKNDIS6.SYS` as in the `ndis6e` row (`f60675326bc72c8a9139b0bdef8223752f376ed3474f978fbb68d7e13480cf3a`).

| Job | System | Leg | Result |
|---|---|---|---|
| ndis6b-w95-basic-r2 | Windows 95 OSR2 | basic | 24 of 26: the 8,000-byte pings answered 98 of 100, and the guest's `B:` floppy gave "File creation error" after the replug so the pings after the plug were not read; every layer check passed that was read |
| ndis6b-w95-basic-r3 | Windows 95 OSR2 | basic | 25 of 26: the 8,000-byte pings answered 99 of 100; every layer check and the pings after the plug passed; the floppy error was not seen again (cause not shown) |
| ndis6c-w95-basic | Windows 95 OSR2 | basic | 25 of 26, with `WKNDIS6.SYS` `049dd3c9e9a88b2c2424542a1f5c99a2284ec9c2ac02d52b7fcb6a01e7d2fa2e` and `WKNDIS.SYS` `15f933e3dbfc2b7572ac9a67aac1839143affa80963ec6f34e3e805f70f2d846` (commit 5ebd6c3b): the 8,000-byte pings answered 99 of 100; every layer check and the pings after the plug passed |
| ndis6d-w95-basic | Windows 95 OSR2 | basic | 25 of 26, with `WKNDIS6.SYS` `6a7a5b6f2d1b8c3d1f45c46e095b0a2a174393312b6171ce348e17eaa9b73c82` and `WKNDIS.SYS` `dfe11363f0ded0c105e8d716d5c07d9161d2da87aafa8ce75a483f38a5bf2e0b` (commit f4a81452): the 8,000-byte pings answered 99 of 100; every layer check and the pings after the plug passed |
| ndis6e-w95-basic | Windows 95 OSR2 | basic | 25 of 26, with `WKNDIS6.SYS` `f60675326bc72c8a9139b0bdef8223752f376ed3474f978fbb68d7e13480cf3a` and `WKNDIS.SYS` `dfe11363f0ded0c105e8d716d5c07d9161d2da87aafa8ce75a483f38a5bf2e0b` (commit 8312338f): the 8,000-byte pings answered 99 of 100; every layer check and the pings after the plug passed |
| ndis6g-w95-basic | Windows 95 OSR2 | basic | 25 of 26, with `WKNDIS6.SYS` `f60675326bc72c8a9139b0bdef8223752f376ed3474f978fbb68d7e13480cf3a` and `WKNDIS.SYS` `45dcf94ab1cd18954956e94f301622104b465d610dfa3cd5a5a336e4e63a4a9e` (commit 0e164be2): the 8,000-byte pings answered 99 of 100; every layer check and the pings after the plug passed |
| ndis6g-w95-basic-r2 | Windows 95 OSR2 | basic | 25 of 26, with `WKNDIS6.SYS` `f60675326bc72c8a9139b0bdef8223752f376ed3474f978fbb68d7e13480cf3a`, `WKNDIS.SYS` `45dcf94ab1cd18954956e94f301622104b465d610dfa3cd5a5a336e4e63a4a9e`, `WINWDM.386` `7e56c28bced7594c04e4e2f52abd13e11ab387f9cec3fd2de68ee489c8ac943f` and `WKNDIS95.SYS` `a1fbacc0ee2420075d3683d730328667082477c94ce2a1091dd7571d4832280a` (commit 665358eb, box 3): the 8,000-byte pings answered 99 of 100; every layer check and the pings after the plug passed |
| ndis6g-w95-basic-r3 | Windows 95 OSR2 | basic | 24 of 26, exit 2, with the `-r9` images (commit 22d1049f, box 3): the 8,000-byte pings answered 99 of 100; after the replug the replacement binding was reported and its 32-byte gateway probe answered (after two retyped commands), but POST.BAT's `DONE.TXT` did not appear within 1,800 s, so the 100 32-byte pings after the replug were not read; the cause is undetermined (the serial log was not kept), and the same images passed the post-replug checks in `-r4` |
| ndis6g-w95-basic-r4 | Windows 95 OSR2 | basic | 25 of 26, with the `-r9` images (`WKNDIS6.SYS` `74fddfe4011f89fad443b113c4a1562bdbcad4e728c0c056d33d314daa970a6f`, `WKNDIS.SYS` `954867f7984fa49dc7f19f05375b86126305e5dc7342897ac8446b4fafb081cd`, `WINWDM.386` `50b4aba6a32908286983c6865192371e085e48c599ec9bd6d656e95dede99c4f`, `WKNDIS95.SYS` `a1fbacc0ee2420075d3683d730328667082477c94ce2a1091dd7571d4832280a`; commit 22d1049f, box 3): the 8,000-byte pings answered 98 of 100; every layer check and the pings after the plug passed |

The 8,000-byte loss is an open reading (see record 0085 section 8), not a pass. The same loss is open on the NDIS 5 path of this system without the layer: [issue 0002](../issues/0002-osr2-8000-byte-ping-loss.md).
