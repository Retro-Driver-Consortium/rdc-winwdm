# 0172 - rdc-winwdm keeps only WDM and KMDF: networking and the supplicant removed

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed: an independent review agreed it with changes, which are written in. Scope of v1.4 (maintainers: "rdc-winwdm keeps only its WDM and KMDF abilities"). Replaces, for v1.4 and later, every record that adds or changes an NDIS ability or the WPA supplicant (section 9); those records stay as the history of what v1.3 and earlier did.

## 1. What this record is

The maintainers decided that from v1.4 rdc-winwdm keeps only its WDM and KMDF abilities. Their instructions, as given:

- Installer: the WPA supplicant and NDIS options are removed, so Setup goes straight to the WDM level options.
- Code: the WPA supplicant and every NDIS ability are removed.
- INF Converter: a network driver INF is converted like any other driver for its WDM parts. There is no network-specific route, and NDIS imports simply show as missing (no special refusal).
- No migration code: v1.4 Setup already refuses to install over v1.3, and the v1.3 uninstaller removes its own NDIS layers. The documents say so.

This record lists precisely what goes, what stays, where the two are entangled and how they are cut apart, what the converter does afterwards, the path from v1.3 to v1.4, and the tests. It changes nothing until it is agreed.

It rests on the tree at the v1.4 head this record is written against, and on the per-OS kit layout of record 0153 ("release kit by Windows level"), which merges into v1.4 first and rewrites Setup, `src/installer/release.py` and the layout table. The code of this record is written on top of that merge; section 7 says how the removal meets that layout.

## 2. Inventory: what is removed

Paths are under `src/` unless they start with `docs/`, `scripts/`, `tests/`, `licenses/` or `fragments/`.

### 2.1 Route A: the NDIS 5 and NDIS 6.20 hosts on Windows 95 and NT 3.1 to 4.0

- `WKNDIS.SYS` (the NDIS 5 miniport host, records 0030, 0043), `WKNDIS6.SYS` (the NDIS 6.20 layer, record 0085), and the translators `WKNDIS95.SYS`, `WKNDIS3.SYS`, `WKNDIS31.SYS`, `RDCN95.SYS` (Windows 95 time stub, record 0151) with `ndis/oemsetup.inf` and `ndis/wkndis95.inf`.
- Their sources in `ndis/`: `wkndis*.c/.h/.def`, `wkn95*`, `wkntr*`, `wkn3mini.c`, `wkn31mac.c`, `ndis51.c/.h`, `ndispure.*`, `ndisfddi.*`, `ndisexp.*`, `ndislayout.c`, `ndis6abi.h`, `ndis6pure.*`, `wkn6core.*`, `wkn6nbl.c`, `wkn6names.c`, `wkn6hw*.c`, `wkn6routea.*`, `wkn6atrace.c`, `wkn6wifi.*`, `wkn6wglue.*`, `wkn6vista.*`, `wkn6vsys.c`, `wkndwpa.*`, `wknwpa*` and the other route A helpers (`wknimage.*`, `wknchunk.h`, `wknlowhold.h`, `wknpacketsafe.h`, `wkndisnode.*`, `wkndishw.*`, `wkndisdma.c`).
- The VMM backend's NDIS hooks in `WINWDM.386`: in `kernel/vxd_loader.c` its include of `../ndis/wkndisif.h`, the `ndis.sys` and `wkndis6.sys` rows of `loaderModules[]` (and the `ndis.sys` row of its host-test `loaderModules[]`, the `WK_LOADER_HOST_TEST` arm), `ndisLookup`, `ndis6Lookup`, `WkNdisEntryResult`, the NDIS 6 registration scan and its `missingNdis6` refusal, the `ndis6Module`/`ndisUpper` branches; `WkLibInitialize`'s WKNDIS boot-level special case (`kernel/vxd_libinit.h`); the device-delete hooks (`kernel/vxd_hio.c`, `kernel/vxd_host.h`); `WkSchedNdisMilliseconds` (`kernel/vxd_sched.c`); `WkGateNdisPublish` and the NDIS snapshot gate case (`kernel/vxd_gate.c`); `WkPnpQueryControllerIrqs`, `WkIrqConnected`, `WkPnpNdisNodeAddress` and the `WKNDIS\ADAPTER` key write (`kernel/vxd_pnp.c`, `vxd_pnp.h`, `vxd_pnpid.c`, `vxd_irq.c`, `vxd_vmm.h`); the `NdisMaxLevel` cap and its publication (`kernel/vxd_plat31.c/.h`, the two `WkPlat31PublishCaps` calls in `kernel/vxd_plat.c`).
- The NT host's NDIS hooks in `WDMHOST.SYS`: the `ndis.sys` row, `WhNdisLookup` and the include of `ndis/wkn6lookup.h` of `host/hmodules.h` (WDMHOST uses only `Wk6ImportsRegistration` and `Wk6LookupForImage` of it, which go); in `host/hload.c` the NDIS 6 registration scan, the `ndis.sys` pin, `WhNdisLookup`, `WhNdisEntryResult`, `ndis6Lookup` and the delete hooks; in `host/hmain.c` the NDIS diagnostic table and the `WH_IOCTL_NDIS_SNAPSHOT` case; the NDIS token around `IoDeleteDevice` in `host/hbus.c`; the Net-class `NetCfgInstanceId` supply of `host/hpnp.c` (`netCfgHash`, `supplyNetCfgInstanceId`); the `WhNdisDevice*` declarations of `host/host.h`.
- The NDIS level of the version caps: `WKVC_NDIS`, `WkVerCapNdis6Level`, `WkVerCapNdisApi` and the NDIS arms of `include/wkvercap.h`; `NdisMaxLevel` wherever it is read or written (VMM backend, WDMHOST's `NdisMaxLevel` key, HOSTCTL, Setup, the NT 3.x wizard's `service.c`).

### 2.2 Route B: NDIS 6 adoption on Windows 98 and Me

- The `WKN6R.SYS` stub (`ndis/wkn6sys.c`, `wkn6load9x.c`, `wkn6hw9x.c`, `wkn6rvmm.asm`, `wkn6r*.h`, `wkn9xroute.h`, and the shared WKN6 sources `wkn6load.c`, `wkn6wdf.c`, `wkn6usbd.c`, `wkn6w600.c`, `wkn6lmath.h`, `wkn6chkstk.h`, `wkn6trace.h`, `wkn6reg.h`, `wkn6if.h`, `wkn6sgalign.h`, `wkn6sys*.h`), its trace build (`N51T/WKN6R.SYS`) and its TEST kit.
- The adoption hook `WKN6ADPT.DLL` and `WKN6A32.DLL` (the NetDi pair, `qa/wkn6adopt*`, `gui.mk`'s `ndis6-netdi`, `build_w32.py`'s `ndis6_netdi`), the template staging and the loose NetDi payload of the 98-me folder.
- The automatic adoption and the "Adopt network adapters" and "Release network adapters" Start menu items (`CreateNdis6Shortcuts`, `RemoveNdis6Shortcuts`, `WriteNdis6Batch`, `RDCADOPT.BAT`, `RDCRELSE.BAT`).

### 2.3 Route C: WKN6 on Windows 2000, XP and Server 2003

- `WKN6.SYS` for 2000, XP x86, XP x64 and Server 2003 (`build_x64.py`'s `wkn6xp`, `wkn6x64`, `wkn6x64wifi`; `build_msvc.py`'s `group_wkn6`; `ndis/wkn6xp2.*`), the WPA and NDIS 6.20 child Setup on 2000, XP and 2003 (`installer/wpasetup.nsi`, `setup_wkn6xp.nsh`, `setup_wkn6_guard.nsh`, `setup_wkn6_own_signals.nsh`), the native KMDF pair it laid for NDIS 6.20 on XP (`setup_xp_native_kmdf.nsh`, `XpNativeReadRepairRoute` in `setup_kmdf.nsh`, `GuardXpKmdfRemoval`, `CheckXpKmdfMaintenance`), and the `WK_XP_COMPLETION_ENTRY` override hook of `kernel/wdxpirp.h`, which existed only for `ndis/wkn6xp2.c` (the entry is hard-wired to `WkW120Completion`).
- The converter's `/WKN6` switch and its "Bind through the WKN6 loader" box (section 5).

### 2.4 The NDIS 5 adoption layer and the placeholder

