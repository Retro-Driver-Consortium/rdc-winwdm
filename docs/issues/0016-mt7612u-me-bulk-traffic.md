# 0016 - Windows Me: the MT7612U bulk-traffic trace check lacks its trace lines

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Open pending the reading `wpame-me-trace-r4`; not a product fault. Single QEMU readings (`wpame-me-trace-r1` to `wpame-me-trace-r3`). Draft wording for the maintainers; removed with networking in v1.4 (record 0172).

## On what

QEMU, Windows Me, the MT7612U model through route B, the supplicant's protocol `WKNWPA.VXD` bound by the kit.

## What was observed

`wpame-me-trace-r3` shows the adapter working end to end: WKWPA lists the A6210 (`wpa-adapter` PASS), a scan result with Connect enabled, a WPA2 join, a DHCP lease, 8 of 8 pings at 32 bytes and at 1472 bytes, and a 1 MiB transfer in each direction with matching SHA-256 (upload `861dbabc...`, download `e86c093e...`).

Its one failure is the check `bulk-traffic` ("bulk IN and OUT completed and each active pipe maximum has a completion"). The check reads the `WKN6T` USB transfer trace lines, which an earlier merge had dropped from the build; they were restored on the wpame branch (`1acf56fa0`) and are in the v1.3 integration build. `wpame-me-trace-r4` runs the restored build to close the check.
