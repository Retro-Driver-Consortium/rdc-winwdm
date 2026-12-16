# 0023 - Windows 98 SE and Me refuse the T2UB driver with a non-stock NTKERN.VXD

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Open in v1.3. Identified by reading the code; removed with networking in v1.4 (record 0172).

On Windows 98 SE and Me, the route 0150 provider check compares the native
thread provider with the stock profile. An updated or patched `NTKERN.VXD`
that fails the check leaves the route unready, so the loader refuses the
route-gated Archer T2UB Nano driver at bind.
[Design record 0150, section 4.8](../design/0150-route-b-vendor-thread-joins-98.md#48-native-thread-providers).
