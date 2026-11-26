# 0039 - WDM 1.20 beside a system's own WDM: Windows 98, 98 Second Edition, Millennium Edition and 2000

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed. Questions 421 to 426.

**Roadmap:** task 1.5 (WDM 1.20, release 1 since question 420), its part on the systems that carry a WDM of their own.

## 1. What this record is

Question 420's answer puts WDM 1.20 in release 1 and adds to its hosts the systems that carry a WDM of their own: Windows 98 first edition, 98 Second Edition and Millennium Edition, whose `NTKERN.VXD` gives WDM 1.0 and 1.05, and Windows 2000, whose kernel gives 1.10 (design record 0006, section 3). There a driver built for 1.20 is to load and run through what rdc-winwdm adds, the system's own WDM kept: nothing of the system replaced or removed (`AGENTS.md`, "Beside, not instead").

Until now rdc-winwdm did nothing on these systems for a driver the system loads. `WINWDM.386` runs on Windows 98 first edition beside `NTKERN.VXD` and takes only the devnodes whose device loader is its own, `*WDMKIT`, never `*NTKERN`; it registers nothing with `VXDLDR` and adds nothing to `NTKERN`'s exports, the alternative of filling `NTKERN`'s missing names not taken (design record 0004, section 3.11; question 40). `AGENTS.md` ("Purpose") puts Windows 98 first edition and later outside the scope; question 420 widens it for WDM 1.20 alone, and this record is the design of that part. It changes nothing on Windows 95, NT 3.1 to 4.0 or Windows 3.x.

## 2. What it rests on

- **The names the systems lack.** The 466 names of the XP DDK's `wdm.lib` (`docs/testing/wdm-120-surface/wdm120-surface.csv`), against the names each system registers under `ntoskrnl.exe` and `hal.dll`, read from rdc-usb-windows' `docs/gap-analysis/wdm9x.csv` (one column per system, each cell the VxD that registers the name), give: 125 missing on Windows 98 first edition, 112 on 98 Second Edition, 109 on Millennium Edition, a single reading for this record. The 125 include names of the 1.10 library that Windows 98's `NTKERN.VXD` lacks (the work items, the remove locks with tags, `IoReuseIrp`, `MmGetSystemRoutineAddress` among them), so a 1.20 supplement on these systems is also a 1.10 one. For Windows 2000 no export table is held in either repository; lane ww-ndis51 is building catalogs of `ntoskrnl.exe` and `hal.dll` for 2000 and its service packs, and the list of names 2000 lacks waits for them (section 5.1).
- **How the systems' loader takes names.** On Windows 98 and Millennium Edition the PE loader of `VXDLDR` resolves a WDM driver's imports against export tables that VxDs register by `_PELDR_AddExportTable` (VXDLDR service 0Ch, Windows 98 DDK `inc/win98/VXDLDR.H`, SHA-256 `a7ffaa5304b40c0ca180883b5127297d0450f6bc355a1138400df96614d38072`); `NTKERN.VXD`, `VMM`, `VTD`, `VWIN32` and others each register names under the module name `ntoskrnl.exe` or `hal.dll`, and a system's set for a module is the union of the tables (design record 0022, section 2; `src/qa/vxd_export_tables.py`). The header declares `PELDR_ERR_EXPORT_DUPLICATE` and `_PELDR_GetProcAddress`; what the loader does with a name two tables register is not stated there. On Windows 2000 the kernel's loader resolves a driver's imports against the export directories of the images it has loaded and fails the load at the first missing name; no documented interface adds names to `ntoskrnl.exe`.
- **What exists to build on.** The portable parts both backends link (`kernel/bitmap.c`, `kernel/csq.c`, `kernel/wdmrtl.c`, `kernel/wdmext.c`), which take what they need from the WDM names they call; lane ww-ndis51's proposal of one image binder (map, relocate, walk the imports, resolve through a chain of tables) for its NDIS 5.1 layer on the same systems (its design record, being written).

## 3. The options

### 3.1 Windows 98, 98 Second Edition and Millennium Edition (question 421)

