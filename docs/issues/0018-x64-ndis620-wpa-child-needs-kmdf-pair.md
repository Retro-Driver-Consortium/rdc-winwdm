# 0018 - XP x64 and Server 2003 x64: NDIS 6.20 through the WPA child needed the amd64 KMDF pair provisioned by hand

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Fixed in v1.3: the WPA child Setup places the kit's amd64 KMDF pair and its library service itself (see the NDIS guide); the guest reading is owed (design record 0117, section 11). Draft wording for the maintainers; removed with networking in v1.4 (record 0172).

## What was observed

On Windows XP x64 and Windows Server 2003 x64, an NDIS 6.20 miniport installed through the WPA child Setup needs the kit's amd64 KMDF pair (`WDFLDR.SYS`, `WDF01000.SYS`) in the native `System32\Drivers`. Setup did not place it there.

## Fix

The WPA child Setup now installs the missing files of the pair and the `WkWdf01000` library service itself, reuses exact ones already present, and Uninstall removes only what it installed. A hand-provisioned pair needs no step. Not yet read in a recorded guest job.