- `WKN51.SYS`, `WKN51U.SYS`, `WKN51K.SYS` (Windows 2000), `WKN51.VXD`, `WKN51L.SYS`, `WKN51M.SYS`, `WKN51R.SYS` and the `N51/detect/WKD*.SYS` companions (98 and Me), `RDCN51P.SYS` (record 0161, section 8): sources `ndis/wkn51*`, `ndis/rdcn51p.c`, the generators `installer/wkn51list.py` and `installer/wkn51probe.py` (after the cold KMDF detector generator is moved out of it, section 3.3), the generated `wkn51detect.h`, `wkn51names.c` and `wkn50f.def`.
- The WKN51 build of the WKW120.VXD sources (`-DWK_N51_VXD`): every `WK_N51_VXD` and `WK_N51_DIAG` arm of `kernel/wkw120vxd_plat.c`, `kernel/wkw120vxd.c`, `kernel/wkw120vxd.h` and `kernel/wkw120vxd.asm`, and the whole of `kernel/wkw120vxd_probe.c` (built only for WKN51.VXD). Section 3.2 says what stays of these files.
- The WKN51 hook inside WKW120.VXD itself: the Directed_Sys_Control `70005751h` branch of `kernel/wkw120vxd.asm` that stores WKN51's thunk in `seh_route_thunk` and hands back `_WkW120SehSelect`, with `seh_route_thunk`, `seh_driver_hooked` and the `WKW120_N51_CONFIG` define. In the `WKW120_SEH_HOOK` macro its third parameter and its two `%if %3` arms (the `seh_driver_hooked` store and the `seh_route_thunk` compare) go; with the `70005751h` test gone, `.kernel32:` falls into `.destroy_thread`, which is the intended path. The rest of the macro stays.
- `include/wkn51path.h`, `include/wk_diag_nt.h`, `include/wk_diag_table.h`, the NDIS rows of `include/wk_diag_snapshot.h`, the `WK_EVLOG_WKN5` and `WK_EVLOG_WKN6` tags of `include/wk_evlog.h` and `kernel/wkevlog.c`.
- The cold KMDF adopted entry of WKW120.SYS and WKW120.VXD (section 3.2).
- Not removed: `WkWdfModuleResolve` of `w120/wkwdfmod.c`. It binds an adopted KMDF image's `ndis.sys` imports to the system's own `ndis.sys` on 2000 and XP for images the WKW120 and WKS600 stubs load; it is a native passthrough, not an NDIS layer, and stays, so that section 5.1's "native where the system exports it" holds for those images too. Only its comment that names KMDF NDIS miniports is reworded.

### 2.5 The NDIS 5.1 supplement of Windows 98 First Edition

- `WKN50F.SYS` (`ndis/wkn50fe.c`), its Setup gate `NDIS98FE`, the 98 FE `ndis50` supplements of `installer/mkdrvnames.py` and `scripts/imports/systems/w98fe/{ndis50,hal-ndis50,ntoskrnl-ndis50}.exp`.

### 2.6 HOSTCTL

- The `ndis95`, `ndis51` (every form: adopt, release, version, transact, devices, inuse, oldstub, native) and `ndis6` (on, off, status, version, image, adopt, release, list, settle-removed) commands of `qa/hostctl.c` and their tables in `qa/hostctl_lib.h` (the v1.2 `WKN51K.SYS` identity, `HcNdis51Desc`, the NDIS copy rules, the NDIS 5.1 device, journal, machine-level and transaction helpers, the native-load graph of record 0044, `HcMaxLevelNdisApplies`).
- The headers `qa/hostctl_ndis95.h`, `hostctl_ndis6_win.h` (its network remainder, after the move of section 3.3), `hostctl_ndis6_net.h`, `hostctl_ndis6_scan.h`, `hostctl_ndis6_scan_win.h`, `hostctl_ndis6_probe.h`, `hostctl_ndis6_names.h`, `hostctl_ndis5_probe.h`, `hostctl_ndis6_hook16.h`.
- The `ndis` kind of `maxlevel` and the `NdisMaxLevel` part of `applySetupLevels`.
- The log collector's network section (`network()`, `adapterSource`, `serviceState`, `windowState`, `HcAdapters`, `HcPipeStatus`, `HcWindowState`, `ssidDigest`), its WPA pipe compile (`wpa/prog/wkwpapipe.c` and the `wpa/port` and `wpa/prog` headers, `-i=wpa/port`), and the NDIS and WPA leaves and products in `installedImages` and `arp`.
- In the collector's install and configuration snapshot (`qa/hostctl_collect_win.c`), the NDIS 6 and NDIS 5.1 adoption families that `readNtAdoption` and `read9xBinding` read, and the `WkNdis6Conversion` entry of `originalNames[]`. The Converted, File, Kmdf and Framework fields that the lane adding Info on every system added to that snapshot for those families are removed on its own branch, which merges first.

### 2.7 The WPA supplicant

- `src/wpa` whole (`upstream`, `port`, `prog`, `wpadet*`), `mk/wpa.mk`, `mk/wpaprog.mk`, `mk/wpaport.mk`, `mk/wpavxd.mk`, `mk/wkwltest.mk`, `installer/build_wpalib.py`, `installer/check_wpa.py`, `resources/wpaicons.py` and the supplicant icons it draws, `rt/rtwpa.c`, `rt/rtfd32.c` and the `sscanf` declaration of `rt/wkrt.h` (defined only in `rtwpa.c`).
- The programs `WKWPA.EXE` ("RDC Wireless Networks"), `WKWPASVC.EXE`, `RDCWPA3.EXE`, `WPADET.EXE`, the drivers `WKNWPA.VXD`, `WKNWPAP.SYS`, `WKNWPAPX64`, the WPA protocol INFs `ndis/wknwpa.inf`, `wknwpa64.inf`, `wknwpap.inf`, the test miniport `WKWLTEST` and the `wkwlcanc` probe, `include/wknwpaif.h`.
- The Start menu item "Wireless networks" (Explorer and the Program Manager group of `gui/dde.c`).
- `licenses/wpa_supplicant.txt`, the nine `src/wpa/upstream` entries of `scripts/check-text.py`'s `EXCEPTIONS`.

### 2.8 Setup and the NT 3.x wizard

- Explorer Setup (`installer/desktop.nsi`): the components page and its NDIS text, the NDIS level group, the NDIS 6.20 choice, the "Service to adopt" box and the WPA box of the levels page, the XP child page; the sections `SecNdis`, `SecWpa`, "-XP native KMDF for NDIS 6.20", "-XP Wi-Fi and NDIS 6.20 Setup"; every `WITH_NDIS`, `WITH_WPA`, `XP_NATIVE_KMDF`, `NDIS620_TRANSACTION_ONLY`, `WKN6R_TRACE` and `WITH_WKN6*` block; the helpers named `Ndis*`, `Ndis620*`, `Ndis51*`, `Ndis9x*`, `Wpa*`, `XpChild*`, `XpNative*`, `RemoveNdis*`, `CheckNdis*`, `RefuseNdis*`; `installer/setup_ndis620.nsh`, `setup_ndis620_cng.nsh` (but see section 4.1), `setup_pending_renames.nsh` (used only by the child and the XP native pair), `wpasetup.nsi`.
- The switches `/NDIS`, `/NDISLEVEL=`, `/NDIS51=`, `/WPA`, `/REMOVE-NDIS`, `/REMOVE-WPA`, `/WKN6UNINSTALL` and `/KITMAINT`, in `installer/setup_levels.nsh`, `gui/setup_levels.h` and the launcher's `/NDISLEVEL=6.20` route to the child folder (`gui/setup_launcher.h`). After removal each of them is an unknown switch and is refused as any unknown switch is (exit 2).
- The NDIS columns of `installer/levels.json` (the `ndis` levels, `native_labels.ndis`, the gates `NDIS98FE`, `NDIS51`, `NDIS620`, their requirements, `ndis51_9x_setup_reason`, columns 2, 4 and 6 of each system row) and the NDIS outputs of `installer/gen_levels.py`; the generated `installer/setup_level_data.nsh` and `gui/setup_level_data.h` are regenerated. The levels page's header loses its "NDIS ..." half.
- The NT 3.x wizard (`gui/gui.c`, `gui/install.c`, `gui/service.c`, `gui/kit.h`, `gui/dde.c`): the NDIS and WPA boxes, the NDIS level group, the `WK_NDIS` and `WK_WPA` file lists and transactions, `WkNdis620Installed`, `WkRemoveNdis6Levels`, `WkWirelessGroup`, `showAdapterNote`, the NDIS argument of `WkInstall`, `WkReadLevels`, `WkChangeLevels`, `WkSaveLevels`, `WkInstalledComponents`.
- The uninstaller's NDIS and WPA steps (the NDIS 5.1 transaction, the WPA child, `NdisMaxLevel`, the NDIS 6.20 removal, WKN51, RDCN51P, NetDi, WKN6R, WKNDIS and translators), and the `CheckNdis9xRemoval` precondition of WDM 1.20 removal on 98 and Me (it existed only because route B reused WKW120; a v1.4 kit can hold no route B state, section 6).
- `installer/DISK.TXT`'s NDIS, WPA and switch text.

### 2.9 Release, checks and build

