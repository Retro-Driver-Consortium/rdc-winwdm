# 0026 - The Wireless networks window can show a stale "The network was not found." line

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Open only for failures from an earlier connection attempt. The empty-list scan case is fixed in v1.3 (design record 0152): with a complete saved-list reply and no enabled profile, the window suppresses the scan failure, and a saved-list refresh with no enabled profile, or a successful change of adapter, clears a not-found line already shown. Guest reading of the fix on Windows Me, on the previous build of the same source, without the converter change of `ExcludeFromSelect` (the window's program is the same): `wpanf-shots-me-2` passes; removed with networking in v1.4 (record 0172).

**Observed.** The RDC Wireless Networks window (`WKWPA.EXE`) can show "The network was not found." from an earlier connection attempt before you connect again. The window also uses that text for the `CTRL-EVENT-NETWORK-NOT-FOUND` events it receives from the supplicant, and it does not tie an event to the attempt that caused it. The affected Windows versions and exact reproduction steps are not yet recorded.

**Empty-list scan.** A scan started on open made the supplicant report `CTRL-EVENT-NETWORK-NOT-FOUND` with no saved network. The window showed the failure before any connection attempt (read on Windows Me with the emulated Intel 4965).

**Earlier attempt.** Connect and Disconnect drain queued events before changing the connection. With an enabled profile, a failure emitted later can still appear even if it belongs to an earlier attempt.
