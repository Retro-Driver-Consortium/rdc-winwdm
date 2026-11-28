# The WDM 1.20 loader stubs on Windows 2000

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was written for the WDM 1.20 loader stub on Windows 2000 (design record 0039, sections 3.2, 3.4 and 8; design record 0041, sections 4.4 and 8; design record 0042, sections 4.1, 4.5 and 4.9), and how it is held to its tests. No guest was run.

## 1. What was built

`src/w120/wkw120stub.c`, one source built twice as `WKW120L.SYS` (no usbd.sys) and `WKW120U.SYS` (`-DWKW120_USBD`), the loader stub: the Safe Mode rule, the `WdmApproximate` option read by `ZwOpenKey` and `ZwQueryValueKey`, the supplement's private interfaces, the target's image read, mapped and bound by `src/kernel/pebind.c`, its `DriverEntry` called and its unload wrapped. The per-driver state is a driver object extension, allocated in `DriverEntry` and taken in the unload by `IoGetDriverObjectExtension`.

`src/installer/mkw120stub.py`, the generator of `src/w120/wkw120stubsys.c`: the override table, the supplement table (the names whose State 2000 in `docs/testing/wdm-120-surface/native.csv` is exact or partial), the option table (the 26 names recorded `none` on 2000 with an approximation, bound only with the option in force for that load, design record 0042, section 4.3) and the usbd.sys table, each entry a static import, with a self-test in `make check`. The usbd table was generated from the 2000 RTM `usbd.exp` on wt/ndis51 and the Windows 2000 DDK's `usbd.lib`. Its second form writes `src/kernel/wkw120ask.h` from the tracked 2000 catalogs `scripts/imports/systems/w2k-rtm`, `w2k-sp1`, `w2k-sp3` and `w2k-sp4`: the names the stub and the supplement may give the system's `MmGetSystemRoutineAddress` (design record 0039, section 3.4), every name at or above `ExAcquireFastMutex` and the 48 below it that every catalog exports; the self-test checks the tracked header against the catalogs.

`src/kernel/wkw120.c` and `src/installer/mkw120sys.py`, the four override groups of design record 0041, section 4.4 (the MDL group `MmAdvanceMdl` alone; the packet start group with `IoCreateDevice`), exported by `WKW120.SYS` for the stub only, and the self-test assertion that no override name is in the VxD's 98-family list.

`src/installer/build_msvc.py` group `w120`, which builds the two stubs against `WKW120.SYS`'s import library and, for the U build, `usbd.lib`, with the import lists `scripts/imports/wkw120l.sys.allow` and `wkw120u.sys.allow`.

`src/qa/wkw120stub_test.c`, the host test over a fake 2000, in `make check`.

The Windows 2000 RTM kernel read offline from the guest fixture was ntoskrnl.exe version 5.00.2195.1 (SHA-256 a89254608f243574e99210afc103d0e3f272d91a1277f8e4599e47343a042769). With this file, `dumpbin /headers /exports ntoskrnl.exe` locates `InitSafeBootMode` at RVA 0x69424, in .data. `dumpbin /disasm ntoskrnl.exe` shows instructions at 0x54B27F, 0x54B877 and 0x54B89A writing the values 1, 2 and 3 directly to 0x469424. The previous stub loaded the slot's contents and dereferenced them. In normal mode that second load addressed zero before the supplement was initialized. The corrected stub reads the DWORD from the imported slot. The host test models that data export.

## 2. The host test

`build/wkw120stub_test`, over a fake 2000, each case as one check run:

- The Safe Mode rule: `InitSafeBootMode` nonzero gives `WkW120SetOptions(0)` whatever the setting.
- The option read: `WdmApproximate` REG_DWORD 1 opts in; REG_DWORD 0 and 2, a REG_SZ, a REG_BINARY of four bytes, an absent value and an absent key are off.
- `WkW120SetSystemLookup` before `WkW120SetOptions` before `WkW120Initialize`, and a failed `WkW120Initialize` ending `DriverEntry` with nothing mapped and the file unread.
- The resolver order: the option table a resolver after the supplement's only with the option in force in the supplement, none without it or in Safe Mode, and a second adopted driver bound by the setting the supplement froze at the first's load whatever the registry says by then, both ways; an override name answered by the supplement though the system has it, a system name, a supplement name absent from the system, and a name no resolver answers refused with its module and name logged.
- The system's lookup, faking 2000's fault for an absent name below `ExAcquireFastMutex`: `CmRegisterCallback` and another absent name below it answered NULL without asking the system, `DbgPrint` (below it, in every catalog) and `ExAcquireFastMutex` asked, no fault.
- The target's `DriverEntry` failure freeing the mapping.
- A NULL unload kept NULL with the mapping kept.
- A non-NULL unload wrapped, the target's unload called before the mapping is freed, the unload taking the extension rather than allocating it again.
- Two driver objects sharing the stub's unload, each with its own extension and mapping, unloading one leaving the other's.
- A reload mapping afresh after the driver object is destroyed.

