# NDIS 5.1 test miniport for the final-round readings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Task 6.11 supplies a build variant of WKWLTEST for the guest readings in
design records 0043, section 5, and 0044, sections 3.1 and 5. It uses the
same CDC Ethernet data path that obtained a DHCP address and passed ping
in [the Windows 2000 WKWLTEST reading](wpa-test-miniport.md#4-the-reading-on-windows-2000).
The variant starts on the open test network, so it needs no supplicant.
It uses the existing test INFs and the same installed file name. Build
with the MSVC 6.0 script's `wkwltest51` group and take the image from
`src/build/ndis51/WKWLTEST.SYS`. Keep this image with the test media.
For Windows 95 and NT 3.1 to 4.0 readings under WKNDIS, the
`wkwltest51host` group builds `src/build/ndis51host/WKWLTEST.SYS` with
5.1 registration, version and shutdown markers, and traffic support,
with the native protocol-side cancellation probe disabled.

Use QEMU usb-net (0525:A4A2) on the guest's USB controller, with QEMU's
user network and the debug console at port E9h. Use the WKWLTEST install
procedure from the [supplicant test record](wpa-test-miniport.md#1-what-it-is).
On Windows 2000 RTM, native `NDIS.SYS` lacks `NdisGetVersion`. Use the
NDIS 5.0 WKWLTEST build for the initial SetupAPI bind. Disable the
device, replace the installed fixture with the NDIS 5.1 build, adopt
the service with `HOSTCTL ndis51 adopt WKWLTEST`, and restart the
device. See the [Windows 2000 RTM guest reading](ndis-final-round-readings.md#windows-2000-rtm-loader-stub).
On 98 first edition use the original 5.0 WKWLTEST when probing major 5
registration, so that the missing NdisGetVersion import cannot prevent
the registration from being reached.

- On 98 SE first, run the record 0044 section 3.1 gate with record 0039's
  `build/pldrprobe/WINWDM.386` probe and its `WKPRBSYS.SYS` and
  `WKPRBIMP.SYS` images. Capture the loader accepting the second
  `ndis.sys` table and `WKPRBIMP.SYS` binding and calling
  `WkProbeNdisName` returning its expected magic value `57500003`. Read the init window
  for the layer after NDIS.VXD and NTKERN.VXD register their tables and
  before miniport load (record 0044, section 3.3).
- With that gate satisfied, on 98 SE and Me boot with the static VxD and
  `WKN51L.SYS` of record 0044, section 3.3. Capture the detector import of
  `ndis.sys!NdisGetVersion` failing to bind and the VxD adding the missing
  name with `_PELDR_AddExportTable` (question 461). Install the 5.1 fixture
  through native NDIS. Expect `WKWLTEST: NdisGetVersion 00050000` from the
  layer (question 464), a nonzero `WKWLTEST: register 5.1` status from the
  system, then `WKWLTEST: register 5.0 00000000`. Run the traffic check
  below on each guest after the 5.0 retry.
- On Windows 95 OSR2 and NT 4.0, expect `WKWLTEST: NdisGetVersion 00050001`
  and `WKWLTEST: register 5.1 00000000`. On 2000 RTM expect the same
  registration success with version `00050000` from the stub (record 0044,
  section 3.2).
- Check DHCP or give the guest a static address on QEMU's user network,
  then ping `10.0.2.2` through this adapter and save the replies.
- On Windows 95 OSR2, NT 4.0 and 2000 RTM, shut down from Windows and
  capture `WKWLTEST: AdapterShutdownHandler 00000000`. Halt alone gives
  no such line. On 2000 RTM capture `WKWLTEST: power profile 00000001`
  for AC at startup and exercise USB removal separately to capture
  `WKWLTEST: surprise removal 00000000`. On 98 SE and Me native 5.0
  registration leaves the 5.1 shutdown and PnP callbacks unused (record
  0044, section 3.7).

## Build host results

MSVC 6.0 and the Windows 2000 DDK built both variants with warnings as
errors. The original image passed its 27-import allowlist and the 5.1
image passed its 25-import allowlist, including `ndis.sys!NdisGetVersion`.
The 5.1 allowlist checks every import against the Windows 2000 SP3 and
SP4 catalogs. All of the 5.1 image's NDIS imports are in
`src/ndis/wkndis.def`. The 98 SE, Me and 2000 RTM catalogs cover the
native imports other than the layer-supplied `NdisGetVersion`.

The host ran `WkPbBind` on the built 5.1 image at a different base, with
dummy addresses for the Windows 2000 stub's override, system and
supplement tables and the RTM kernel catalog. The image relocated and
bound with an entry point inside the image. Removing just the version
override produced an unresolved `NdisGetVersion`. No guest code ran in
this check.

The host tests passed for registration (five scenarios: 5.1 success with
either reported version, both outcomes of a 5.0 retry, and refusal
without a retry at reported 5.1), the radio (1039 checks), the Windows
2000 stub (350), the 5.1 helper routines (1344) and the PE binder (47).
The WKNDIS
kernel harness requires the POSIX process and memory mapping headers
absent from the local MinGW toolchain. See the
[guest readings and outstanding checks](ndis-final-round-readings.md#ndis-51-610-r)
for task 6.10-R.

## Windows 2000 RTM rig fixtures

The rig's `SHA256.txt` identifies the two instrumented NDIS 5.1 images.

| Rig path | SHA-256 |
| --- | --- |
| `pkg/main/WKWLTEST.SYS` | `0c7cc14d0d3ccd852bc6ffd40f0ea354005a21a00245345003f178866b6a790b` |
| `pkg/ctl/WKWLTEST.SYS` | `c122cef4c0c28a56278264ac0e4013c7fac357793a77c4d00791c22f2e93fcbe` |

Both were built from the scratch export of rdc-winwdm commit
`c29685f14cc691648c618d40bda636d393b1ee1f` after applying the scratch
`instrument.py` (SHA-256
`1c08e315615681a0a6f119a267c5fdef0474118a479438548820dc519f39137a`).
The script modified `src/qa/wkwltest/wkwltest.c` and
`src/installer/build_msvc.py` in the export. The patched files had
SHA-256 `9e05fb9f92664357b12a2b5960e5de0bf98f0d3791075efbb73a405c1e49700c`
and `c5112146aee2527928702bfb8f652a7945f55b40234a2c7b55e8812519f17a79`,
respectively.

The fixture adds a second `NDIS_MINIPORT_TIMER` to the adapter, initializes
it immediately after the first with the same handle, callback and context,
and prints each timer's `Dpc.DeferredRoutine` as `miniport timer 1 DPC`
and `miniport timer 2 DPC`. Both images use the MSVC 6.0 script's
`wkwltest51` group. For the control build, `WKWLTEST_USBD_CONTROL=1`
adds the same-named define and links the Windows 2000 DDK's
`libfre/i386/usbd.lib`. Before CDC selection, the control calls
`USBD_ParseConfigurationDescriptorEx` with the retrieved configuration
descriptor as both the configuration and start position, and `-1` for
each of the five interface filters. It prints `USBD descriptor call`
with the result of comparing the return value to NULL. The tracked
build group alone lacks this instrumentation.
