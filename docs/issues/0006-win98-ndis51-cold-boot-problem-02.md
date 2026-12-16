# 0006 - Windows 98 SE, Me and 98 FE: the USB NDIS 5.1 adapter gets Problem 02 at a cold boot

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**State** - Fixed on branch `wt/wkn51l` for Windows 98 SE and Me (early publication from a `Sys_Critical_Init` hook, before NDIS calls `Register_DevLoader`; the appy-time retry was removed). Confirmed in a guest by an A/B on one build and by cold starts of the final build, see "The fix and its readings". First Edition: the cold start loads the miniport and starts USB (`wkn51l-fin-fe`), but its traffic gates fail on a separate rig or fixture problem (no DHCP frames, APIPA address), recorded in the readings below. Seen on an emulator only (QEMU); not read on a real machine; removed with networking in v1.4 (record 0172).

## On what

Windows 98 Second Edition and Millennium Edition (jobs `wkn51l-n51nat-98se-*` and `wkn51l-n51nat-me-*`) and Windows 98 First Edition (jobs `wkn51l-fe50-*`) in QEMU, with the emulated `usb-net` device (0525:a4a2) and the test miniport `WKWLTEST.SYS`, loaded through the NDIS 5.1 layer `WKN51.VXD` (design record 0044). The retry was part of design record 0080 and is removed (see the fix below); its version 1 at `359ae49c` (READY, once the table is published) and version 2 at `1d00c314` (READY first, then a parent reenumerate if Problem 02 remains).

## What was observed

With the adapter present at a cold boot, the adapter's devnode has CM Problem 02 (devloader failed) and the miniport does not start. A hot-plug after a clean boot works: in the same jobs the earlier boot (b2) with the adapter plugged in passes the layer, version-import, USB-start, DHCP and ping checks. The queue results and logs are under `E:/rdc-usb-scratch/guestq/`; the runs' own directories are `E:/rdc-usb-scratch/wkn51l/res-98se8`, `res-98se9` and `res-me9`.

- `wkn51l-n51nat-98se-r8` (`1d00c314`, cold start after the install; failed, exit 1, 1472 s): `cold_usb_started`, `cold_dhcp` and `cold_ping` fail, while the earlier checks pass. The debug console reads "Device_Init before ndis.sys publication: Problem-02 devnodes 0x00000001", then "stage 1 READY ... Problem 02 still present: yes", then "stage 2 Reenumerate_DevNode ... Problem 02 still present: yes".
- `wkn51l-n51nat-98se-r9` (cold start, then unplug and replug in the cold start; failed, exit 1, 1535 s): the same cold failures and the same retry lines; `info_replug` (no verdict; the log prints it as FAIL) shows 0 ping replies and the fixture's USB start 0 times in that start.
- `wkn51l-n51nat-me-r9` (the same legs on Me; failed, exit 1, 1859 s): `cold_usb_started`, `cold_dhcp`, `cold_ping` fail, and `info_replug` shows no replug recovery. The Me debug console is empty, so the Problem value is taken from the dump `logs/cold-dyn.txt` (devnode `Problem` 02, status 088006A4h), as in the SE run.
- `wkn51l-n51nat-me-r8` (failed, exit 1, 167 s): not a reading of this issue. The rig stopped after set-up ("desktop gate: desktop-me differs", "shut down command withheld"), so no boot after the install ran.
- `wkn51l-fe50-r1` to `-r6` (98 FE; all failed, exit 1) and `-r7` (cancelled): `-r1` failed at the fixture install (no `WKWLTEST.SYS` in SYSTEM). In `-r2` the cold boot lost the adapter; in `-r3` to `-r6` the checks fail with no DHCP frames, no traffic and no re-initialisation after the replug, with `-r6` on the `359ae49c` build. `-r7` (the `1d00c314` build) was cancelled with no reading. The FE legs are not read for the Problem value here.

Retry version 1 and version 2 and a same-boot replug did not clear it: after "stage 1" and "stage 2" the devnode still has Problem 02 (SE, `-r8` and `-r9`), and the replug devnode still has Problem 02 on SE and Me.

## Leading cause (analysis, not confirmed in a guest)

From `E:/rdc-usb-scratch/wkn51l/n51why-REPORT.md`, read from the First Edition `NDIS.VXD` only (SHA-256 `01167350e00b94834137b9f3ca9782603516aa8b912b6f637f5dc9d23a5f9bd6`; no SE or Me `NDIS.VXD` file was read): `NDIS.VXD`'s `Device_Init` registers its `NDIS.SYS` and `TCPIP.SYS` export tables and then immediately calls `_CONFIGMG_Register_DevLoader`, so CONFIGMG loads the adapter before WKN51's `Device_Init` publishes its table. The load fails on the missing 5.1 import. The failure is then held in `NDIS.VXD`'s own per-devnode bookkeeping (most likely), since NTKERN and the PE loader leave no failed image or driver object behind; this is why the retries do not clear it. The report is by one reader and has not been reviewed.