`build/wkw120_test`, over a fake system initialized as the 2000 stub initializes it (on the 98 family the section 4.4 names take their approximation), also checks the supplement's 2000 groups: the lookup answering an override name with the supplement's form before the system's, and, over a system lookup faking 2000's fault, `CmRegisterCallback` and a name cut short answered NULL without asking, `DbgPrint` and `ExAcquireFastMutex` asked, no fault; the interrupt table marking a disconnected record free without freeing it while another is read and freeing only after the reader count reaches zero, and, with one disconnect held inside the system's `IoDisconnectInterrupt`, another disconnect freeing nothing and the held record still answering until the system's call returns; an interrupt kept connected while another is connected and disconnected 100 times, the table staying at two records, and a connect the system refuses neither answered nor growing it; the service routine run inside the system's connect before the object is given back, getting the driver's context and its lock by its object raising to the recorded level; a connection of several objects, the routine run inside the connect with a second processor's object and after it with a third's, the lock taken by each and by the returned object raising to the recorded level and the disconnect of the returned object freeing the record; with one disconnect held inside the system's call, a new connect given its object's address and taking the free record behind it, the lock taken by that address inside the connect and after it raising to the new connection's level, and so again when the held disconnect ends between the routine's reading of the old record's objects and its second reading of the state (a hook of the host build, `WKW120_TEST_HOOKS`); the bound `IoCreateDevice` refused with no pool, creating nothing, and, twice, a device it made keeping the deferred attribute `IoSetStartIoAttributes` set with no pool (three packets run, StartIo never entered from within itself) until the bound `IoDeleteDevice`; `MmAdvanceMdl` moving a probed MDL's span and frames by a page and by part of one, refusing an advance past the end and an MDL mapped to a system address unchanged, moving a nonpaged pool MDL's system address, and `MmUnlockPages`, `MmUnmapLockedPages` and `IoFreeMdl` not among the supplement's names.

## 3. Altered copies

Each is a copy of `src` with the one change, its test built and run under WSL with a 60 s bound; caught when its build or run fails.

| The change | Test | Caught |
|---|---|---|
| Safe Mode not turning the option off | `wkw120stub_test` | yes |
| `InitSafeBootMode` declared as a pointer | `wkw120stub_test` | yes |
| the option's wrong type or size taken | `wkw120stub_test` | yes |
| the options given after the initialization | `wkw120stub_test` | yes |
| the target's failure keeping the mapping | `wkw120stub_test` | yes |
| a NULL unload wrapped | `wkw120stub_test` | yes |
| the unload not calling the target | `wkw120stub_test` | yes |
| the unload allocating the extension again | `wkw120stub_test` | yes |
| the 2000 lookup answering the system's name before an override | `wkw120_test` | yes |
| an interrupt record freed under a reader | `wkw120_test` | yes |
| an interrupt record marked free before the system's disconnect | `wkw120_test` | yes |
| a mapped MDL advanced | `wkw120_test` | yes |
| a nonpaged pool MDL's system address not moved | `wkw120_test` | yes |
| the supplement's lookup asking the system for any name | `wkw120_test` | yes |
| the stub asking the system for any name | `wkw120stub_test` | yes |
| the names below the boundary asked without the table | `wkw120stub_test` | yes |
| the boundary name itself not asked | `wkw120_test` | yes |
| the bound `IoCreateDevice` entering no start record | `wkw120_test` | yes |
| a free interrupt record never taken again | `wkw120_test` | yes |
| the service routine's object not entered | `wkw120_test` | yes |
| the service routine's object taken for the connection's | `wkw120_test` | yes |
| a held record answering in table order | `wkw120_test` | yes |
| a record's state read once, after its objects | `wkw120_test` | yes |
| the option table bound by the stub's own reading | `wkw120stub_test` | yes |

24 of 24 caught. The stubs' import lists hold their system rows to the four 2000 catalogs (`# systems:`) and name `wkw120.sys` their own (`# own:`, `scripts/check-imports.py`), its rows held to `WKW120.SYS`'s exports by `installer/mkw120stub.py selftest`. The L build's link without the USB aliases is held by `scripts/check-imports.py`: `WKW120L.SYS` imports nothing of `usbd.sys` (`scripts/imports/wkw120l.sys.allow`). The stubs import the supplement's names by name, not by ordinal (`installer/mkw120sys.py` writes no ordinals), and its three private exports through aliases of their undecorated import symbols (`installer/build_msvc.py`, `wkw120stub_aliases`).

## 4. Not run

No guest was run. The guest readings of design record 0039, section 8, design record 0041, section 10, and design record 0042, section 4.10, for Windows 2000 are owed: the stub loading an adopted driver with and without the option, its `IoIsWdmVersionAvailable` answering 1.20 with the option and 1.10 without, the supplement loaded as the stub's export driver, its unload and a reload, two adopted services, a demand and a system start, and a Safe Mode start with the option off.
