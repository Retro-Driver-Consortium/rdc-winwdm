# 0039 - WDM 1.20 beside a system's own WDM: Windows 98, 98 Second Edition, Millennium Edition and 2000

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed. Questions 421 to 426.

**Roadmap:** task 1.5 (WDM 1.20, release 1 since question 420), its part on the systems that carry a WDM of their own.

## 1. What this record is

Question 420's answer puts WDM 1.20 in release 1 and adds to its hosts the systems that carry a WDM of their own: Windows 98 first edition, 98 Second Edition and Millennium Edition, whose `NTKERN.VXD` gives WDM 1.0 and 1.05, and Windows 2000, whose kernel gives 1.10 (design record 0006, section 3). There a driver built for 1.20 is to load and run through what rdc-winwdm adds when every name it imports is supplied exactly on that system (section 6), the system's own WDM kept: nothing of the system replaced or removed (`AGENTS.md`, "Beside, not instead").

Until now rdc-winwdm did nothing on these systems for a driver the system loads. `WINWDM.386` runs on Windows 98 first edition beside `NTKERN.VXD` and takes only the devnodes whose device loader is its own, `*WDMKIT`, never `*NTKERN`; it registers nothing with `VXDLDR` and adds nothing to `NTKERN`'s exports, the alternative of filling `NTKERN`'s missing names not taken (design record 0004, section 3.11; question 40). `AGENTS.md` ("Purpose") puts Windows 98 first edition and later outside the scope; question 420 widens it for WDM 1.20 alone, and this record is the design of that part. It changes nothing on Windows 95, NT 3.1 to 4.0 or Windows 3.x. Design record 0044 (proposed, on wt/ndis51) designs the same route for NDIS 5.1 on the same systems; the two share the mechanism on each system and the binder (section 5, step 2).

## 2. What it rests on

- **The names the 98 family lacks.** The 466 (module, name) pairs of the XP DDK's `wdm.lib` (`docs/testing/wdm-120-surface/wdm120-surface.csv`: 444 under `NTOSKRNL.EXE`, 22 under `HAL.DLL`), compared with the pairs of rdc-usb-windows' `docs/gap-analysis/wdm9x.csv` whose column for the system is not `missing` (each cell names the VxD that registers the pair), the module compared case-insensitively, leave 125 pairs absent on Windows 98 first edition, 112 on 98 Second Edition and 109 on Millennium Edition: a single reading. The catalog is the one at rdc-usb-windows commit `e683401af10f13dc72ab54d06f51e90833b78db5` (branch `dev`), the file as git holds it there (LF endings) having SHA-256 `c2c7c6438836d13d00949226e63dc4e5d8a7a33a578018c1ffcf4f537322d397`. One of each count is `HAL.DLL`'s `KeFlushWriteBuffer` (surface row 203), which the three systems register under `ntoskrnl.exe` only. The 125 include names of the 1.10 library that Windows 98's `NTKERN.VXD` lacks (the work items, the remove locks with tags, `IoReuseIrp`, `MmGetSystemRoutineAddress` among them), so a 1.20 supplement on these systems is also a 1.10 one.
- **The names Windows 2000 lacks.** The same 466 pairs against the PE export directories of `NTOSKRNL.EXE` and the standard `HAL.DLL` (the other HALs of the media not read) of four Windows 2000 media, a single reading: 52 absent on RTM and SP1, 51 on SP3 and SP4 (`RtlPrefetchMemoryNonTemporal` exported from SP3). `MmGetSystemRoutineAddress` and `IoIsWdmVersionAvailable` are exported by all four; `MmGetSystemRoutineAddress` by none of the 98 family. The images read, as expanded from the media (SHA-256):

  | Build | `NTOSKRNL.EXE` | `HAL.DLL` |
  |---|---|---|
  | RTM | `a89254608f243574e99210afc103d0e3f272d91a1277f8e4599e47343a042769` | `ad863d1b51d6d1f67c1b8150a097d4ee26aa2ae13e14c6121bbdb1e634df1501` |
  | SP1 | `d08f9404507b439ddf29311a276608dffa152bcd7b896435dfcca4dc24310f21` | `ad863d1b51d6d1f67c1b8150a097d4ee26aa2ae13e14c6121bbdb1e634df1501` |
  | SP3 | `5ea6eeda1732c4a1ad633d6442fbbc80c5fdce9357953a0c6d85a5deed13660a` | `741ebb68013e733807bd3b63afde6f9d265f1b34f3961721051b12510d029d50` |
  | SP4 | `80a8ccf2aa9dfb05408ac35d97fdb227c29f81cb329417eb1c43451f33b6271e` | `7c040e3792dbbbccab173e845da9a86bb8e753f2de07f007efba625a18be0d1a` |

