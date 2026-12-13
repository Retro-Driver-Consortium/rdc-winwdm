# Windows 95 NDIS 6.20 and RDCN95 stub readings, and the covn6m finder runs

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Guest readings on QEMU emulators. Each entry is taken from the job's guest queue log (`guestq/logs/<id>.log`), its job record and its run folder. A hash that neither the log nor the run folder's `result.json` holds is said to be not kept. These are single emulator readings.

## LANWIN6.SYS on Windows 95 through the NDIS 6.20 layer

Jobs `lw6on95-w95rtm-1` (Windows 95 retail) and `lw6on95-w95osr2-1` (Windows 95 OSR2), both on this PC. LANWIN 1.1's Windows 7 NDIS 6 miniport `LANWIN6.SYS` 1.1.0.0 runs on QEMU's emulated PCI e1000 (8086:100E) through route A. The kit's own `DESKTOP\SETUP.EXE` is run in the guest as `SETUP.EXE /S /WDM=6.00 /NDIS /NDISLEVEL=6.20`. The Setup was built from kit commit 36f9e0f23 (job note).

| Job | System | Queue exit | Checks | Seconds |
|---|---|---:|---:|---:|
| `lw6on95-w95rtm-1` | Windows 95 retail | 0 | 20/20 | 2544 |
| `lw6on95-w95osr2-1` | Windows 95 OSR2 | 0 | 20/20 | 2700 |

Checks, the same 20 in both: the kit's Setup finished; Setup put `WKNDIS6.SYS` in the RDC WinWDM folder and `WINWDM.386` and `WKNDIS95.INF` in place; `WINWDM.386` loads `WKNDIS.SYS` as `ndis.sys`; the e1000 devnode started (START_DEVICE 00000000); `wkndis6` kept the PCI adapter's bus interface with no "refused (" line; the hosted interrupt was claimed; the hosted adapter came ready with no failed `InitializeHandler`; the node installed from `WKNDIS95.INF` with TCP/IP bound; 10 pings of 32 bytes and 10 of 1,472 bytes to 10.0.2.2, every reply; after the disable restart no reply and no devnode started; after the enable restart the devnode started again and the adapter came ready; both ping runs again, every reply; and "orderly shutdown requested and the guest still ran 120 s later" (the screens `shutdown-*.png` are kept in the run folder).

Hashes. The rig refuses to run (exit 4) unless each of these matches, and both jobs ran, so each is the hash of what the guest used. The log prints the first 12 hexadecimal digits of the seed disk's files; the run folder's `result.json` holds five hashes: its own base image and the four shared ones, QEMU included.

| File | SHA-256 |
|---|---|
| kit `SETUP.EXE` (DESKTOP Setup) | `cbb250392f3987cf38edfe84d1e2f82f9b01fcf07e21ef02cfc39493f02b3d71` |
| `LANWIN6.SYS` | `f905dfd11cc1c59357c82ebaec718844d810fb1e7082db17c4afe3870ff8326e` |
| `BOOT98SE.IMG` | `a003128d5d926cd06263a0459ceb6eb6b63bd2d33b9249a740f26651b6df75b9` |
| Windows 95 retail base image (`lw6on95-w95rtm-1`) | `bde84ebf320c6aa289fda5997825e0f5d661740f63b20419cdae5f04639f6712` |
| Windows 95 OSR2 base image (`lw6on95-w95osr2-1`) | `61da28e6123dafedb79430a635afa5fd291c366306f51c5e0552beb2aea74d50` |
| QEMU binary `qemu-system-i386.exe` (both jobs, from `result.json`) | `dbbf7242e5b0d295e54336c69034a266ee1cc117d7ac6e3060e38bb61651200b` |
| the kit zip | not kept |

The queue log of each job ends with "archive failed" for `com1.log`; the run folders `E:\rdc-usb-vm\lw6on95\<id>` were kept.

## The RDCN95.SYS stub on Windows 95 retail

Jobs `n95time-w95rtm-4` (this PC) and `n95time-w95rtm-5` (another machine). LANWIN 1.1's `LANWIN.SYS`, which imports `NdisGetCurrentSystemTime`, is installed from its INF on the e1000 of Windows 95 retail; `HOSTCTL ndis95 scan` adopts it, so `NDIS.VXD` loads the per-adapter stub `RDCN95.SYS` in its place (design record 0151). `-4` ran 19 of 19 with the stub built then; `-5` ran 19 of 19 with the shipped `RDCN95.SYS`.

| Job | Queue exit | Checks | Seconds |
|---|---:|---:|---:|
| `n95time-w95rtm-4` | 0 | 19/19 | 1375 |
| `n95time-w95rtm-5` | 0 | 19/19 | 1226 |

Checks: the DOS stage finished; `LANWIN.SYS` on the guest has 3,312,355 bytes; one Net instance with `DeviceVxDs` lanwin.sys and `DevLoader` *ndis; the e1000 devnode's Driver is that instance; TCP/IP bound; before the scan neither ping run got a reply; the scan adopts the instance (exit 0) and `inuse` names it (exit 1); after the scan `DeviceVxDs` is the private copy `RDC50000.SYS` and the `WkNdis95OriginalVxDs` and `WkNdis95Image` values are lanwin.sys, and SYSTEM holds `RDCN95.SYS` and `RDC50000.SYS`; after the restart the address is recorded and both ping runs (10 of 32 and 10 of 1,472 bytes) are answered in full, with the same registry state and `inuse` still exit 1; `HOSTCTL ndis95 release all` releases the instance (exit 0), `DeviceVxDs` is lanwin.sys again, the `WkNdis95*` values are gone, no `RDC5*.SYS` stays in SYSTEM (`RDCN95.SYS` stays) and `inuse` exits 0.

