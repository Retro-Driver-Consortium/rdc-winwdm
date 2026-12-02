# 0064. Windows 95 resource reports, exact

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Status: proposed. It becomes agreed under the maintainers' blanket decision (roadmap question 11) once an independent review agrees it (`AGENTS.md`, "How work is done").

**Roadmap:** task 1.8, the exact-first step order of record 0063 section 5; the maintainers' decision that the two Windows 95 resource reports are made exact (maintainers, in the lane brief: "make the Windows 95 implementations of IoReportResourceUsage and IoReportResourceForDetection EXACT ... while keeping the existing drivers that rely on them loading (eqn, parport and rocket must still load)").

**Questions:** 595 to 599 (section 8).

## 1. What this replaces

Record 0063 held both names on Windows 95 in both modes under question 316(b) and question 594, because `src/kernel/vxd_hio.c` answered `STATUS_SUCCESS` and cleared the conflict flag without looking at any resource. This record makes them exact, so that the hold of question 594 ends for these two names: they bind in both modes, with and without `WdmApproximate`, as exact forms. Record 0063's sections 3.1, 5 (steps 3 and 4), 6 (question 594), 7 (the two rows) and 8.1 (the migration note, which names `SP3/parport.sys`, `SP3/rocket.sys` and `DRIVER/eqn.sys` as unable to load) are amended by this record; the sections themselves are edited by the batch that lands it.

Only the Windows 95 backend changes (`WINWDM.386`). On NT 3.1 to 4.0 the host (`src/host/hkernel.c`, `WDMHOST.SYS`) forwards the first name to the system's own routine and has none of the second; neither is touched.

## 2. The contract

The contract is the NT DDK's, as `ntddk.h` of the XP DDK 5.1.2600.1106 declares it (`IoReportResourceUsage`, line 17829; `IoReportResourceForDetection`, line 19471) and as its reference text describes it, with the routing of `ARBITER_REQUEST_SOURCE` (`ArbiterRequestLegacyReported`, `ArbiterRequestPnpDetected`) showing that the two calls feed the one arbiter of the system.

**Owners.** A driver (`DriverObject`) and, under it, a device (`DeviceObject`). `DriverList` is the resource list of the driver as a whole; `DeviceList` is the list of `DeviceObject`. A claim never conflicts with another claim of the same driver, whether kept for the driver or for one of its devices. `DriverClassName` names the class for the registry map and changes no result here.

**Resources.** In each `CM_FULL_RESOURCE_DESCRIPTOR` of a list: ports (`CmResourceTypePort`, `Start` and `Length`), memory (`CmResourceTypeMemory`), interrupts (`CmResourceTypeInterrupt`, `Level` and `Vector` are the same number on Windows 95: the IRQ) and DMA channels (`CmResourceTypeDma`, `Channel`). Other types (device specific, bus number) are accepted and not compared. Windows 95 has one resource space, CONFIGMG's, so the interface type and bus number of a full descriptor do not separate two resources.

**DMA channels** are never shared: two claims on one channel conflict even when both say shared (the intended choice, `vxd_res.h`).

