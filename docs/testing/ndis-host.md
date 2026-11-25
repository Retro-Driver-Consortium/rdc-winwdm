# The NDIS 5 miniport host: host tests and altered copies

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was run for design record 0030 (roadmap tasks 6.2 to 6.5). Host only: no guest was run, and no image of the host or of a translator is built yet. What a guest is to read is listed at the end; none of it has been read.

## 1. The pure parts and the layouts

`src/ndis/ndispure.c` holds the parts of the host and the translators that call no kernel: the version check of a miniport's characteristics (question 204), the claim of hosted adapters by translator instances (section 3.8, questions 207 and 208), the serialized send queue and the request queue (section 3.4), the status indications passed per system version (section 3.9, question 210), the check-for-hang period, and the copy of a frame (question 211). `src/ndis/wkndisabi.h` declares the structures an i386 miniport reaches without a call; `src/ndis/ndislayout.c` holds their offsets and sizes as compile-time checks, compiled by the cross compiler of the images (`i686-w64-mingw32-gcc`, `DRIVER_CFLAGS`) as a prerequisite of the host test, so that `make check` stops if a layout moves.

`make check` (`src/Makefile`, on the build host under Linux, GCC for the host tests): every test passed, exit 0; `ndis_pure_test: 94 checks, 0 failures`, and `build/ndis/layout.o` compiled, each of its 46 checks holding.

## 2. Altered copies

Each copy changes one rule of `src/ndis/ndispure.c` in a copy outside the tree, and builds and runs `ndis_pure_test` against it; each failed it:

| Copy | Failures |
|---|---|
| characteristics of NDIS 5.1 accepted | 1 |
| an instance whose adapter was withdrawn claims any adapter | 5 |
| an adapter coming back not given back to its instance by address | 3 |
| `AdapterNumber` ignored | 1 |
| two sends in a serialized miniport's handler at once | 8 |
| a send refused for resources put at the tail, not the head | 4 |
| a completion not restarting a stopped queue | 1 (86 checks: the test stops at the missing send) |
| the queue idle with a send still pending | 1 |
| media connect and disconnect passed to an NDIS 3.x system | 2 |
| a frame longer than the room cut short instead of refused | 2 |

## 3. Not run yet

The host image, the translators and their builds, the import lists, the WDM side (the driver object, start, surprise removal and removal), the receive paths through a miniport's transfer and return handlers, and every guest reading of record 0030, section 5.