- `installer/release.py`, `installer/check_release.py`, `installer/route0150.py`, `installer/check_nsis.py`, `installer/build_gui.py` (`--ndis`, `--wpa`, `--qa-ndis-cycle`), `installer/build_msvc.py` (groups `ndis`, `ndis_guest`, `ndis6`, `wkn6`, `ndis51`, `ndis51u`, `rdcn51p`, `ndis51vxd`, `wkn6r`, `ndis95`, `ndis95t`, `ndis_nt`, `wpap`, `wkwltest*`, `pr98`, `wpavxd`, the `PELDR_IMAGES` N51 rows, `--ndis51-usb-trace`, `--native-wifi`), `installer/build_x64.py` (the WKN6 and supplicant images), `installer/build_w32.py` (WPADET, the WPA programs, the NetDi pair, `WK51SVC.INF`), `installer/cloud-build.sh`'s NDIS groups: the NDIS and WPA rows only.
- The NDIS and WPA rows of record 0153's `installer/levels-payload.json` and of its `release.py` layout table, including the `WPA` subfolders of the level folders and the loose NetDi rows of `98-me/`.
- The thread route of record 0150 keeps its two WDM images (`W120/WKW120.SYS`, `WKW120.VXD`); `N51/WKN6R.SYS` leaves `route0150.py`'s `IMAGES`, `bld.mk`'s `route-0150-inputs` and `qa/wkthwait_check.py`, and `--thread-route-0150` no longer needs `wkn6r` or `ndis51vxd` built.
- `installer/collect_rc.py` (the NT 3.x NDIS files and its `FROM_SRC` `wkndis95.inf`), `installer/qualscan.py`'s WKW120.VXD rows `wkN51Log` and `wkN51ReportDevNodes`, `qa/check_media.py`'s `WPA/SETUP.EXE`, `check_nsis.py`'s import of `wkn51list.detector_numbers`, and record 0153's `levels-payload.json` rows `WKN6XP/WDFLDR.ID` and `WKN6XP/WDF01000.ID` (they go with `XP_NATIVE_KMDF`, which is defined only with the NDIS and supplicant parts).
- The build: `mk/ndis.mk` (after moving its kept targets, section 3.4), `mk/bld.mk`'s `NDIS_PACKAGE`, `WPA_PACKAGE`, `NATIVE_WIFI_IMAGES`, `imports-native-wifi`, `imports-wpa-setup`, `NDIS51_PELDR_IMAGES`, `check-ndis51-setup*` and the NDIS and WPA parts of `package`, `nsis-check`, `NE_LE_IMAGES`, `IMPORT_IMAGES`, `imports-package`; `gui.mk`'s NDIS and WPA tests and the NetDi block; `v95.mk`'s `vxd_ndis_report_test.py`; `infconv.mk`'s NDIS parts (section 5); the `CC32` and `DRIVER_CFLAGS` of `Makefile` (used only by `ndis.mk` and `wpa.mk`) and the `qa/wifi95` self-tests.
- `scripts/imports`: the allow lists of every removed image (`n51t-wkn6r`, `ndis51-wkwltest`, `ndis51host-wkwltest`, `ndisfe-wkwltest`, `nt3-ndis-*`, `nt3-wpa-*`, `rdcn51p`, `rdcn95`, `rdcwpa3`, `wkn50f`, `wkn51*`, `wkn62k-wkn6`, `wkn6a32`, `wkn6adpt`, `wkn6r`, `wkn6x64*`, `wkn6xp-wkn6`, `wkndis*`, `wknwpa*`, `wkwlcanc`, `wkwltest*`, `wkwpa*`, `wpa-setup`, `wpacheck`, `wpadet`); `scripts/check-imports.py`'s `ndis` and `wpa` NT 3.x variants and `check_wkn6_capabilities`; `scripts/README.md` and `scripts/imports/README.md` to match. `wknotify` and `wkntio` are release 1 probes and stay.
- Host tests and alter suites in `src/qa`: `wkn31mac_test.c`, `wkn3mini_test.c`, `wkn50fe_*`, `wkn51*`, `wkn6*` (with `wkn6r9x/`, `wkn6test/`), `wkn95*`, `wkndis*`, `wkntr*`, `wknwpa*`, `wknwpap*`, `wknwpav_*`, `ndis*`, `wpa*`, `rt_wpa_test.c`, `rt_host/wpa_names.h`, `wifi_fixture.h`, `wifi95/`, `wkwltest/`, `wk51svc.inf`, `drvnames_wkn51_test.py`, `vxd_ndis_report_test.*`, `pr98/`, `kmdf2k/` (the vendor KMDF NDIS rig with the WKN51 stub), `kmdf9x/kmdf9x_net_*`, `kmdf9x/run-kmdf9x-net.ps1`, `hpnp_netcfg_test.*`, the HOSTCTL NDIS tests (`hostctl_n51_hook_test.c`, `hostctl_net_alter_test.c`, `hostctl_ndis5_probe_test.py`, `hostctl_ndis6_probe_test.py`, `hostctl_ndis6_net_test.h`, `hostctl_ndis6_scan_test.h`, `hostctl_placeholder_alter.py`, `hostctl_asd_alter.py`), `install_rollback_ndis_test` and `install_rollback_wpa_test`, the converter's `infconv_w25_alter.py`, `infconv_ndidef_alter.py`, `infconv_delreg_alter.py`, and `qa/setuprig` (every job is NDIS). The glob `wkn*` is not used: `wknotify.reg` and `wkntio_probe.c` stay.

### 2.10 Documents

Section 9.

## 3. What stays, and where it is cut from the network code

### 3.1 What stays

- The WDM supplement: `WKW120.SYS`, `WKW120.VXD`, the WDM 1.20 and 6.00 levels, the WKS600 and WKW120 stubs, including every name first added for a network driver (the guarded mutex, `SeSinglePrivilegeCheck`, the WDM 6.00 names of `w120/wkw600names.txt` and `installer/wkw120list-600.txt`, `wkw120list-xp98.txt`): they are WDM services. None of the WKW120 name lists holds a pure NDIS export.
- KMDF: the own framework, `WDFLDR.SYS`, `WDF01000.SYS`, WKWDFX, WKWDFH, the KMDF 1.9 and 1.11 routes, the Windows 98 cold KMDF route.
- The kernel images and the host (`WINWDM.SYS`, `WINWDM.386`, the `W1xx` targets, `WDMHOST.SYS`), the class modules, `WDMWAVE.DLL`.
- HOSTCTL's WDM parts: `wdm120`, `wdm600`, `install`, `maxlevel wdm`, the adoption core as it serves `HcWdm120Desc`, `HcWdm600Desc` and `HcWdm600LegacyDesc`, the in-use scan, the PE import walkers that `HcWdmImports` uses, `collect` without its network section.
- The INF Converter for every class (section 5), Info, Setup without network pages.
- The release-1 probes and the class modules' loaders' stand-in table (`kernel/wkalias.h` has no `ndis.sys` entry).

### 3.2 WKW120.VXD and the WKN51 build

WKN51.VXD was built from the WKW120.VXD sources with `-DWK_N51_VXD`. Every `#ifdef WK_N51_VXD` and `WK_N51_DIAG` arm goes and every `#ifndef WK_N51_VXD` arm becomes unconditional, in `kernel/wkw120vxd_plat.c`, `wkw120vxd.c`, `wkw120vxd.h` and `wkw120vxd.asm`. `wk_diag_snapshot.h` and `wk_evlog.h` stay in the plain WKW120.VXD build for its event log (`WK_LOG_EVENTS`, `WK_DIAG_VXD_EVENTS`), which HOSTCTL's collector reads. The Directed_Sys_Control hook of section 2.4 goes; `WKW120.VXD`'s own SEH selection stays.

The cold KMDF "adopted entry" (`WkW120KmdfAdoptedEntryV1`, exported by WKW120.SYS through `installer/mkw120sys.py`, offered by WKW120.VXD with `WKW120_KMDF_ENTRY_OFFER`, `wkKmdfColdAdoptedEntry`, `platform.AdoptedEntry`) has, in this tree, only WKN51R and WKN6R as consumers. It is removed in v1.4 (maintainers, question 3): the `WkW120KmdfAdoptedEntryV1` export and its row in `installer/mkw120sys.py`, `wkKmdfColdAdoptedEntry`, the `AdoptedEntry` field of the `WKW120_KMDF_BRIDGE` and of `platform`, and the `WK51_KMDF_ADOPTED_ENTRY_*` operations with the rest of the `WK51_*` set.

The cold-pair start path (`wkKmdfStartCold`, the provider lease, the cold arm of `wkDosReadImage`, the `ColdAllocate`/`ColdFree` tail, the offer/acceptance pair and the `WKDPROV.SYS` detector) is removed too, because only WKN51R and WKN6R ever reached it. A cold request after IFSMgr is ready goes to the ordinary loader, and one before is answered `WK_COLD_UNABLE`. The KMDF USB work on 98 and Me held on its own branch must bring its own route, with its own record, if it ever needs a boot-time start.

With no adopted entry, the cold route's native DOS arm has no caller: `wkColdScope` was set only by `wkKmdfColdAdoptedEntry`, and `wkKmdfColdContext` admitted a cold request made before IFSMgr is ready only through `wkKmdfSameRoute(&wkColdScope)`. Only WKN51R and WKN6R ever reached that arm. It is removed as dead code: the `wkColdNative` tracking in the `LoadModule2` hook, `wkColdScope`, `wkKmdfSameRoute`, the DOS arm of `wkKmdfColdContext` and its `proof` path. The cold route keeps its `wkIfsMgrReady()` arm (`WK_COLD_USE_PELDR`); a cold request made before IFSMgr is ready is answered `WK_COLD_UNABLE`, as a non-network request is today. The KMDF USB work on 98 and Me that is held on its own branch rebases on top of this record, and its follow-up must not depend on the removed arm; a boot-time entry, if it ever needs one, comes with a non-NDIS stub and its own record. Section 8.3, leg 6, reads which arm a cold load takes.

### 3.3 Files that move out of `src/ndis`

`src/ndis` goes whole. Three things in it serve WDM or KMDF and move first, with no change of behaviour:

