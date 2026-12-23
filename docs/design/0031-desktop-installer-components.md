# 0031 - The Explorer installer's components: WDM, and the optional NDIS layer

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' decision on proposed design records (roadmap question 11), on the maintainers' component choice in task 7.4 (section 2) and the independent review's agreement. Questions 239 to 241, 282 to 284 and 293 to 300 are decided by the recommended option under the maintainers' standing instruction and recorded as delegated (section 6), not as the maintainers' pick; questions 294 and 298 replace the answers of questions 241 and 283 for the NDIS files and of question 282 for the Win16 wizard. Record 0172 replaces the NDIS and WPA components and their installer page flow.

## 1. What this record is

Roadmap task 7.4, for the Explorer installer `src/installer/desktop.nsi` (the installer `README.md` lists as `DESKTOP\SETUP.EXE`, for Windows 95, 98, Me, NT 4.0 and 2000 with Explorer), and the same choice in the `src/gui` wizards. Whether task 7.4 needs a numbered record before it is ticked was put to the maintainers, who answered (maintainers: "Write a short record (Recommended)"). This is that record: what the installers install and where, the optional NDIS component, uninstall, and what is out of scope. It describes the scripts as they stand; every claim below names the relevant sections and functions or the test and compile records (`docs/testing/installer-compile-check.md`, `docs/testing/wizard-install-rollback.md`, `docs/testing/ndis-package.md`). The NSIS script was compiled over dummy image inputs; `install.c` was compiled separately and host-tested. No wizard carrying the NDIS component was linked for this record, no package with real images was built, and nothing was installed or uninstalled in a guest.

## 2. What it rests on

- **The maintainers' wording** (task 7.4): "WINWDM installer needs to give users a choice whether to install the NDIS, if they install NDIS, whether to install the supplicant as well". NDIS is an optional component and the supplicant is offered only with it (`AGENTS.md`, "Purpose").
- **Question 231** (decided, delegated): the NDIS component exists only in a build made with `/DWITH_NDIS`, is off by default. Its earlier rule to always install WDM was superseded by record 0006, section 13. **Question 232** (decided, delegated): the Explorer installer gets the components page now, its inventoried text approved (roadmap question 566), and the Win16 and Win32 wizards of `src/gui` take the same choice later; they take it now (section 3.2), in a `WK_NDIS` build (question 282), the NT 3.x wizard alone (question 298). **Question 293**: the package is built with the component.
- **Design records 0002 and 0030:** NDIS sits beside the system's NDIS; the NDIS host is `WKNDIS.SYS`, the NT translators are `WKNDIS3.SYS` and `WKNDIS31.SYS`, the Windows 95 translator `WKNDIS95.SYS` with its INF (0030, sections 3.1, 3.2, 3.7 and 3.8; question 203 names `WKNDIS.SYS`, with wording approval in roadmap question 566). Where each loader takes the host is record 0030, section 3.2: on NT `WhNdisLookup` (`src/host/hload.c`) loads it from the fixed path `\SystemRoot\System32\Drivers\WKNDIS.SYS`; on Windows 95 `ndisLookup` (`src/kernel/vxd_loader.c`) loads it from WINWDM's own folder, the folder of the `StaticVxD` value under `System\CurrentControlSet\Services\VxD\WDMKIT`, else the Windows folder's `WINWDM` (`folder`).
- **The compile record:** `docs/testing/installer-compile-check.md`, with the logs `plain.log` and `with-ndis.log` of the same run, kept in the lane's scratch folder, not tracked.

## 3. What the installer installs, and where

### 3.1 The base WDM component and native hosts

- **Where Setup installs.** DESKTOP requests administrator rights and uses `$WINDIR\WINWDM`. The `-WINWDM base` section calls `PlanNativeAddon`. On Windows 98, Me and 2000 the system supplies WDM. The native defaults leave the machine untouched. When an add-on is selected, Setup prepares the kit's uninstaller and, on Windows 2000, stages HOSTCTL for the add-on.
- **Refusals before the copy.** Setup refuses an existing uninstall entry, WINWDM Info desktop shortcut, or nonempty WINWDM folder. Use the existing kit's uninstaller before running a different version of Setup. See the proposed maintenance amendment below.
- **The reported levels.** DESKTOP and NT3 offer WDM 1.00, 1.05, 1.10 and 1.20 as each system permits (record 0006, section 13). On Windows 95 and NT 4.0, `TargetDriver` extracts the selected image as `WINWDM.386` or `WINWDM.SYS`. On native hosts, the gated WKW120 supplement is a separate selection. ReadLevelSwitches rejects mistyped WDM and NDIS switches with exit code 2.
- **On NT 4.0.** Setup places Info, the selected driver and NTSVC in the kit folder. The `HOST` folder holds WDMHOST, HOSTCTL, WDMWAVE, WAVETEST and STREAM. `HOSTCTL host register` creates the demand-start WDMHOST service when absent. Setup records ownership with `HostService` and writes the selected settings for the service it created. `NTSVC install` registers the selected kernel driver.
- **On Windows 95.** Setup places Info, the selected image, PORTCLS, STREAM, KS and the Windows 95 audio files. The `StaticVxD` value under `System\CurrentControlSet\Services\VxD\WDMKIT` names the installed VxD. Setup writes missing level settings in `SYSTEM.INI` and records the values it owns.
- **Registration and rollback.** Setup creates the Start menu item (record 0111, section 14) on Windows 95 and NT 4.0. It writes `UNINST.EXE` and an Add/Remove Programs entry for a kit with a base driver or selected add-ons. The base rollback removes the service or VxD registration and the settings it owns before deleting its files. On a native host, `FinishNativeAddon` removes the kit registration and aborts with exit code 2 if every selected add-on failed and its cleanup completed. The uninstaller stays available for successful add-ons and any retained partial installation.

### 3.2 The optional NDIS component

