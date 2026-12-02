# WDM 1.20 XP step 5: Memory and mappings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

This checkpoint covers the 17 kernel import pairs and 107 image import
occurrences assigned to step 5 of [design record 0063](../design/0063-wdm-120-xp-standard.md).
The two contiguous SpecifyCache exports retain their step 2 bindings.
The [provider matrix](wdm-120-surface/xp-step5-capabilities.csv) lists every
pair by profile. The [import comparison](wdm-120-surface/xp-step5-comparison.csv)
records default and option binding for each occurrence. The
[image comparison](wdm-120-surface/xp-step5-images.csv) tests each affected
image's full set of imports from the 148 pairs. The modeled default bindings
have zero new or cumulative losses. Both Windows 95 resource reports
carry forward as exact from step 4. The option now satisfies the
148-pair comparison for loose/tdpipe.sys on both 95 editions. The
protected controls carry forward from step 4. The reported WDM levels
stay at their existing gates.

## Providers

The common set is MmAllocateContiguousMemory, MmFreeContiguousMemory and
MmGetPhysicalAddress. Validity means MmIsAddressValid in the table below.
The nonpaged query is MmIsNonPagedSystemAddressValid. The section lock is
MmLockPagableSectionByHandle. Each map/unmap or allocate/free pair counts
as two rows.

| Profiles | Exact hosted or catalogued native | Option-only partial | Existing default pending qualification | Held in both modes |
|---|---|---|---|---|
| 95 retail and OSR2 | Common set and validity (4) | Nonpaged query (1) | Section lock (1) | Noncached allocation/free, video map/unmap, system and session views, secure/unsecure and user-page remap (11) |
| NT 3.1 and 3.50 | Native common set, both validity queries, noncached allocation/free (7) | None | Section lock (1) | Video map/unmap, system and session views, secure/unsecure and user-page remap (9) |
| NT 3.51 | NT 3.1 native set plus section lock, system views and secure/unsecure (12) | None | None | Video map/unmap, session views and user-page remap (5) |
| NT 4.0 | NT 3.51 native set plus video map/unmap (14) | None | None | Session views and user-page remap (3) |
| 98 FE, 98 SE and Me | Native common set (3) | None | None | Both validity queries, section lock, noncached allocation/free, video map/unmap, system and session views, secure/unsecure and user-page remap (14) |
| 2000 RTM, SP1, SP3 and SP4 | All 17 in each native export catalog | None | None | None in these catalogs |

The Windows 95 allocator verifies every frame in the VMM's returned
locked run before publishing it. A missing or discontinuous page
releases the original VMM handle. The opt-in nonpaged query returns
TRUE only inside the requested byte range of a live PG_SYS/PAGEFIXED
allocation recorded by WINWDM's contiguous allocator. It reports the
ownership snapshot at the time of the call. The ordinary validity
query reports the present bit. The Windows 2000 DDK declares the two
validity queries in ntddk.h at 12131 and 12137. Design record 0040
section 3.6 records the VMM page flags. The XP DDK declarations are listed
in 0063 section 7.4. See Microsoft's
[contiguous allocation contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-mmallocatecontiguousmemory)
and [validity query contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddk/nf-ntddk-mmisaddressvalid).

The existing resident-image section-lock fallback is still callable
by default on 95 and NT 3.1/3.50. The original audit marked it exact.
It keeps an address as the handle and has no reference state. Native
maintains a section handle and reference count and can lock again from
zero. Qualifying or replacing this fallback is the open implementation
point. Moving it behind the option now would lose SP3/modem.sys on both
95 editions and DRIVER/cyyport.sys, DRIVER/cyzport.sys,
DRIVER/otcsercb.sys and SP3/modem.sys on NT 3.1 and 3.50 in the 148-pair
comparison. Those losses are outside the section 8.2 allowance.
On early NT, check how the hosted fallback pairs with the winning
providers of MmLockPagableDataSection and MmUnlockPagableImageSection.
See Microsoft's [section lock lifetime](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/locking-pageable-code-or-data).

On 95 and 98/Me, qualify VMM cache attributes, alias exclusion and
symmetric teardown before adding noncached or video mapping providers.
On 98/Me, establish NTKERN page residency for native addresses.
Views, securely pinned user memory and user-page remapping each
require the native memory manager or equivalent ownership and
lifetime semantics. A refused operation must leave the address space
and all references unchanged.

## Host checks

