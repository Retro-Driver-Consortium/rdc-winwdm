# 0008 - Route A: a hosted adapter's FDO kept by an upper filter after a withdrawal reaches the vendor's dispatch

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Fixed in v1.3 (design record 0085, section 3.10a). Found by reading the code and exercised by a host test. The failure has not been seen in a guest; removed with networking in v1.4 (record 0172).

## On what

NT 3.1 to 4.0 and Windows 95, route A: an NDIS 6 miniport hosted through `WKNDIS6.SYS` on `WKNDIS.SYS` under `WDMHOST.SYS` (or `WINWDM.386`), withdrawn (its `NdisMDeregisterMiniportDriver`, by its unload or outside it) while an upper filter is still attached to one of its adapters' FDOs.

## What could happen before the fix

The withdrawal takes the adapter off the host's lists and asks for its FDO to be deleted; the driver host defers that deletion while the filter stays attached. The route A layer then gives the driver object back its vendor entries (or, on the driver object that holds the supplicant's door, serves them from its kept table). A request the filter sends to the FDO in that time reaches the vendor's own dispatch routine with a device the host made, whose extension is the host's adapter, not the vendor's.

## The fix

The route A layer keeps its dispatch on every route A driver object for good, serving the vendor's own devices from its kept entries, and the host keeps each retiring device its own until the driver host reports that the deletion has completed; a host test sends a request to the FDO after the withdrawal returns and before the filter detaches.
