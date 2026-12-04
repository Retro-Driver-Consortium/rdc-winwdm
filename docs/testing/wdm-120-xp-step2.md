# WDM 1.20 XP step 2: PCI bus data and SpecifyCache

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

This record covers [0063](../design/0063-wdm-120-xp-standard.md), section
5, step 2. The Windows 95 PCI provider starts from
[0065](../design/0065-windows-95-pci-bus-data.md). The NT registry and
cache paths start from [0066](../design/0066-nt-host-registry-query-and-cache-pair.md).

## Providers and limits

| Backend | PCI names in step 2 | SpecifyCache allocate/free |
|---|---|---|
| 95 retail and OSR2 | Both default-bound. Mechanism 1 PCI contract passes the host model. Native XP comparison and retail start are pending. Non-PCI calls return zero in both modes. | Partial and default-bound. Only cached pages are returned. The VMM receives the physical page limits and the result is checked before publication. An allocation crossing a boundary is retried with power-of-two alignment. The SpecifyCache free requires a matching base, size and cache policy. |
| NT 3.1 and 3.50 | Existing HAL and hosted PCI routes. | Partial and default-bound through the record 0066 host provider. Cached allocation and the guarded uncached path need guest readings on both releases. |
| NT 3.51 | Existing HAL and hosted PCI routes. | Partial and default-bound. Record 0066 read cached and both uncached types on uniprocessor non-PAE x86. |
| NT 4.0 | Existing HAL and hosted PCI routes. | Partial and default-bound. Record 0066 read cached allocations and uncached refusals caused by a 4 MB alias. The page split is owed under question 621. |
| 98 FE, 98 SE, Me | Native exports listed on each edition. | Held in both modes. Neither member is in the edition's NTKERN catalog or offered by the supplement. |
| 2000 RTM, SP1, SP3, SP4 | Native HAL exports. | Native in all four kernel catalogs. The stub's system resolver returns both modeled native addresses with the option off and on. Runtime reads of the adopted path are owed. |

The VMM backend uses the same page allocator as its other contiguous
allocations. It supplies the requested minimum and maximum page to
`_PageAllocate` and checks the returned span. The second allocation
attempt can miss a fitting run whose base lacks the chosen alignment.
The cached subset also requires enough memory within the 32-bit range
and an available allocation record. The earlier VMM provider silently
served cached pages for other requested policies. Those requests now
fail before acquiring any page. A matching cached allocation can also
be released by the ordinary contiguous free.

For 95, the missing cache capability is a verified policy transition on
the VMM-owned pages, with all aliases accounted for and the original
policy restored before release. 98/Me lack a verified native pair or a
VMM allocation route that preserves native WDM provenance. NT's host
resolver prefers system exports when they are present, then uses the
0066 provider on the legacy releases. That provider lacks WC/USWC,
multiprocessor shootdown and a PAE page-table walk. Questions 621 and
622 record the requested follow-up. No backend uses a conflicting
alias as a substitute for the requested cache mode.

On 95, the mechanism 1 cycles preserve CF8 while interrupts are masked.
The HAL path rejects a bridge whose primary bus disagrees with the bus
being scanned or whose secondary-to-subordinate window is invalid. The
host fixture covers narrow writes, an endpoint with read-only vendor
and device IDs, invalid and absent functions and buses, large lengths,
and non-PCI refusal. Mechanism 2, the XP HAL's Type 1 bridge-write
behavior, and the system bus owner's behavior on the two editions
remain open PCI checks. Both protected PCI names still resolve from
the default table.

The paired memory API's parameters and documented free route are
described by [the allocator](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddk/nf-ntddk-mmallocatecontiguousmemoryspecifycache)
and [the matching free](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddk/nf-ntddk-mmfreecontiguousmemoryspecifycache).
The bridge-write caveat is in [the offset write documentation](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddk/nf-ntddk-halsetbusdatabyoffset).

## Import comparison and drivers affected

