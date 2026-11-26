# The WDM 1.20 loader stubs on Windows 2000

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was written for the WDM 1.20 loader stub on Windows 2000 (design record 0039, sections 3.2, 3.4 and 8; design record 0041, sections 4.4 and 8; design record 0042, sections 4.1, 4.5 and 4.9), and how it is held to its tests. No guest was run.

## 1. What was built

`src/w120/wkw120stub.c`, one source built twice as `WKW120L.SYS` (no usbd.sys) and `WKW120U.SYS` (`-DWKW120_USBD`), the loader stub: the Safe Mode rule, the `WdmApproximate` option read by `ZwOpenKey` and `ZwQueryValueKey`, the supplement's private interfaces, the target's image read, mapped and bound by `src/kernel/pebind.c`, its `DriverEntry` called and its unload wrapped. The per-driver state is a driver object extension, allocated in `DriverEntry` and taken in the unload by `IoGetDriverObjectExtension`.

`src/installer/mkw120stub.py`, the generator of `src/w120/wkw120stubsys.c`: the override table, the supplement table (the names whose State 2000 in `docs/testing/wdm-120-surface/native.csv` is exact or partial) and the usbd.sys table, each entry a static import, with a self-test in `make check`. The usbd table was generated from the 2000 RTM `usbd.exp` on wt/ndis51 and the Windows 2000 DDK's `usbd.lib`.

`src/kernel/wkw120.c` and `src/installer/mkw120sys.py`, the four override groups of design record 0041, section 4.4, exported by `WKW120.SYS` for the stub only, and the self-test assertion that no override name is in the VxD's 98-family list.

`src/installer/build_msvc.py` group `w120`, which builds the two stubs against `WKW120.SYS`'s import library and, for the U build, `usbd.lib`, with the import lists `scripts/imports/wkw120l.sys.allow` and `wkw120u.sys.allow`.

`src/qa/wkw120stub_test.c`, the host test over a fake 2000, in `make check`.

## 2. The host test

`build/wkw120stub_test`, over a fake 2000, each case as one check run:

- The Safe Mode rule: `*InitSafeBootMode` nonzero gives `WkW120SetOptions(0)` whatever the setting.
- The option read: `WdmApproximate` REG_DWORD 1 opts in; REG_DWORD 0 and 2, a REG_SZ, a REG_BINARY of four bytes, an absent value and an absent key are off.
- `WkW120SetSystemLookup` before `WkW120SetOptions` before `WkW120Initialize`, and a failed `WkW120Initialize` ending `DriverEntry` with nothing mapped and the file unread.
- The resolver order: an override name answered by the supplement though the system has it, a system name, a supplement name absent from the system, and a name no resolver answers refused with its module and name logged.
- The target's `DriverEntry` failure freeing the mapping.
- A NULL unload kept NULL with the mapping kept.
- A non-NULL unload wrapped, the target's unload called before the mapping is freed, the unload taking the extension rather than allocating it again.
- Two driver objects sharing the stub's unload, each with its own extension and mapping, unloading one leaving the other's.
- A reload mapping afresh after the driver object is destroyed.

`build/wkw120_test`, over a fake system, also checks the supplement's 2000 groups: the lookup answering an override name with the supplement's form before the system's, the interrupt table marking a disconnected record free without freeing it while another is read and freeing only after the reader count reaches zero, and the advance record restoring only a matching MDL and dropping a stale record of a reused pointer.

## 3. Altered copies

One altered copy of the stub and its test per rule above, each to be caught by the host test. Not run yet.

| Rule | Caught |
|---|---|
| Safe Mode turns the option off | pending |
| InitSafeBootMode read as a value | pending |
| The option's 1, 0, absent and wrong type | pending |
| The option taking a REG_SZ | pending |
| The private interfaces' order and a failed initialization | pending |
| The resolver order and a refused name | pending |
| The target's DriverEntry failure frees the mapping | pending |
| A NULL unload stays NULL and keeps the mapping | pending |
| A non-NULL unload wraps and calls the target first | pending |
| The unload allocating again | pending |
| Two driver objects' state apart | pending |
| A reload maps afresh | pending |
| The L build given the USB aliases | pending |
| The 2000 lookup answering the system's name before an override | pending |
| An interrupt record freed under a reader | pending |
| A stale advance record restored | pending |

## 4. Not run

No guest was run. The guest readings of design record 0039, section 8, design record 0041, section 10, and design record 0042, section 4.10, for Windows 2000 are owed: the stub loading an adopted driver with and without the option, its `IoIsWdmVersionAvailable` answering 1.20 with the option and 1.10 without, the supplement loaded as the stub's export driver, its unload and a reload, two adopted services, a demand and a system start, and a Safe Mode start with the option off.
