# NDIS 6.20 layer: host tests

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was run for design record 0085 (roadmap task 6.18) on the build host: the host tests of the layer's own source, single runs. The counts are those of the current source; earlier counts (2,094 pure checks, 2,664 core checks, 635 and 679 route A checks) belong to earlier commits of the layer and are historical. The guest readings of route A with the layer's test miniport are in `docs/testing/wkn6-test-miniport.md`. Nothing here says a vendor NDIS 6 driver loads on any system.

| Test | What it holds | Result |
|---|---|---|
| `ndis6_pure_test` | the WDK 7.1 layouts of the net buffer list, net buffer, OID request, miniport characteristics, attributes, status indication and link state for x86 and x64 (240 assertions); the pure core: characteristics check (the baseline minors and the native version table from minor 30, the minor 89 size window), adapter state machine, NBL pool and translation both ways, OID table, status mapping, reported level (2,153 checks) | passed |
| `wkn6core_test` | registration, attributes, initialize, pause and restart, halt reasons, reset, pending OID and reset completion (including a completion whose header the miniport altered), the reset request with and without the provider's request-reset entry, status translation and the version answer, port events (including a port-activation payload too short for the port number, refused before it is read) and a refused 802.11 miniport that controls the default port, over a fake beneath NDIS 5 and a fake NDIS 6 miniport (3,485 checks) | passed |
| `wkn6nbl_test` | NBL and MDL pools, send and receive translation, copy and MDL-chain modes, returns out of order, cancel, the remaining names (439 checks) | passed |
| `wkndis6_test` | the export table against the record's list (170 NDIS exports, 176 definition entries), the lookup order, the common-name wrappers, provider selection with and without the layer, interface registry validation and teardown, and the status conversions at the boundaries of each native rule (26 rows; 1,096 checks) | passed |
| `wkn6routea_test` | route A over the real `wkndis.c` host and its test kernel, run three times in separate processes, a revision 2, minor 20 miniport, a revision 3, minor 89 one, and the minor 89 one over the older provider: initialize to running, send, receive, OID, link status, surprise removal ordering, reset with a late completion, the miniport's reset request through the host's request-reset entry, the host's timeout reset of a 6.89 miniport with no hang checker, halt, unload, a failed `DriverEntry` rollback, an NDIS 5 miniport beside it, and a provider with only the older interface table and no request-reset entry (638 checks at 6.20, 682 at 6.89 and 225 with the older provider) | passed |
| `hostctl_test`, `vercap_test`, `wkn51_test` | the `ndis6` verb and the shared reported level: 6.20 once chosen with no further step, a lowered value, unset leaving the native answer | passed |

An earlier WSL `make check` of the whole tree passed with these suites in it. The `wkndis6_test` row records a later targeted WSL run. The images `WKNDIS6.SYS` and `WKNDIS.SYS` were linked with MSVC 6.0 and matched their import lists (`scripts/imports/wkndis6.sys.allow`, 27 rows; `wkndis.sys.allow`, 68 rows).

xHCI98: not affected (it has no NDIS layer). ReactOS: its NDIS (`drivers/network/ndis`) is NDIS 5 only, so it gave no NDIS 6 layout or call order; nothing was taken from it.

Owed: the RTL8157 readings of record 0085, section 8 on every system of section 3.9; routes B, C and D are another lane's.

## Intel 4965AGN halt and pool header

Single host runs on WSL on the Route B base. The host builds used the targets in
`src/mk/ndis.mk`. The altered builds used the same compiler flags and new tests
with a product change removed in a scratch copy.

| Run | What it exercises | Result |
| --- | --- | --- |
| `wkn6nbl_test` | Timer and work delivery during halt, suppression after halt, and the 12-byte pool header with no backing data MDL | 476 checks, exit 0 |
| `wkn6sys_test` | Timer and work delivery during `HaltHandlerEx` and callback drain after it returns | 5,878 checks, exit 0 |
| `wkn6sys50_test` | The same halt checks in the NDIS 5.0 bridge | 5,932 checks, exit 0 |
| `wkn6core_test` | Core registration and adapter lifecycle | 3,550 checks, exit 0 |
| `wkn6sys9x_test` | Route B and the four live 512 KiB tagged allocations, first fit, paired free, fallback capacities and stop | 2,850 checks, exit 0 |

The Windows 98 SE shutdown reading remains open.

## Route B integer configuration reads

Single Windows UCRT GCC host runs for record 0119, section 4.7.
The SYS builds used the existing scratch command line with
`-Wno-array-bounds`. Scratch copies of the two non-9x SYS fixtures
expected the AMD64 ProcessorType. The core fixture used a local
condition-variable rename and a Windows guard-page shim.

| Test | What it exercises | Result |
| --- | --- | --- |
| `wkn6sys9x_test` | Four-byte binary values read as decimal and hex integers through NDIS.VXD and the late registry path, plus explicit binary reads, shorter binary values, decimal strings, result lifetime and allocation failure | 3,590 checks, exit 0 |
| `wkn6sys_test` | Native NDIS 5.1 bridge, including a late four-byte binary value retaining its binary type | 5,878 checks, exit 0 |
| `wkn6sys50_test` | Native NDIS 5.0 bridge on NT, including the same late binary check | 5,932 checks, exit 0 |
| `wkn6nbl_test` | Network buffer list and MDL support | 476 checks, exit 0 |
| `wkn6core_test` | Core registration and adapter lifecycle | 3,550 checks, exit 0 |
| `infconv_test` | INF converter suite, including rule W10. The generated driver-name table also matched the checked-in table | 411 checks, exit 0 |

With the regression fixture and the original glue, the 9x suite failed at
its first 4095 assertion. In the Windows Me emulator, the original
binary INF gave integer 4 (`iwl98-me-u1`). The decimal-string trial
(`iwl98-me-v1`) gave integer 4095 and reached open association before
the bridge issued a disconnect. A guest reading of the product fix with
the original converted INF is owed.