[The capability matrix](wdm-120-surface/xp-step2-capabilities.csv) and
[the comparison](wdm-120-surface/xp-step2-comparison.csv) cover 13
profiles and the 66 import occurrences of the four XP-extra pairs in
the tracked audit. The comparison includes the protected PCI imports of
`rdcuxhci.sys` and `rdcuehci.sys` and the affected registry and cache
checks from the 466-name surface. It shows zero default import losses
against the original audit and against the starting providers. This
compares name bindings at source and catalog level. Driver starts and
linked-image import comparisons are still owed. The host's merged
`RtlQueryRegistryValues` path is included as a comparison row.

On 98/Me, `ZwSetValueKey` and `ZwDeleteKey` bind natively.
The supplement registers `ZwDeleteValueKey` after the question 502
handle readings on all three systems. The partial default `MmMapLockedPagesSpecifyCache` remains
available to `portcls.sys`, `ks.sys`, `stream.sys` and `USBSTOR.SYS`
per section 8.4. There is no new gate or reported-level promotion.

The SpecifyCache allocation import users from the audit are
`ac97intc.sys`, `hdaudbus.sys`, `scsiport.sys`, `usbport.sys`,
`agp440.sys`, `agpcpq.sys`, `alim1541.sys`, `amdagp.sys`,
`gagp30kx.sys`, `nv4_mini.sys`, `sisagp.sys`, `uagp35.sys` and
`viaagp.sys`. Of these, `ac97intc.sys`, `hdaudbus.sys`,
`scsiport.sys` and `nv4_mini.sys` import the matching free. Import
lists do not reveal the requested modes or placement. In particular,
any of these callers relying on a previously accepted noncached
request on 95 can now see allocation failure even though it binds.
Audit that path before merge.

The cache-only default-load exposure if the pair is later gated is the
projection in 0063 section 8.2: one image each on 95 retail, 95 OSR2,
NT 3.1 and NT 3.50, and nine each on NT 3.51 and NT 4.0. For 98/Me
the audited import users already lack this pair. Keeping the real
cache policy, placement and matched free is a prerequisite to any
later gate.

## Checks and readings owed

Host coverage: `vmm_pci_test`, `vmm_mem_test`, the existing NT
`hpure_test`, `wkw120stub_test`, and the step 2 manifest. The
`wdxp_step2_alter` checks compile and run the production VMM sources
and detect offset rounding, shortened writes, non-PCI acceptance, a
swapped cache mode and a free crossing allocation families.

The full WSL host suite passed. The NT pure test passed 1211 checks,
and the Windows 2000 stub test passed 99. All five alterations were
caught. The text and shared-list checks also passed.

Build groups for the reading: `nt class host vmm tests`. Add `w120`
for the 2000 stub and `wkw120vxd` for the 98/Me supplement. Use `w32`
if the guest loader tools must be rebuilt. Check both probe images
against their own import allowlists after linking.

- Read `src/qa/wwxppci.c` as `WWXPPCI.SYS` on 95 retail and OSR2,
  with QEMU EDU at 00:06.0 and slot 31 unused. Read the same matrix
  against the XP HAL and compare transfer counts. On each 95 edition
  read `rdcuxhci.sys` and `rdcuehci.sys` import resolution and start
  with the option off. Repeat the probe with the option on.
- Read `src/qa/wwxpcach.c` as `WWXPCACH.SYS` on both 95 editions,
  all four NT host releases, and through the adopted stub on 2000
  RTM, SP1, SP3 and SP4. Compare stub bindings with native kernel
  addresses and read allocation/free and cache policy. The new probe
  logs placement and cache requests. Use existing `WKQCP.SYS` for
  NT cache-bit and restoration observations.
- Confirm refusal of the cache pair on 98 FE, 98 SE and Me while the
  native ordinary contiguous routines still resolve. Read the affected
  protected class and storage drivers with their dependencies, including
  the `USBSTOR.SYS` and `usb8023.sys` cases from 0063 section 8.4.
  Record guest start and failures separately from resolved imports.

No new Microsoft compiler build or guest reading is recorded here.
