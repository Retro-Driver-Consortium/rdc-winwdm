# 0124 - Reading the system's module list on every NT

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (`AGENTS.md`, "How work is done"): the independent review of the merge gate agreed it. It was written after the code of issue 0009's first fix, when that review asked for a record of the shared policy. It answers issue [0009](../issues/0009-w2k-module-list-size-probe.md). Record 0172 replaces the network loader uses of the loaded-module list reader.

## 1. What changes

Three kernel-mode readers take the system's module list (`ZwQuerySystemInformation` class 11, `SystemModuleInformation`): `findNdis` in `src/ndis/wkn6load.c` (`WKN6.SYS`, routes B and C, record 0089: NDIS's mapped image, the running `USBD.SYS` (record 0089, section 3b), and on 2000 and XP the running kernel and HAL, all from the one list it reads), `AuxKlibQueryModuleInformation` in `src/kmdf/port/rdckmdfaux.c` (the own KMDF's auxiliary library, record 0101) and `kernelApcDisableOffset` in `src/w120/wk600nt.c` (the 2000 kernel's `KernelApcDisable` probe, record 0088, section 4.2). The first two sized the list with a query that had no buffer, which Windows 2000 answers with no size (issue 0009); the third read the list once.

All three now read it through one routine, `WkModQueryList` in `src/kernel/wkmodquery.h`:

- the size is asked with a buffer of one `ULONG`, which Windows 2000 and every later NT answer with the list's size (`wk600nt.c` read 2000 this way before this record), as does each list this project answers itself (`src/host/hload.c`, `src/kernel/vxd_wdm.c`, `src/kernel/wkw120kmdf.c`);
- the list is read into that size plus 4 KB, room for modules loaded between the two calls, from paged pool at `PASSIVE_LEVEL`, as each reader did;
- a list that is still longer is read again at the size the system gives, or, if it gives none, at twice the last buffer, the slack added to each size (16 KB plus the slack first when even the probe gave none); at most four reads;
- no list is read into more than 1 MB (about 3500 entries; a system lists a few hundred): the slack is cut to what the bound leaves, the doubling stops at it, and a size above it ends the reading;
- a success is taken only with a length from the list's header to the buffer's size, so no byte the system did not write is read as an entry; `findNdis` and `AuxKlibQueryModuleInformation` still check the count against that length, and `kernelApcDisableOffset`, which reads the first entry only, checks that the count is not 0 and that the length holds that entry;
- a refused class, a failed allocation, a length the list cannot have and a list over the bound return no list and leave nothing allocated. The reader then does what it did when the old query failed: `findNdis` finds nothing (the vendor's imports from those modules stay unresolved, as they were on 2000), `AuxKlibQueryModuleInformation` returns the status, `kernelApcDisableOffset` leaves 0.

## 2. What stays

The layouts each reader uses, what each does with the list, its pool tag and its free routine (the own KMDF frees by tag, `WK_MODQUERY_FREE`); the readers in user mode and the guest probe (`src/gui/vendor.c`, `src/qa/hostctl.c`, `src/qa/wkw69t/services.c`), which never relied on a query with no buffer; the answering side. No import is added to any image.

## 3. How it is tested

- Host: the stand-ins of `ZwQuerySystemInformation` in `src/qa/wkn6load_test.c`, `src/qa/wkn6carrier_test.c` and `src/qa/wk600nt_test.c` answer as Windows 2000 does; `src/qa/wkn6load_test.c` (`moduleQueries`, the four loader builds, with the host's 64-bit layout, each list holding `USBD.SYS`, which the same read finds) and the new `src/qa/kmdf_aux_test.c` (x86 layout, fewer cases) read the list as 2000 and XP give it, with modules loaded between the calls (within and past the slack), a list that keeps growing, no size at all, a list over the bound, a refused class and a failed allocation, and successes with a length shorter than the header and one past the buffer; the loader cases alone add a list just under the bound (the slack cut), the doubling cut to the bound and a success with no length, and the KMDF cases alone a list of no modules, the caller's buffer too small and a bad element size; `src/qa/wk600nt_test.c` the probe's one-`ULONG` size query, one re-read and the bounded give-up. Against the code before this record: the 2000 cases of `wkn6load_test.c` and `kmdf_aux_test.c` fail (no list, or no one-`ULONG` probe), and for `wk600nt.c`, which already probed with one `ULONG`, the re-read, the bounded give-up and the refusal of a length that does not hold the first entry fail.
- Guest: the Windows 2000 preflight of the Native Wi-Fi rig (record 0122) with the route B `WKN6.SYS`, read for the vendor image's kernel, HAL and NDIS imports resolving; and the Server 2003 preflight with the XP and 2003 route C image, for no change there. The readings are in issue 0009.