**Sharing** (`ShareDisposition`): `CmResourceShareDeviceExclusive` conflicts with any overlapping resource of another owner; `CmResourceShareDriverExclusive` conflicts with any overlapping resource of another driver (the same driver's own claims do not count, as above); `CmResourceShareShared` conflicts with an overlapping resource that is not shared. An interrupt is shared only when both claims say shared; a system interrupt is shared when CONFIGMG marks it `WK_FIRQD_SHARE`.

**What a claim is compared with.**

1. The usage claims of other drivers (kept by the host, section 3).
2. Their detection claims (section 4).
3. The resources Windows 95 itself has allocated, which is what its resource arbiter holds: for every devnode of CONFIGMG's tree except those the reporting driver's own hosted Plug and Play nodes stand for, the allocated configuration (`CM_Get_Alloc_Log_Conf`: ports, memory ranges, IRQs, DMA channels). The system's devices (interrupt controller, DMA controller, timer, keyboard, the display adapter) are devnodes with allocated configurations, so they are found here and nowhere else. A devnode with no allocated configuration holds nothing. The tree is read at each call, never cached.

**IoReportResourceUsage.**
- The call replaces the owner's earlier claims: a non-empty `DriverList` replaces the driver's list, a non-empty `DeviceList` replaces the list of `DeviceObject`. `DriverList` and `DeviceList` both `NULL` or of no resources (size 0, or `Count` 0) release the driver's list and the list of `DeviceObject`; the result is `STATUS_SUCCESS`, `*ConflictDetected` `FALSE`.
- No conflict: the claim is recorded, `STATUS_SUCCESS`, `*ConflictDetected` `FALSE`.
- Conflict with `OverrideConflict` `FALSE`: nothing is recorded and the owner's earlier claims stay as they were; `STATUS_CONFLICTING_ADDRESSES`, `*ConflictDetected` `TRUE`.
- Conflict with `OverrideConflict` `TRUE`: the claim is recorded as the driver asked, `STATUS_SUCCESS`, `*ConflictDetected` `TRUE`.
- A list whose sizes do not hold what its counts say, or a null `DriverObject`, is refused with `STATUS_INVALID_PARAMETER` and changes nothing. `ConflictDetected` may be `NULL`, as the declaration makes it `OUT` and the 3.1 and 4.0 routines tolerate it; it is then not written.
- A driver's claims end when its image unloads; the hosted unload path releases them (the loader calls the release), so that a driver that does not release by hand leaves nothing behind.

**IoReportResourceForDetection.** Reports what a driver is about to probe. Conflicts are found as above. No conflict: the resources are claimed under the driver, `STATUS_SUCCESS`, `*ConflictDetected` `FALSE`; the driver's earlier detection claims are replaced. Conflict: nothing is claimed, `STATUS_CONFLICTING_ADDRESSES`, `*ConflictDetected` `TRUE`; there is no override. A call with no list (null, size 0 or no resources) releases the driver's detection claims. Detection claims conflict with other drivers' usage and detection claims, never with the same driver's own usage claims; a driver's usage report for what it detected does not need the detection released first.

Both calls run at `PASSIVE_LEVEL` and are serialised against each other by one lock. Both are safe from any thread of the host.

## 3. The claim table

One table of claims in the VMM backend, new file `src/kernel/vxd_res.c` with the two routines and the release called at unload, `src/kernel/vxd_res.h` for the pure part (range, share and interrupt comparison, the list walk and its validation) which the host test links without CONFIGMG. `vxd_hio.c` loses its two stubs and takes the two routines from `WkResExports` in its export table. The table keeps, per claim, the driver, the device (or none), the kind (usage or detection), the type, start, length and share disposition.

## 4. What stays, and what cannot be exact

- Windows 3.0, 3.1 and Windows for Workgroups have no CONFIGMG and no resource arbiter: their system resource set is empty, so only claims between hosted drivers conflict. The same code runs; the system walk is guarded as the other CONFIGMG uses are. This is the Windows 95 record's exactness; the Windows 3.x hosts have no other resource authority to compare with, and the reports say so in the log when the walk is absent.
- A resource that Windows 95 holds in no devnode (a legacy ISA card with no devnode) cannot be seen. The reports conflict only with what CONFIGMG and the host know.
- The XP arbiter also maps bridge windows and the PCI bus's translation; Windows 95's resources are the bus-relative values CONFIGMG gives, and nothing is translated.
- The registry map `HARDWARE\RESOURCEMAP` of the NT I/O manager is not written; no driver in the audit reads it.
- Two devices of one driver never conflict with each other, whatever their sharing, and a driver's detection claims belong to the driver whatever `DeviceObject` the call names; both follow the owner model of section 2. A non-empty pointer with a size of 0, and a null pointer with a size, are taken as no list (the pointer is what the DDK's routines read).
- The exclusion of the reporting driver's own hosted nodes applies once the driver is attached to the node's device chain. A report made from `DriverEntry`, before `AddDevice`, of resources CONFIGMG has already allocated to the driver's own devnode conflicts with that allocation, as on NT for resources the Plug and Play manager owns.
- The walk of CONFIGMG's tree is bounded (4096 nodes, a loop guard). A walk cut short by the bound, a loop or a CONFIGMG failure sees only the nodes it reached; it does not refuse the report.

