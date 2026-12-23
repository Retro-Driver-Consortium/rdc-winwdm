# Windows 98-family own KMDF route host checks

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Design record [0101](../design/0101-own-kmdf-framework.md), section 11,
step 7. The checks read the lane source based on `31478b935`.

## Host checks

Ran the selected `src/Makefile` targets on WSL with the host compiler's
warnings as errors. The VxD platform test supplies fake IFSMgr, VXDLDR and
VMM services. The SYS test calls the production service dispatcher and
starts a fake loader and library through the bridge.

| Test | Observation |
|---|---|
| `wkw120_test` | 28,801 checks passed. An own load matches `WkWdf01000`, passes its full registry path to DriverEntry and passes the same path to the registration export. A Microsoft route load retains its original service and `ImagePath` check. Both routes refuse the other route's service. The first own export call retries after an early IFSMgr refusal. |
| `wkw120plat_test` | 19,519 checks passed. The active build metadata is read through its own key. Both images are refused before PELDR for a wrong file size, different bytes of the right size, or a short read. On an accepted load the fake PELDR sees an open handle for the verified path and the handle closes after the map returns. Invalid route and incomplete build metadata are refused. |
| `wkw120vxd_test` | 2,555 checks passed, including existing kernel-table and Microsoft-route publication gates. |
| `vmm_modlib_test` | 836 checks passed, including the Windows 95 reader of the shared build name, folder, size and SHA-256. |
| `wdfldr_test`, `kmdf_bind_test` | 9,180 loader checks passed. The production loader and extracted framework paths bound 1.9 and 1.11 clients, and refused 1.13. |
| `wkn51vxd_test`, `wkn50fe_test`, `wkn51lib_test`, `wkn51lib_safe_test` | Shared NDIS build and mapper checks passed (31,938, 215, 356 and 364 checks). |

In scratch copies of the platform test, accepting an invalid route,
removing the size refusal before the file read, and removing the SHA-256
comparison each caused the test to fail at the corresponding assertion.

## Image builds and import checks

Built `wkw120vxd`, `w120`, `ndis51vxd`, `vmm` and `wdfldr` with
MSVC 6.0, and linked the dedicated `--peldr-loader` framework with WDK
7.1. The 98-family pair has native subsystem version 3.10 and matching
PE section file offsets and virtual offsets. The JSON metadata describes
the final image sizes, entry RVAs, file sizes and SHA-256 digests. The
framework passed the i386 instruction gate, the KMDF import check and the
`WDF_LIBRARY_INFO` ABI check.

`scripts/check-imports.py` passed for `WKW120.VXD`, `WKW120.SYS`, the
four `WKW1209/A/L/U.SYS` stubs, `WKN51.VXD`, `WINWDM.386` and both
members of the own pair.
`kmdf_98_imports_test.py --own-pair` found no unresolved static imports for
the built own pair with the WDM 6.00 option against the 98 FE, 98 SE and
Me catalogs. The Microsoft 1.9 import lists also passed on all three.

## Guest readings (MT7612U QEMU model, pre-0144 image; a WKW120.VXD built with `--kmdf-cold-build`; the kit build does not include the cold route)

On 98 SE and Me the cold route verified the provider detector and both pair digests, mapped WDFLDR and WDF01000 privately, and reached WdfVersionBind 0 and vendor DriverEntry 0. On Me, MiniportInitializeEx returned 0xc0000001 at the Patch_7662.bin open. On 98 SE the trace stopped after lower initialize entry and the guest stayed at the splash for 300 s; the blocking operation was not identified. Both readings predate the 0144 rundown; readings with it are owed.

- 98 SE proof manifest SHA-256 `7f7350a6ba992fd8df7336427a3412ca2515b36ebf4870dcea288842111fed66`
- Me proof manifest SHA-256 `f2151ddd9fe23c23574558d38cafd138e5ea6b3b58dc6a978608c67075afc1f1`

## Guest readings (98 First Edition own route, record 0179)

