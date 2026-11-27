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

Use QEMU usb-net (0525:A4A2) on the guest's USB controller, with QEMU's
user network and the debug console at port E9h. Use the WKWLTEST install
procedure from the [supplicant test record](wpa-test-miniport.md#1-what-it-is).
On Windows 2000 RTM adopt service WKWLTEST with
`HOSTCTL ndis51 adopt WKWLTEST` and restart the device. On 98 SE and Me use
the native NDIS install to read whether the added export table is taken.
On 98 first edition use the original 5.0 WKWLTEST if probing major 5
registration, so that the missing NdisGetVersion import cannot prevent
the registration from being reached.

- On Windows 95 OSR2 and NT 4.0, expect `WKWLTEST: NdisGetVersion 00050001`
  and `WKWLTEST: registered 00000000`. On 2000 RTM the stub reports
  `00050000` by design (record 0044, section 3.2).
- Check DHCP or give the guest a static address on QEMU's user network,
  then ping `10.0.2.2` through this adapter and save the replies.
- Shut the guest down from Windows and capture
  `WKWLTEST: AdapterShutdownHandler 00000000`. Halt alone gives no such
  line. On 2000 RTM capture `WKWLTEST: power profile 00000001` for AC,
  and exercise USB removal separately to capture
  `WKWLTEST: surprise removal 00000000`.

## Build host results

MSVC 6.0 and the Windows 2000 DDK built both variants with warnings as
errors. The original image passed its 27-import allowlist and the 5.1
image passed its 25-import allowlist, including `ndis.sys!NdisGetVersion`.
All of the 5.1 image's NDIS imports are in `src/ndis/wkndis.def`. The
98 SE, Me and 2000 RTM export catalogs cover the other names the native
systems supply.

The host ran `WkPbBind` on the built 5.1 image at a different base, with
dummy addresses for the Windows 2000 stub's override, system and
supplement tables and the RTM kernel catalog. The image relocated and
bound with an entry point inside the image. Removing just the version
override produced an unresolved `NdisGetVersion`. No guest code ran in
this check.

The host tests passed for the radio (1039 checks), the Windows 2000 stub
(350), the 5.1 helper routines (1344) and the PE binder (47). The WKNDIS
kernel harness requires the POSIX process and memory mapping headers
absent from the local MinGW toolchain. Guest readings are owed by 6.10-R.
