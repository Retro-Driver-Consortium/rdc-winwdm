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
