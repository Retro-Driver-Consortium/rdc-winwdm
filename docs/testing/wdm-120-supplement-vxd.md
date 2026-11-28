# WDM 1.20 supplement: WKW120.VXD, the table list (design records 0039, 0041, 0042)

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The first two steps below record host checks. The final section records the subsequent emulator starts.

## 1. What was built

`WKW120.VXD`, the static VxD of design record 0039, sections 3.5 and 3.6, with the list of record 0041, section 7, and the publication of record 0042, section 4.9:

- `src/kernel/wkw120vxd.c`, the core: every library of the list loaded once with `PELDR_LOADFLAG_KEEP_INIT`, its initializer (when the entry names one) and `WkW120SetRegistered` resolved; every listed name detected by its detector image before any table is registered; each library's initializer called, a failure freeing it; one table per entry of the names kept (detected absent, not held by question 502, the split name only where its partner is detected absent), ordinals 0 to n-1 from base 1; a failure (no memory for a table, a listed name not exported, a refused table) removing the library's earlier tables and freeing the library when every removal succeeds, keeping it and its arrays when one fails, and trying no further table of it; `WkW120SetRegistered` called once per library with the names of the tables still registered, never after a rollback that removed them all; `WKW120.SYS` without `WkW120SetRegistered` registers nothing, and the publication's storage is taken before any table, its failure registering nothing; at the end a library with no table in is freed with its storage, and the detections and bookkeeping are given back, only what a table points into kept.
- `src/kernel/wkw120vxd_plat.c`, the adapter: the VMM's heap asked for zeroed memory (`HEAPZEROINIT`, 1); the folder `<Windows>\SYSTEM\WKW120\` from `Get_Config_Directory` (a directory unknown, empty or too long loads nothing at all, never a relative name, logged), a detector refused with `PELDR_ERR_IMAGE_UNDEFINEDIMPORT` (-9) taken as absent, bound as present, any other answer as present (nothing registered over an unknown). It probes for the undecorated USBD name and borrows the decorated routine from the native library when available. With the option enabled it can bind the supplement's request builder beside a resident native provider that lacks both spellings.
- `src/kernel/wkw120vxd.asm`: the DDB (`WKW120`, no device number, `Init_Order` 16210000h, after `NTKERN_INIT_ORDER` and before `CONFIGMG_INIT_ORDER`), the control procedure (only `Device_Init` acts; carry clear on every message), the VXDLDR thunks (`_PELDR_LoadModule` 7, `_PELDR_GetModuleHandle` 8, `_PELDR_GetProcAddress` 0Bh, `_PELDR_AddExportTable` 0Ch, `_PELDR_RemoveExportTable` 0Dh, `_PELDR_FreeModule` 0Eh, `_PELDR_LoadModuleEx` 11h with its arguments in `VXDLDR.H`'s order, the flags last), the VMM's `_HeapAllocate`, `_HeapFree` and `Get_Config_Directory`, and the debug-port writer. Standalone: nothing of `WINWDM.386` is linked (`src/kernel/wkw120vxd.lnk`).
- `src/installer/wkw120list.py`: the initial default list from `native.csv`, 75 names (74 under `ntoskrnl.exe`, `KeFlushWriteBuffer` under `hal.dll`), six names of question 502 held in that build, `IoReleaseRemoveLockAndWaitEx` requiring `IoAcquireRemoveLockEx` absent; further entries, including the `MmHighestUserAddress` data binding, from `installer/wkw120list-*.txt`, numbered on, with or without an initializer.
- `src/installer/mkdetect.py`: one detector image of 1024 bytes per listed name, `WKDnnnnn.SYS`, and the separate `WKDUSBD.SYS` class detector for the undecorated spelling (record 0041, sections 6 and 4.9).
- The build: `build_msvc.py` group `wkw120vxd` (MSVC 6.0, NASM, JWlink), `build/WKW120.VXD` and `build/detect/`; `scripts/imports/wkw120.vxd.allow` and `make check-imports`.

## 2. Initial host results

- `make check`: exit 0; `wkw120vxd_test` 39 checks, `wkw120plat_test` 14; the self-tests of `wkw120list.py` and `mkdetect.py` passed.
- `build_msvc.py wkw120vxd`: `WKW120.VXD` built, 75 default detector images written at this step. The option later brought the count to 125, and the data and class-library probes bring it to 127.
- `make check-imports`: `WKW120.VXD` held to its list, 0 failed.

## 3. The host test

`src/qa/wkw120vxd_test.c`, over a fake loader: one name under two modules; only the names detected absent registered, in ascending order; detection of every name before the first table; a held name of question 502 not registered; the split name on a fake 98 first edition and not on a fake Second Edition; an initializer's failure freeing the library; a refused second table removing the first and freeing the library; a failed removal keeping the library and publishing the table left; a listed name not exported stopping the library; no table tried after a failure that kept the library; two libraries independent; an entry with no initializer registered with none called; no memory leaving nothing registered; the data cell registered when absent and skipped when the native name is present; `WkW120SetRegistered` once with the names registered; `WKW120.SYS` without the setter, and the publication's storage refused, each registering nothing; the allocations outstanding after each run exactly those a registered table needs.

`src/qa/wkw120plat_test.c`, the adapter over replaced thunks: the heap's flag, the paths with and without the directory's backslash, `PELDR_LOADFLAG_KEEP_INIT` as `_PELDR_LoadModuleEx`'s last argument and the list 0, a detector refused with -9 as absent, bound as present and freed, another answer as present, and no load at all for a directory unknown, empty or too long.
The USBD cases cover resident priority, the two search paths, refusal of
an overlong directory, a mismatched mapping freed before trying the
next path, the decorated alias, a probe that already binds, the opt-in
fallback, a repeated call and cleanup after registration fails.

The host suite rebuilt and ran both tests on Linux. The core passed
72 checks and the adapter passed 75.

## 4. Altered copies

Each is a copy of `src` with the one change, its one test built and run under WSL with a 60 s bound; caught when the run fails (check: the test's own check; crash: a signal, here a failed check followed by a read of the name it did not get).

| Test | The change | Caught |
|---|---|---|
| `wkw120vxd_test` | a name detected present registered | check |
| `wkw120vxd_test` | a held name of question 502 registered | check |
| `wkw120vxd_test` | the split name registered whatever its partner | check |
| `wkw120vxd_test` | an initializer's failure not freeing the library | check |
| `wkw120vxd_test` | the earlier tables left in on a failure | crash |
| `wkw120vxd_test` | a failed removal freeing the library | crash |
| `wkw120vxd_test` | the tables left in by a failed removal not published | crash |
| `wkw120vxd_test` | a listed name not exported passed over | check |
| `wkw120vxd_test` | further tables tried after a failure | check |
| `wkw120vxd_test` | no detection, every name taken as absent | check |
| `wkw120plat_test` | the heap asked without `HEAPZEROINIT` | check |
| `wkw120plat_test` | a relative load when the folder is unknown | check |
| `wkw120plat_test` | `KEEP_INIT` given as the list argument | check |
| `wkw120vxd_test` | `WKW120.SYS` registered without its setter | check |
| `wkw120vxd_test` | tables registered when the publication cannot be stored | check |
| `wkw120vxd_test` | nothing given back at the end | check |

16 of 16 caught.

## 5. Readings owed after the initial build

The initial build had no guest reading. Owed, in the final round's readings (record 0039, section 8; record 0041, section 10): on 98 first edition, Second Edition and Millennium Edition, the VxD started from the registry's `VxD` key at its order, its log of the names detected absent and registered, the drivers loaded by then, a test driver importing supplied names loaded by `NTKERN.VXD` from a devnode and one importing a name recorded `none` refused, and the time of the 75 detections. `WKW120.SYS` is the next step; until it exists the VxD's load of the library fails, logged, and registers nothing.

## 6. The option and the mark (design record 0042, step 3)

The step adds the WDM 1.20 opt-in of record 0042, sections 4.1 to 4.6, to the VxD:

- `src/qa/native_kinds.csv` and `docs/testing/wdm-120-surface/native.csv` gain a last `Approx` column: `kernel/wkw120opt.c` for every row recorded `none` on a system and not held by a reading, `-` otherwise. `src/qa/native_surface.py` holds it: `verify` fails a row recorded `none` on a system with `Approx` `-` unless the row is one of the seven held names (question 502's six and `IoReleaseRemoveLockAndWaitEx`), and its self-test refuses a none row without `Approx` and takes a held row.
- `src/kernel/wkw120vxd.h`: `WKW120_NAME` becomes `{ Name, Detect, Flags, Requires }` with `WKW120_FLAG_HELD` 1 (the old Wait), `WKW120_FLAG_OPTION` 2 and `WKW120_FLAG_LEVEL` 4; `WKW120_LOADER` gains `ReadOption`.
- `src/installer/wkw120list.py`: the default 75 keep their numbers and held flags; the option names (recorded `none` on a 98-family system and approximated, 50 of them) follow, numbered on, flagged `WKW120_FLAG_OPTION`; the level name `IoIsWdmVersionAvailable` is its own entry at the end of the list, no detector, `WKW120_FLAG_LEVEL`. `src/installer/mkdetect.py` writes no detector for the level name. Each emitted group is in ascending name order, the option names among the default ones, each keeping its detector number.
- `src/kernel/wkw120vxd.c`: the option read once; an option name detected and registered only with it, a name with `Detect` 0 never detected; the opted-in set complete when every absent name of the default and option sets is kept; the level entry registered as its own table last, only with the option and a complete set; `WkW120SetOptions` resolved and called with the option before the initializer, `WKW120.SYS` without it refused as without its setter.
- `src/kernel/wkw120vxd_plat.c` and `src/kernel/wkw120vxd.asm`: `ReadOption` over the VMM's `_RegOpenKey`, `_RegQueryValueEx` and `_RegCloseKey` on the kit's settings key, the value by `WkVerCapOptIn`, each query given a DWORD's buffer size and a value longer than it (`ERROR_MORE_DATA`) taken as found but not understood; the mark `LevelsPending` found answering 0 (logged), not found (`ERROR_FILE_NOT_FOUND`) written and flushed before 1 is answered, any other failure to read it answering 0 (logged) without writing; a detector the adapter cannot load for a reason other than an undefined import answers that detection cannot tell, and the core neither registers such a name nor counts the opted-in set complete; the control procedure's `Kernel32_Initialized` (31h) calling `WkW120VxdKernel32`, which deletes the mark and flushes, a failure logged. `scripts/imports/wkw120.vxd.allow` holds the six new services.

## 7. Altered copies

Each is a copy of `src` with the one change, its one test built and run under WSL with a 60 s bound (120 s for the Python self-tests); caught when the run fails (check: the test's own check).

| Test | The change | Caught |
|---|---|---|
| `wkw120vxd_test` | an option name registered without the option | check |
| `wkw120vxd_test` | the level entry registered without the option | check |
| `wkw120vxd_test` | the level entry registered on an incomplete set | check |
| `wkw120vxd_test` | `WKW120.SYS` registered without `WkW120SetOptions` | check |
| `wkw120vxd_test` | `WkW120SetOptions` called after the initializer | check |
| `wkw120vxd_test` | an option name detected without the option | check |
| `wkw120vxd_test` | a held name detected absent counted as complete | check |
| `wkw120plat_test` | a malformed setting answering 1 | check |
| `wkw120plat_test` | the setting read with no buffer size | check |
| `wkw120plat_test` | the mark found answering 1 | check |
| `wkw120plat_test` | a failed mark write answering 1 | check |
| `wkw120plat_test` | a failed mark flush answering 1 | check |
| `wkw120plat_test` | the mark not deleted at `Kernel32_Initialized` | check |
| `native_surface.py selftest` | a held name given an `Approx` | check |
| `wkw120list.py selftest` | an option name numbered among the default 75 | check |
| `wkw120list.py selftest` | an emitted group left in list order | check |
| `wkw120vxd_test` | a name whose detection cannot tell counted as complete | check |
| `wkw120plat_test` | a detector not loaded answering present | check |
| `wkw120plat_test` | a mark that cannot be read written over | check |

19 of 19 caught.

The library's side of the option (its approximations, exported for the option names, and `IoIsWdmVersionAvailable`'s answer) is record 0042's step 2, in `WKW120.SYS`; until it is in, a load with the option finds the option names unexported and the library's tables are not registered, logged.

## Native loader at Device_Init

Single Windows 98 First Edition, Second Edition and Millennium
Edition cold starts with the original supplement found the native
kernel and HAL tables available when the VxD ran. The loader
could not bind the forwarder from `ntoskrnl.exe!IoWMIAllocateInstanceIds`
to `WMIDRV.sys` until a later callback. The library now omits four
unused WMI forwarders and the VxD still registers before CONFIGMG.
See record 0041, section 3.1, and `wdm-120-xp-drivers.md` for
the loader readings and the unchanged level gate.

A subsequent Me trace mapped the library after exclusion of the
WMI forwarders and halted during initialization at a call using
an import cell outside the descriptor arrays. With the corrected
link, a single Me boot completed initialization and registered
the supplement names at `Device_Init`. A probe loaded
`ExFreePoolWithTag` after that callback and before CONFIGMG.
The static and lookup queries answered the system's 1.05 and
the recovery mark was removed. See record 0041, section 3.2.

The branch build also bound new names before CONFIGMG on
First Edition and Second Edition. On all three systems its
temporary mark was removed and the static and lookup queries
gave the same native level. The question 502 holds were in
force with the supplement active. The full XP driver and
devnode readings are in `wdm-120-xp-drivers.md`.
