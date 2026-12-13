# The own KMDF framework on amd64

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Design record 0101, section 11, step 8. Host build and image checks for the
kit's own pair.

## Build and imports

`src/installer/build_kmdf.py --arch amd64` compiles the framework and port
with WDK 7.1 and links against the kit's Server 2003 amd64 import libraries.
It writes the relocatable native 5.02 image and map under
`src/build/kmdf/amd64`. `src/installer/build_wdfldr_wdk.py` writes the loader
and its map under `src/build/wdfldr-wdk/amd64`.

The framework imports 139 kernel names and two own-loader exports. The loader
imports 15 kernel names. Both images match their amd64 allow lists, and all
system imports occur in the tracked catalogs of XP x64, Server 2003 x64 and
Vista x64. XP x64 uses the SP2 kernel export catalog. The Server 2003 x64 and
Vista x64 catalogs come from the kit's import libraries.

The framework's `WDF_LIBRARY_INFO` is 56 bytes, reports 1.11.7600, and has
four relocated entry points matching the link map. Its `WDFVERSION` table
has 444 eight-byte entries, each a relocated code address. The loader's
entry point and nine exports match its map. Host tests also exercise the
amd64 module-list layout and bind-table copies with nonzero upper pointer bits.

## Reproducibility

Both images were built twice in separate output directories and compared
byte for byte. WDK 7.1 LINK 9 accepts `/Brepro` and writes a fixed COFF
timestamp of `0xffffffff`. The amd64 loader links as a native executable with nine exports. Both links use `/DEBUG:NONE` and `/PDBPATH:NONE`.
The framework's diagnostic source paths are made relative before compilation.
Both images have empty debug directories and the scan for embedded absolute
paths found none. The x86 framework passed its existing build checks. An x86
relink changed the COFF timestamp and PE checksum, so the x86 link retains
its existing options.

| Image | SHA-256 |
|---|---|
| `WDF01000.SYS` | `8d51b57dfa6bb7b06ae12dbd8e5cdf65d319b401ed8d11a6cc917d1db0fda6cd` |
| `WDFLDR.SYS` | `f0e5364ff7259c6dbdec2e4b2988157eb55a418f88fe954c2fb90d6e6e06732c` |

## Unwind

`src/qa/kmdf_unwind_test.py` checked sorted, non-overlapping runtime function
ranges inside executable sections, file-backed unwind RVAs inside each image,
and version 1 records without UWOP 6 or 7, including records reached by chains.

| Image | Runtime functions | Distinct version 1 records | With handlers | Chained records |
|---|---:|---:|---:|---:|
| `WDF01000.SYS` | 3242 | 1495 | 3 | 1061 |
| `WDFLDR.SYS` | 72 | 39 | 0 | 0 |

Design record 0101, section 7 and section 11, step 8, says the system loader
registers unwind information for the images it loads. The kit-service route
uses `ZwLoadDriver`, so it needs no extra registration for these images.
Private mapping still needs the unwind lookup reading called for by step 8.
Guest bind and unwind readings of the own amd64 pair are still due.

## Planned readings

On XP x64 SP2 and Server 2003 x64 SP2, select NDIS 6.20 in DESKTOP Setup
and restart. Verify that WkWdfBoot captured the own route and that
WkWdfH serves the selected build. Keep the adopted amd64 KMDF test
client running during WKX6 and converted RTL8157 checks. Compare with
a boot where the own route is unavailable and verify that a vendor WDF
import refuses to bind.

Repeat on separate overlays with Microsoft's native KMDF installed by
its coinstaller before Setup. Compare its native WdfLdr/Wdf01000
images, service state and registration before and after kit
installation and removal. Verify that WKN6 binds through the own
framework while the native pair is present. Record the own owner and
carrier state and the bind and unbind diagnostics.