- **(a) An export supplement.** A supplement image, `WKW120.SYS`, a PE image built like the NT images and importing only names every one of the three systems registers, exports the 1.20 names; a small static VxD, `WKW120.VXD`, loads it with `_PELDR_LoadModule` once `NTKERN.VXD` has registered its tables, and registers under `ntoskrnl.exe`, by `_PELDR_AddExportTable`, each of its exports that the system does not already resolve (asked first by `_PELDR_GetProcAddress`). A driver then loads under `NTKERN.VXD` unchanged, from its own INF, and finds its 1.20 names. This is the way WDMEX 0.3 adds names to Windows 98's `NTKERN.VXD` (`docs/references/README.md`; read for facts only), and the way the system's own VxDs share `ntoskrnl.exe` among them.
- **(b) A loader stub for each driver.** The driver's service points at a stub, which maps the driver's image with the binder of section 2 and binds its imports to the system's names and the supplement's, then calls its entry point with the stub's driver object. Nothing global changes, but each driver's INF or service is rewritten by an installer, and on these systems the stub has no `MmGetSystemRoutineAddress` to find the system's names by.
- **(c) The driver under `WINWDM.386`'s own loader**, as a `*WDMKIT` devnode. The driver would then run in `WINWDM.386`'s world, not `NTKERN.VXD`'s: a USB function driver could not sit on the system's USB stack, nor any driver in a stack the system built.

**Recommended: (a).** It leaves the driver, its INF and the system's names as they are, adds only what is absent, and is the system's own way of sharing a module name; (b) changes every driver's service, and (c) cannot serve a driver in the system's stacks.

### 3.2 Windows 2000 (question 422)

- **(a) A loader stub with the binder.** As 3.1 (b): the installer points the driver's service at the stub `WKW120L.SYS` and names the real image in a value of the service's `Parameters` key; the stub maps the image, binds each import first to the system's export (`MmGetSystemRoutineAddress` for `ntoskrnl.exe` and `hal.dll`, the export directory of a loaded image for any other module), then to `WKW120.SYS`'s, loaded beside it as a kernel export image, and fails the load naming the first import neither has; then it calls the driver's entry point with the driver object the system gave the stub, so that the system's Plug and Play manager calls the driver's `AddDevice` and dispatch routines directly. The binder is the one shared with lane ww-ndis51 (question 425).
- **(b) The driver host `WDMHOST.SYS` on 2000.** The host carries a Plug and Play manager of its own for NT 3.1 to 4.0, which would stand beside the system's and enumerate what the system enumerates.
- **(c) Names added to the kernel's export directory in memory.** A change to a system image in memory, through internals: what `AGENTS.md` rules out ("patch no binary that is not this project's own"; "Do not use undocumented operating-system internals without recording why there is no other way"), and (a) is another way.

**Recommended: (a).**

### 3.3 One supplement image for all four systems (question 423)

