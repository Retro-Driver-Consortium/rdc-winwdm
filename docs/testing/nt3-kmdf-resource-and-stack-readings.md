# KMDF 1.9 on NT 3.50 and 3.51: the release name and the kernel stack, guest readings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What these readings show: design record 0096's section "NT 3.50" (`ExReleaseResourceLite` bound to the kernel's own release for the current thread) and design record 0035's section 5.1 (an image read on a new System thread when less than 6 KB of kernel stack is left). Each job below is a single QEMU reading. The framework files are Microsoft's KMDF 1.9 pair, supplied by the tester and not tracked: `wdfldr.sys` SHA-256 `d2d9b91438d5cc4915d1e24ae2727c9210153f48cc09339351744e465fd491fd`, `wdf01000.sys` `407284d3055dc11944d4ee7e4357e7cf9caf8ca40ca50633ab6fd4a82cb7eea6`, laid from the coinstaller `WdfCoInstaller01009.dll` `7a6bf1f950684381205c717a51af2d9c81b203cb1f3db0006a4602e2df675c77`.

## 1. The KMDF client on NT 3.50, 3.51 and 4.0

The rig of `docs/testing/kmdf-nt-readings.md`: the framework laid with `HOSTCTL kmdf extract` from the coinstaller and registered with `HOSTCTL kmdf register 1`, the Plug and Play client `WKKMDP9.SYS` (`e02a56ecccd8bf6320466efc1f6ec4efeb8a9ee450a88effab9e659054030ff7`) started by `HOSTCTL start` with `HOSTCTL wdm120 600`; `HOSTCTL.EXE` `caafded71aac77037bb1dca9101579d5252cb12739ed36693fcb78127b1bdd0a`.

| Job | System | WDMHOST.SYS | What was read |
|---|---|---|---|
| hostgaps-nt35-kmdf-base1 | NT 3.50 | `85f2df1d67c0fea3b2cdd44b9cffab794ee9f26e6b7fcf3bcc9cd76f5773d204` (the base, before these changes) | `WDFLDR.SYS: unresolved ntoskrnl.exe!ExReleaseResourceLite`, the loader refused (`c000007a`), the client not loaded |
| hostgaps-nt35-kmdf-fix1 | NT 3.50 | `30719342ec92fd536c1bf3a8e4099050b6b9c26837efcb54997ee7f97dcbc3cb` (the release only) | `WDFLDR.SYS` bound, `WdfVersionBind` returned 0 (its `LibraryLinkInClient` takes and releases the loader's resource), 12 of 12 PASS |
| hostgaps-nt35b-kmdf-final1 | NT 3.50 | `6ff746e8f6049380e8f96ed8ec8c28296980bd0ca88a92c4839541e2bb04c53a` (this branch) | no unresolved import; `WKKMDP9.SYS`, `WDFLDR.SYS` and `wdf01000.sys` read on new threads with 5,784, 4,368 and 3,704 bytes of stack left; 12 of 12 PASS |
| hostgaps-nt351-kmdf-final1 | NT 3.51 | the same | the same three reads on new threads, the same stack left; 12 of 12 PASS |
| hostgaps-nt40-kmdf-final1 | NT 4.0 | the same | no read on a new thread (the 12 KB stack leaves more than the margin); 12 of 12 PASS |

## 2. The MT7612U miniport hosted at NT 3.51's start

The [Native Wi-Fi rig](../design/0122-native-wifi-on-every-system.md) of design record 0122 (its NT leg, open access point): the Windows 7 MT7612U image `netr28u.sys` (`ced3a6d673d4604629dfa1980a7493fda45a1d1320db183b4afbe1d427a2d4c6`, KMDF 1.9) installed through NT 3.51's network setup; the boot that follows hosts it at the system's start. These readings used a `WDMHOST.SYS` built from the Native Wi-Fi branch with this branch's changes on it, since the leg needs that branch's other host changes.

| Job | WDMHOST.SYS | What was read |
|---|---|---|
| nwifiall-nt351-open-r1 | the Wi-Fi branch alone | the boot after the network install stopped after `rdccng.sys: DllInitialize returned 0`, the screen at the boot banner |
| nwifiall-nt351-open-diag1, -diag2 | the same with log lines added | the stop inside the host's read of `WDFLDR.SYS`, before its `ZwCreateFile` returned |
| nwifiall-nt351-open-diag3b, -diag4 | the same, -diag4 opening the two framework files first | QEMU's monitor showed the processor at the reset vector and in the firmware (`EIP` `f000:fff0`, `f000:cf30`): the machine had reset itself. With the early opens the stop moved to the read of `wdf01000.sys` |
| nwifiall-nt351-open-fix1 | `e4b28b8b0805ab9ee6a931617bb74f2b10b1f90a36346576be3deac544d9aa09` (the read on a new thread, first form) | the boot after the install passed: every hosted read on a new thread, `wdf01000.sys` with 2,888 bytes left; the adapter ready, the supplicant joined the access point, DHCP, ping 8 of 8 at 32 and 1,400 bytes. A STOP 0x0000000A at the rig's later plug-out of the device, in the kernel's `ExAllocatePoolWithTag`, is outside these changes and reported to the Wi-Fi work |
| nwifiall-nt351-open-fix2 | `8f37f49bfa05a2d0361d3ab3b12b1515ef0c81576997a092a2634e4bf9a1739f` | the boot after the install passed in the host (every image loaded, `Wdf01000` and `A6210` `DriverEntry` 0, the adapter ready); the supplicant service did not answer in that run, so the join was not reached |
| nwifiall-nt351-open-fix3 | `ca2286d65395e2f134bb99f3cb735a574b4ea516d3a079afea1cab9e3a6cb207` (this branch's final form) | the host as in -fix2: the boot after the install passed, every image read on a new thread (`wdf01000.sys` with 2,928 bytes left), the adapter ready, no blue screen; the supplicant service did not answer and opened nothing, so the join was not reached. The host's paths in -fix2 and -fix3 are those of -fix1, which joined; the supplicant's start in these two runs is not read here |

The in-place read of `rdccng.sys` went through with 3,552 bytes of stack left in the diagnostic runs; design record 0035, section 5.1, takes its margin from these numbers.