A test kit from this branch (zip SHA-256 `2aec80e7f3cf61b8622f5bd643a2cdbfe7ce947ab3ebae446859fb1b84976d10`, `WKW120.VXD` `ae1abf6f998810bca0ec410c23e83e4c443b90d27ce67dde87abdb932dfe5fc3`), on the 98 FE PCI emulator base, one emulator host. The 1.9 client `WKKMDP9.SYS` is `fdacb718bd68ebbd5019dea1b6731994539717768bc760a55c2df3ce94142310`; the 1.11 client `WKKMDP11.SYS` (staged under the 1.9 client's name) is `5f8ae0587e89c44ecb4f7e31102a904d23f277cfc09e7e36e7ab8d4783bc18e8`.

| Job | System | Result |
| --- | --- | --- |
| `kmdf98fe-setupui-98fe-g1` | 98 FE | PASS. Interactive first run: the KMDF page shown (its screenshot shows the component ticked and WDM 6.00 selected), then Setup cancelled. |
| `kmdf98fe-kpresent9-98fe-g2` | 98 FE | PASS. Setup `/S /WDM=6.00 /KMDF=own`; at the first device start the client installed by the wizard and started (`KMDFT PNP SUMMARY pass=12 fail=0`, built for 1.9); at the next three starts (the third ending in uninstall) the bind refused before IFSMgr (C000026C), recorded and retried, problem 0, `fail=0`; uninstall exit 0, the KMDF keys, folder and kit key gone; the next start reaches the desktop with the client at problem 2. |
| `kmdf98fe-kpresent11-98fe-g2` | 98 FE | PASS. The same with the 1.11 client (built for 1.11). |
| `kmdf98fe-mixed-98fe-g1`, `kmdf98fe-mixedown-98fe-g1` | 98 FE | PASS. An ordinary WDM driver at problem 0 and an unrelated device left at problem 2, without and with the own route. |
| `kmdf98fe-from16-98fe-g1` | 98 FE | PASS. Over the 1.6 release kit with WDM 6.00: Setup exit 0, the supplement replaced (`vxd=new`), `StaticVxD` on the folder's VxD, no `WKW120S.VXD`, route own; at the next start the client installed by the wizard and started, and at the one after it was refused before IFSMgr and retried to problem 0. |
| `kmdf98fe-from16-98se-g1` | 98 SE | PASS. The same on 98 SE, where the client was installed in preparation: the first start after the upgrade retried it to problem 0. |
| `kmdf98fe-kpresent9-98se-g2` | 98 SE | PASS. The 98 SE regression of the 1.9 leg. |

Shutdowns on the same base and host, five starts per leg, the client's device present at every start:

| Group | Legs | Starts | Stalled shutdowns |
| --- | --- | --- | --- |
| No kit, the client installed without a framework | `kctl-98fe` (3 legs) | 15 | 0 |
| The own route (1.9 and 1.11 clients) | `kpresent` (7 legs, one cut short by its stall) | 33 | 1 |
| The kit with WDM 6.00 and no own route, Microsoft's 1.9 pair laid by WKWDFX (the fifth start of each leg after uninstall) | `kctlms-98fe` (3 legs) | 15 | 1 |

Each stall left the system running after the shutdown request; in the control leg the next start continued normally. Both came with the kit installed: one at the third start of `kmdf98fe-kpresent9-98fe-g1`, with the own route and the client at problem 0 (`fail=0`), one at the second start of `kmdf98fe-kctlms-98fe-r2-g4`, without the own route and with the client at problem 2. For the Microsoft-pair legs the count is of observed shutdowns: their first starts are marked invalid in the leg's own verdict, which needed the client to run on that pair (below), and their fifth starts follow uninstall. The counts do not separate the kit from the base, and the cause is unknown. Known limit: an intermittent shutdown stall on 98 FE under this emulator.

In the third group the Microsoft pair served the client only sometimes. In two legs the first device start bound it (`WdfVersionBind` 0, problem 0, `KMDFT PNP SUMMARY pass=11 fail=1`); every other start with the pair installed answered C000007B and left the client at problem 2. In the boot log of `kmdf98fe-kctlms-98fe-g3`, `wdfldr.sys` maps and its `DriverEntry` returns 0, then the image check of `wdf01000.sys` logs `KMDF invalid mapped image` and the bind returns C000007B. The 1.6 release kit gives C000007B at each of the four starts with the pair installed (`kmdf98fe-kctlms16-98fe-g4`). Owed: the cause, its fix and the failing self-test.

## Guest readings owed

Run the own route on 98 FE, 98 SE and Me with the built pair and its
metadata. Read IFSMgr readiness at the first bind before and after the
system's initialization. Record PELDR mapping success, the library's
DriverEntry and its registration on `WkWdf01000`, a successful client
bind, and the stack margin from step 7. Replace each image after staging
in separate emulator readings, once with a different file size and once
with different bytes of the same size. Show the refusal before mapping
and the log. Change the selection during one boot and verify that a later
client still uses the boot's choice. Repeat on the Microsoft route and
with its earlier registration lacking a route value. Use FE's native
WDM and remove-lock path and a compatible conformance client for its
reading. The 98 SE and Me model legs also owe the vendor initialization
and USB, network and teardown readings.