- **(a) One `WKW120.SYS`**, its imports held to the names every one of the four systems has (the 98 first edition column of `wdm9x.csv`, intersected with 2000's table once read), each of its routines written over those names and the portable library; where a routine needs what one system keeps inside (section 4), it asks at run time which system it is on, as `AGENTS.md`'s "Detect, do not assume" has it, from what the system registers (a name present or absent), not from its version number. On each system only the names that system lacks are registered (3.1) or bound (3.2).
- **(b) Two images**, one for the 98 family and one for 2000.

**Recommended: (a)**: one source and one image, and the tables decide per system what is used.

## 4. What each name is written over

The names fall in three kinds on these systems:

- **Portable**: the bitmaps, the cancel-safe queues, the security descriptor routines, the byte swaps, the S-lists, the WMI stubs of record 0005, the tagged and prioritised pool forms, the work items over `ExQueueWorkItem`, the remove locks with tags, `IoReuseIrp`, the synchronous forward, `MmGetSystemRoutineAddress` over the module's export table: the code of `kernel/bitmap.c`, `kernel/csq.c`, `kernel/wdmrtl.c` and `kernel/wdmext.c`, built into `WKW120.SYS`, or new portable code in those files where a backend's form is not portable.
- **Over the system's objects**: names whose answer lives in an object the system made and keeps its own way (the executive resource forms, the interrupt object's lock, a thread's APC state, the registry, the files): each is written over the system's exported routines where that gives the exact answer, and otherwise is not supplied on that system, with the reason recorded (question 424). No layout of a system object is read that its kit does not document.
- **Hard**: the reserved mappings, the pages for an MDL, `KeQueryRuntimeThread`, the registry callbacks: as on the other hosts (task 1.5's hard names), each with its own design or its reason recorded.

The per-system table of every missing name, its kind and what it is written over, is section 5.1's step, and it is reviewed before that code is written.

## 5. The steps

1. **The tables.** Windows 2000's `ntoskrnl.exe` and `hal.dll` exports, for 2000 and its service packs, read by the reader of `src/qa/vxd_export_tables.py`'s kind for PE images and kept as facts (names, the image's version and SHA-256), no system file tracked; the Windows 98 family's from `wdm9x.csv`. A list `docs/testing/wdm-120-surface/native.csv` gives, for each of the 466 names, each system's answer and the kind of section 4.
2. **The binder** (shared, question 425): pure, host-tested.
3. **`WKW120.SYS`**: the portable names first, then the rest by kind; held to an allow list of `scripts/imports/` that `scripts/check-imports.py` checks, and that list held, by a new check, to the names every one of the four systems has (question 426).
4. **`WKW120.VXD`**: the load and the registration on the 98 family; host tests of the name filter (what is registered given what the system resolves).
5. **`WKW120L.SYS`**: the stub on 2000.
6. **The installer**: the supplement on the 98 family as a static VxD in the registry's `VxD` key; on 2000 the stub and the service rewritten only for a driver the user names; an uninstall that puts each back.

## 6. The level each system reports

`IoIsWdmVersionAvailable` is the system's own on these systems and answers its own level; a name already registered is not registered again (3.1), so on the 98 family the answer stays the system's, 1.0 or 1.05, whatever the supplement adds. On 2000 the stub binds the driver's `IoIsWdmVersionAvailable` to the supplement's, which answers 1.20 once every name of the level is there on that system (the rule of record 0006), the system's answer otherwise. A driver on the 98 family that asks for 1.20 is told no; that is stated in the user documents (question 424).

## 7. What stays

`NTKERN.VXD`, the Windows 2000 kernel and every system file as they are; `WINWDM.386` on Windows 98 first edition as record 0004 has it; Windows 95, NT 3.1 to 4.0 and Windows 3.x untouched by this record.

## 8. How it is tested

Host tests: the binder (relocations, imports by name and ordinal, a forwarder refused, a missing name named, bounds of every table read); the supplement's name filter; each routine of `WKW120.SYS` that is not already tested in the backends' suites; altered copies for each. The image checks: `WKW120.SYS`'s imports against its allow list and that list against the four systems' tables. Guest readings, not taken in this lane (they wait for the final round): on 98 first edition, 98 Second Edition and Millennium Edition, the supplement registered and a test driver importing 1.20 names loaded by `NTKERN.VXD`; on 2000, the same driver through the stub. Before code: whether `VXDLDR` refuses or shadows a name two tables register, and whether `_PELDR_GetProcAddress` takes the module name `ntoskrnl.exe`, are facts of the loader that a host cannot read; the filter asks before it registers, so neither answer changes the design, and both are listed for the readings.

## 9. Questions

421. The way on the 98 family (3.1): (a) export supplement, (b) loader stub, (c) `WINWDM.386`'s loader. Recommended (a).
422. The way on 2000 (3.2): (a) loader stub with the binder, (b) the driver host, (c) the kernel's exports in memory. Recommended (a).
423. One supplement image or two (3.3). Recommended (a), one.
424. A name whose exact answer the system's objects keep inside (section 4) and the level the 98 family reports (section 6): (a) not supplied on that system, the reason recorded, and the system's level answer kept there; (b) an approximate answer. Recommended (a): an approximate answer states something false.
425. The binder: (a) one pure unit shared with the NDIS 5.1 layer, written by lane ww-ndis51 and reviewed by this lane; (b) one per layer. Recommended (a).
426. The supplement's imports: (a) held to the names all four systems have, by a check over the tables of step 1; (b) an allow list alone. Recommended (a): a name one system lacks would stop the supplement loading there.
