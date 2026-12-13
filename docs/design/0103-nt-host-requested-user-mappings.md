# 0103 - Requested user addresses for NT host locked-page mappings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Status: agreed. Recommended option, adopted as a delegated decision; not the maintainers' own pick. Row class: C (MmMapLockedPagesSpecifyCache, UserMode with a non-NULL BaseAddress, NT 3.1 to 4.0).

XP RTM, XP SP3 and Server 2003 map a locked MDL at a valid, free, page-aligned address in the current process and return the mapped base plus the MDL byte offset. An unaligned base or a span outside user space raises `STATUS_INVALID_ADDRESS`. A conflicting range raises `STATUS_CONFLICTING_ADDRESSES`, and resource failures raise regardless of `BugCheckOnFailure`.

On NT 3.1 to 4.0, `MmMapLockedPages(UserMode)` chooses the address. A section view cannot place the MDL's scattered frames at a chosen base. The host applies XP's alignment and user-range checks: the requested address plus the full page span must not wrap, and the span's last byte must not lie above the value of the kernel's exported `MmHighestUserAddress`, or `0x7ffeffff` if the export is absent (the XP SP3 kernel compares the inclusive last byte, so a span ending on the last user page passes validation). After validation, the host logs the refusal and raises `STATUS_NOT_SUPPORTED` for a valid requested address. This is a class C approximation. Calls with a NULL base continue through the legacy user mapper.

The XP SP3 x86 `ntoskrnl.exe` (5.1.2600.5512, SHA-256 `6005a1a1db35481612ef76856a609954990f058bfc42dfa7b0d43402bf3f3dcf`) enters its user mapping helper at RVA `0x5fd6c`. The helper indexes the cache translation table with the cache value and has no enum range check at that lookup. This gives no basis for a dedicated invalid-cache exception. The host retains its existing cache validation.

The x86 NT 3.1, 3.5, 3.51 and base 4.0 export tables examined lack `MmHighestUserAddress`. The NT 4.0 SP3 and SP6 uniprocessor and multiprocessor kernels examined export it. The SP6 `ntoskrnl.exe` has SHA-256 `a019784c86f2c8490961e492c6ec888b59a83eb484b53d825b0b5603f6992d12`. The host's published fallback was already a constant. Using the native value where it is exported avoids hard-coding the split on such a kernel. On a kernel that does not publish the value, the fallback cannot recognize a raised ceiling.

## Reserved system mappings

XP SP3 x86 `ntoskrnl.exe` sets `MDL_MAPPED_TO_SYSTEM_VA` and sets `MDL_PARTIAL_HAS_BEEN_MAPPED` on a partial MDL at RVA `0x5f492`. It stores the reservation base in `MappedSystemVa` and adds `ByteOffset` only to the return value. Unmap clears both flags at RVA `0x5f60a` and leaves the stored pointer alone. Server 2003 x86 `ntoskrnl.exe` (5.2.3790.0, SHA-256 `fad5112e971e296792a171cfaee0757f608d079a16c39cdb96137ddbd4d4532a`) does the same at RVAs `0x63811` and `0x62fbe`. The Server 2003 SP1 DDK (3790.1830), `kmarch.chm`, topic `MmMapLockedPagesWithReservedMapping`, describes the offset in the return value. The help file's SHA-256 is `2416aae879a7ecde53244500c1ce00132a40d94136106d53c2e2c2b053aa5501`. The XP DDK `wdm.h` macro `MmGetSystemAddressForMdlSafe` reads `MappedSystemVa` from a mapped MDL, so it yields the unadjusted base while the reservation is mapped.

The XP SP3 kernel's reserved map at RVA `0x5f2c1` and ordinary map at RVA `0x1787c` translate the requested cache type through the same table. Managed PFNs use their established cache attribute on a conflict. A managed PFN without an established attribute can adopt the request, and unmanaged I/O PFNs use the translated request. The legacy host uses cached PTEs for ordinary RAM and retains the requested translation for MDLs describing I/O space in both entry points. This is limited by the absence of the XP per-PFN attributes on the legacy host, including for RAM with an exceptional cache type.

The host keeps the reservation independent of the native user view. `MmUnmapLockedPages` uses the reserved teardown only for an address in the reservation or the exact end address left by a complete MDL advance. A failed PTE clear is logged, leaving the reservation and MDL live for a retry. The host's unlock and free paths return before releasing the backing pages or MDL in that case.

## Host tests

The host test exercises both values of `BugCheckOnFailure`, alignment and span validation, the exception for a valid requested address using both the fallback and an exported higher ceiling, and the absence of mapping and MDL changes on refusal. It also covers successful NULL-base mapping and the existing out-of-resources exception and rollback. Reserved mapping tests check nonzero byte offsets, stale VA fields after unmap, partial flags, RAM and I/O cache policy, an unrelated native user view, failed clears and retry. The MSVC 6 build and import check cover the host image.
