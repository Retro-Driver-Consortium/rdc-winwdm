# The NDIS component's package files: host test record

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Roadmap task 7.4, design record 0031, section 3.5: the files the installers' NDIS component carries, checked against each other and against the translators' sources by `src/qa/ndis_package.py`, which `make check` runs as `python3 qa/ndis_package.py selftest` (`src/mk/ndis.mk`). It checks names and structure on the build host; it is not a run of the systems' network setup, which is read in a guest (section 4).

## 1. What it checks

- **`src/ndis/oemsetup.inf`**, the NT translators' Setup script: its options are `WKNDIS3` and `WKNDIS31`; each has its constants section, its strings section, its file list and its option text; each option's driver name is the option, its image path `\SystemRoot\System32\drivers\<option>.sys`, its file list that image alone; the MAC option's driver name is the name `src/ndis/wkn31mac.c` registers (`macName`); every label `[InstallOption]` jumps to or starts at is defined, every section it reads by `read-syms` exists for both options, every section it installs exists; a card's `Parameters` are written from the one list `CardParameterValues`, which is exactly `WaitSeconds` 30, `BusType` 0 and `BusNumber` 0, all REG_DWORD, each written once from a named constant, nothing else in the list, `WaitSeconds` a name the translators read (`src/ndis/wkntrnt.c`) within 0 to 3600; no `AdapterNumber` is written (question 297); the result of every `AddValueList` call is read before its key is closed; the tag file is `OEMSETUP.INF`.
- **`src/ndis/wkndis95.inf`**: it installs on the device id the host reports (`deviceId` of `src/ndis/wkndisnode.c`, `WKNDIS\ADAPTER`), with `DevLoader` `*ndis`, `DeviceVxDs` `wkndis95.sys`, copies `wkndis95.sys` alone, from disk 1, the one disk of its `[SourceDisksNames]`, with no subfolder.
- **What the installers carry**: the NT wizard's NDIS folder (`ndisFiles` of `src/gui/install.c`) is `OEMSETUP.INF`, `WKNDIS3.SYS` and `WKNDIS31.SYS`, its host `WKNDIS.SYS`; `build_gui.py` stages those four; desktop.nsi's NT branch packs the three and the host as `WKNDIS.TMP`, its Windows 95 branch `WKNDIS95.INF`, `WKNDIS95.SYS` and the host as `WKNDIS.TMP`; each branch moves `WKNDIS.TMP` by `Rename` to where its loader looks (`System32\Drivers`, or beside `WINWDM.386`), no `Rename` with `/REBOOTOK`; every file the NDIS section packs is deleted by name by its uninstaller's NDIS part and by `NdisCleanup`.

## 2. The altered copies

The selftest then runs the checks over twenty-two altered copies, made in memory from the files, each of which must fail: an option dropped from `[Options]`; the miniport's image path made the host's; a label renamed; `AdapterNumber` written; `WaitSeconds` 4000; `BusType` dropped from the list; `BusNumber` misspelled; an extra value in the list, with a constant and with a literal value; `BusType` written twice; `BusType` 1; the `Parameters` written to the card's entry key; one `AddValueList` result not read; the MAC's file list naming the miniport's image; the MAC's registered name changed in `wkn31mac.c`; the Windows 95 INF's device id misspelled; its image renamed; its source file's line dropped; `OEMSETUP.INF` dropped from the wizard's list; the NT host moved with `Rename /REBOOTOK`; the uninstaller's delete of `WKNDIS95.SYS` taken out; `NdisCleanup`'s delete of `WKNDIS.TMP` taken out.

## 3. Observed

Under Windows' Python 3 (`python -I -B -W error src/qa/ndis_package.py selftest`, its output kept in the lane's scratch folder, not tracked) and in `make check` under WSL: the files passed every check, each of the twenty-two altered copies was caught, "ndis_package selftest passed", exit 0. `make check` as a whole exited 0 (its other suites as `docs/testing/wizard-install-rollback.md`, section 6, gives for the install rollback tests). Single runs.

## 4. Not read

- What the network setup of NT 3.1, 3.50, 3.51 and 4.0 does with `OEMSETUP.INF`: the option list shown, the routines of the system's `UTILITY.INF` and their returns, the services and network rules made, the bindings, the values written, a removal through the network settings. The checker reads the script's text only, so a script the network setup refuses for a reason the text does not show passes it.
- Windows 95's new hardware wizard taking `WKNDIS95.INF` and its source file from the kit's `NDIS` folder.
- Whether the systems' NDIS reads `BusType` and `BusNumber` for these adapters.