- **When it exists.** `WITH_NDIS` builds include the NDIS section. `make package` builds DESKTOP with `WITH_NDIS` and `WITH_WPA` and NT3 with `--ndis --wpa` (`src/mk/bld.mk`).
- **When it is offered.** The components page precedes the reported levels page. Its text reads "The NDIS layer runs newer NDIS 5 and Windows 7 (NDIS 6.20) network adapter drivers on older Windows." (draft wording). The NDIS section is off by default. `/NDIS` selects it for unattended Setup. Windows 98 First Edition has no offered layer while its gate is closed. Windows 98 Second Edition, Me and 2000 offer optional WKN51 compatibility. The component is labelled "NDIS 5.1 layer (optional)" on Windows 2000 and keeps "NDIS layer (optional)" on Windows 98 Second Edition and Me, where it also carries the NDIS 6.20 route B template. This draft wording was shortened to fit the 9x components list.
- **What it installs, and where.** Section 3.5. On NT 4.0 the ceiling is written to the kit-owned WDMHOST service. On Windows 95 Setup writes a ceiling in `SYSTEM.INI` if the setting is absent. On Windows 2000, Setup records `Ndis51` and, for an adapter selected with `/NDIS51=SERVICE`, records `Ndis51Service` after adoption. The system's network setup registers the legacy translators when the user adds an adapter.
- **Failure.** The section stages WKNDIS as `WKNDIS.TMP` in the kit's NDIS folder and uses `Rename` to place it without replacing an existing file. `NdisCleanup` takes back copies and settings owned by the run. A failed component reports its failure, leaving the base driver or other successful components installed. `FinishNativeAddon` handles a native host with no remaining add-on as described in section 3.1.
- **The other wizard.** NT3 offers NDIS in its `WK_NDIS` build and rolls back the whole install on an NDIS copy failure. The WIN3 development wizard installs its fixed target without an NDIS component or reported levels page. WIN3 returns in release 2 (maintainers, roadmap note to question 304).
- **The supplicant.** On Windows 95 and NT 4.0 the optional WPA section needs the NDIS layer. On native WDM systems the supplicant can use its own protocol component and be selected without the optional WKN51 layer.

### 3.3 Uninstall

The `Uninstall` section closes the Info window. On Windows 2000, before anything is deleted, it releases an NDIS 5.1 miniport the install adopted and asks `HOSTCTL ndis51 inuse` whether an adopted miniport is left (record 0044, question 466): a release that fails while the miniport is still adopted keeps the kit, a miniport already released by hand, whose `Parameters` has no `WkNdis51Image`, is a success, and HOSTCTL exits 0 when no adopted miniport is left, 1 when some remain (each named; a service counts as adopted when its `Parameters` hold `WkNdis51Image` or when its `ImagePath` still names `WKN51.SYS` or `WKN51U.SYS`, as a release whose own undo failed half-way can leave it) and 2 when the Services key, a service's key, its `Parameters` key or the value cannot be read, which NSIS's `EnumRegKey` could not tell apart; on anything but 0, or when HOSTCTL does not start, the uninstaller stops before the entry, `HOSTCTL.EXE`, the uninstaller and the `Ndis51` mark are deleted, so that the user can release the rest by hand and remove the kit again. Then on NT it removes the `WDMHOST` service with `HOSTCTL.EXE host unregister` when the `HostService` mark is set and keeps everything if that fails, stops and removes the service with `NTSVC.EXE remove` and keeps everything if that fails, on the other systems deletes the `StaticVxD` value, and deletes the shortcut, the Add/Remove entry and the kit's files, `PORTCLS.SYS` by name among them, `HOST` files after `HOSTCTL.EXE wave remove` on NT, and the kit folder, with `/REBOOTOK` where a file may be in use. In a build made with `/DWITH_NDIS` it also deletes the NDIS files by name and the `NDIS` folder, whether or not the component was installed (an absent file is harmless), on NT the host in `System32\Drivers` only when the component's `OEMSETUP.INF` is in the kit's `NDIS` folder, the mark that this kit placed it (question 295), and the stubs `WKN51.SYS` and `WKN51U.SYS` in `System32\Drivers` only where the entry's `Ndis51` mark is set, after `HOSTCTL ndis51 inuse` found no adopted miniport left. The NT 3.x wizard's uninstaller (`WkUninstall`) removes the NDIS files, the host first and the INF that marks it after, before it removes the Program Manager group and `UNINST.EXE`, so that a file in use there leaves the kit able to run its uninstaller again. In the plain build it does not name them. It removes only the folders it can empty (`RMDir`), so a file the user put in the kit folder stays. What the system's network setup or new hardware wizard installed from the `NDIS` folder (the adapter, its services or device node, the translator it copied into the system's folders) is left to the system's network settings (question 300; section 3.5). Removing the kit removes the component. See the proposed maintenance amendment for question 240.

### 3.4 The libraries in the kit's folder: the HID stand-in and the Windows 95 `PORTCLS.SYS`

The plan, added after the record above for rdc-usb-windows' study (its `docs/gap-analysis/winwdm-study.md` at `7ecae13a` on its branch `wt/gap252`, section 5, the HID stand-in's row). Two files are to be found by hosted drivers as libraries: rdc-usb-class-drivers' HID class stand-in `hidclass.sys` (its `src/basic/standin/hidclass`; its design record 0023, whose question 504 is decided: on NT 3.1 to 4.0 in `System32\Drivers` beside the hosted drivers, only where no `hidclass.sys` is there; on Windows 95 in a folder of rdc-winwdm's own), and this repository's Windows 95 `PORTCLS.SYS` (design record 0025, section 3.6). The `PORTCLS.SYS` part is carried out now (question 260's "later change"); the HID stand-in stays with rdc-usb-windows' installer.

- **NT 3.1 to 4.0, `hidclass.sys`.** No change here. No table of the host answers `hidclass.sys`: the host's own module table answers `ndis.sys` alone (`src/host/hmodules.h`, `WhHostModules`; record 0030, section 3.2), and the modules it answers by its tables are `portcls.sys`, `ks.sys`, `ntoskrnl.exe` and `hal.dll`, with `usbd.sys` where no file is found (`src/host/hload.c`, `link`). Any other module is loaded as a file, from the importing image's folder, then `\SystemRoot\System32\Drivers` (`loadDependency`; design record 0024, section 3.2). A minidriver installed by `HOSTCTL install` is in `System32\Drivers` (`README.md`), so the stand-in installed there is found either way. Its placing is the RDC USB package's, which bundles the class drivers: rdc-usb-windows' installer (rdc-usb-class-drivers' record 0023 leaves where its installation is written to rdc-usb-windows' task 25.1).
- **Windows 95, `hidclass.sys`.** `WINWDM.386` reads a library other than `usbd.sys` from its own folder alone: the folder of the file the `StaticVxD` value of `System\CurrentControlSet\Services\VxD\WDMKIT` names, else the Windows folder's `WINWDM` (`src/kernel/vxd_loader.c`, `folder`; design records 0020, section 3.3, and 0024, section 3.3). This installer writes that value as the path of `WINWDM.386` in `$WINDIR\WINWDM` (section 3.1). Planned: rdc-usb-windows' installer, after WINWDM is installed, reads `StaticVxD`, takes its folder and copies `HIDCLASS.SYS` there where no file of that name is; WINWDM's installer does not carry it (`AGENTS.md`, "Purpose": nothing of the RDC USB repositories is copied in). What the kit as it stands means for that plan: WINWDM must be installed first, since its installer refuses a kit folder that already holds files (section 3.1); its uninstaller deletes the kit's files by name and removes only a folder it can empty (section 3.3), so `HIDCLASS.SYS` and the folder stay after WINWDM is removed, for the RDC USB package's uninstaller to remove; with no `StaticVxD` value the kit is not installed and there is no loader to place the file for.
- **Windows 95, `PORTCLS.SYS`.** The Windows 95 branch of `-WINWDM base` copies `build\WIN95\PORTCLS.SYS` into `$INSTDIR` beside `WINWDM.386`. Its `failed` cleanup and the `Uninstall` section delete the kit's copy by name. The `package` rule of `src/mk/bld.mk` depends on `build/WIN95/PORTCLS.SYS`. The file is built by `src/installer/build_msvc.py` (the `class` group) directly into `build/WIN95/`, so `build_gui.py`'s staging, which copies the kernel images into `build/WIN3` and `build/NT3`, has nothing to stage for it; the earlier mention of `build_gui.py`'s staging was wrong, and is corrected here (question 284).

