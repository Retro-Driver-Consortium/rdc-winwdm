# Windows 95 Native Wi-Fi guest rig

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The Windows 95 RTM and OSR2 readings in record 0122 use the MT7612U
QEMU model. Stage the runner and its modules out of tree. Supply the earlier
Windows 95 PCI runner as `run_pci95_orig.py` and the shared guest harness in
`guests/nt`, `guests/winwdm-usbd` and `guests/wkndis`. The kit uses a local
Windows base disk through a QEMU overlay, a DOS boot floppy, and the vendor
package, USB and WINWDM files supplied by the tester. Keep the media, captures
and local queue wrapper in scratch.

Build `NWJOIN95.EXE` with `build_nwjoin95.py`, the Watcom runtime and
supplicant objects, and the WPA library built from the same source tree.
The helper reports scan and join progress to the heartbeat file. Its one-shot
watcher records that Explorer displayed the shutdown dialog and exits before
the rig confirms shutdown. Supply the model network name with `WIFI95_SSID`
and the WPA2 passphrase with `WIFI95_PSK` at run time.

Use `--evidence clean` with the production Native Wi-Fi layer. This reads
scan, join, DHCP, probes, transfer, leave and rejoin, USB retirement, stable
restart after replug, the shutdown dialog and successful shutdown power on the
replacement USB stack. The observer readings use `--evidence observer` with
the test layer that emits the `w95gate` markers. Use the observer on open and
WPA2 to record the runtime NDIS level, vendor halt return at USB removal and
vendor shutdown handler return at orderly shutdown. For WPA2 the observer
also compares the layer's DOT11 key bytes and the model's installed bytes for
both associations. The observer layer is a test build and is kept in scratch.