- `ndis/wkn6carrier.c` and `ndis/wkn6carrier.h`, the x64 carrier: used by the WKS600L and WKS600U stubs (`build_x64.py`'s `CARRIER`), WKWDFH (`build_wkwdfh_wdk.py`'s `OWNER`), WKWDFX, WKWDFXG and WKWDFXT (`mk/wkwdfx.mk`, `build_w32.py`'s `wkclaim_carrier`), `kernel/wkcarload.h` and its tests; the include paths that change are those of `kernel/wkcarload.h`, `qa/wkwdfunwind_test.c`, `qa/wkwdfx/wkclaim_win.c`, `qa/setup_kmdf_files_test.py` (which names `ndis/wkn6carrier.c`), `qa/check_wkwdfx_win_compile.py`, `qa/rt_calls_test.py`, `mk/w120.mk` (`wkwdfunwind_test64`, `wks600stub_test`), `mk/wkwdfx.mk`, `build_x64.py`'s `CARRIER`, `build_wkwdfh_wdk.py`'s `OWNER` and `build_w32.py`'s `wkclaim_carrier`. They move to `src/kernel/wkcarrier.c` and `wkcarrier.h`. Their identifiers (`WkN6Carrier*`, `WKN6C_*`) and the registry mark value `WkN6Carrier` stay as they are, so that no behaviour and no on-disk value changes; only comments that call it the NDIS carrier are reworded.
- From `ndis/wkn6lookup.h`, the PE bounds helpers `Wk6ImportSlots` and `Wk6ImportString`, which `WINWDM.386`'s loader uses for every image (`kernel/vxd_loader.c`). They move into a kernel header (`kernel/wkimpwalk.h`); the rest of `wkn6lookup.h` and `include/wkn6imports.h` go.
- `ndis/wkn6chkstk.h`, included by `qa/hmath_test.c` (the MSVC `selftest` group): the part that test needs moves into `qa/hmath_test.c` or a `qa` header.
- From `qa/hostctl_ndis6_win.h` ("Win32 registry and SYSTEM file operations shared by HOSTCTL and WKN6A32"), the helpers kept HOSTCTL code uses: `diskMakeTemp`, `diskMoveNew`, `diskRemove`, `readWholeFile`, `readWholeHandle`, `adoptionQueryValue`, `adoptionSetValue`, `adoptionStubExists`. `install /inf`'s data files (`placeDataFile`), `placeStreamLibrary` (through `dataMakeTemp`, `dataMoveNew` and the `HcFiles` disk table) and the adoption core of `wdm120` and `wdm600` use them. They move to `qa/hostctl_win.h`, included by `qa/hostctl.c` and `qa/hostctl_registry_test.c`; the other eight HOSTCTL NDIS headers hold nothing kept code uses.
- From `installer/wkn51probe.py`, `companion` with `check_carried_size` and the PE writer it needs: `installer/kmdf98.py`'s `provider_image()` imports it to build the cold KMDF 98 provider detector `WKDPROV.SYS` (`build_msvc.py`; placed by `setup_kmdf98.nsh`, checked by `check_release.py` as `KMDF98/WKDPROV.SYS`, loaded by WKW120.VXD's `wkKmdfLoadProviders`). Round 1 moved the writer to `installer/kmdfprobe.py`, repointed `kmdf98.py` and moved the `peldr=True` cases of `qa/wkn51probe_test.py` to `qa/kmdfprobe_test.py`. The writer and its tests were then removed with the detector (section 3.2).

The host-test stand-in header `qa/wkndis_host/ntddk.h`, still used by the kept `hostctl_collect_test`, `wk_diag_table_test` and carrier test rules and by `mk/infconv.mk`, moves to `qa/wdm_host/ntddk.h`; `wk_diag_table_test` goes with `include/wk_diag_table.h` unless a WDM row remains in it (none does at this base).

`kernel/pebind.c` stays; `fileImports`, `WkPbImportNames` and `WkPbVisitImports`, used only by `src/ndis`, go. `kernel/usbd_w7.c` keeps its code; the build case without `WK_HOST`, `WK_VMM` or `WK_W120` that existed for `ndis/wkn6usbd.c` goes if no kept build uses it. `kernel/wkcng.c`'s WDK 7.1 guard, which existed for WKN6, is simplified. Comments in kept files that name NDIS as the reason for a WDM service (`kernel/wdmext.c`, `kernel/wdmmodhook.h`, `kernel/wkcharint.h`, `host/hdma.c`, `host/hmath.asm`, `kernel/vxd_res.c`, `kernel/pebind.h`, `kernel/wkcarload.*`) are reworded; the code is unchanged.

### 3.4 Kept targets that live in network fragments

`mk/ndis.mk` and `mk/wpaprog.mk` hold some kept targets. They move to the fragment that owns their code before the network fragments go:

- `build/pebind_test` (kernel only) and `installer/pe_layout.py`, `qa/peldr_images_test.py` (the W120 PELDR images) to `mk/w120.mk`;
- `qa/vpowerd_check_test.py` (it checks `kernel/wkw120vxd.asm`) to `mk/w120.mk`;
- `qa/check_i386_test.py` (it checks `installer/check_i386.py`, used by `build_kmdf.py` and `build_w32.py`) to `mk/kmdf.mk`, rewritten not to read `mk/wpaport.mk`'s `WPA_CFLAGS`;
- the dependencies of `avstream_bind_test` and `vmm_usbd_test` on `ndis/wkn6lookup.h` repoint to the moved header.
- the carrier tests `qa/wkn6carrier_test.c` (`wkn6carrier_test`, `wkn6carrier_trace_test`, with their `WKN6_CARRIER_CNG` objects) to `mk/w120.mk`, renamed with the carrier (`qa/wkcarrier_test.c`); the `wkn6*` glob of section 2.9 does not take them;

Mixed tests are cut to their WDM cases: `usbd_w7_test` (its WKN6 case goes, `usbd_w7_host_test` stays), `vercap_test`, `vmm_plat31_test`, `vmm_modlib_test`, `vmm_hio_test`, `vmm_pnp_test`, `vmm_pnplife_test`, `vmm_usbd_test`, `avstream_bind_test`, `hbus_remove_test`, `vmm_gate_test`, `wklog_privacy_test`, `wkevlog_test`, `guest_check.c`, `wkw120vxd_test.c` (its further-entry case is retargeted to a non-NDIS module name), `wk600nt_test.c` and `wdm600_test.c` (the `WKN6_DIFF` sections), `pebind_test.c`, `pebind64_test.c`, `wkwdfmod_test.c`, `hostctl_test.c`, `hostctl_registry_test.c`, `hostctl_collect_test.c`, `hostctl_collect_fake.h`, `hostctl_collect_formats.txt`, `install_rollback_test.c` and `install_maintenance_test` (built without `-DWK_NDIS -DWK_WPA`), `setup_desktop_policy_test.py`, `setup_level_policy_test.py`, `setup_levels_test.c`, `setup_storage_test.c`, `setup_launcher_test.c`, `setup_kmdf_policy_test.py`, `program_manager_check.c`, `wkthwait_check.py`, `vxd_export_tables.py`, `kmdf_imports_test.py`, `rt_calls_test.py`, `check_wkwdfx_win_compile.py`, `wdm_level_surface.py`, `xp_surface.py`, the `kmdf9x` rig's N51 staging, `installer/wkw120list.py`'s self-test fixture `wkw120list-ndis.txt` (retargeted: it tests the further-entry mechanism, not NDIS), `tests/test-check-nsis.py`, `tests/test-collect-rc.py`, `qa/wkw120_vxd_control_test.py` (its `-DWK_N51_VXD` case), `qa/hostctl_events.h` (the `WK_EVLOG_WKN5` and `WK_EVLOG_WKN6` names), `qa/install_host/shim.h` (`WkRemoveNdis6Levels`, `WkGroup`'s `wpa` argument), `qa/nsis_option_test.py` (the `NDIS620_TRANSACTION_ONLY` guard), `qa/hostctl_collect_formats_test.py` (the `ndis` folder), `qa/hostctl_collect_win.c` and `qa/hostctl_collect.c` (their `wpa/prog` and `wkn51path.h` includes), `qa/wdxp_step13_manifest.py` (`wkndis.sys`), `qa/kmdf9x/kmdf9x_stage.py` and `qa/kmdf9x/guest/KM9LEG.BAT` (their WKN51 staging). `pldrprobe.c` and `pldrprobe_img.c` (`WKPRBIMP`, which imports `ndis.sys!WkProbeNdisName` as a sample) and `build_msvc.py`'s `prbimp-ndis` are retargeted to a non-NDIS module name.

## 4. Points that are not pure NDIS

### 4.1 RDCCNG.SYS

`RDCCNG.SYS` is the kernel CNG stand-in of record 0116, opened by WDMHOST and the VMM backend's loader for `cng.sys` imports (`host/hload.c`, `kernel/vxd_pnp.c`, `kernel/vxd_modlib.h`, `kernel/wkalias.h`). It is built in the class group, but only the NDIS 6.20 path installs it (`setup_ndis620_cng.nsh`, `bld.mk`'s `NDIS_PACKAGE`).

Decided (maintainers, question 1): option A.

- **A (decided):** it is a WDM-side stand-in, like the names first added for network drivers, and stays: its source, build, allow list, loader alias and converter row stay, and Setup installs it with the WDM 6.00 level on the systems where the NDIS 6.20 path placed it (Windows 95 and NT 4.0), from the part of `setup_ndis620_cng.nsh` that places and removes it, moved into the WDM 6.00 installer code.
- **B (not taken):** it leaves with networking, since no shipped driver of the kit needed it but NDIS 6.20 miniports.