- **How the 98 family's loader takes names.** The PE loader of `VXDLDR` resolves a WDM driver's imports against export tables that VxDs register by `_PELDR_AddExportTable` (VXDLDR service 0Ch, Windows 98 DDK `inc/win98/VXDLDR.H`, SHA-256 `a7ffaa5304b40c0ca180883b5127297d0450f6bc355a1138400df96614d38072`); `NTKERN.VXD`, `VMM`, `VTD`, `VWIN32` and others each register names under the module name `ntoskrnl.exe` or `hal.dll`, and a system's set for a module is the union of the tables (design record 0022, section 2; `src/qa/vxd_export_tables.py`). The header declares `_PELDR_GetModuleHandle` (a file name to a module handle), `_PELDR_GetProcAddress` (a module handle, a name and an export table list), `_PELDR_LoadModule`, `_PELDR_FreeModule` and `PELDR_ERR_EXPORT_DUPLICATE`; it does not say whether a lookup by handle searches every table registered under a module name, nor what `_PELDR_AddExportTable` does with a name already registered. `VMM.H` of the same kit (SHA-256 `1c8a6f7637ffa7ba97b095cc543c6bb89092bbc41fa32b5a980870e219fc6727`) gives `VXDLDR_INIT_ORDER` 0x16000000, `NTKERN_INIT_ORDER` 0x16200000 ("Must be after VxDLdr and before configmg") and `CONFIGMG_INIT_ORDER` 0x16400000.
- **Windows 2000's loader** resolves a driver's imports against the export directories of the images it has loaded and fails the load at the first missing name; no documented interface adds names to `ntoskrnl.exe`.
- **WDMEX 0.3**, a static VxD that adds missing names to Windows 98's `NTKERN` (`docs/testing/wdm-120-moderate-names.md`, section 2), read for facts only; its archive holds two variants of `WDMEX.VXD`, under `STANDARD/` and `FORCE/` (`docs/references/README.md`). How either treats a name the system already has is not read here.
- **What exists to build on.** The portable parts both backends link (`kernel/bitmap.c`, `kernel/csq.c`, `kernel/wdmrtl.c`, `kernel/wdmext.c`), which take what they need from the WDM names they call; the binder of design record 0044 (proposed, on wt/ndis51), section 3.4.

## 3. The options

### 3.1 Windows 98, 98 Second Edition and Millennium Edition (question 421)

- **(a) An export supplement.** `WKW120.SYS` is an export library, not a driver: a PE image built like the NT images, importing only pairs every one of the three systems registers, loaded by `WKW120.VXD` with `_PELDR_LoadModule`, which binds its imports against the system's tables. Its entry point is not called and no `DRIVER_OBJECT` exists on this path. The VxD reads each export of the library by `_PELDR_GetProcAddress`, calls its exported `WkW120Initialize` (no arguments, returning a status), and registers what is absent (below); the image stays loaded for the life of the system, never freed. On any failure before registration the module is freed by `_PELDR_FreeModule` and nothing is registered. A driver then loads under `NTKERN.VXD` unchanged, from its own INF, and finds its 1.20 names.
  - **(Module, name).** The filter and the registration work on pairs, with one table for `ntoskrnl.exe` and one for `hal.dll`; `KeFlushWriteBuffer` is registered under `hal.dll`, where the 1.20 library imports it, although the system has it under `ntoskrnl.exe`. A host test covers one name under two modules.
  - **When.** `WKW120.VXD` is static, with an `Init_Order` after `NTKERN_INIT_ORDER` and before `CONFIGMG_INIT_ORDER`, and registers in its `Device_Init`: after `NTKERN.VXD`'s own initialization and before `CONFIGMG` enumerates devnodes and `NTKERN.VXD` loads their drivers. That this window holds is inference, proved by the probe of section 5, step 0.
  - **The lookup.** `_PELDR_GetModuleHandle` for `ntoskrnl.exe` and `hal.dll`, then `_PELDR_GetProcAddress` per name; a pair it finds is not registered.
  - **Refusal and coexistence.** One table per module, of exactly the absent pairs, so that a refusal leaves nothing half-registered; on any refusal the VxD registers nothing more and logs it. A second supplement (another product registering the same names, WDMEX for instance) is seen by the same lookup: its names are present, and are not registered again by ours.
