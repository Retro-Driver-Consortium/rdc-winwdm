# 0015 - Windows 98 SE: the Intel 4965 did not join in the vendor's join handler

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Fixed by the allocation reserve in v1.3 (design record 0138, section 1.6); readings in progress. Single QEMU readings. Draft wording for the maintainers; removed with networking in v1.4 (record 0172).

## On what

QEMU, Windows 98 Second Edition, the Intel 4965 model with the Windows 7 `netw5v32.sys` driver through route B (design records 0115 and 0119).

## What was observed

Before the fix the open-network join reading `i98u-98se-open-jh` failed its Wi-Fi checks (no association: `model-leave-rejoin` reads 0 associations, pings 0 of 8 and 0 of 20, no transfer). A trace suggests the vendor's join handler fails because an object in its slot 8 is null from initialization; the slot is not printed in the job log, so this is not confirmed. On Windows Me the same reading (`i98t-me-open-join`) associated.

With the allocation reserve of `WKN51R` (not yet merged when this was written) the WPA2 reading `i98w-98se-wpa2-fix` passes its workload: join, DHCP lease, 8 of 8 and 20 of 20 pings, 1 MiB in each direction, leave and rejoin, clean power-off. The run exits 1, because its trace-only CCMP key comparison is incomplete and is not read (record 0122, section 6.2). On the open-network readings (`i98w-98se-open-fix` on 98 SE, `i98w-me-open-fix` on Me) the first join, lease and traffic pass; their rejoin check failed, which is read as a rig fault, and the rerun is queued.

## Not read

Windows 98 First Edition; the open-network rejoin on 98 SE and Me until the rerun.
