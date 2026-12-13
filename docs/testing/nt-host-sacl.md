# NT host system ACL getter

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The WKKE2 kernel2 pass ran once per guest in QEMU with pci-testdev,
using the WDMHOST.SYS and WKKE2.SYS images from the MSVC 6.0
`host wkke2` build for [design record 0097](../design/0097-nt-host-audit-services.md).
Each probe called its imported RtlGetSaclSecurityDescriptor through
WDMHOST. All five checks passed in each guest: absolute, self-relative,
present NULL, absent, and unknown revision. Each pass exited 0.

| QEMU guest | Reported build | Rig log |
| --- | --- | --- |
| NT 3.1 | 528 | wwxntke-out8-nt31.log |
| NT 3.5 (build 807) | 528 (first host) | wwxntke-out8-nt35b.log |
| NT 3.51 | 1057 | wwxntke-out8-nt351.log |
| NT 4.0 | 1381 | wwxntke-out8-nt40.log |

The NT 3.5 guest is build 807. The first host reported 528 there, from
its PsGetVersion answer at the time; the host as integrated with record
0086 reports 807 on the same guest (record 0107's readings). These guest
runs exercise the hosted SACL getter.

The images below are those of these first runs and are superseded by the
images named in record 0107's readings, which repeat this check.

| Image | SHA-256 |
| --- | --- |
| WDMHOST.SYS | 0f814190200a924ecf86433953e73b934d92df1fae52a8b8ffa6c1813b88fe61 |
| WKKE2.SYS | e9253a9093292cbc27346cc743961c22a049f555f8a8514e5d399825f6ed0ac2 |