## The fix and its readings

Publish the table inside NDIS's own window: a hook installed at `Sys_Critical_Init` that runs the detectors and publishes before NDIS calls `Register_DevLoader` (the report's option F1), with the existing `Device_Init` publication as the fallback. On by default; `EarlyPublish` DWORD 0 disables it for comparison; `LoaderTrace` stays off. The appy-time retry (commits `359ae49c`, `1d00c314`) never cured the failure and is removed in `8e57894a` (record 0080, "The retry that was removed").

The discriminating pair, one build (`ee9b118d`, `WKN51.VXD` SHA-256 `e455516e3353796c11b5064fb0f7bf2873458c28682e53455fc77c354e77202c`), single QEMU readings:

- `wkn51l-e2-se-on` (98 SE) PASS, cold start with USB started, DHCP 10.0.2.15 and 4 pings; `wkn51l-e2-se-off` (`EarlyPublish` 0) FAIL `cold_dhcp`, `cold_ping`.
- `wkn51l-e2-me-on` (Me) PASS; `wkn51l-e2-me-off` FAIL `cold_usb_started`, `cold_dhcp`, `cold_ping`.
- 98 FE `wkn51l-e2-fe-on` and `-fe-off`: both FAIL, exit 1 after about 5.4 h (19,555 s and 19,670 s), and do not discriminate: in the first start the fixture never started in either leg (`fe_version`, `registered`, `usb_started` fail); the debug console shows `registered ndis.sys via Register_DevLoader` with early publication and `via Device_Init` with `EarlyPublish` 0, and no miniport initialization in either. These two legs differ from the final-build leg below by `--loader-trace` (which also sets `FullLookupProbe`) on First Edition; the cause was not found and the legs are not read further

The final build (tip `65923bcd`, `WKN51.VXD` SHA-256 `0db7aec2814c71eb872bd8714d2a4c4d7ac97f2d8eb0e1ad5f358c738a8da68f`), default settings, cold starts: `wkn51l-fin-se` (98 SE, box 2, 1440 s) and `wkn51l-fin-me-b2` (Me, box 2, 1298 s) both PASS overall: layer_registered, library_selected, version_import, usb_started, dhcp (10.0.2.15), ping (4 replies), shutdown_handler, cold_usb_started, cold_dhcp, cold_ping and clean_power_off pass. The check `info_replug` carries no verdict (the rig, `wkn51n_rig.py`, records None for it and its printer prints None as FAIL, so the log shows FAIL and the run is still PASS overall); its figures show the replug worked on both: 4 ping replies and the fixture's USB start counted 2 times in the cold start, against 0 replies and 0 starts before the fix (`wkn51l-n51nat-98se-r9`, `wkn51l-n51nat-me-r9`, `wkn51l-e2-me-off`). First Edition final-build leg `wkn51l-fin-fe` (box 3, 4001 s): FAIL overall, but the cold start loads the miniport: `provider_selected`, `ndis_published`, `fe_version`, `registered`, `control_registered`, `usb_started`, `cold_usb_started` and `cold_probe` PASS. Every traffic gate fails (`dhcp` 0 frames, `traffic_both_ways`, `cold_traffic` 0 replies) and the guest holds 169.254.18.118; this is the First Edition rig problem below, not the cold-start load. The fixture read `AutoJoin 00000000` in the first start (the rig sets the class-key AutoJoin to 5 after the install) and `AutoJoin 00000005` in the cold start, and the cold start still passed no frames, so AutoJoin is not the whole cause and the First Edition traffic problem stays open as a rig or fixture issue

## Limits

With `FullLookupProbe` 1 and `FullLookupApply` 1 (a valid opt-in) early publication is off: the apply step needs the Device_Init reading of the captured NDIS.SYS table (`wkw120vxd_probe.c`, `earlyEnabled = early && !captureApply`), so the cold-start fix does not apply in that mode and the cold start there behaves as the `EarlyPublish` 0 legs did.

## Not known

Whether the state is in `NDIS.VXD` as ranked (the A/B shows publication order is the cause on SE and Me; the mechanism inside `NDIS.VXD` is not read); whether SE and Me `NDIS.VXD` order their steps as the First Edition's does; real-hardware behaviour.
