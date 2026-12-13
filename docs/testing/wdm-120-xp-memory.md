# XP SP3 memory compatibility on legacy hosts

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

## Interface comparison

The XP DDK signatures are in ntddk.h at MmMapVideoDisplay,
MmUnmapVideoDisplay, MmIsAddressValid and MmLockPagableSectionByHandle
(record 0063, section 7.4). The Microsoft DDI pages for
[MmIsAddressValid](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddk/nf-ntddk-mmisaddressvalid),
[MmMapIoSpace](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-mmmapiospace)
and [locking pageable code or data](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/locking-pageable-code-or-data)
describe the caller's validity, cache and handle contracts.

The x86 non-PAE XP SP3 reference ntoskrnl.exe has SHA-256
6005a1a1db35481612ef76856a609954990f058bfc42dfa7b0d43402bf3f3dcf.
Use objdump -p to get the export RVAs and objdump -d -Mintel with
--start-address and --stop-address to examine the entry points.
The validity export at RVA 0xc661 tests directory and leaf presence.
A present large-page directory entry returns true without a leaf read.
When the leaf has bit 7 set, the corresponding directory slot is also
checked to reject a large page's apparent page-table alias. The video
exports at RVAs 0x14dad6 and 0x14dafb delegate to the I/O-space pair.
The map code consumes the low byte of CacheType. Its translation table
at RVA 0x7a6a8 maps selectors 0 through 5 to UC, WB, WC, WB, UC, WC.
Selectors beyond this range return NULL.

The early NT x86 references were compared by the same export and
disassembly commands.

| NT build | MmMapIoSpace RVA | ntoskrnl.exe SHA-256 |
| --- | --- | --- |
| 3.1 build 511 | 0x4e846 | 3a73765d37b3254ae711a9043cdcd03ba1d22a3ca6b12737775224dbc99a305f |
| 3.5 build 807 | 0x2d184 | 53fbab64fc65db823540bb6987ffeac0b869b09744739c94eb5cdd1ecf3eea58 |
| 3.51 build 1057 | 0x1f9ce | 16a0f9e28f3e8fba93ff5383cb477667a0dc11b5726ca36805c5545836f20fe1 |

## Backend contracts

- 98 SE and Me use the VMM's recursive view to answer MmIsAddressValid.
  Windows 95 System Programming Secrets, "Page Tables and Global
  Memory", describes the 0xff800000 window. The implementation uses it
  because the WDM supplement has no directory-entry query. The Windows
  98 DDK VMM.INC lists _CopyPageTable, and the Windows 95 DDK KERNEL.DOC
  describes its missing-directory failure. The supplement first copies
  the directory view's PTE through that service. Publication requires the
  private WkW120QualifyPageQuery export and a qualified recursive view.
  If either is unavailable the supplement leaves the name unbound. The
  provider repeats qualification in the caller's address space. It requires a present
  mapping of CR3 before reading the directory slot, then verifies that
  the slot itself points back to CR3 before walking. The walk
  distinguishes missing directory entries, missing leaves, present large
  pages and their recursive aliases.
- 98 SE and Me delegate video mapping and unmapping to the native
  I/O-space pair after translating the cache selector. The Windows 98
  DDK's wdm.h declares MmMapIoSpace with a cache enum including
  MmWriteCombined. WKW120 considers the three names after the
  existing SE-or-later detection and leaves native providers in place.
- NT 3.1 through 3.51 delegate supported video maps and all paired unmaps
  to the native I/O-space pair. The x86 MmMapIoSpace entries in builds
  511, 807 and 1057 consume a Boolean CacheEnable from the low argument
  byte. The WC selectors are class C because those entries expose only
  cached and uncached mapping.
- Windows 95 supplies cached video mappings and releases their private
  ranges through _PageReserve, _PageCommitPhys and _PageFree. The
  Windows 95 DDK's KERNEL.DOC requires _LinPageLock for interrupt-time
  access to those mappings. On unmap or a failed PTE check, WINWDM
  passes the same page, count and flags to _LinPageUnLock while the
  pages are committed, then decommits and frees the range. VMM.H defines
  PC_INCR and PC_WRITEABLE. _CopyPageTable checks the resulting cache
  bits before the mapper publishes the address. UC and WC are class C
  for these services because _PageCommitPhys exposes no selector for
  either cache type. The older _MapPhysToLinear service has no inverse.
- These legacy 32-bit video providers refuse ranges reaching above
  4 GiB. The path has no supported mapping of physical frames above the
  backend's 32-bit physical range.
- Windows 95 and NT 3.1 load hosted PE images resident for their entire
  lifetime. Their by-handle fallback therefore already covers residency
  for handles from the hosted lock pair, including relock after paired
  unlock. NT 3.5 has the same residency rule, but its native unlock
  export expects a native handle. WDMHOST now consumes its own resident
  image handles and delegates other handles to the native unlock.
  XP-style pageable residency is unavailable for hosted images because
  these loaders allocate the whole image resident. NT 3.1 and 3.5
  also lack a native by-handle re-lock export for pageable system
  images. The existing hosted-pending classification stays until a
  guest reading of the hosted lock and unlock sequence.

## Host and guest readings

make -C src check runs wdxp_memory_test. Its fixtures cover missing
directories and leaves, an unavailable directory view, a wrong
directory frame, large pages, recursive aliases, all cache selectors,
range refusals, mapper failures, verified cache bits, unlock before
decommit and release for mapping rollback and unmap, and paired section
unlock routing. The WKW120 host test also
checks that each generated export has a callable target. Both tests
passed on the WSL build host, with 2101 checks in the WKW120 test.
The full make -C src check also exited 0.

MSVC 6 compiled the touched WDMHOST translation units and linked the
WKW120 supplement and the VMM images. The import check passed for both
supplement images and the six release VMM images.

Guest readings remain due for the SE and Me recursive window and the
live mappings on the target hosts, and for the resident section-lock
cycle on Windows 95 and the two early NT systems.