Fresh Explorer Setup places and flushes the companion before writing the WDM 6.00 setting or publishing the uninstall entry. Placement failure keeps the pending kit and companion receipts for a retry. After placement, failures copying or flushing the recovered NT4 host image, launching HOSTCTL host register, verifying WDMHOST, or writing the Windows 95 StaticVxD registration enter base rollback. On a fresh install, rollback removes the companion before deleting the pending receipt and kit files. If companion removal fails, Setup retains the receipt and kit files for repair. A repair run retains the companion and pending receipt when base registration fails. The host source check holds placement and its error exit ahead of the level and uninstall writes and checks the affected rollback branches.

Setup reserves RDCCNG.TMP beside RDCCNG.STG and flushes its name and
payload identity in the stage receipt before creating the scratch file.
It copies without replacing an existing file. After checking and flushing
the complete copy, Setup moves it to RDCCNG.STG. Retry, removal and
Uninstall verify the scratch named in the receipt under an exclusive
handle. They accept an empty file, a file matching the recorded size and
SHA-256, or a byte-for-byte prefix of the packaged payload with the same
receipt identity. On NT, Setup deletes through that handle. On Windows
95, Setup seeks to zero and truncates the verified file with
`SetEndOfFile` before closing the handle. It then reopens the name
exclusively and checks that the file is still zero length immediately
before closing the second handle and deleting by name. A nonempty
replacement seen by that check is preserved. The name can still change
between the second close and the delete on Windows 95. Setup logs and
shows the path and stops when verification or removal fails.
Earlier receipts naming temporary files use the same checks. Receipts
without a basename give Setup no authority over extraction scratch files.

Setup can resume a complete RDCCNG.NEW from an older receipt. If that file
is incomplete or belongs to someone else, Setup keeps it and uses the new
stage path. After Uninstall, fresh Windows 95 Setup can reuse the kit
folder when RDCCNG.NEW is its only entry. The file stays in place. Retry after a failed
final flush completes the flush before publishing the new level. Host
tests exercise these retries and check the exits from failed base
registration.

### 4.2 Info and the network rows

