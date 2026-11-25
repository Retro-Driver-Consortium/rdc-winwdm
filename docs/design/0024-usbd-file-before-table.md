# 0024 - usbd.sys from a file before the host's own table, on both backends

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed. Its six questions, 141 to 146 of `docs/roadmap.md`, are taken by the recommended option under the maintainers' standing instruction and recorded as delegated (section 7), not as the maintainers' picks. It is agreed once an independent review agrees it (`AGENTS.md`, "How work is done").

## 1. What this record is

rdc-usb-windows' design record 0024 (its `usbd.sys` for Windows 95 and NT 3.1 to 4.0, carrying out its question 498: "Our own usbd.sys, in our packages for those systems, installed only where the system has none.") asks rdc-winwdm, in its section 7, for:

- **W1 (NT).** For `usbd.sys`, the file in `System32\Drivers` first, then next to the importing image; the host's table `WhUsbdExports` only where there is no file. Never a mix: once a file is mapped, a name it lacks is missing and the driver is refused with it logged.
- **W2 (Windows 95).** An import of a module that is no kernel name mapped from `SYSTEM32\DRIVERS`, then `SYSTEM`, once, its exports kept, its own imports resolved the same way.
- **W3.** The bridge to WINUSB's NT driver unaffected.
- **W4.** `USBD_GetUSBDIVersion` under `WK_HOST` compared with a reading of Windows 2000.
- **W5.** `ntpnp.sys` as a kernel module name of `WINWDM.386`: the USB supplement's `USBD.SYS` imports `IoInvalidateDeviceRelations` and `IoOpenDeviceRegistryKey` from it (that record's section 8; its question 686, taken there as recommended: on Windows 95 with the supplement the supplement's own file is the one used).

Since that record, design record 0020 has given `WINWDM.386` libraries: a module other than the kernel and the HAL is loaded from WINWDM's own folder, never from `SYSTEM32\DRIVERS` or `SYSTEM` (its section 3.3), so that a `hidclass.sys` of the supplement stays with its own loader. That meets W2's loading but not its folders: rdc-usb-windows installs its `usbd.sys` to `SYSTEM32\DRIVERS` (its record 0024, section 9) and the supplement's is in `SYSTEM`, so neither would be found.

This record designs W1, W2's folders for `usbd.sys` alone and W5, and one gap of the task 25.1 study of rdc-usb-windows (its `docs/gap-analysis/winwdm-study.md`, item 1): on NT a dependency module that is not found is logged by its name alone, not its names. W3 and W4 change nothing here (section 3.5). It answers roadmap tasks 3.2 and 4.6's share of the loaders; it is not a new task.

## 2. What it rests on

- **This repository** at `33c28af` (`dev`): `src/host/hload.c` (SHA-256 `7d72a296b560603cc939420b73982585013ceb5f03b3cff8ed0487490e8ffd4c`), `loadDependency` and `link`; `src/host/hexport.c` (`4fa0f7da4b5ef795c633e28c724c15d4fbc98ff13ed7a3ccf88e888750ab5e41`), `WhResolveImport`, which answers `usbd.sys` from `WhUsbdExports`; `src/host/hksusb.c` (`dbbb96e89b82c4663485184ce622d0e19afbb3504b88b148b98aa2bcf41f3476`), that table, seven routines in ten names; `src/kernel/vxd_loader.c` (`62e8eb0403f18c35b60668480ae3f381884477a6071e0cdebd9b1b914ef69064`), `loaderModules`, `WkLoaderLookup`, the import loop of `mapImage`; `src/kernel/vxd_modlib.h` (`04d207550b190eda6b7158bcfdd6bd8e3856c23af3d36451314b6d08e9185e1d`), `WkLibLoad`; `src/kernel/vxd_pnp.c` (`ac6263a911274580889c0ec3d22f5338680a269b7b0cda94263b088ad8402a31`), whose `loadImage` reads a driver from `SYSTEM32\DRIVERS`, then `SYSTEM`; design record 0020 (`5888adc2f09256b1f574dac7484795194e54d811104d2ac1965223f9b8f12565`).
- **rdc-usb-windows** at `4c30a306` (`dev`): `docs/design/0024-usbd-sys.md` (SHA-256 `0eebeec95ff8641b53d8b197b567b921c7d071d03dd37e773f61f445531aa1b9`), sections 6 to 9, and its questions 684 and 686.
- Nothing of Microsoft's: the supplement's `USBD.SYS` imports, as stated, are that record's reading (its section 8), not read again here.

## 3. The design