The VMM memory fixture injects a gap and a missing page in a run,
exercises frame zero, the 4 GiB limit and size overflow, and compares
owned, interior, padding, foreign and freed addresses. It verifies
that a foreign or interior address cannot free the live allocation and
that a release requesting a different cache mode keeps it live. The
existing placement fixture also exercises low and high bounds,
fragmentation, alignment retry across a boundary and all three cache
requests for the cached-only path. The mutation test alters the free
cache check and then the ownership check in the production source.
The Windows 2000 stub fixture resolves all 17 modeled native entry
points through both kernel and HAL module lookups in both modes. It
also refuses an absent session mapping.

## Linked and guest readings owed

Build vmm and tests for WINWDM.386 and the five WWXP probes, host and
nt for legacy NT, w120 and wkw120vxd for 98/Me, and w120stub for the
2000 adopted path. Use w32 for the loader tools and class for
protected class-driver replays. Run the PE import allowlist check on
WWXPMEM.SYS, WWXPVAL.SYS, WWXPOWN.SYS, WWXPNC.SYS and WWXPSECT.SYS
and the existing image import checks on the changed VMM image.
Compare linked imports and runtime starts separately.

- On XP use all five WWXP images as controls. Record placement below
  16 MiB, each page frame, starting and ending physical addresses,
  positive validity answers, noncached page attributes and matched
  frees. For WWXPSECT observe the reference counts 1, 2, 1, 0, 1 and 0
  with paging pressure before reacquiring from zero.
- On 95 retail and OSR2 use kitload WINWDM.386 and LOADTEST. Run
  WWXPMEM and WWXPVAL with WdmApproximate off and on. Require WWXPOWN
  to fail binding at MmIsNonPagedSystemAddressValid with DriverEntry
  pending when off and to pass on the owned pages when on. Under the
  debugger verify rejection of a present foreign VA and a released VA
  by the opt-in query and confirm that a refused free leaves the run
  live. Repeat allocation under fragmentation and inspect that each
  successful page remains cached and fixed through the paired free.
  Require WWXPNC to fail binding in both modes. Run WWXPSECT to observe
  permanent residency and replay default binding of SP3/modem.sys.
  Carry forward the step 4 Windows 95 resource-report and importer
  replays on the same rebuilt WINWDM.386. Replay the loose/tdpipe.sys
  import set in both modes and record any
  unresolved imports or additional module dependencies before starting it.
- On NT 3.1, 3.50, 3.51 and 4.0 use WWXPMEM, WWXPVAL, WWXPOWN and
  WWXPNC with the option off and on. Check the resolved addresses
  against the loaded kernel and HAL. In WWXPNC verify both pages'
  cache bits, writable contents and free by the original base/size.
  Inspect all three WWXPSECT imports before running it on a hosted
  image. Run the lock cycle on native NT 3.51/4.0 and compare hosted
  lock handles and unlock pairing on the earlier profiles before
  invoking a lock cycle there. Replay default binding of the four
  early-NT section consumers listed above. On NT 3.51 and 4.0 read
  both native system-view calls using one scratch section through
  map, view access and unmap. For the secure pair, run the owner
  process through pin, refused deletion/protection change, unpin, and
  process exit with a live pin. On NT 4.0, read map and unmap on an
  enumerated scratch display aperture, recording flags and teardown.
- On 98 FE, 98 SE and Me run WWXPMEM with the supplement disabled,
  then with it enabled in both modes. Check that the three imports
  retain their native providers. Require WWXPVAL, WWXPOWN, WWXPNC and
  WWXPSECT to refuse binding on their held imports.
- On 2000 RTM, SP1, SP3 and SP4 adopt the probes and compare their
  IAT addresses with the running kernel in both modes. Read lookup
  results for all 17 names. Use a scratch driver for the mapping
  calls, comparing its IAT too. Repeat the native noncached, section,
  video, system-view and secure-pair readings above on the adopted path.
  In a scratch session exercise session view map, process-local
  access, unmap and session destruction. For user-page remapping use
  a disposable process and owned backing page. Check the returned
  address and protection, backing-page identity, cleanup on refusal
  and teardown when the process exits. Compare these runs to the
  corresponding XP control.
- Request the USB/host-controller and class rigs to replay the
  section 8.4 protected default loads and starts, including
  rdcuxhci.sys, rdcuehci.sys, XP portcls.sys and USBSTOR.SYS.
  Request a separate audited XP NDIS image import replay on NT
  3.51/4.0 for the native section lock.

This checkpoint records host checks and source inventories. Linked
image checks, cache-bit and page-residency readings, and actual
driver starts are owed.
