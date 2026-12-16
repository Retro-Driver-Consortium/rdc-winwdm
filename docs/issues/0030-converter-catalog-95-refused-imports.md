# 0030 - The converter reports Windows 95 imports that the loader refuses

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Fixed on this branch. Both Windows 95 profiles are covered by a host test.

## On what

RDC INF Converter's static import analysis for Windows 95 retail and OSR2.

## What was observed

The catalog reported refused kernel imports as supplied by WinWDM or available under an option. On both profiles, a test image reports `RtlAssert`, `KeSaveFloatingPointState` and `KeRestoreFloatingPointState` missing. A second image reports the section and video mappings as supplied and gives the WDM 1.20 option for `RtlWalkFrameChain`.

## Cause and fix

The catalog generator filled the profiles from the loader's export tables and the recorded bindings without applying the loader's refusals. `WkLoaderLookup` in `src/kernel/vxd_loader.c` refuses the names listed by `win95RefusedImport` and refuses the two floating-point state calls because VMCPD ownership is not integrated. Before the refusal table, the loader searches `WkSectionExports`, answers `MmMapVideoDisplay` and `MmUnmapVideoDisplay`, and answers `RtlWalkFrameChain` with the WDM opt-in and narrowed SEH (`WkSehNarrowed`). Those earlier answers take precedence in the catalog. The generator reads the section names from `src/kernel/vxd_section.c`, fills the previously empty cells for `ZwCreateSection`, and checks for unexpected overlap between the refusals and earlier lookups.

Against v1.4, the corrected missing cells on both 95 retail and OSR2 are `KeRestoreFloatingPointState`, `KeSaveFloatingPointState`, `MmPageEntireDriver`, `MmResetDriverPaging` and `RtlAssert`. Each was WinWDM in v1.4. See [the complete cell comparison](../testing/athr-import-analysis.md#2-windows-95-cells-changed-since-v14).