At this base Info (`gui/gui.c`'s driver information page) shows no network row; the network rows are the levels page header's "NDIS ..." half and HOSTCTL's collector section, both removed here. The lane adding Info on every system adds network rows; those rows go there, through main, and this record's code removes any that reach v1.4 first.

### 4.3 The components page

After the removal, the components page of Explorer Setup holds only "KMDF framework (optional)" (the WDM 1.20 section is hidden). Setup goes straight to the WDM level options:

- **Decided (maintainers, question 2):** the page order is welcome, levels page, KMDF route page, KMDF licence page (as now, only for Microsoft's 1.9), install, finish. The components page is dropped; the levels page carries one more check box, "KMDF framework (optional)", below the level groups, which selects `SecKmdf` as the components page did, with the same defaults and switches (`/KMDF=`).
- The NT 3.x wizard drops its "Choose components" page in the same way: its WDM 1.20 approximate box moves to the levels page.
- The welcome text loses "and network adapters": "Choose support for WDM drivers on this computer." This and the check box label are approved as drafted (maintainers, question 2).

### 4.4 Shared Setup helpers

`Ndis620ReadValue`, `Ndis620QueryDWORD` and `Ndis620QueryStr` serve the WDM levels too and are renamed `KitReadValue`, `KitQueryDWORD`, `KitQueryStr`; `N51REPORTKEY` (`System\CurrentControlSet\Control\WdmKit`, the `WdmApproximate` key) is renamed `WDMREPORTKEY`, its value names unchanged, and its `Ndis51ReportVersion` value goes. `PlaceSystemUsbd` and `RemoveUsbdScratch` lose their NDIS callers (`check_nsis.py`'s count of four `PlaceSystemUsbd` calls becomes two). The functions that handle both kinds (`ReadLevelSwitches`, `InvalidLevels`, `ResolveLevels`, `LevelAvailability`, `TargetPage`, `TargetLeave`, the four level macros, `PreflightWindows7`, `SaveMaintenanceLevels`, `RemoveDeselectedComponents`, `ApplyLevelComponents`, `ApplyFullDefaults`, `PlanNativeAddon`, `FinishNativeAddon`, `.onInit`, `.onInstSuccess`, `.onInstFailed`, `ReadMaintenance`, `RemoveKitRecords`, `ReadDesktopReceipt`, `RestoreDesktopReceiptMarks`, `CheckRegistry9x`, `CheckWdm95Choice`, the registry durability section) keep their WDM and KMDF halves unchanged.

## 5. The INF Converter

### 5.1 What it does afterwards

A network INF is converted as any other INF, for its WDM parts:

- On Windows 95, 98 and Me, the device's loader is the WDM loader, as for every class: `*ntkern` and `NTMPDriver` (`*WDMKIT` on Windows 95), and the INF's `Class` and `ClassGuid` lines are kept as written. No `*ndis` DeviceVxDs line, no `Ndi` hook, no `Ndi\DeviceID`, no Ethernet `Ndi\Interfaces`, no LowerRange row is written.
- On NT 3.x and 4.0 the steps are the generic `HOSTCTL install` step; no NDIS step.
- Every import is classified by the generic resolver (`classify` in `qa/infconv/infconv_core.c`): a name the package itself exports is native; on a running NT system a name the system's own module exports is native; otherwise the catalog row decides, and a name no provider gives is missing. An `ndis.sys` import is therefore missing wherever the system does not export it, and native where the system's own `ndis.sys` does (98 FE to XP, from `scripts/imports/systems/*/ndis.exp`). There is no refusal: the conversion runs, writes its output and lists the missing names in "Missing functions:", with exit code 1, as for any missing import.
- `ndis.sys` stays a covered module for all eleven profiles in the catalog. On a running NT 4.0 system, the converter classifies imports against the system's own `ndis.sys` exports. When the resolver falls back to the catalog for NT 3.x, NT 4.0 or Windows 95, the profiles have no `ndis.exp`, so unresolved imports are classified as missing. `cng.sys` stays covered on the profiles where `RDCCNG.SYS` serves it (Windows 95 and NT 4.0, question 1), its rows becoming WINWDM-supplied cells there instead of the network option code G; elsewhere its imports read as they do today.
- The option codes of WINWDM's network layers go: of `OVCDXASKBGUHQ` the codes O, V, C and K stay; D, X, A, S, B, G, U, H and Q go. A kernel or HAL name that only an NDIS layer gave (an `A` or `S` cell) falls to the cell beneath it or to missing.
- A converted network INF is not expected to give a working network adapter. On Windows 95, 98 and Me a Class=Net INF goes through NETDI's class installer, and output that keeps `Class=Net` with no `Ndi` keys may fail to install or install without working; on every system nothing of the kit serves the NDIS names the driver imports. The converter says so in its report for a Class=Net INF, in one line approved by the maintainers as drafted: "Network drivers: rdc-winwdm has no NDIS layer; this conversion covers the WDM parts only and the adapter is not expected to work.", and `docs/using/inf-converter.md` says the same.

### 5.2 What goes from the converter

- The rules W24, W25, W28, W29 and the route C pseudo-rule "WKN6"; rule I9; the network parts of W6 (Net to directory 11 on 98 SE and Me), W7 (the `wkn6` terms), W9 (the `*ndis` loader, `Ndi\DeviceID`, Ethernet, LowerRange, the route B hook), W9a (`Class=System`, `ClassGuid`, the `Ndi` drop on 95), W10's W29 hook, W12's NDIS keyword text, W14's `wkn6_keeps_kmdf` exception, W16's NDIS steps, its NDIS 5.1 registration scan and its `ndis51 adopt` note, W19's `Ndi\params` reservation, W21's two NDIS 6 refusals, W23's route B reserved names and `wkn6_probe`.
- The vendor wireless special case of W22 (`intel_page_files`, which drops Intel's `CopyFiles_NCPA32` on 98 SE and Me for route B, and its SourceDisksFiles pruning) goes with route B. The 9x drop of `netvwifibus.inf`'s Include and Needs under W7 is a fact about the system INFs of Windows 9x, not an NDIS route, and stays.
- Every network refusal: `w25_refuse`, `ndis6_intent`'s "NDIS 5 / NDIS 6" refusals, `w25_kept`'s, the two "NDIS 6 converted INF exceeds the SETUPX ..." refusals, every `wkn6_refuse` caller, the `/WKN6` target refusal and "WKN6 requires a network INF". The generic refusal "W9 no name for the loader section" stays.
- The `/WKN6` switch, its usage line, the "Bind through the WKN6 loader" box of the window (`qa/infconv/infconv.c`), `InfConvIO.driver` and `InfConvIO.image_user` (`infconv_core.h`, `infconv_win.c`'s `driver_file`, `service_image`, `image_user`). `module_file` and `exports` stay.
- In `installer/mkdrvnames.py`: the WKN6, ADOPT and WKN51 inputs (the CNG input stays, for `RDCCNG.SYS`, question 1), the WKN51 condition parser, `ndis_route_c`, the 98 FE `ndis50` supplements, the WKN6 tables (`InfWdm600Names`, `InfWkn6*`, `InfWkn6NdisForwards`, `InfWkn6Native`), the D, X, A, S, B, G, U, H and Q cells and the legend; `qa/infconv/drvnames.h` is regenerated. `InfWin95Conditions` stays. `mk/infconv.mk`'s inputs lose `ndis51-new.csv` and every `ndis/*` file, and the `kernel/wdmrtl.c`, `kernel/wdmsvc.c`, `kernel/wdmext.c` and `w120/wk600nt.c` inputs that fed only the WKN6 tables; `WKN6_DIFF_TESTS` and `check-infconv-w25-alter` go.
- `infconv_core.c` loses its includes of `qa/hostctl_ndis6_names.h` and `include/wkn6imports.h`; `pe_imports` calls `pe_imports_compatible` for every image instead of `Wk6ClassifyRawImports`.

### 5.3 What stays of the converter

The generic W1 to W5, W8, W10, W11 (its reason reworded: it drops keywords Windows before Vista does not know), W13, W15, W17 to W20, W22's generic drops, W23's DOS device names, W26, W27, P7, `sha_hex`, the KMDF `wdfldr.sys` entry, `classify`, `pe_imports_compatible`, the `exports` callback, `settle_9x`'s generic part.

### 5.4 Converter tests

The network cases of `qa/infconv_test.c` go (`wireless_9x`, `registration_51`, `ndis51_override_imports`, `adoption_*`, `ndis6_setupx_limits`, every `wkn6_*`, `route_b_4965_*`, `image_nt_form`, `kept_fixture`, `ndis5_w25_refusals`, `ndis5_9x`, `ndi_defaults_9x`, `firmware_alias`, `raw_ndis_imports`, `loader_caps`, `chkstk_miniport_imports`); the cases that used a Class=Net fixture for a generic rule (`rewriting`, `imports`, `athr_import_names`, `virtual_wifi_9x`, the `pci_aspm` group and `include_needs_matrix`, `names_83_9x`, `w23_registry`, `devices_large_9x`, `empty_and_page_lists_9x`, the `S9_INF` fixture) keep their generic expectations with the WDM loader. A new case converts one Class=Net INF whose image imports `ndis.sys` names, for 98 SE and for NT 4.0, and expects the WDM loader lines, no `Ndi` line, the `ndis.sys` names under "Missing functions:" as `I8 missing`, and exit code 1.

## 6. The path from v1.3 to v1.4

No migration code is written. The path is the one the kits already give:

- v1.4 Explorer Setup refuses to install over v1.2 and v1.3. `ReadMaintenance` (`installer/desktop.nsi`, run from `.onInit` before any change, under `/S` too) reads the kit's uninstall record (`Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKit`); a record whose `DisplayVersion` is not this Setup's version is refused with "Setup could not identify this as a supported installation of RDC WinWDM. Use its original uninstaller before running Setup again." and exit code 2. Record 0153 raises `KIT_VERSION` to 1.4, which brings this refusal into effect for v1.3; the per-level Setups of record 0153 are the same `desktop.nsi`. The adoption of a pre-v1.2 kit that has no `DisplayVersion` (`AdoptLegacyKit`, on systems with their own WDM, in `$WINDIR\WINWDM`) stays as it is: v1.1-pre had no network parts. The NT 3.x wizard refuses the same way (`WkUnsupportedKit`, `KIT.VER`, before it parses switches, quiet runs included).
- One check is added, not migration code: v1.4 Setup also refuses, with the same message and exit code 2, when the v1.3 XP and Server 2003 child's own record `Software\Microsoft\Windows\CurrentVersion\Uninstall\WdmKitNdis620` exists. The v1.3 main uninstaller removes the child first and keeps the whole kit if that fails, so the record is normally gone; the check stops a fresh v1.4 install beside a child record that outlived the main kit, which v1.4 could not remove. The NT 3.x wizard has no such child.
- The v1.3 uninstaller removes v1.3's NDIS layers, the supplicant and the WPA and NDIS 6.20 child with the rest of the kit.
- So the user removes v1.3 in Add or Remove Programs (or with its NT 3.x uninstaller), restarts, and installs v1.4. A machine on which v1.4 is installed holds no NDIS or WPA file, record or adoption of this kit; this is why the v1.4 uninstaller carries no NDIS step and why `CheckNdis9xRemoval` goes.
- An installed rdc-usb-windows (section 10): its files in `System32\drivers`, its Windows 95 devnodes (`DevLoader` `*WDMKIT`) and its own install record are not the kit's and are left by the v1.3 uninstaller. On Windows 95 the uninstaller takes the `WDMKIT` key's `StaticVxD` and `WINWDM.386`, so the devnodes have no loader until v1.4 is installed, which writes them back. On NT 3.1 to 4.0 the uninstaller removes the `WDMHOST` service when the kit made it (`HostService` 1, through `HOSTCTL host unregister`), which can take the `Drivers\<NAME>` keys with it, and it removes the wave and MIDI registrations. So the documents tell the user, after installing v1.4, to run rdc-usb-windows's installer again (which writes its keys again) and `HOSTCTL wave install` and `HOSTCTL midi install` again where they used them. Section 8.3, leg 7, reads what survives.

The documents say this in `docs/using/install.md` (a section "Moving from v1.3"), `docs/using/release-notes.md` (a v1.4 section) and `installer/DISK.TXT`. They also say that a user who needs network adapters on these systems keeps v1.3, or uses the systems' own NDIS drivers.

## 7. Base and order

The order was revised to reflect the rounds as run. The review rounds covered the revision.

1. Move the shared code and targets of sections 3.3 and 3.4. Run the
   section 8.1 gate with `src/ndis` and `src/wpa` moved away and the
   network-only HOSTCTL headers hidden.
2. Cut the INF Converter to the generic WDM rules of section 5.
3. Cut the kernel, driver host, WKW120 and HOSTCTL as described in
   sections 2 and 3. Delete `src/ndis`, `src/wpa`, their build rules,
   import lists and tests.
4. Cut Explorer Setup, the NT 3.x wizard, release packaging and checks
   on top of record 0153's per-system layout. Remove the network and
   supplicant payload rows, the child installer and the WPA folders.
5. Update the documents and roadmap as described in section 9.

## 8. Tests

### 8.1 Host and build, every round

- make check from `src`, with the build host's overlay that skips the windowed NSIS tests; every test kept, none skipped but those the overlay names.
- `src/installer/build_msvc.py` for every group but `selftest`, `build_w32.py`, `build_x64.py`, `build_kmdf.py`, `build_wkwdfh_wdk.py` and `build_gui.py` (Open Watcom), on the Windows build host: everything kept still compiles and links, warnings as errors.
- `scripts/check-imports.py` (`imports`, `imports-package`), `scripts/check-text.py`, `scripts/check-lists.py` with the fragments gathered, `installer/check_nsis.py`, `installer/check_release.py` with their self-tests.
- A search of the tree for `ndis/`, `wpa/`, `WITH_NDIS`, `WITH_WPA`, `WK_NDIS`, `WK_WPA`, `WKN51`, `WKN6`, `WKNDIS`, `RDCN51P`, `NdisMaxLevel`, `/NDIS`, `/WPA`, `Wireless networks`, `Adopt network adapters` finds only the history documents of section 9, the comments that say networking was removed, `releases/`, and the guards below.
- **HOSTCTL removal inventory exceptions:** The WDM adoption descriptors in `src/qa/hostctl_lib.h` recognize `WKN51.SYS`, `WKN51U.SYS` and `WKN51K.SYS` and check `WkNdis51OriginalImagePath` and `WkNdis51Image` to refuse conflicts with legacy adoption. The stub-name reservation scans in `src/qa/hostctl.c` read `WkNdis51StubCopy` so a WDM operation does not reuse a name still claimed by a legacy service.
- The new converter case of section 5.4.
- After round 1, once: `src/ndis` and `src/wpa` renamed away and the HOSTCTL NDIS headers hidden, then make check, `build_msvc.py`, `build_w32.py`, `build_x64.py` and `build_kmdf.py` must pass for every kept target; anything that fails names a coupling round 1 missed.

### 8.2 One windowed NSIS policy run

The windowed NSIS policy tests (`setup_desktop_policy_test`, `setup_level_policy_test`, `setup_kmdf_policy_test`), which open Setup windows, are run once, at the end, on the build host, with the maintainers' approval of a windowed run.

### 8.3 Guest readings (emulator)

On the final kit, one per system: Windows 95, 98 First Edition (where Setup runs), 98 Second Edition, Me, NT 3.51, NT 4.0, 2000, XP x86, Server 2003 x86, XP x64 or Server 2003 x64, on QEMU:

1. Setup shows only the WDM level options and the KMDF choice (screens captured), installs with its defaults, the system restarts, and Info and `HOSTCTL` report the WDM level and the KMDF framework as before.
2. The uninstaller removes the kit cleanly: no file of the kit is left in the Windows folder, no `WdmKit` record remains, the system restarts.
3. The INF Converter converts one non-network INF (the QEMU audio INF of the kit's tests) with no missing function, and its output installs.
4. On one system (98 Second Edition), the converter converts one network INF (the RTL8111F NDIS 5 INF of the earlier readings) and lists its `ndis.sys` imports that the system lacks as missing, with exit code 1 and no refusal; installing the output is tried and what Windows does is recorded (section 5.1 expects no working adapter). On NT 4.0 the converter classifies the same INF's 48 `ndis.sys` imports against the system's own `ndis.sys` exports, as in section 5.1. It classifies 43 imports as native and lists the five NDIS 5 additions as missing (`NdisAllocateMemoryWithTag`, `NdisAllocatePacketPoolEx`, `NdisMInitializeScatterGatherDma`, `NdisMDeregisterDevice` and `NdisMRegisterDevice`). Conversion exits with code 1 and no refusal.
5. On Windows 95 and NT 4.0, the WDM 6.00 level places `RDCCNG.SYS` and its record, and the uninstaller removes them (section 4.1). This leg replaces the `qa/setuprig` job that was the only guest check of `RDCCNG.SYS` placement.
6. On Windows 98 Second Edition and Me, a KMDF driver loads through the cold KMDF route with the adopted entry removed (section 3.2): the kit's KMDF test driver starts and its device works, which proves the `WK_COLD_USE_PELDR` arm. With an E9-enabled PnP fixture, the guest judge requires `KMDFT PNP SUMMARY` with a positive pass count and `fail=0`. Then cold boot with the device present and read the WKW120 log lines so that which arm each cold request took (and any `WK_COLD_UNABLE` before IFSMgr is ready) is known, not assumed. The owed KMDF readings of section 9 are tied to this leg.
7. On one system with v1.3 and rdc-usb-windows 0.1.8.0 installed, v1.4 Setup refuses with exit code 2 and the message of section 6; after v1.3's uninstaller and a restart, v1.4 installs; what of rdc-usb-windows survived is recorded, and after its installer is run again its USB disk arrives. The same refusal is read with only a `WdmKitNdis620` record present.

### 8.4 rdc-usb-windows and the function drivers on the v1.4 kit (emulator)

Section 10 is a requirement of this record: rdc-usb-windows and rdc-usb-function-drivers keep working with v1.4. On the final v1.4 kit, rdc-usb-windows's 0.1.8.0 package (which carries the function drivers' 0.1.8.0 images) is installed on top of rdc-winwdm v1.4, through rdc-usb-windows's own rigs, unchanged:

1. Windows 95 OSR2: v1.4 Setup, then rdc-usb-windows's installer, which finds rdc-winwdm by section 10's marker and installs its Windows 95 package; after the restart a USB disk arrives (a drive letter, a file read back) and a HID device arrives (input read), through `WINWDM.386` (rigs `tests/guests/winwdm`, `winwdm-usbd`, `installer`).
2. NT 4.0 and NT 3.51: v1.4 Setup, then rdc-usb-windows's installer, which writes the hosted drivers' keys under `Services\WDMHOST\Drivers\<NAME>`; after the restart (or `HOSTCTL start` with a stopped demand-start host) a USB disk and a HID device arrive, `HOSTCTL tree` lists them, and `HOSTCTL eject 0` and `HOSTCTL restart 0` remove and re-add the disk (rigs `ntwdm`, `installer`, `startprog`).
3. NT 4.0: `HOSTCTL wave install` and `HOSTCTL midi install` succeed and a WinMM program opens the hosted wave device (rig `winwdm`). If the rdc-usb-windows build for its record 0267 is available, also read one native-NDIS open of a hosted device on NT 4.0. Otherwise record that reading as owed.
4. Windows 98 Second Edition and Me: v1.4 Setup with the WDM 1.20 supplement (WKW120), then rdc-usb-windows's installer; after the restart a USB disk and a HID device arrive (rigs `x98os`, `installer`).
5. The other rigs that use rdc-winwdm (`split211`, `startprog`, `x98os`, `s5-handback`, `cmrig`) are run where main's selective rerun rule finds a loaded file of theirs changed by this record; `WINWDM.386`, `WDMHOST.SYS`, `HOSTCTL.EXE`, `WKW120.SYS` and `WKW120.VXD` all change here, so the Windows 95, NT and 98 Second Edition and Me legs of those rigs are run.

The function drivers' build check (section 10, item 6) is run against the v1.4 tree on the build host: `scripts/build-msfe.ps1` and `scripts/build-srfe.ps1` of rdc-usb-function-drivers 0.1.8.0, pointed at this tree, pass their `WINWDM.386` import checks.

## 9. Documents

- **Removed (network only):** `docs/using/ndis.md`, `docs/using/wireless.md`, `docs/using/guides/ethernet-rtl8111f-98se.md`, `wifi-intel4965-me.md`, `wifi-usb-me.md`, `wifi-usb-xp.md`, and the images only they use (`docs/images/usage/4965-me-*`, `rtl8111f-98se-*`, `rtl8111f-me-*`, `wifi-usb-me-*`). The KMDF text of `ndis.md` (the own pair, `/KMDF=`, `/REMOVE-KMDF`, the amd64 payload, the carrier removal, "KMDF 1.11 drivers on Windows 2000, XP and Server 2003") moves to `docs/using/install.md` and a KMDF page first; every link to the removed pages is repointed or dropped.
- **Edited:** `README.md` (scope, supported, limitations, support matrix, package, layout, links, the architecture paragraph), `AGENTS.md` (section 9.1), `docs/README.md`, `docs/architecture.md` (section 5 "The NDIS layer" removed; the rest cut to WDM and KMDF) and `docs/architecture.svg` (redrawn without the NDIS and supplicant boxes), `docs/build.md`, `docs/using/install.md`, `scope.md`, `package.md`, `maximum-level.md` ("What it does to NDIS" removed), `approximate-apis.md` (the NDIS 5.1 and NDIS 6.20 sections removed; title "Approximate WDM names"), `inf-converter.md` (section 5), `log-collect.md`, `wdm-driver-host.md`, `wdmhost-keys.md` (`NdisMaxLevel`), `win3x-driver-host.md`, `kmdf-98-own-route.md`, `source-interface.md`, `guides/README.md`, `guides/setup.md`, `release-notes.md` (a v1.4 section; the v1.3 section stays as history), `docs/using/known-limitations.md`, `docs/testing/untested-later-release.md` (the NDIS readings owed go), `docs/legal-provenance.md` ("The supplicant" and "NDIS" kept as the record of what came in, each with a line that it was removed in v1.4; `licenses/wpa_supplicant.txt` removed), `docs/references/README.md` (a note), `installer/DISK.TXT`. Screens that show network options (`install-95-02-components.png`, `install-95-03-levels.png`, `install-95-06-start-menu.png`, `setup-*-components.png`, `setup-*-levels.png`, `infconv-xp-x64.png`) are retaken from the guest readings of section 8.3, or their references dropped until then.
- **Issues:** each network or supplicant issue keeps its file and history; its state line gains "removed with networking in v1.4" and `docs/issues/README.md` says the same: 0002, 0006, 0007, 0008, 0010, 0011, 0013, 0014, 0015, 0016, 0018, 0019, 0020, 0021, 0022, 0023, 0024, 0026, 0027. Issues 0009 (the module list reader, a kernel fix), 0028 and 0029 (converter fixes that hold for every class), 0030 and the rest stay as they are. The known limitations of networking leave `known-limitations.md`; its issues list follows the issue states (0002 is split from 0003 and 0004 there).
- **Design records:** kept as history. The network and supplicant records (0002, 0030, 0036, 0043, 0044, 0061, 0069, 0070, 0075, 0076, 0078, 0080, 0082, 0085, 0089, 0091, 0110, 0112 to 0115, 0117 to 0122, 0125, 0126, 0128 to 0130, 0133 to 0136, 0138, 0141 to 0144, 0148 to 0152, 0155, 0156, 0157, 0158, 0160 to 0163, 0165, those present in the tree) get status "replaced by 0172" in the index, and their status line gains one sentence saying so; 0156 and 0163, which have no index row, get one. The mixed records (0031, 0038, 0071, 0104, 0111, 0116, 0123, 0124, 0137, 0145, 0159) get one sentence naming the parts this record replaces. The index gains this record.
- **Test records:** kept as they are; `docs/testing/README.md` gains a head note that the NDIS and supplicant records are the history of v1.3 and earlier.
- **Roadmap:** the NDIS and supplicant tasks move to "Superseded" as `- [~] N.M` with one line ("removed with networking, record 0172"), keeping their numbers so that `scripts/check-lists.py` finds no gap; this includes the fragment tasks 6.36, 6.37, 6.37-R and 7.16, and the unnumbered bullet on `src/ndis/wkndwpa.c`. The ticked-tasks sentence of `docs/roadmap.md` is updated by `check-lists.py --fix`. The KMDF tasks of phase 6 (6.15, 6.16, 6.17, 6.19, 6.20, 6.32, 6.35 and their readings) keep their KMDF parts; where a task's subject is a KMDF NDIS driver it is superseded too, and its KMDF reading, where one is still owed, is moved to a plain KMDF task (maintainers, question 4). The open NDIS and supplicant questions (356, 398, 399, 475, 573, 718, 987, and those of the fragments) are answered "removed with networking". The maintainers' decision of this record is added under "Decided"; the earlier decision lines are not changed (`AGENTS.md`, "Maintainers decide"), and the new line says which ones it supersedes. The v1.4 scope of `docs/roadmap-release-2.md` is changed by the same decision.
- **Fragments:** `fragments/conv51`, `conv9x`, `n6easy`, `n6proc`, `pscst`, `rt8111n6`, `sg98fe`, `t2ub98fix`, `ws03x86`, `x64conv` are gathered as superseded (their task numbers kept as `[~]`); the network note of `convinst` goes; `n6crt` stays.
- `releases/` is not touched: the v1.2 and v1.3 entries and kits stay as what those releases held.

### 9.1 AGENTS.md

The **NDIS:** scope bullet records maintainers' decisions and is not reworded; a sentence after it records this decision (maintainers: "rdc-winwdm keeps only its WDM and KMDF abilities") and says that the NDIS work and the supplicant were removed in v1.4, their records kept as history. The layout rows of `src/ndis` and `src/wpa`, `ndis.mk` and `wpa.mk` in the `src/mk` row, the status lines on the NDIS host and the record 0044 readings, the "route C's resolver" among the stand-in loaders, the MinGW-w64 sentence (it stays for the NSIS stub and the DDK declarations only), the `EXCEPTIONS` count (twenty-five becomes sixteen, the supplicant clause removed), "and do not take the place of a system's NDIS" are edited to match the tree.

## 10. What rdc-usb-windows and the function drivers rely on

Requirement (maintainers, as given through the coordinator: rdc-usb-windows and the function drivers must still work with rdc-winwdm v1.4). Read from rdc-usb-windows 0.1.8.0 (`src/installer/rdcu_inst_nt*.c`, `rdcu_inst_wwdm*.c`, `rdcu_inst_wpa.c`, its records 0053, 0054, 0057, 0066, 0097, and its rigs) and rdc-usb-function-drivers 0.1.8.0 (`scripts/build-msfe.ps1`, `build-srfe.ps1`, `build-hidclass.ps1`, `scripts/imports/winwdm-surface.exports`). Each dependency, and how it is kept:

1. **The hosted drivers' keys on NT 3.1 to 4.0.** `WDMHOST.SYS` hosts rdc-usb-windows's drivers through `Services\WDMHOST\Drivers\<NAME>`, in the form `docs/using/wdmhost-keys.md` describes: `ImagePath` (`\SystemRoot\System32\drivers\<image>`), `HardwareIds`, no `Start`, and for each id `AddReg\<ID>` (each `\` written `#`) with `Driver`, `Hardware`, `Interfaces\<reference>`, `Function`, `Class` and `ClassGuid`. rdc-usb-windows's installer writes these keys itself, as `HOSTCTL install /inf` writes them, and copies HOSTCTL's INF reading (`infLoad`, `infSection`, `infExpand`, `infFields`, `infValue`, `infAddReg`, `infInstall`, `infModels`, `infFunction`, `infIds`, `importId`, and the limits of 256 characters a field, 1024 a value and 4096 lines an INF). **Kept exactly:** the key layout, the host's reading of it (`host/hpnp.c`, `host/hload.c` outside the NDIS parts of section 2.1), `HOSTCTL install` with `/inf` (and several `/inf` options), its boot forms, and the INF reading functions and limits are not changed by this record; only `supplyNetCfgInstanceId`, which acts on Net-class devices alone, goes. `docs/using/wdmhost-keys.md` loses only its `NdisMaxLevel` row.
2. **HOSTCTL commands rdc-usb-windows names or its rigs run.** `HOSTCTL wave install`, `HOSTCTL midi install` (named by its installer's summary, record 0097), `HOSTCTL start`, `HOSTCTL install`, `HOSTCTL boot`, `HOSTCTL host register`, `HOSTCTL tree`, `HOSTCTL eject`, `HOSTCTL restart`, `HOSTCTL log`. **Kept:** every one, with its arguments, output and exit codes; this record removes only `ndis95`, `ndis51`, `ndis6`, `maxlevel ndis` and the collector's network section (section 2.6). The host's start and stop (`HOSTCTL start`, "already running" taken as done) are unchanged.
3. **Finding rdc-winwdm (rdc-usb-windows record 0054, `rdcu_inst_wwdm.c`).** On Windows 95 it reads `HKLM\System\CurrentControlSet\Services\VxD\WDMKIT`, value `StaticVxD`, a REG_SZ drive path to `WINWDM.386`, and checks that the file is there. On NT 3.1 to 4.0 it reads `HKLM\System\CurrentControlSet\Services\WDMHOST`: `Start` a REG_DWORD of 0 to 3, and the file `ImagePath` names (`System32\drivers\WDMHOST.SYS` when there is none) present. **Kept:** v1.4 Setup and the NT 3.x wizard write both exactly as v1.3 did; the `WDMKIT` key's other values that this record removes (`NdisMaxLevel` and the NDIS layer's values) are not read by it.
4. **Windows 95: `WINWDM.386` loads rdc-usb-windows's drivers** by the devnode's `DevLoader` `*WDMKIT` and `NTMPDriver` (its record 0053), and WKW120 serves the WDM 1.20 names. **Kept:** the VMM backend's loader, its `*WDMKIT` devloader, the stage-2 export tables and WKW120 lose only the NDIS rows and hooks of sections 2.1 and 2.4; the `ntpnp.sys` row of `loaderModules[]` stays.
5. **Windows 98 and Me:** rdc-usb-windows's drivers run on the system's own NTKERN and, where needed, the WDM 1.20 supplement (`WKW120.SYS`, `WKW120.VXD`). **Kept:** section 3.2.
6. **The function drivers' build reads this tree.** `scripts/build-msfe.ps1` (and `build-srfe.ps1` the same way) checks the storage image's x86 imports against `docs/testing/wdm-10-surface/coverage.csv` (the "WINWDM.386 stage 2" column), the export entries `{ "<name>", ...}` of `src/kernel/vxd_sched.c`, the `{ "ZwLoadDriver", (PVOID)zwLoadDriver }` entry of `src/kernel/vxd_wdm.c`, the `{ "RtlUnwind", (PVOID)WkRtlUnwind }` entry of `WkSehExports[]` in `src/kernel/vxd_sehx.c`, and in `src/kernel/vxd_loader.c` that `stage2Exports[]` holds `WkSehExports` and is passed to `WkLoaderLookupTables` or `WkLoaderLookupWdm`. **Kept:** these files keep their paths and those entries in the same textual form; `coverage.csv` is a history record and is not changed. `WkSchedNdisMilliseconds`, which goes from `vxd_sched.c`, is not an export entry.
7. **The WDM 1.0 surface both loaders give** (`winwdm-surface.exports`, the function drivers' list from `coverage.csv`): every row stays supplied; nothing in sections 2 and 3 removes a WDM export.
8. **The kit's folders.** rdc-usb-windows 0.1.8.0 tells the user to use the kit's `DESKTOP` and `NT3` folders (`setup_folder()` in `rdcu_inst_wwdm.c`) and to run `HOSTCTL` "in the rdc-winwdm kit's HOST folder". Record 0153 renames these folders (`95`, `98-me`, `nt3-4`, `nt-x86`, `nt-x64`); that change, and the follow-up of rdc-usb-windows's text it brings, are record 0153's, and that record lists the follow-up so that neither record drops it.

9. **rdc-usb-windows's native-NDIS USB4 networking on NT 3.1 to 4.0 (its record 0267).** A native NDIS miniport opens rdcucm's hosted device `\Device\RdcuCmNet<n>` with `IoGetDeviceObjectPointer` and sends an internal IOCTL. v1.4 keeps named `IoCreateDevice` through WDMHOST (`WhIoCreateDevice` creates real named NT devices), dispatch of `IRP_MJ_CREATE` and `IRP_MJ_INTERNAL_DEVICE_CONTROL` from a non-hosted caller to the hosted driver, and the guarantee that the host does not unload the hosted driver while a native caller holds a reference to its device, which `WhAdoptDevice` gives. **Kept:** no round changes `WhIoCreateDevice`, the hosted dispatch or the unload rundown. The only change in `host/hbus.c` drops the NDIS layer's delete token around `IoDeleteDevice`. On Windows 95 that route uses a mailbox VxD of rdc-usb-windows's own, so it needs no new service of `WINWDM.386`.

Losses that are rdc-usb-windows's and the function drivers' follow-ups, not work of this record (rdc-winwdm keeps no NDIS for them):

- The v1.3 hosted-NDIS route for rdc-usb-windows's USB4 networking on Windows 95 and NT 3.1 to 4.0 (`rdcunet.sys`, `rdcunetw.inf`, the installer option `WWO_USB4NET`) runs on this kit's NDIS hosts (`WKNDIS3.SYS`, `WKNDIS31.SYS`, `WKNDIS95.SYS`); rdc-usb-windows drops it on its side.
- rdc-usb-windows's WPA supplicant plan line (`rdcu_inst_wpa.c`, "WPA supplicant (rdc-winwdm): ... offered by rdc-winwdm's setup") goes on its side.
- The function drivers' USB tethering NDIS 5 miniport's route on rdc-winwdm's NDIS 5 host (`scripts/build-tnet.ps1`, `rdcutnet`) has no host on Windows 95 and NT 3.1 to 4.0 after v1.4; Windows 2000's own NDIS route is untouched. This is a follow-up of rdc-usb-function-drivers: rdc-usb-windows does not package `rdcutnet`.

## 11. Decisions of the maintainers

The questions this record raised, as decided by the maintainers:

1. `RDCCNG.SYS`: option A, kept as a WDM-side stand-in and installed with the WDM 6.00 level on Windows 95 and NT 4.0 (section 4.1).
2. The page flow of section 4.3 (the components page dropped, the levels page after the welcome page with the "KMDF framework (optional)" check box) and both texts, approved as drafted.
3. The cold KMDF adopted entry of WKW120.SYS is removed in v1.4, by this record (section 3.2).
4. The KMDF tasks of phase 6 whose subject is a KMDF NDIS driver are superseded, and their owed KMDF readings move to a plain KMDF task (section 9).

Each is recorded as a numbered, answered question of `docs/roadmap.md` through this record's fragment when its code is merged.
