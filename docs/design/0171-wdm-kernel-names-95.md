# 0171 - Windows 95 WDM kernel names

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed. Adds to record 0004 (the VMM backend's loader tables).

## Evidence

The RDC INF Converter v1.4 import survey found these gaps on Windows 95 retail and OSR2. The two survey packages contain NDIS miniport drivers that this release does not host, and the reruns show only the converter catalog's kernel and HAL import cells, without demonstrating a loadable driver.

| Name | Driver | Finding |
|---|---|---|
| `hal.dll!KeLowerIrql` | Intel 2200BG and 2915ABG (`w29n51`) | The loader already answered the name via `WkSyncExports`. The catalog omitted that table and used the other Windows 95 tables to fill gaps only for `ntoskrnl.exe`. |
| `ntoskrnl.exe!ZwAllocateVirtualMemory`, `ZwFreeVirtualMemory` | Intel 5100 and 5300 (`NETwNs32`) | Both the catalog and the Windows 95 loader lacked these names. |

## Design

### Windows 95 converter catalog

The generator `src/installer/mkdrvnames.py` reads `WkSyncExports` with the other Windows 95 loader tables. The loader searches its second-stage tables for both `ntoskrnl.exe` and `hal.dll`. The generator fills gaps for both modules where the catalog has a row, skips explicit HAL refusals and gives measured bindings priority.

The loader already supplies `KeRaiseIrql`, `KeLowerIrql`, `KeRaiseIrqlToSynchLevel` and `KeAcquireSpinLockRaiseToSynch` for `hal.dll`, and `ExInterlockedAddUlong`, `ExTryToAcquireResourceExclusiveLite`, `ZwCreateEvent`, `ZwOpenEvent` and `ZwSetEvent` for `ntoskrnl.exe`. The catalog fills these gaps for Windows 95 retail and OSR2.

### `ZwAllocateVirtualMemory` and `ZwFreeVirtualMemory` on Windows 95

`WkSectionExports` in `src/kernel/vxd_section.c` supplies both calls. The loader consults that table for `ntoskrnl.exe` on Windows 95 before its refusal list. A new region is a linearly contiguous range obtained through `WkPlatAllocateRegion` (`src/kernel/vxd_plat.c`), which calls `_PageAllocate(PG_SYS, PAGEFIXED | PAGEZEROINIT)`.

Both calls check for PASSIVE_LEVEL and then for NULL argument pointers. Either check can give `STATUS_INVALID_PARAMETER`. Allocate then checks `ZeroBits`, `AllocationType`, protection, zero size, the process handle and the 64 MiB size limit, in that order, before looking at the supplied base. A zero size gives `STATUS_INVALID_PARAMETER_4`. An allocation type of zero or `MEM_TOP_DOWN` alone gives `STATUS_INVALID_PARAMETER_5`. Free checks its type before the handle and gives `STATUS_INVALID_PARAMETER_4` unless the type is `MEM_RELEASE` or `MEM_DECOMMIT`.

With a NULL base, `MEM_COMMIT`, `MEM_RESERVE` or both allocate a region. A commit at a supplied base in a region returns the page-rounded range and preserves its contents. A reserve at a supplied base or a commit outside the bounds of its region gives `STATUS_CONFLICTING_ADDRESSES`, subject to the size limit below. Free returns `STATUS_MEMORY_NOT_ALLOCATED` if the address is in no region and `STATUS_UNABLE_TO_FREE_VM` if the range runs past its region. `MEM_RELEASE` at the region base accepts size zero or a size that rounds to the whole region and returns the whole base and size.

#### Differences from NT

- A region is global in the VMM system arena (0xC0000000 and above). The address is above `MmHighestUserAddress` and is unsuitable for an application buffer or for `ProbeForRead` and `ProbeForWrite` as a user address.
- `MEM_RESERVE` commits the entire region as fixed (locked), zeroed physical memory up front. A large reserve consumes RAM immediately and may fail on a small machine where NT could reserve the address space. An allocation failure or a request above 64 MiB gives `STATUS_NO_MEMORY`.
- `ZeroBits` must be zero. Values 1 to 21 give `STATUS_NOT_SUPPORTED`, and values above 21 give `STATUS_INVALID_PARAMETER_3`.
- `MEM_TOP_DOWN` is accepted and ignored when combined with `MEM_COMMIT` or `MEM_RESERVE`. Allocation bits outside NT's set give `STATUS_INVALID_PARAMETER_5`, even if an unsupported flag is also set. `MEM_RESET`, `MEM_WRITE_WATCH`, `MEM_PHYSICAL` and `MEM_LARGE_PAGES` are valid NT allocation flags and give `STATUS_NOT_SUPPORTED` here.
- The accepted protections are `PAGE_READONLY`, `PAGE_READWRITE`, `PAGE_EXECUTE_READ` and `PAGE_EXECUTE_READWRITE`. `PAGE_NOACCESS` is accepted only for a reserve without `MEM_COMMIT`. `PAGE_GUARD`, `PAGE_NOCACHE`, `PAGE_WRITECOMBINE` and other protection values give `STATUS_INVALID_PAGE_PROTECTION`. The arena permits access, writes and execution regardless of the accepted protection.
- A new allocation chooses its own page-aligned base. It has no 64 KiB allocation granularity and does not support reserving at a supplied base.
- `MEM_DECOMMIT` clears the range, one page at a time with interrupts masked for each page, and a later commit sees zeroed pages. A decommitted range remains accessible. The loop checks the region node and its generation on each page so a release and reuse cannot cause it to clear a replacement region.
- Partial release and splitting are refused with `STATUS_UNABLE_TO_FREE_VM`, including a nonzero release size at a non-base address. For either free type, size zero requires the exact region base and gives `STATUS_FREE_VM_NOT_AT_BASE` at another address in that region.
- Both calls take only `NtCurrentProcess()`. Another handle gives `STATUS_INVALID_HANDLE`. Nothing frees a region for its owner at process exit. It stays allocated until explicitly freed or the machine reboots.

## Verification

`vmm_section_test` and `vmm_section_alter.py` cover argument validation, range rounding, zero fill, commit inside a region, whole-region release, refused partial releases, cleanup after failed allocations, and page-by-page decommit and node reuse. `infconv_test` and `drvnames_kernel_test.py` check the Windows 95 catalog and its relationship to the loader tables. The converter reruns are recorded in [Windows 95 WDM kernel names](../testing/wdm-kernel-names-95.md).

A Windows 95 guest reading of a driver that calls the two memory services is owed.