| File | `n95time-w95rtm-4` SHA-256 | `n95time-w95rtm-5` SHA-256 |
|---|---|---|
| `LANWIN.SYS` | `148decab51d6848f412e38a973180e2638a2afbb254ff68fed3ce9da508883e2` | the same |
| `NETLW9XL.INF` | `5f03d439c843b625554f2daf94dfcd10f520cb6fa28e96c91d1f30d8a2f1862a` | the same |
| `RDCN95.SYS` | `c4ef8341cbe0b0ef4e0f254e2cb02ef3b464fd9e65e809f3389b725c76d881dc` | `d5dacb4b6f36e6ebe72c104d4a77a13f006d5713378e89567793cc79289c297a` |
| `HOSTCTL.EXE` | `dd872f1eeb9a4d966fc0ee01c9d5f449599e66b5e883c3a93fbdce00e1e64840` | the same |
| `BOOT98SE.IMG` | `a003128d5d926cd06263a0459ceb6eb6b63bd2d33b9249a740f26651b6df75b9` | the same |
| Windows 95 retail base image | `bde84ebf320c6aa289fda5997825e0f5d661740f63b20419cdae5f04639f6712` | the same |
| QEMU binary | `dbbf7242e5b0d295e54336c69034a266ee1cc117d7ac6e3060e38bb61651200b` | the same |

## Finder runs: covn6m-r2 on XP, Server 2003 and XP x64

Jobs `exerrig-covn6m-r2-xp`, `exerrig-covn6m-r2-ws03` and `exerrig-covn6m-r2-xp64`, all on this PC. Each installs the covn6m test miniport (`WKX6M.SYS`, `WKX6M.INF`) on an emulated `edu` device after the kit's Setup, converted with `/WKN6` (`/os xp /arch x86`, `/os ws03 /arch x86`, `/os xp /arch x64`), and expects 64 output lines. They are finders: they exit 1 by design when a name is missing, and are not passes.

| Job | Queue exit | Seconds | Base image SHA-256 | QEMU SHA-256 |
|---|---:|---:|---|---|
| `exerrig-covn6m-r2-xp` | 1 | 930 | `533887683b6f368cfb6fe5a198b305a6d709ec97f5d3e524ccdffbab01ad236d` | `dbbf7242e5b0d295e54336c69034a266ee1cc117d7ac6e3060e38bb61651200b` |
| `exerrig-covn6m-r2-ws03` | 1 | 838 | `5ab7192929345f4a373a7f8d2d10c65aae3e7b4fcd91cc7fa034441bce6c324a` | `dbbf7242e5b0d295e54336c69034a266ee1cc117d7ac6e3060e38bb61651200b` |
| `exerrig-covn6m-r2-xp64` | 1 | 875 | `68a3c6049d0407e80db9e7e8f10b7a61d0e8f5ce6206d43be79fe1290a799f13` | `47d57a6072e0bb3bd98f87926eb129eb1736dfe818c67b3b81ef7ce4edd0b3cd` |

What they found, the same on all three: no blue screen, hang or host error, and the guest reached its end line (two passes); the install exited 0 and service `WKX6M` was not running afterwards. The import check failed with two unresolved names, `NdisCompareAnsiString` and `NdisCompareUnicodeString` of `NDIS.SYS` (unresolved total 2), so the driver did not start and none of the 64 expected lines appeared (64 "expected" failures on each). These two names are among the eight that the `/WKN6` route had not yet answered (record 0119, section on the eight `NDIS.SYS` names); the fix is host-tested only (`wkn6sys_test`, record 0119) and is not read in a guest. Kit and payload hashes: the log prints only the first 16 digits of the five payload files; the full hashes below are those of the files in the round's payload folder, and each begins with the digits the log prints (the kit zip's hash is not kept). `WKX6M.SYS` is the `i386` file on XP and Server 2003 and the `amd64` file on XP x64.

| Payload file | SHA-256 |
|---|---|
| `WKX6M.SYS` (`i386`) | `68c74cb0d607bced8eb3e72c88bbf484921cad89d8e5fb8ce616a2a2b0e6ab66` |
| `WKX6M.SYS` (`amd64`) | `927bb3cf211a32fb4b496f8e6eb908948533f19c91e6c962803321549b4550e7` |
| `WKX6M.INF` | `bd3645615aed5fc8963bfda9daea8439402abcc691cad4b9d240d52897ebe784` |
| `EXPECT.TXT` | `3b2324c36ebd9a0894e72b5a4f28caad52ff7342b06ee0ce9085c2befb179b55` |
| `IMPORTS.TXT` | `8089769a163b5951c8e1a3ee9e2bea0956c5554538509d67fdaa67a2aa806af2` |
| `SHA256.TXT` | `0edbd29c88f63a72fd135c1bb865abe3ed7b45accda8f27c4754b40ebcdabc9b` |