## 5. How it is tested

- **Host test** `src/qa/vmm_res_test.c` (new), the pure part and the routines over a model CONFIGMG tree: every case of section 2, one resource type at a time and in mixed lists; shared and exclusive pairs; same-driver claims; replace and release; the failed report keeping the earlier claim; the override; detection claims; a system conflict; the hosted node excluded; the walk's bounds; malformed lists. Each case has an altered copy that must fail.
- **Guest reading** with `WKRRA.SYS`, `WKRRB.SYS` and `WKRRC.SYS` (`src/qa/resreport_drv.c`, built by `build_msvc.py`'s `tests` group), one image from one source that makes the calls of section 2 from `DriverEntry`, loaded in the order A, B, C by `LOADTEST.EXE` through the `kitload` image of `WINWDM.386`, after `WKRRD.SYS`, a survey that claims nothing and shows which interrupts, DMA channels and ranges the guest's own devices hold; the lines `RR <role><number> <status> <conflict>` they write to the debug console are checked by `src/qa/resreport_check.py` against the answers of section 2. The same image runs on Windows XP, where it gives the XP contract's answers (owed; section 6).
- **Loading** of `eqn.sys`, `parport.sys` and `rocket.sys` (XP SP3 `DRIVER.CAB` and `SP3.CAB`; their SHA-256 are in the guest record) by `LOADTEST.EXE` on Windows 95 retail and OSR2, before and after: the imports resolve, and `DriverEntry` returns the same status with the change as without it.
- **The RDC USB drivers** (`rdcuxhci.sys`, `rdcuehci.sys`) still load and start by the rdc-usb-windows rig.

## 6. Not read

A reading of the same image on Windows XP, which would settle the points the DDK text leaves open: the status of a refused report (section 2 takes `STATUS_CONFLICTING_ADDRESSES`), whether a failed replace keeps the earlier claims, the detection rules. Until it is read, these are the DDK text's reading and not an XP reading, and this record does not call them read. Windows 95's system resource set is what CONFIGMG gives; a real machine's legacy devices are not read.

## 7. Questions

- **595: The status of a refused report.** (a) `STATUS_CONFLICTING_ADDRESSES` with `*ConflictDetected` `TRUE`, nothing claimed. (b) `STATUS_SUCCESS` with `*ConflictDetected` `TRUE` and nothing claimed. **Recommended: (a).** It is the NT DDK's reading and what the drivers in the audit test for.
- **596: A failed replace.** (a) The owner's earlier claims stay. (b) They are released first. **Recommended: (a).** A driver that probed a second range and failed keeps the first.
- **597: Unload.** (a) The loader releases a driver's claims when it unloads the image. (b) Only the driver's own release. **Recommended: (a).** Nothing outlives its owner here, as nothing does on NT after a restart.
- **598: Windows 3.x.** (a) The same code with an empty system set. (b) The two names unsupplied there. **Recommended: (a).** Drivers that import them keep loading.
- **599: The XP reading.** (a) Take it before the record is called agreed. (b) After. **Recommended: (b).** The reading is owed in any case and needs an XP guest rig this repository does not have.

Questions 595 to 599 are taken as recommended under the maintainers' blanket decision pending the independent review, and are not recorded as the maintainers' answers.
