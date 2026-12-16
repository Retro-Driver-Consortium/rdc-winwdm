# 0019 - The INF converter refuses `/WKN6` on x64

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Fixed in v1.3: `/WKN6` converts for XP x64 and Server 2003 x64 (design record 0117, section 9.4); the guest readings of converted packages passed (`docs/testing/ndis6-x64-readings.md`, section 4). Found by reading the code and confirmed by its message: `src/qa/infconv/infconv_core.c` (the `/WKN6` option check in `execute()`) answered "/WKN6 requires an x86 Windows 2000 or XP target." for an x64 target, so an NDIS 6 adapter could not be converted with `/WKN6` for XP x64 or Server 2003 x64. Not seen in a guest; removed with networking in v1.4 (record 0172).
