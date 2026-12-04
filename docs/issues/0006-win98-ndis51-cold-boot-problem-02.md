# 0006 - Windows 98 SE, Me and 98 FE: the USB NDIS 5.1 adapter gets Problem 02 at a cold boot

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Open. A fix is in progress on branch `wt/wkn51l` (early publication from a `Sys_Critical_Init` hook, before NDIS calls `Register_DevLoader`). The cause below is an analysis, not yet confirmed in a guest. Seen on an emulator only (QEMU); not read on a real machine.

## On what

Windows 98 Second Edition and Millennium Edition (jobs `wkn51l-n51nat-98se-*` and `wkn51l-n51nat-me-*`) and Windows 98 First Edition (jobs `wkn51l-fe50-*`) in QEMU, with the emulated `usb-net` device (0525:a4a2) and the test miniport `WKWLTEST.SYS`, loaded through the NDIS 5.1 layer `WKN51.VXD` (design record 0044). The retry is design record 0080 (proposed), on `wt/wkn51l`: version 1 at `359ae49c` (READY, once the table is published) and version 2 at `1d00c314` (READY first, then a parent reenumerate if Problem 02 remains).

## What was observed

With the adapter present at a cold boot, the adapter's devnode has CM Problem 02 (devloader failed) and the miniport does not start. A hot-plug after a clean boot works: in the same jobs the earlier boot (b2) with the adapter plugged in passes the layer, version-import, USB-start, DHCP and ping checks. The queue results and logs are under `E:/rdc-usb-scratch/guestq/`; the runs' own directories are `E:/rdc-usb-scratch/wkn51l/res-98se8`, `res-98se9` and `res-me9`.

- `wkn51l-n51nat-98se-r8` (`1d00c314`, cold start after the install; failed, exit 1, 1472 s): `cold_usb_started`, `cold_dhcp` and `cold_ping` fail, while the earlier checks pass. The debug console reads "Device_Init before ndis.sys publication: Problem-02 devnodes 0x00000001", then "stage 1 READY ... Problem 02 still present: yes", then "stage 2 Reenumerate_DevNode ... Problem 02 still present: yes".
- `wkn51l-n51nat-98se-r9` (cold start, then unplug and replug in the cold start; failed, exit 1, 1535 s): the same cold failures and the same retry lines; `info_replug` fails with 0 ping replies and the fixture's USB start 0 times in that start.
- `wkn51l-n51nat-me-r9` (the same legs on Me; failed, exit 1, 1859 s): `cold_usb_started`, `cold_dhcp`, `cold_ping` and `info_replug` fail. The Me debug console is empty, so the Problem value is taken from the dump `logs/cold-dyn.txt` (devnode `Problem` 02, status 088006A4h), as in the SE run.
- `wkn51l-n51nat-me-r8` (failed, exit 1, 167 s): not a reading of this issue. The rig stopped after set-up ("desktop gate: desktop-me differs", "shut down command withheld"), so no boot after the install ran.
- `wkn51l-fe50-r1` to `-r6` (98 FE; all failed, exit 1) and `-r7` (cancelled): `-r1` failed at the fixture install (no `WKWLTEST.SYS` in SYSTEM). In `-r2` the cold boot lost the adapter; in `-r3` to `-r6` the checks fail with no DHCP frames, no traffic and no re-initialisation after the replug, with `-r6` on the `359ae49c` build. `-r7` (the `1d00c314` build) was cancelled with no reading. The FE legs are not read for the Problem value here.

Retry version 1 and version 2 and a same-boot replug did not clear it: after "stage 1" and "stage 2" the devnode still has Problem 02 (SE, `-r8` and `-r9`), and the replug devnode still has Problem 02 on SE and Me.

## Leading cause (analysis, not confirmed in a guest)

From `E:/rdc-usb-scratch/wkn51l/n51why-REPORT.md`, read from the First Edition `NDIS.VXD` only (SHA-256 `01167350e00b94834137b9f3ca9782603516aa8b912b6f637f5dc9d23a5f9bd6`; no SE or Me `NDIS.VXD` file was read): `NDIS.VXD`'s `Device_Init` registers its `NDIS.SYS` and `TCPIP.SYS` export tables and then immediately calls `_CONFIGMG_Register_DevLoader`, so CONFIGMG loads the adapter before WKN51's `Device_Init` publishes its table. The load fails on the missing 5.1 import. The failure is then held in `NDIS.VXD`'s own per-devnode bookkeeping (most likely), since NTKERN and the PE loader leave no failed image or driver object behind; this is why the retries do not clear it. The report is by one reader and has not been reviewed.

## Fix in progress

Publish the table inside NDIS's own window: a hook installed at `Sys_Critical_Init` that runs the detectors and publishes before NDIS calls `Register_DevLoader` (the report's option F1), with the existing `Device_Init` publication as the fallback. Open until a guest shows the cold boot starting the adapter on SE, Me and FE; the report's discriminating pair of runs (gate off and on) has not been read.

## Not known

Whether the state is in `NDIS.VXD` as ranked; whether SE and Me `NDIS.VXD` order their steps as the First Edition's does; whether early publication clears the cold boot.
