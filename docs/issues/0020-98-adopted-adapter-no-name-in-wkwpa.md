# 0020 - Windows 98 SE and Me: an adopted adapter showed no name in WKWPA

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Fixed in v1.3 (branch base `e725df4a9`: the adapter's `DriverDesc` is written as its description). The adopted adapter showed no name in the supplicant's window until then. Reading: in `wpame-me-trace-r3` the log line `E0 CHECK wpa-adapter PASS WKWPA lists the A6210` shows the adopted MT7612U named in WKWPA on Me, single QEMU reading. The 98 SE reading is not cited; removed with networking in v1.4 (record 0172).