### 3.1 NT: `usbd.sys` from a file before the table (W1)

In `link`, an import descriptor naming `usbd.sys` (by any case, and not a module of the host's hook table) is no longer a module the host answers by its table alone. In order:

1. **A module of that name already known** (`WhFindModule`): one the host loaded for an earlier image, or one of the system's loaded modules that the host lists at start (`hload.c`, `WhFindSystemModules`), which is the system's own `usbd.sys` where some other package installed and loaded one.
2. **The file**, `\SystemRoot\System32\Drivers\usbd.sys`, then the file of that name in the importing image's folder (question 142), mapped and linked as any library (`WhLoadImage`; `DllInitialize` called where it has one). A folder whose file is absent (`STATUS_NO_SUCH_FILE`, `STATUS_OBJECT_NAME_NOT_FOUND`, `STATUS_OBJECT_PATH_NOT_FOUND`) passes to the next; a file that is there but cannot be read, is not an image or cannot be linked is **not** passed over (question 143).
3. **The host's table**, `WhUsbdExports`, only where neither folder holds a file: logged once per importer, `host: <image>: no usbd.sys file; the host's own routines answer`.

Never a mix: where a file is used, every name of the descriptor is taken from its export table, and one it lacks is unresolved and refuses the importer as any missing name does. An export of any image that forwards into `usbd.sys` (`WhModuleExport`) is likewise taken from that file's export table alone where a file of it is known, and from the table only where none is; an export of the file that is itself a forwarder is not followed from there (the name is unresolved), so that no chain of forwarders through the file recurses. The importing image's folder is read up to its last backslash over its whole path; where that folder and the name do not fit the host's 250 characters, the file beside the image is not looked for under a shortened path, which would name another folder, and that attempt fails with `STATUS_NAME_TOO_LONG`, which is not an absent file. Where a file was found and refused, every name of the descriptor is logged as unresolved and the importer is refused (`host: <image>: usbd.sys found and not loaded (<status>)`). `portcls.sys` and `ks.sys` stay the host's own (question 141).

The pure part is in `src/host/hpure.h`: `WhDepFileFirst` (which module), `WhDepAbsent` (which failures are an absent file), `WhDepTryNext` (whether the next folder is tried), `WhDepAnswer` (file, table or refused) and `WhDepFolderEnd` (the importing image's folder, and whether it and the name fit).

### 3.2 NT: a dependency not found, logged by its names

Today a module that is neither the host's nor found as a file is logged as `host: <image>: dependency <dll> not found` and its names are not listed (`hload.c`, `link`). Now that line is followed by one line per name of the descriptor, `host: <image>: unresolved <dll>!<name>` (or `!#<ordinal>`), the form of any other name not found, so that the log lists what a driver lacks whatever module it was to come from (question 146). Of other libraries only the over-long folder of section 3.1 changes (where the path was cut short at 200 characters, the attempt beside the image now fails and `System32\Drivers` is tried): their order stays the importing image's folder, then `System32\Drivers`, the second tried after any failure of the first.

### 3.3 Windows 95: the folders of `usbd.sys` (W2)

A library's file is looked for in a list of folders, in order, the first file read whole being the one mapped:

- `usbd.sys` (by any case): `<windir>\SYSTEM32\DRIVERS\`, then `<windir>\SYSTEM\`, then WINWDM's own folder (question 144). The first two are where rdc-usb-windows installs its file and where the supplement's is, and the folders `vxd_pnp.c`'s `loadImage` reads drivers from; WINWDM's own folder comes last, so that a copy of rdc-winwdm's experimental `USBD.SYS` put there by hand does not come before a system's file.
- Every other library: WINWDM's own folder alone, as record 0020, section 3.3, has it; a `hidclass.sys` of the supplement in `SYSTEM` stays with its own loader.

Only a folder where the file is not opened passes to the next. A file that is opened and not read whole (empty, over 8 MB, no pool for it, a short read), and one read whole and then refused as record 0020 refuses a library (structured exceptions, not an image, a name of its own unlinked, a failed or forwarded `DllInitialize`), is not passed over for the next folder's (question 143's rule, as on NT), and stays refused for the session. The loader's read (`libRead`) says whether it opened the file. It cannot say why an open failed: the image reads (`WkImageFileOpen`, through the file worker or directly) give no reason, so a file that is there and cannot be opened (a sharing violation, say) is taken as absent on this backend and the next folder is read. On NT, where the open's status is kept, such a file is refused (section 3.1). Where a library has more than one folder, the one it was read from is logged (`WINWDM loader: library usbd.sys read from <path>`).

The pure part is `src/kernel/vxd_modlib.h`: `WkLibSystemFolder` (a folder of the Windows folder), `WkLibFolders` (the list for a name) and `WkLibLoadFrom` (the load over a list); `WkLibLoad` stays, as the load from one folder. The Windows folder is `WkPlatWindowsDirectory`, as record 0020's folder already reads it.

### 3.4 Windows 95: `ntpnp.sys` (W5)

`ntpnp.sys` is added to `vxd_loader.c`'s hook table, `loaderModules` (`wdmmodhook.h`), with a lookup that answers every name as the kernel does (`WkLoaderLookup("ntoskrnl.exe", name)`; question 145). It is then a module the backend supplies (`supplied`), not a library, so no file of that name is looked for. Of the two names the supplement's `USBD.SYS` imports from it, `IoInvalidateDeviceRelations` and `IoOpenDeviceRegistryKey`, stage 2 gives both from its I/O manager and Plug and Play tables. The NT host is not changed for it: no NT system has a `usbd.sys` that imports `ntpnp.sys` among the systems rdc-usb-windows' record reads (its section 8).

### 3.5 What is not changed

- **W3.** The bridge to WINUSB's NT driver (`husb.c`): its device objects' drivers are images like any other, so a `usbd.sys` file, where there is one, serves them too; where there is none the table does, as now.
- **W4.** `USBD_GetUSBDIVersion` of the host's table (`usbd_legacy.c` built with `WK_HOST`: 0x300 and 0x110) is not changed: comparing it with a reading of Windows 2000 needs that reading, which is not taken here (section 8). Where rdc-usb-windows' file is used, its own answer applies (that record's question 682).
- `portcls.sys` and `ks.sys` on NT; libraries other than `usbd.sys` on the VMM backend; the first stage (record 0020, section 3.7), which loads no library; the folders drivers are read from.

## 4. What changes, what stays

- **Changes:** `src/host/hpure.h` (the five pure routines of section 3.1); `src/host/hload.c` (`link`: `usbd.sys` as section 3.1, a dependency's names logged as section 3.2, the routine `unlinkedNames`; `loadDependency`: an argument choosing `System32\Drivers` first, the second folder tried as `WhDepTryNext` says); `src/kernel/vxd_modlib.h` (section 3.3); `src/kernel/vxd_loader.c` (the folders of a library, found once; `ntpnp.sys` in `loaderModules`); `src/qa/hpure_test.c` and `src/qa/vmm_modlib_test.c` (new cases; the latter's log buffer made large enough for a path); `docs/using/vmm-libraries.md` (the folders of `usbd.sys`).
- **Stays:** every module and name the host answers today but `usbd.sys` where a file is there; `WhUsbdExports`; the build rules (both tests already run in `make check`, and both headers are already among their objects' prerequisites).

## 5. How it is tested

- **On the build host:** `src/qa/hpure_test.c`, its new cases: which module is file-first (`usbd.sys` by any case, not `usbd.sy`, `xusbd.sys`, `portcls.sys`, `ks.sys`, `hidclass.sys`); the three absent statuses passing to the next folder and, in both, to the table; seven other failures (not an image, access denied, a sharing violation, no pool, too large, a short read, names unlinked) not passed over for `usbd.sys` and refused; other libraries refused when absent and tried in the next folder after any failure; a file loaded used whatever the status; the importing image's folder found past the 200th character, and at the 250-character limit. `src/qa/vmm_modlib_test.c`, its new cases: the system's folders with and without the Windows folder's backslash, an empty Windows folder and buffers one too small; the list for `usbd.sys` (three folders, any case) and for other names (WINWDM's alone), folders not known left out; `usbd.sys` found in `SYSTEM32\DRIVERS` and logged with its path, found again with no read, found in `SYSTEM`, found in WINWDM's folder, absent in all three and kept refused, read in `SYSTEM32\DRIVERS` and refused for structured exceptions with no second read, opened and not read whole in `SYSTEM32\DRIVERS` (and, absent there, in `SYSTEM`) with no later folder read, a folder too long refusing the library, no folder listed not recorded. `make -k check` runs both with the other host tests, and the NT and VMM images are built with the change; `scripts/check-imports.py` over the images.
- **Altered copies**, each made in a copy of the sources and run against its test, each to fail it: `usbd.sys`'s list with WINWDM's folder first; every library given the system's folders; one folder only looked in; a file opened and not read whole passed over; a refused file passed over for the next folder; on NT the next folder tried after any failure; the table after any failure; `STATUS_OBJECT_PATH_NOT_FOUND` not taken as absent; `portcls.sys` taken as file-first; the importing image's folder read from its first 200 characters only. The forwarder rule and `loadDependency` call the system and are not run on the build host.
- **In a guest** (QEMU, emulator readings, not taken for this record): on NT 4.0 and 3.51, a hosted test driver importing `usbd.sys` with rdc-usb-windows' `rdcuusbd.sys` copied as `\SystemRoot\System32\Drivers\usbd.sys` (the file used, `USBD_CalculateUsbBandwidth` linked), then with none (the table, its line logged); on Windows 95 OSR2, the same driver with the file in `SYSTEM32\DRIVERS` (read from there) and with none (refused, its names listed); on Windows 95 OSR2 with the USB supplement, the supplement's `USBD.SYS` mapped from `SYSTEM` with its `ntpnp.sys` names linked and its routines called with its `DriverEntry` never run. They are among rdc-usb-windows' record 0024, section 12.2, readings, and are listed for its combined guest round with that task (its roadmap task 25.3), not run here.

## 6. Provenance

No code of another project. The statuses are NT's `ntstatus.h` values as this tree's headers declare them; the folders are those `vxd_pnp.c` and rdc-usb-windows' record 0024 name.

## 7. Questions

Each is also a question of `docs/roadmap.md`, under the same number.

- **141. Which of the host's own modules a file comes before on NT** (section 3.1). (a) `usbd.sys` alone; (b) `usbd.sys`, `portcls.sys` and `ks.sys`. **Recommended: (a).** rdc-usb-windows' question 498 supplies a `usbd.sys` file for these systems; nothing supplies a `portcls.sys` or `ks.sys` there, and the host's PortCls and KS are fuller than a file another package might leave.
- **142. The order of `usbd.sys`'s folders on NT** (section 3.1). (a) `System32\Drivers`, then the importing image's folder; (b) the importing image's folder first, as other libraries. **Recommended: (a).** It is W1 as asked: a copy of a `usbd.sys` beside one driver does not come before the one the system holds for all.
- **143. A `usbd.sys` found and refused** (sections 3.1 and 3.3). (a) Not passed over: the importer's names of it are unlinked and logged, the importer refused, neither the next folder nor the table used; a file opened and not read whole is found and refused (on the VMM backend a file that cannot be opened is taken as absent, its reads giving no reason); (b) the next folder, then the table. **Recommended: (a).** A file that is there and fails is a fault to show, not to hide behind a different implementation; "never a mix" of W1 holds; (b) would run a driver on routines other than those installed.
- **144. Where `WINWDM.386` looks for `usbd.sys`** (section 3.3). (a) `SYSTEM32\DRIVERS`, `SYSTEM`, then WINWDM's own folder; (b) WINWDM's own folder only, as record 0020 has every library, with rdc-usb-windows installing its file there; (c) WINWDM's own folder first, then the system's two. **Recommended: (a).** It finds the file where rdc-usb-windows installs it and the supplement's where Windows put it, as both records ask; (b) would need rdc-usb-windows to install its file where the system has one, against its question 498, and leaves the supplement's unused, against its question 686; (c) lets a hand-placed copy come before the system's.
- **145. What `ntpnp.sys` answers on `WINWDM.386`** (section 3.4). (a) Every name, as the kernel answers it; (b) the two names the supplement's `USBD.SYS` imports only. **Recommended: (a).** The names under `ntpnp.sys` are kernel names, which stage 2 already gives under `ntoskrnl.exe`; a list of two would have to grow with each file read.
- **146. A dependency module not found on NT** (section 3.2). (a) Its line, then each of its names as unresolved; (b) its line alone, as now. **Recommended: (a).** It is the study's gap: the log then says what a driver lacks whatever module was to give it, as the VMM backend already does for a library.

## 8. Open points

- W4: the host's `USBD_GetUSBDIVersion` set against a reading of Windows 2000's (rdc-usb-windows' `docs/gap-analysis/facts.md`, F12); not taken here.
- Whether the supplement's `USBD.SYS` passes record 0007's check for structured exceptions, and whether its routines run as a library with its `DriverEntry` never called, are not read: the guest reading of section 5.
- The guest readings of section 5.
- A cycle of forwarders between libraries other than `usbd.sys` is bounded by nothing in `WhModuleExport`, as before this record; only a chain through a `usbd.sys` file is (section 3.1).
- On the VMM backend a file that is there and cannot be opened is taken as absent (section 3.3): telling the two apart needs the image reads of records 0008 and 0021 to return why an open failed, a change of those records' code that this one does not make.
