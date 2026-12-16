# 0152. Opening the Wireless Networks window

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Status: agreed under the maintainers' blanket decision following independent design review. Replaced by record 0172: rdc-winwdm keeps only WDM and KMDF from v1.4.

This corrects the WKWPA window of records 0036 and 0126. When its
single-instance mutex already exists, the launcher waits for the first
window as before. It restores a minimized window or shows a hidden
window, then requests foreground activation before posting the existing
open message. The launcher can request foreground activation when the
tray process is refused on Windows 98 and Me. The calls are already
imported by WKWPA, and the restore-and-show sequence follows RDCWPA3.
Showing another process's window is synchronous, so a second launch
waits while the first copy is still starting and not yet pumping
messages; ShowWindowAsync is not used because NT 3.51 lacks it.

On a visible initial open, read the cached scan results and STATUS before
deciding whether to refresh. A tray open uses the current scan count
after initialization and reads STATUS again when the list is empty. The
new-shell reader returns its model's scan count so both layouts use their
own results. An empty scan list requests one refresh on open when STATUS
reports a disconnected adapter and shutdown has not started. Scanning
takes an associated radio off-channel and shares the worker used for key
setup on Windows 98 and Me route B. A hidden background start waits until
the window opens. The existing three-second timer reads the results
without issuing another scan. The Refresh button remains available.
In both WKWPA layouts, a batch with a network-not-found event probes the
supplicant's saved networks before displaying that failure. A complete
reply with no enabled profile suppresses the line and its tray notice.
Failed or potentially truncated replies leave the failure visible. A
probe or saved-list refresh with no enabled profile clears a displayed
not-found line. Connect, Disconnect, Forget and the new-shell profile
changes drain queued events before changing profiles or clearing the line.
The command goes ahead if the poll fails. An active drain or shutdown
cancels the command so a tray notice cannot dispatch a profile change
midway through a batch. Changing adapters uses the same drain before switching, restores
the combo selection on cancellation while the window is open, and clears
a displayed not-found line after a successful switch. Hidden and Advanced
also check before opening their dialogs.
A failure emitted later can still belong to an earlier attempt (issue
0026).

The host program test covers the drain decision and enabled, empty,
disabled-only, malformed and potentially truncated replies. A disabled
row must have a BSSID of `any` or six colon-separated hex pairs. In a
guest, check that opening with no enabled profiles leaves the failure
line empty, a failed join with an enabled profile displays the line (and
the tray notice when hidden), and removing or disabling the last enabled
profile clears an existing not-found line while preserving any save error.
The client host test uses the production drain with a mocked transport and
window calls. A notice reenters the dialog drain decision and the adapter
selection handler. Another notice closes the window during a batch.

Host tests exercise the restore/show, foreground and post order and the
initial and tray open paths using extracted code. Altered copies remove
each of the fixes to check that the tests catch the omissions. Windows
foreground behavior can be read in a guest by launching again with the
first window visible, minimized and in the tray. With the list empty,
initial and tray opens should each start one scan while disconnected. An
empty timer read should leave it at one. Both opens should skip the scan
while connected or connecting, including when the state changes while
the window is hidden.
