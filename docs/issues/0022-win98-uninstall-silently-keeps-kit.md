# 0022 - Windows 98 SE and Me: Uninstall keeps the kit with NDIS 6.20 and WPA and does not say why

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Fixed in v1.3, host-tested; the guest readings on Windows Me and 98 SE are owed; removed with networking in v1.4 (record 0172).

**Observed.** Windows Me (and by the same code 98 SE), a kit installed with the optional NDIS layer (route B, NDIS 6.20) and the WPA supplicant: Uninstall removed nothing, and nothing told the user why.

**Cause, found by reading the code.** `Section "Uninstall"` of `src/installer/desktop.nsi` had three stops before anything is removed, none of which wrote the reason anywhere:

- The 9x removal scan (`CheckNdis9xRemoval`) refused on the transaction mutex, on any value under `HKLM\Software\WINWDM\Ndis6Pending`, on any route B marker of a Net instance, or on a binding naming `WK6RNNNN.SYS` or `WKN6R.SYS`; its message was suppressed under `/S` and no log line was written.
- The driver log's retirement (`WK_LOG_RETIRE`) stopped with a status line only.
- The WPA supplicant's uninstaller, run silent, refused whenever `SYSTEM\WKNWPA.VXD` existed on 98 and Me. The network settings' removal of the "WINWDM WPA supplicant door" protocol deletes that file only at the next start, or not at all, so a user who removed the protocol as documented could still be refused; its message never showed, since the child always runs `/S`, and the parent said only "The supplicant could not be removed."

A pending route B removal whose boot finisher (`HOSTCTL ndis6 settle-removed`, run once from `RunServicesOnce`) failed was not scheduled again, `HOSTCTL ndis6 release` refused it as "pending removal", and `settle-removed` was not in HOSTCTL's usage.

**Fix.**

- Each of the three stops logs its specific reason to `WINWDM-SETUP.LOG` in the temporary folder, shows it, and exits with code 2; `src/installer/check_nsis.py` holds them to the early-refusal rule.
- The supplicant's uninstaller decides on 98 and Me by the protocol's registration (`Enum\Network\WKNWPA` or a NetTrans class key naming `wknwpa.vxd`), not by the file. A `WKNWPA.VXD` that no protocol names is deleted with the supplicant. A refusal appends "WPA supplicant removal refused: REASON" to the log, and the kit's uninstaller shows that reason.
- The uninstaller first runs `HOSTCTL ndis6 settle-removed NNNN` for each pending value, as the restart would, then refuses any value that stays, naming its Net number. `HOSTCTL ndis6 release NNNN` settles a pending removal of its instance first, then releases the adapter if it is still managed; `settle-removed` is in the usage. A pending value is not ignored: the agreed design record 0135 has Setup refuse a pending record that survives the class key, since the record is what deletes the instance's stub and companion.
- `docs/using/install.md`, "Removing the kit on Windows 98 SE and Me", gives the order: release or remove each route B adapter, remove the supplicant's protocol in Network, restart, then Uninstall.

**Second cause, observed in a Windows Me guest.** The kit ran the WPA
uninstaller with `_?=`, keeping the installed `UNINST.EXE` open. Windows 9x
could not delete it, and the supplicant returned exit 2 without logging why.

The kit now passes `/KITMAINT` on Windows 95, 98 and Me and removes the WPA
executables and folders itself. The child removes a retry copy that still
matches its recorded identity and logs the reason for a refusal, including the
full path when a file or folder cannot be removed. The NT invocation still
allows in-use files to be queued for deletion at restart. NT kit maintenance
with `/KITMAINT` now also deletes a recorded retry copy.

**Third cause, inferred from the Windows Me guest reading and the code.**
The standalone supplicant uninstaller returned 2 and left an empty `NDIS`
folder and `WPA\UNINST.EXE`. The record had `MadeNdisFolder=1` and no
`RetryCopy` or `RetryId`. Cleanup needs a retry copy in this case, but its
identity read asked `CreateFileA` for `FILE_SHARE_DELETE`, which Windows 9x
rejects. An empty identity sends Cleanup to delete the unrecorded copy and
keep the original. The guest did not capture the call's result.

On 9x the identity read now opens with read access and shares read and
write. It records the volume serial, creation time and size of the retry
copy. A guest reading of the fix is still owed.

**Tests.** Host: `src/qa/hostctl_ndis6_net_test.h` (`net6UninstallerView`: adoption and release leave none of the scan's values and no routed binding; a release that exits 4 keeps `WkNdis6Cleanup` until a retry; a pending removal refuses release until settled), `tests/test-check-nsis.py`, `src/qa/ndis_package.py selftest`. The compiled NSIS cases in `src/qa/setup_desktop_policy_test.py` (`ndis9x_scan_cases`, `uninstall_wpa_refusal_cases`, `wpa_door9x_cases`) run with the installer tests at the cut. Guest readings of the fixes are owed on Windows Me and 98 SE.