- **(b) A loader stub for each driver.** The driver's service points at a stub, which maps the driver's image with the binder and binds its imports to the system's names and the supplement's. These systems have no `MmGetSystemRoutineAddress`, so the stub would find the system's names through `VXDLDR`'s lookup instead: possible, but each driver's INF or service is rewritten by an installer.
- **(c) The driver under `WINWDM.386`'s own loader**, as a `*WDMKIT` devnode. The driver would then run in `WINWDM.386`'s world, not `NTKERN.VXD`'s: a USB function driver could not sit on the system's USB stack, nor any driver in a stack the system built.

**Recommended: (a).** It leaves the driver, its INF and the system's names as they are, adds only what is absent, and uses the system's own way of sharing a module name; (b) changes every driver's service, and (c) cannot serve a driver in the system's stacks. Record 0044, section 3.2, takes the same way for `ndis.sys`.

### 3.2 Windows 2000 (question 422)

- **(a) A loader stub with the binder**, after record 0044's stub (its section 3.3) where that gives a contract:
  - **Adoption.** The installer points the driver's service at `WKW120L.SYS` and names the real image in the value `WkW120Image` (REG_SZ, the file name under `System32\Drivers`) of the service's `Parameters` key; the vendor's file is not changed. One target per service. Start types demand (3) and system (1) only; boot (0) is refused by the installer.
  - **The mapping.** The stub reads the file into nonpaged pool and maps it with every section resident, `INIT` not discarded; the stub owns the mapping and never unmaps it while the driver object lives. The driver object's `DriverStart`, `DriverSize` and `DriverSection` stay as the system set them for the stub.
  - **The binding**, each import by the policy of section 3.4; a missing name fails the load, logged by module and name, `DriverEntry` answering `STATUS_DRIVER_UNABLE_TO_LOAD` (record 0044's answer).
  - **Entry and unload.** The target's `DriverEntry` is called with the stub's driver object and registry path, so that the system's Plug and Play manager calls the target's `AddDevice` and dispatch routines directly; on its failure the mapping is freed and its status returned. After it succeeds, the stub stores the target's `DriverUnload` and installs its own, which calls the target's and then frees the mapping. Record 0044 instead keeps its image mapped for the life of the system with no unload routine of the stub's; the shared stub code follows one rule, settled under question 425.
  - **Other modules.** The first implementation resolves `ntoskrnl.exe` and `hal.dll` by `MmGetSystemRoutineAddress`, the supplement's own exports, and a listed set of export drivers that the stub imports statically, `USBD.SYS` first: each found, as record 0044 finds `NDIS.SYS`, from an address in the stub's own import address table, by looking back for the image whose headers cover it, and its export directory read. The static import keeps the module loaded while the stub is. A target importing any other module is refused at install, naming it. Ordinals are refused but from a listed module whose export directory has the ordinal; forwarders are followed only to `ntoskrnl.exe` and `hal.dll`.
  - **The stub's own imports.** `WKW120L.SYS` has its own allow list in `scripts/imports`, compiler helpers included, checked by `scripts/check-imports.py` and held to the four 2000 catalogs (question 426).
- **(b) The driver host `WDMHOST.SYS` on 2000.** Reuse of its whole Plug and Play manager, which would stand beside the system's and enumerate what the system enumerates. Reuse of its loader parts alone is a different thing, and is what (a) does through the binder.
- **(c) Names added to the kernel's export directory in memory.** A change to a system image in memory, through internals: what `AGENTS.md` rules out ("patch no binary that is not this project's own"; "Do not use undocumented operating-system internals without recording why there is no other way"), and (a) is another way.

**Recommended: (a)**, with the other-module rule above.

### 3.3 One supplement image or two (question 423)

- **(a) One `WKW120.SYS`**, its imports held to the pairs all four systems have; where a routine needs what one system keeps inside (section 4), it asks at run time which system it is on, from what the system registers (a name present or absent), not from its version number (`AGENTS.md`, "Detect, do not assume").
- **(b) Two images**, one for the 98 family and one for 2000, from one portable source, each with its own platform adapter (its initialization, its lookup of the system's names, its answers over the system's objects) and its own import set.

**Recommended: (a) only if** the per-name native table (section 5, step 1) shows that one import set and one ABI (calling conventions, initialization, the semantics of each name on each system) serve all four; **(b) otherwise**, as the fallback.

### 3.4 The binding policy on each system

One policy per import, in this order: (i) a short override list, bound to the supplement whatever the system has; (ii) else the system's export; (iii) else the supplement's; (iv) else refused, naming it. On 2000 the override list is `IoIsWdmVersionAvailable` (the level of section 6) and `MmGetSystemRoutineAddress`, whose supplement form looks in the supplement's table first for a name the system lacks, then calls the system's. In record 0044's binder this is a resolver chain: the override table, the system, the supplement.

On the 98 family the override list is empty: the design never registers a name already present. The supplement supplies `MmGetSystemRoutineAddress` itself, which 98 lacks, over `_PELDR_GetModuleHandle` and `_PELDR_GetProcAddress` across `ntoskrnl.exe` and `hal.dll`; those then include the supplement's tables if the probe of section 5, step 0, confirms that a lookup searches every table of a module.

## 4. What each name is written over

The names fall in three kinds on these systems:

- **Portable**: code over WDM names alone (the bitmaps, the cancel-safe queues, the security descriptor routines, the byte swaps, the S-lists, the WMI stubs of record 0005, the tagged and prioritised pool forms, the work items over `ExQueueWorkItem`, the remove locks with tags, `IoReuseIrp`, the synchronous forward): the code of `kernel/bitmap.c`, `kernel/csq.c`, `kernel/wdmrtl.c` and `kernel/wdmext.c`, built into `WKW120.SYS`, or new portable code in those files. A routine that is portable between the backends is not thereby portable to the system's objects: where it reads an object of the backend's own, the per-name table records it and it is written again or not supplied.
- **Over the system's objects**: names whose answer lives in an object the system made and keeps its own way (the executive resource forms, the interrupt object's lock, a thread's APC state, the registry, the files): each is written over the system's exported routines where that gives the exact answer, and otherwise is not supplied on that system, with the reason recorded (question 424). No layout of a system object is read that its kit does not document.
- **Hard**: the reserved mappings, the pages for an MDL, `KeQueryRuntimeThread`, the registry callbacks: as on the other hosts (task 1.5's hard names), each with its own design or its reason recorded.

## 5. The steps

0. **The probe, before the supplement's code.** A probe VxD in `src/qa`, a test image not shipped, at the `Init_Order` of section 3.1, at `Device_Init`: looks up a name `NTKERN.VXD` registers (`IofCallDriver`), one the VMM registers (`KeInitializeDpc`, `wdm9x.csv`) and one no one registers; registers a test table with one name already registered; writes each answer to the debug port. Read on 98 first edition, 98 Second Edition and Millennium Edition in QEMU. It answers what no kit states: whether `_PELDR_GetProcAddress` on a module handle searches every table registered under the name, the phase at which `NTKERN.VXD` registers its tables, and what `_PELDR_AddExportTable` does with a duplicate. Section 3.1 (a) is written to those answers.
1. **The per-name native table.** `docs/testing/wdm-120-surface/native.csv`: for each of the 466 pairs, each system's answer (from `wdm9x.csv` and the 2000 catalogs of section 2, kept as facts: names, image version and SHA-256, no system file tracked), its kind (section 4), its exact semantics and its dependencies. The rows of an implementation batch are approved before that batch's code is written.
2. **The binder**: record 0044's `src/kernel/pebind.c`, pure and host-tested (question 425).
3. **`WKW120.SYS`**: the portable names first, then the rest by kind; held to an allow list of `scripts/imports/` that `scripts/check-imports.py` checks, and that list held to the systems' catalogs by record 0044's `# systems:` line (section 3.6 there; question 426).
4. **`WKW120.VXD`**: the load, `WkW120Initialize` and the registration on the 98 family; host tests of the (module, name) filter.
5. **`WKW120L.SYS`**: the stub on 2000, with its allow list.
6. **The installer**: the supplement on the 98 family as a static VxD in the registry's `VxD` key; on 2000 the stub and the service rewritten only for a driver the user names, refusing a boot-start service and a target importing an unlisted module; an uninstall that puts each back.

## 6. The level each system reports, and which drivers are served

`IoIsWdmVersionAvailable` is the system's own on the 98 family and answers its own level, 1.0 or 1.05, whatever the supplement adds, since a registered name is not registered again. On 2000 the stub binds it to the supplement's (section 3.4), which answers 1.20 once every name of the level is there on that system (the rule of record 0006), the system's answer otherwise. A driver on the 98 family that asks for 1.20 is told no.

A driver loads and runs through the supplement only when every name it imports is supplied exactly on that system. One that imports a name recorded as not supplied there is refused: on 2000 by the stub, naming it; on the 98 family by `VXDLDR`'s own load failure. The user documents say both (question 424).

## 7. What stays

`NTKERN.VXD`, the Windows 2000 kernel and every system file as they are; `WINWDM.386` on Windows 98 first edition as record 0004 has it; Windows 95, NT 3.1 to 4.0 and Windows 3.x untouched by this record.

## 8. How it is tested

- **Host tests:** the binder's own (record 0044, section 5), with a forwarder to `ntoskrnl.exe` followed and one to another module refused, an ordinal from an unlisted module refused; the (module, name) filter, one name under two modules among its cases; the binding policy's order, the override list and the 98 family's empty one; the stub's unload, its `DriverEntry` failure freeing the mapping; each routine of `WKW120.SYS` not already tested in the backends' suites; altered copies for each.
- **Image checks:** `WKW120.SYS`'s and `WKW120L.SYS`'s imports against their allow lists, and the lists against the systems' catalogs.
- **The probe** (section 5, step 0): read before the supplement's code, on the three 98-family systems in QEMU.
- **Guest readings**, not taken in this lane: on the 98 family, the supplement registered and a test driver importing 1.20 names loaded by `NTKERN.VXD`, and a driver importing a name not supplied refused; on 2000, the same driver through the stub, its unload, and a demand and a system start.

## 9. Questions

421. The way on the 98 family (3.1): (a) export supplement, registering by (module, name) at `Device_Init` after `NTKERN.VXD`, its lookup proved by the probe first; (b) loader stub; (c) `WINWDM.386`'s loader. Recommended (a).
422. The way on 2000 (3.2): (a) loader stub with the binder, owning the mapping and wrapping the unload, its other modules limited to the listed export drivers and a target importing any other refused at install; (b) the driver host; (c) the kernel's exports in memory. Recommended (a).
423. One supplement image or two (3.3). Recommended (a), one, only if the per-name table shows one import set and ABI serve all four; (b), two, otherwise.
424. A name whose exact answer the system's objects keep inside (section 4), the level the 98 family reports and the drivers served (section 6): (a) not supplied on that system, the reason recorded, the system's level answer kept there and a driver importing it refused; (b) an approximate answer. Recommended (a): an approximate answer states something false.
425. The binder and the stub's shared code: (a) record 0044's one pure unit, shared with the NDIS 5.1 layer, written by lane ww-ndis51 and reviewed by this lane, the two records agreeing one rule for the image's unload; (b) one per layer. Recommended (a).
426. The supplement's and the stub's imports: (a) held to the pairs all their systems have, by record 0044's `# systems:` check over the catalogs of step 1; (b) an allow list alone. Recommended (a): a name one system lacks would stop the image loading there.