Question 260.

### 3.5 Where the NDIS component puts each file

Each file goes where its loader takes it (question 294): the host where record 0030, section 3.2, has each backend load it, the translators where each system's own network setup takes a network adapter's driver from. The kit's `NDIS` folder is `$WINDIR\WINWDM\NDIS`.

| System | Installer | The host `WKNDIS.SYS` | The kit's `NDIS` folder | Then, by the user |
|---|---|---|---|---|
| NT 4.0 | `DESKTOP\SETUP.EXE` | `System32\Drivers\WKNDIS.SYS` (`$SYSDIR\drivers`) | `OEMSETUP.INF`, `WKNDIS3.SYS`, `WKNDIS31.SYS` | Control Panel, Network, Adapters: Add, Have Disk, the kit's `NDIS` folder; the option for NT 3.50 to 4.0 |
| NT 3.1, 3.50, 3.51 | `NT3\SETUP.EXE` (`src/gui/install.c`, `WkInstall`) | `System32\Drivers\WKNDIS.SYS` (the Windows folder's `SYSTEM32\DRIVERS`) | `OEMSETUP.INF`, `WKNDIS3.SYS`, `WKNDIS31.SYS` | Control Panel, Network: Add Adapter, `<Other>`, the kit's `NDIS` folder; the option for the system: NT 3.1 or NT 3.50 and 3.51 |
| Windows 95 | `DESKTOP\SETUP.EXE` | beside `WINWDM.386` in the kit folder | `WKNDIS95.INF`, `WKNDIS95.SYS` | when Windows reports the new WINWDM network adapter, the kit's `NDIS` folder given to the new hardware wizard |
| Windows 2000 | `DESKTOP\SETUP.EXE` (the 2000 branch) | none: the system's own NDIS loads the miniport through the layer's stub | none | the loader stubs `WKN51.SYS` and `WKN51U.SYS` in `System32\Drivers`, then `HOSTCTL ndis51 adopt SERVICE` for each miniport (below) |
| 98 SE and Me | `DESKTOP\SETUP.EXE` | none | none | the optional WKN51 VxD and its libraries go in the system's `WKN51` folder |

- **The host on NT.** A `WKNDIS.SYS` already in `System32\Drivers` is not this kit's: the component is not installed over it. desktop.nsi tells the user and keeps WDM; the wizard fails the whole install, rolls it back, and its message names the file (`install.c`, the `access` before the host's copy). Both write the host whole under the name `WKNDIS.TMP` in the kit's `NDIS` folder and then move it, desktop.nsi by `Rename`, the wizard by `MoveFileExA` with no flag, neither of which replaces a file that is there: a host that appears after the check is refused as one found by it. The rollback deletes the staged copy, and the host only where this run moved it (`$NdisHostWritten`; `hostWritten` in `install.c`), and the uninstallers only when the kit's `NDIS` folder holds the component's `OEMSETUP.INF` (section 3.3; `WkUninstall`). Question 295.
- **The 2000 loader stubs** (question 466; record 0044, section 3.4). On Windows 2000 the component places `WKN51.SYS` and `WKN51U.SYS` in `System32\Drivers`, the path the stub's `ImagePath` names, never over a file already there: each is written whole as `WKN51.TMP` or `WKN51U.TMP` in the kit's `NDIS` folder and moved by `Rename`, which does not replace, and a stub found by the earlier check stops the component, as a `WKNDIS.SYS` does (question 295's principle). It then writes the uninstall entry's `Ndis51` value, the mark that this kit placed the stubs, and, when the command line named a miniport (`/NDIS51=SERVICE`, which also selects the component), runs `HOSTCTL ndis51 adopt SERVICE` and records the name in `Ndis51Service` for the uninstaller to release; an adoption whose record cannot be written is undone, and where that undo also fails the stubs are kept for the user to release by hand; a miniport not installed yet is refused by HOSTCTL, and the message tells the user to run the command after installing it. The stubs are deleted on rollback only where this run moved them (`$Ndis51Written`), and the uninstaller only when the `Ndis51` mark is set and no adopted miniport is left (section 3.3): it releases the recorded miniport first, taking a miniport already released by hand as a success and a release that fails while the miniport is still adopted as a reason to keep the kit, and it stops before deleting the entry, `HOSTCTL.EXE`, the uninstaller or the `Ndis51` mark while any adopted miniport is left, or while `HOSTCTL ndis51 inuse` cannot read the Services key, a service's key, its `Parameters` key or the value; an adoption made by hand after the install is read from each service's `WkNdis51Image` value, so the stubs are kept while any miniport depends on them.
- **The translators on NT** (question 296). `src/ndis/oemsetup.inf`, packed as `OEMSETUP.INF`, is a network-adapter Setup script of the form NT 3.1 to 4.0's network setup reads (`[Identification]` `OptionType = NetAdapter`, `[Options]`, `[InstallOption]` calling `UTILITY.INF`'s `AddSoftwareComponent`, `AddHardwareComponent`, `RemoveSoftwareComponent` and `RemoveHardwareComponent`; the form read from RLTKLAN 1.1's NT scripts, whose files and hashes and what was taken from them `docs/legal-provenance.md`, "NDIS", records). It offers two options, which the user picks in the network setup's list: `WKNDIS3`, "WINWDM network adapter (Windows NT 3.50, 3.51 and 4.0)", the miniport, and `WKNDIS31`, "WINWDM network adapter (Windows NT 3.1)", the full MAC driver, since NT 3.1's NDIS takes no miniport (record 0030, section 3.6). The first adapter of an option copies the option's image into `System32\drivers` and makes its driver service (kernel, group `NDIS`, the image path `\SystemRoot\System32\drivers\<image>`, the event message file `netevent.dll`) with its network rules; each adapter added makes one adapter service through `AddHardwareComponent`, from the hardware name `WkNdisA` for the miniport or `WkNdisM` for the MAC and the network card number the setup gives (the service's exact name is the network setup's, not read), bound by the system's binding rules as any adapter's. The MAC's driver service is named `WKNDIS31`, the name `src/ndis/wkn31mac.c` registers with `NdisRegisterMac`. A wrong pick is a driver that does not load: `WKNDIS3.SYS` imports `NdisMRegisterMiniport`, which NT 3.1's `NDIS.SYS` does not export (record 0030, section 2); that is not read.
- **The values an adapter gets** (question 297; record 0030, section 3.8). Each adapter service's `Parameters` key: `WaitSeconds` 30, `BusType` 0 (internal, the interface the miniport translator gives `NdisMSetAttributes`, `src/ndis/wkn3mini.c`) and `BusNumber` 0, all REG_DWORD. No `AdapterNumber`: each instance claims the first hosted adapter no other instance holds; a user who wants an instance tied to one adapter adds `AdapterNumber` (`docs/using/ndis.md`). Whether the systems' NDIS reads `BusType` and `BusNumber` for an adapter of either kind, and needs them, is not read.
- **The translator on Windows 95** (question 299). `src/ndis/wkndis95.inf`, packed as `WKNDIS95.INF`, and `WKNDIS95.SYS` in the kit's `NDIS` folder. The INF installs on the device id `WKNDIS\ADAPTER` that the host reports (`src/ndis/wkndisnode.c`) and copies `wkndis95.sys` into the system folder (`DestinationDirs` 11) from its one source disk (`[SourceDisksNames]` 1, `[SourceDisksFiles]` `wkndis95.sys=1`, no subfolder), the folder the user gives the wizard. The installer writes no INF or image into a folder of the system.
- **After the copy.** desktop.nsi tells the user what to do next in `SecNdis`, and so does the wizard (`install.c`, the message after a successful install with the component); wording approval is recorded in roadmap question 566.
- **What the NT host needs besides.** `WKNDIS.SYS` is loaded by `WDMHOST.SYS` when a hosted driver imports `ndis.sys`, so a miniport is hosted only once the driver host is installed and the miniport registered with it (`HOSTCTL install`, `README.md`; rdc-usb-windows' installer for the USB stack and its class drivers, record 0030, section 3.3); neither is this component's.

## 4. What the compile check and the host tests show

The original check, before the level policy and native-skip changes (`docs/testing/installer-compile-check.md`, NSIS 3.11 over 24 dummy input files and the two INFs of `src/ndis`, the script's `../` paths rewritten to backslashes in the scratch copy) gave:

| Build | makensis exit | `SETUP.EXE` | Pages | Sections |
|---|---|---|---|---|
| Plain | 0 | 57,914 bytes | 4 | 1 (1 required) |
| `/DWITH_NDIS` | 0 | 66,034 bytes | 5 | 2 (1 required) |

- The original plain build had welcome, version, file-copy and finish pages. The NDIS build added the components page and its optional section. The current script declares the components page in every build and uses `TargetPage` and `TargetLeave` (defined in `setup_levels.nsh`) for the reported levels page. `SecNdis` is declared only in NDIS builds. A raw text search of a zlib-compressed installer cannot establish which pages are present.
- Forward-slash paths: the script as it stands, compiled by NSIS 3.11 on Windows with `/DWITH_NDIS`, stopped at its first `File` of the welcome page's bitmap ("`../resources/wizard.bmp` -> no files found", exit 1); the backslash copy compiled. That original reading used Windows NSIS (question 239). See the installer compile record for the current check.
- The NT wizard's placing, its rollback and its uninstall of the host are host-tested (`docs/testing/wizard-install-rollback.md`); the package files' names and structure are checked against each other and the translators' sources by `src/qa/ndis_package.py` in `make check` (`docs/testing/ndis-package.md`). The DESKTOP policy harness runs the selection logic with simulated system identities. See section 8 of the installer compile record for the exercised paths.

## 5. What is out of scope, and what is not yet read

- **Out of scope here:** the WPA supplicant component (task 6.9); the NDIS component for Windows 3.x (release 2); the installation of `WDMHOST.SYS`'s hosted drivers (rdc-usb-windows' installer); approval of the installer wording and the inventoried text of `README.md`'s install section and `docs/using/ndis.md`, recorded in roadmap question 566.
- **Not read:** any run of the installers or the uninstallers in a guest; the components page as shown; the NDIS section's default state on it; `/NDIS` and `/NDIS51=`; the wizards' components page and their NDIS copy as linked programs (`install.c` was compiled by Open Watcom alone, not linked); the error path of the NDIS section and `.onInstFailed`; the patched i386 NSIS build `README.md` describes (the check used the stock 3.11 build); the network setup of NT 3.1, 3.50, 3.51 and 4.0 reading `OEMSETUP.INF`, its two options, its services, bindings and values, and a translator then started; Windows 95's new hardware wizard taking `WKNDIS95.INF` from the kit's `NDIS` folder; the systems' network settings removing an adapter; a 2000 guest reading the stubs placed and an adoption made and released.
- **Tests to come:** guest readings, on an emulator and called that, on the systems the installers are for: on NT 4.0 and Windows 95, install without NDIS, install with it (`/S /NDIS` and the page), the adapter added from the `NDIS` folder, traffic through it (record 0030, section 5), a forced NDIS-copy failure, and uninstall of both; on NT 3.x, the wizard's components page, its NDIS box off by default and its copy. The final round's legs for NT 4.0 and Windows 95 are listed outside the repository for the rig that runs them.

## 6. Questions

- **239. The installer's forward-slash `File` paths** (task 7.4). (a) Leave the script as it is, since `README.md` builds it on Linux, and read the Linux build before changing any path; the Windows check keeps rewriting a scratch copy; (b) change the script to backslashes now; (c) make the paths a build-host switch. **Recommended: (a)**: the Linux build was not read and a change that breaks it would be made blind. **Decided** under the maintainers' standing instruction: (a); delegated.
- **240. Changing the components after install** (task 7.4). (a) No: a second install is refused as it is, and the NDIS component is added or removed by removing the kit and installing again; (b) a maintenance mode that adds or removes components. **Recommended: (a)** for the first release: (b) needs the installer to read what is installed, and the supplicant's dependency on NDIS (task 6.9) is to be designed with the supplicant. **Decided** under the maintainers' standing instruction: (a); delegated.
- **241. Which NDIS files the component copies** (task 7.4). (a) All three images on every system until the registration tasks (6.2 to 6.4) say which a system loads; (b) choose by system now, WKNDIS31.SYS for NT 3.1 only and WKNDIS3.SYS elsewhere. **Recommended: (a)**: the host's and translators' loading is not designed in code yet, and the copy is inert, a file in the kit's own folder. **Decided** under the maintainers' standing instruction: (a); delegated. Replaced by question 294, now that the loading is designed.
- **282. The wizards' NDIS page and its build** (task 7.4; question 232's "then"). (a) A `WK_NDIS` define, off by default: `build_gui.py` passes it only when asked (`--ndis`), the plain build keeps its two pages, and a build made with it adds the components page after the welcome page, NDIS off by default and WDM always installed, exactly as desktop.nsi's `/DWITH_NDIS`; (b) the page always present. **Recommended: (a)**: it matches the installer and keeps the shipped wizard, a plain build, unchanged until the NDIS images exist. **Decided** under the maintainers' standing instruction: (a); delegated. For the Win16 wizard, see question 298.
- **283. What the wizards' NDIS choice copies** (task 7.4; question 241). (a) The three images `WKNDIS.SYS`, `WKNDIS3.SYS` and `WKNDIS31.SYS` into the kit's `NDIS` folder, removed by name on uninstall, nothing registered and no system file touched, as desktop.nsi copies them; (b) by system. **Recommended: (a)**: question 241's answer for the installer, and the copy is inert until the images are built. **Decided** under the maintainers' standing instruction: (a); delegated. Replaced by question 294.
- **284. Where the Windows 95 `PORTCLS.SYS` is staged** (task 7.4; question 260's later change). (a) By `build_msvc.py` directly into `build/WIN95/` as now, the `package` rule depending on it and desktop.nsi reading it there, `build_gui.py` staging nothing for it; (b) built to `build/` and staged by `build_gui.py` like the kernel images. **Recommended: (a)**: the file already lands in `build/WIN95/` and a second copy adds nothing; the earlier mention of `build_gui.py`'s staging in section 3.4 was wrong and is corrected. **Decided** under the maintainers' standing instruction: (a); delegated.
- **293. The package with the NDIS component** (task 7.4; section 3.2). (a) Now that the four NDIS images are built and placed, the `package` rule builds the NT 3.x wizard with `--ndis` and the Explorer installer with `/DWITH_NDIS`, the component off by default (question 231's default kept), the defines kept so that a build without them offers WDM alone, and `/NDIS` selecting the component for an unattended install; (b) the shipped installers stay plain until the guest readings of task 6.7. **Recommended: (a)**: the maintainers' wording asks that users be given the choice, which a plain installer does not give, and a user who does not tick the component gets WDM alone as before; (b) ships release 1 without the network it carries. **Decided** under the maintainers' standing instruction: (a); delegated.
- **294. Where the NDIS component puts each file** (task 7.4; section 3.5; replaces questions 241 and 283). (a) By system, where each loader looks: on NT the host in `System32\Drivers` and `OEMSETUP.INF` with both NT translators in the kit's `NDIS` folder; on Windows 95 the host beside `WINWDM.386` and `WKNDIS95.INF` with `WKNDIS95.SYS` in the `NDIS` folder; on 98 first edition and later nothing, since their own NDIS 5 loads the miniports; (b) every image in the `NDIS` folder, the loaders changed to look there. **Recommended: (a)**: the loaders' paths are record 0030's, agreed and host-tested; (b) would change the NT host's fixed path and the VMM loader's folder rule for a packaging choice. **Decided** under the maintainers' standing instruction: (a); delegated.
- **295. A `WKNDIS.SYS` already in `System32\Drivers`** (task 7.4; section 3.5). (a) The component is not installed over it (desktop.nsi keeps WDM and says so; the wizard rolls the install back and names the file); the rollback deletes the host only where the run wrote it, and the uninstallers only when the component's `OEMSETUP.INF` is in the kit's `NDIS` folder; (b) overwrite it and delete it at uninstall. **Recommended: (a)**: the kit never replaces or deletes a file in a system folder that it did not place there; a file left by an earlier kit is deleted by hand, as the message says. **Decided** under the maintainers' standing instruction: (a); delegated.
- **296. How the NT translators are registered** (task 7.4; record 0030, section 3.8). (a) By the system's network setup from `OEMSETUP.INF` in the kit's `NDIS` folder, one Setup script with two options, the miniport for NT 3.50 to 4.0 and the MAC for NT 3.1, which the user picks; each copies its image into `System32\drivers` and makes its driver and adapter services in the `NDIS` group, bound by the system's rules; (b) the installers write the services and the network bindings themselves; (c) one INF per translator, the installer choosing by the system's version. **Recommended: (a)**: the network setup is these systems' one way to add an adapter with its bindings; (b) would write the network setup's records by hand; (c) would choose by the version number, where `AGENTS.md` asks to detect, not assume, and the user picks from what the INF names. **Decided** under the maintainers' standing instruction: (a); delegated.
- **297. The values `OEMSETUP.INF` writes** (task 7.4; record 0030, section 3.8). (a) `WaitSeconds` 30, `BusType` 0 and `BusNumber` 0 into each adapter's `Parameters`, no `AdapterNumber`, so that each instance claims the first hosted adapter no other instance holds, `AdapterNumber` documented for a user who wants an instance tied to one adapter; (b) `AdapterNumber` written as the network setup's card number less one. **Recommended: (a)**: the network setup numbers cards from 1 and does not take a number back, so after an adapter is removed and added again (b) would name an adapter that is not there, while the first free claim serves the usual single adapter; record 0030, section 3.8, is brought to it. That the systems' NDIS reads `BusType` and `BusNumber`, and needs them, is not read. **Decided** under the maintainers' standing instruction: (a); delegated.
- **298. The Win16 wizard and the NDIS component** (task 7.4; question 282). (a) No NDIS component in the Win16 wizard for release 1, since the Windows 3.x NDIS hosts are release 2 (question 246): `build_gui.py --ndis` builds the NT 3.x wizard alone with `WK_NDIS`, and `install.c` stops a Win16 compile given it; (b) the Win16 page kept, copying files nothing loads. **Recommended: (a)**: on Windows 3.x the choice would install nothing that runs. **Decided** under the maintainers' standing instruction: (a); delegated.
- **299. How Windows 95 finds the translator's INF** (task 7.4; record 0030, section 3.8). (a) `WKNDIS95.INF` and `WKNDIS95.SYS` in the kit's `NDIS` folder, which the user gives the new hardware wizard when Windows reports the new adapter, the wizard copying the image into the system folder from there; the installer says so; (b) the installer copies the INF into `Windows\INF` and the image into the system folder; (c) the installer adds the `NDIS` folder to the device installer's search path in the registry. **Recommended: (a)**: the wizard's own route for a driver on a disk, with no system folder written by the kit; (b) leaves the wizard an INF whose source folder it may not find; (c) rests on a registry value of Windows 95's not read here and edited in place. (b) or (c) can follow once the round has read (a). **Decided** under the maintainers' standing instruction: (a); delegated.
- **300. Removing the kit with a network adapter installed** (task 7.4; section 3.3). (a) The uninstallers delete the kit's files, the host included where the kit placed it, and leave to the system's network settings what they installed from the `NDIS` folder; the user guide says to remove the adapter in the network settings first; an NT adapter left behind finds no host and fails its initialization after `WaitSeconds`, with an error-log entry on NT 3.50 to 4.0, the NT 3.1 translator writing a debug diagnostic (record 0030, section 3.7a), and on Windows 95 no node is reported without the host; (b) the uninstallers refuse while a translator's service or node exists; (c) the uninstallers delete the adapter's services themselves. **Recommended: (a)**: the network settings remove what they installed, with its bindings; (b) blocks a removal for a state the system handles; (c) would edit the network setup's records by hand. **Decided** under the maintainers' standing instruction: (a); delegated.

## 7. Is task 7.4's exit met

No. Task 7.4 asks for WDM alone when NDIS is not chosen, an NDIS component offered on every system where it applies, and a supplicant offered only with NDIS and removed with it. The first two are implemented and enabled by the `package` rule (the component in the Explorer installer and the NT 3.x wizard, off by default, each file where its loader looks, the translators' INFs written; the plain choice installs WDM alone); the third is not started. Missing before it can be ticked: the supplicant component (task 6.9) and the guest readings of section 5. The roadmap line stays open and points here.

## Amendment - The first window's WDM level on Windows 95 and NT 4.0

**Status:** agreed: the maintainers' decision quoted below, an independent review of this amendment and its code agreeing.

The maintainers decided that the first interactive window of Explorer Setup starts at WDM 1.00 on Windows 95 (retail and OSR2) and at 1.10 on NT 4.0, not at 6.00 (approximate), and that the Program Manager wizard on NT 3.1 to 4.0 starts at 1.10; the approximate 1.20 and 6.00 choices stay offered and unticked (maintainers: "the default should be 1.00 for win 95 and 1.10 for Win NT 3.1-4"). This amends the first window's defaults of the v1.3 release notes ("Setup opens with everything it offers chosen").

What changes: `ApplyFullDefaults` (`src/installer/desktop.nsi`) raises the reported level only on a system with a WDM of its own (`$NativeWdm` set: 98 First Edition, Second Edition and Me, 2000, XP and Server 2003), so Windows 95 and NT 4.0 keep their default level (`$DefaultWdm`, `src/installer/levels.json`). The NT 4.0 stop at 1.20 for a WDMHOST registration another installation made goes with the raise it limited; `PreflightWindows7` still refuses an explicit 6.00 for such a host.

What stays: the 98 family, 2000, XP and Server 2003 first windows; the KMDF component's defaults, until record 0101, section 16, left it unticked on every new installation (on NT 4.0 the RDC framework needs no level, `KmdfUpdateLevel600`; Microsoft's route there still selects 6.00); silent, switch-driven, maintenance and repair runs; the Program Manager wizard, which already started at the policy default with its approximate box unticked (`src/gui/gui.c`).

How it is tested: `check_nsis.py` (`full_defaults_source`) holds the whole body of `ApplyFullDefaults` to its exact text (`FULL_DEFAULTS_BODY`), and `tests/test-check-nsis.py` shows the check failing for a removed guard, a guard closed early, a raise moved to another branch, a widened condition, a level set outside it, a relative jump and a label. The compile matrix (`check_nsis.py --dummy`) compiles every edition. No guest reading is needed: the level a first window starts at follows from `$DefaultWdm` and the guard, which the host checks read.

## Amendment - Maintaining an installed kit

Amendment status: Proposed. Roadmap question 574 supersedes the original
release assignment. Tasks 7.7 and 7.7-R belong to release 2.

Question 240's original answer (since superseded by question 574) was
(maintainers: "In release 1"). DESKTOP and NT 3.x Setup identify their own
installed kit by its uninstall or kit record and a matching kit version.
Both installers take the release version from `src/installer/kit_version.nsh`.
NT3 Setup requires the kit ownership marker and a `KIT.VER` containing the current version, CRLF and `RDC WinWDM`. DESKTOP Setup requires `RDC WinWDM` in the uninstall record's `DisplayName`. It checks the recorded version and applies the legacy ownership checks on Windows 98, Me and 2000 when the version value is absent. Both installers refuse kits installed before the rename and direct interactive users to the original uninstaller before changing the installed kit. This amendment applies to the DESKTOP
and NT 3.x installers.

Setup and Add/Remove Programs show the product as "RDC WinWDM". The archived rdc-winwdm 1.2 kit shows "WINWDM". DESKTOP Setup exits with code 2 when it refuses a kit installed before the rename.

Setup shows installed optional components checked. It adds newly selected
components and removes deselected ones, leaving the base kit in place.
Adding the supplicant in maintenance needs the NDIS component, and removing
NDIS removes its supplicant first. A standalone native NDIS supplicant
already present can still be removed on its own.
Before removing NDIS, Setup checks for hosted adapters in Network Setup.
Supplement removal checks for drivers still adopted through its stubs. The
supplicant's own uninstaller checks for its installed protocol door where
applicable (question 490). Network Setup owns the adapter and protocol
registrations (question 300).

The levels page starts with the installed settings. A component change alone
preserves them, including an existing ceiling when NDIS is removed. Setup
writes changed levels through the same settings the installation uses. The
level policy in record 0006 still decides which choices Setup can offer.
On NT 4.0, maintenance reads and writes the WDMHOST levels only if the
kit's Add/Remove entry has the ownership mark `HostService` set to `1`.
Otherwise Setup keeps the existing service settings and reports that
in its details. On NT 3.x Setup uses the same mark for service access.
Without it Setup uses pending choices in `Uninstall\WdmKit` for a
future HOSTCTL installation. When WDMHOST already exists without the
ownership mark, NT 3.x maintenance keeps both sets of levels and
interactive Setup directs the user to HOSTCTL. The host test covers
interactive and silent maintenance with an existing unowned service.
On a native WDM host, an NDIS or WPA component change uses the existing
native routing and writes neither WdmMaxLevel nor NdisMaxLevel. Switching
to or from the optional WDM 1.20 level adds or removes its supplement where
offered. Maintenance runs the native WPA uninstaller from a temporary copy
so the older uninstaller can remove its installed image without scheduling
that path for deletion at restart.

Unattended Setup uses /S with /NDIS or /WPA to add and /REMOVE-NDIS or
/REMOVE-WPA to remove. Unspecified components and levels retain their current
state. Conflicting requests and unavailable choices fail before applying
changes. New installer wording and the maintenance instructions are drafts
for the maintainers.

Host checks cover switches, dependencies, ownership, level writes and
compilation. Task 7.7-R reads the three-run sequence and removal guards.
On Windows 98 Second Edition, Me and 2000, verify that Setup refuses the pre-rename kit and preserves its installed components, levels and saved values. It also reads the absence of the WDM layer and the two level settings. Read First Edition
after the release gate for its NDIS 5.0 supplement opens.

## Amendment - Recovering an interrupted DESKTOP installation

Amendment status: agreed by independent review of the power-cut recovery
amendment. New installer messages are drafts for the maintainers.

On NT 4.0 an emulator power cut after Setup returned kept the Add/Remove
entry and lost the kit directory, including its uninstaller. On Windows 95
the registry can reach disk after the files. Setup needs an on-disk order
for both cases, and a retry must handle installations left by earlier kits.

### File and registry order

- Write the pending `DESKTOP.VER` receipt before copying the first payload
  file. On NT, flush the installation volume to commit the new directory
  entry. On Windows 9x, flush the receipt file. A cut during the copy then
  leaves evidence that Setup can use to resume installation.
- Place the base files and write `UNINST.EXE` before registering the kit.
  On NT, open the volume of the destination with write access and shared
  read and write access. Call `FlushFileBuffers` and close the volume
  before registering the services or publishing the uninstall entry.
  The volume flush includes the directory entries for newly placed files.
  On Windows 9x, open and flush the placed files individually, including
  the uninstaller, before writing `StaticVxD` or the uninstall entry.
- The WDMHOST registration helper first checks for a service of that
  name. If creating the service, it copies and flushes its target under
  `System32\drivers` before the service manager writes `ImagePath`.
  Registration reuses a byte-identical image left by an interrupted run
  and refuses to replace a different image. If the service appears while
  the image is being prepared, the helper reports it as already present.
  `HOSTCTL install` still refreshes the image, with the same volume flush
  before service creation. Both use a local drive volume.
  DESKTOP flushes the service keys after registration and the Add/Remove
  key after writing `HostService` and the display and uninstall values.
  It flushes the Windows 95 VxD key after writing `StaticVxD`.
- Open each key with `KEY_QUERY_VALUE` and `KEY_SET_VALUE`, call
  `RegFlushKey`, and close it. A required flush that fails is a failure
  of the corresponding file or registration step.
- The NDIS 6.20 implementation is on the branch for record 0117 and
  depends on its separate placement and ownership protocol. Commit
  `42dc8443c` there adds file flushes before recording the completed
  staged and placed images. DESKTOP flushes the pending key before
  moving the file into place.
  The earlier intent records still reach disk before the file operations
  they authorize. When integrating the branches, retain those barriers.

### Recovery

- With the current display name and version, the DESKTOP kit's
  `$WINDIR\WINWDM` location and the quoted uninstall command for that
  location, a missing `UNINST.EXE` selects the first-install path at the
  recorded location. Setup reports the repair in its details and in
  an information message with an OK default under `/S`. An entry of
  another version or form still stops Setup. Legacy maintenance still
  requires the uninstaller. If a selected native add-on is refused during
  repair, Setup keeps the kit's records, receipt and uninstaller.
- A versioned receipt in the kit's folder identifies its own payload if
  the Add/Remove record was lost. The receipt records whether initial
  registration is pending or complete. An earlier receiptless base kit may
  use its existing uninstaller and a byte-for-byte comparison of its
  DESKTOP base driver against one of this kit's embedded base images.
  On NT it must also have `NTSVC.EXE`, which DESKTOP alone places in the
  installation folder. A nonempty folder without ownership evidence
  is still refused. The retry keeps user files.
- Keep the existing base WdmKit or StaticVxD registration only when its
  path is exactly the expected path and the base kit is identified.
  On NT, when repair keeps the WdmKit service and restores its missing
  driver image, request a restart after the WdmKit key flush succeeds.
  A surviving WDMHOST service remains unowned unless its `ImagePath`
  matches and either the stale entry or a separate field in the receipt
  records ownership. Recreate a missing owned WDMHOST image from the
  kit before restoring the mark. A failed retry leaves retained
  registrations and their payload available for the next run. NDIS
  cleanup during repair leaves retained translators and WPA in place and takes back a translator the repair itself placed.
  Setup compares a translator already at its destination with the kit's
  payload and rolls back only a translator placed by this run. If repair
  keeps WKNDIS.SYS, an explicitly selected NDIS level is saved for the
  kit's WDMHOST service or to the Windows 95 setting the kit owns. Windows
  95 keeps a pre-existing SYSTEM.INI entry when its text is unowned.
  For 6.20, Setup verifies the retained parent files as in record 0117.
- If NTSVC launches but reports an installation error on a fresh install,
  roll back and run `NTSVC remove`. Keep the driver files if removal cannot
  confirm that the service is gone. A repair failure keeps the pending
  receipt and driver files for the next run.
- Windows 95 Setup appends the WdmMaxLevel and NdisMaxLevel ownership
  marks to the installation receipt and flushes them before writing the
  corresponding SYSTEM.INI entries. During an NDIS level change the
  receipt can record both the old and the new text. During repair after
  a key loss, Setup restores a missing mark only when the current INI
  text matches the receipt. Uninstall uses the restored marks to remove
  the settings it owns. Older receipts have no level marks to recover.
- Uninstall removes the installation receipt with the other kit files.
  The NT 3.x wizard and its maintenance rules are outside this amendment.
  The Windows 95 multimedia test switch has its own installation ledger.

### Readings

The DESKTOP policy harness has cases for silent stale-entry repair,
repair when a native add-on is refused, a retry after key loss with
the files and receipt kept, and the order of file and registry flushes
on NT and Windows 95. It keeps the refusal cases for other versions
and forms.

The queue logs record four single emulator runs with plain /NDIS on
kit 18342b80. DESKTOP SETUP.EXE has SHA-256
46ee849b5f2e9b0aad1dfe7e1aeebdb9d31cfe2dfcffc0e344b89018f7cf9108.

| Run | Post-cut reading |
| --- | --- |
| nt40-cutplain4 | Payload, receipt, uninstaller, uninstall key and both services present. Uninstall cleared the files and registrations. |
| nt40-cutplain8 | Payload, receipt, uninstaller, uninstall key and both services present. Uninstall cleared the files and registrations. |
| nt40-cutplain12 | Inconclusive. The first listing was empty and the initial Setup run was unconfirmed. |
| w95osr2-cut40 | Payload, receipt, uninstaller, uninstall key and StaticVxD present. Uninstall cleared the files and registrations. |

A later retry in each run restored the deliberately deleted uninstall
key.

The next single emulator readings used the TEST kit built from
`aed950a3a61673736759c5c9ccd281e4542886e9`. The runners checked the kit
and the executable used for each reading.

| Kit file | SHA-256 |
| --- | --- |
| `rdc-winwdm-TEST-aed950a3a.zip` | `405d66e9a9679622875ffe6fe8049e63390c64c75526307ea918b4c8195d0813` |
| `DESKTOP/SETUP.EXE` | `1a61d2885215bf30b7d51ec7c01654eb1837cc8ab596606af826669cf03536ad` |
| `HOST/HOSTCTL.EXE` | `9cb24bbb60ac08f54a7ace6f4f0ae34b936df6d256599eadbd964a113e428c17` |

| Guest and queue job | Reading |
| --- | --- |
| NT 3.51, `setuplockout2-nt351` | HOSTCTL install PASS. It returned 0 and the installed images matched the hashes below. |
| Windows 2000 SP3, `setuplockout2-w2000` | HOSTCTL install PASS. It returned 0 and the installed images matched the same hashes. |
| NT 4.0, `setuplockout2-nt40b`, cuts at 4, 8 and 12 s | Setup returned 0 before each cut. After each power cut the files, receipt, uninstaller, uninstall key and WdmKit and WDMHOST registrations were present. Uninstall, reinstall, repair after deletion of the uninstall key and final Uninstall passed on all three legs. Each leg passed 23/24 checks. The failed check expected Setup to be running at the cut. |
| NT 4.0, `setuplockout2-nt40b`, loaded-driver repair | PASS 25/25. Only `UNINST.EXE` was deleted. After reboot WdmKit was already started. Setup restored the uninstaller and the final Uninstall cleared the checked files and registrations. |
| Windows 95 OSR2, `setuplockout2-w95osr2b`, cut at 40 s | PASS 18/18. Setup had returned before the power cut. The files, receipt, uninstaller, uninstall key and StaticVxD registration were present. Uninstall, reinstall, repair after deletion of the uninstall key and final Uninstall passed. |
| Windows 95 OSR2, `setuplockout2-w95osr2b`, repair | PASS through phase 8 (7/7 checks). Only `UNINST.EXE` was deleted. After guest shutdown, the rig required QEMU to report running under `-no-shutdown` and stopped before reboot. |
| Windows 95 OSR2, `setuplockout2-w95osr2c`, loaded-driver repair | PASS 20/20. Only `UNINST.EXE` was deleted and the uninstall key was kept. After reboot, `WINWDM.386` initialized. `SETUP /S /NDIS` repaired the installation while the driver was loaded and restored the uninstaller. Uninstall cleared the checked files and registrations. |
| Windows 95 OSR2, `setuplockout2-w95osr2c`, cut at 6 s | Complete install in `CHK1.TXT`, including `DESKTOP.VER`. The uninstall key and StaticVxD registration were present. |
| Windows 95 OSR2, `setuplockout2-w95osr2c`, cut at 10 s | Complete install in `CHK1.TXT`, including `DESKTOP.VER`. The uninstall key and StaticVxD registration were present. |
| Windows 95 OSR2, `setuplockout2-w95osr2c`, cut at 14 s | Complete install in `CHK1.TXT`, including `DESKTOP.VER`. The uninstall key and StaticVxD registration were present. |
| Windows 95 OSR2, `setuplockout2-w95osr2c`, cut at 18 s | Complete install in `CHK1.TXT`, including `DESKTOP.VER`. The uninstall key and StaticVxD registration were present. |

The `setuplockout2-w95osr2c` readings used the same `aed950a3a` TEST kit
and `SETUP.EXE`. The `setuplockout2-w95osr2c.log` SHA-256 is
`c2a1812745cf91d954da44e4386903ffa0ea47e71e202bdd38b7fc11e9b8eb83`.
Each post-cut `CHK1.TXT` listed the same entries under the WINWDM
folder: `DESKTOP.VER`, `INFO.EXE`, `WINWDM.386`, `PORTCLS.SYS`,
`STREAM.SYS`, `KS.SYS`, `AUDIO`, `UNINST.EXE`, `NDIS`, `WKNDIS.SYS`,
`AUDIO\WDMWAV16.DRV`, `NDIS\WKNDIS95.INF` and `NDIS\WKNDIS95.SYS`.
Setup finished before every cut, so no cut landed during the payload
copy. Only the host trace and static guards cover the receipt-first
change. An emulator reading of recovery from a cut during the copy
is still owed.

The SHA-256 of the installed `WDMHOST.SYS` on both HOSTCTL guests was
`f748e81e30dfb95f9d25d49baf0b2ffec08058a515945866e44fa91e46ff070e`.
The SHA-256 of the installed `WKLVLA.SYS` was
`325b3efc6a71ec2751878615040911105b59d299a582a954cd67513a35444e44`.

The first NT 4.0 job, `setuplockout2-nt40`, is excluded from the
readings. Its only failed checks used the rig's batch status before
the Setup child exit code was verified. The direct child exit checks
in `setuplockout2-nt40b` returned 0.

The three NT 4.0 cuts supersede the inconclusive `nt40-cutplain12`
reading. They cover power loss after Setup returned, the case this
amendment began from. Setup returned within 4 s on NT 4.0 and within
40 s on Windows 95 OSR2, so no cut landed inside Setup; the cuts on
kit 18342b80 used the same times and were not checked for it.

In the 4 s leg the WDMHOST value `NdisMaxLevel` was absent after the
cut although Setup had returned 0; the 8 s and 12 s legs had it. Setup
writes that value after the last flush of the WDMHOST key. An absent
value reads as NDIS 5.1, the level these runs asked for; a 5.0 choice
would be lost the same way. Setup now flushes the WDMHOST key after that write, and the uninstall key after
`NdisMaxLevelWritten` on Windows 95 (record 0117's branch); neither flush is read on a guest.

On Windows 95 the kit's `StaticVxD` was registered at the boot after
the cut, so the reinstall and the key-loss repair of that leg ran with
WINWDM.386 loaded; the rig did not assert the load.

Guest readings owed: a power cut during base file copy on NT 4.0
(at 0.5, 1, 1.5 and 2 s) and Windows 95 OSR2 (5 through 25 s), with
Setup still running and a partial base payload observed; an NT 4.0
cut after the Wdm600Files flush and before the uninstall entry is
written; Windows 95 OSR2 key-loss repair followed by Uninstall with
both restored level marks; rollback after a nonzero NTSVC exit on
fresh NT Setup and retention after the same error in repair; repair
when a native add-on is refused; Windows 98 Second Edition;
and `HOSTCTL install` on NT 3.1 if a suitable rig is available.

Read later on the kit of `2a535a7cf` (zip 08e1b206), which has the
Windows 9x uninstaller's log steps: Windows 95 OSR2 with `UNINST.EXE`
deleted and WINWDM.386 loaded after a restart is repaired by `SETUP /S
/NDIS` and removed by Uninstall
(`ndis6opt-r9c.ndis6opt.w95osr2-repair`, 20 of 20); one NT 4.0 cut at
8 s with NDIS 6.20 (record 0117, section 11).
