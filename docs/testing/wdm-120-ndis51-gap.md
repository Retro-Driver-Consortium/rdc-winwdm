# The WDM 1.20 and NDIS 5.1 surfaces: names, each backend's cover, and what closing them would take

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

A measurement for the question whether WDM 1.20 (roadmap task 1.5, the level of Windows XP) and NDIS 5.1 (the NDIS level of Windows XP) can be in the first release. It is a reading of files and source only: no driver code was changed, nothing was built, and nothing was run in a guest. The level a kit's header states is not a level a system implements, and nothing here says a hosted driver works. No roadmap task is ticked or changed.

The lists are beside this note, under `docs/testing/wdm-120-surface/`:

| File | Rows | What it holds |
|---|---|---|
| `wdm120-surface.csv` | 466 | every name of the XP target's `wdm.lib`: its module, whether the 1.10 library has it, whether `WINWDM.386`'s second stage and the host's tables supply it, and where the host finds it on each NT release |
| `wdm120-new.csv` | 112 | the names the 1.20 library has and the 1.10 library has not, with the class of each missing name on each backend |
| `ndis51-new.csv` | 22 | the names the XP target's `ndis.lib` has and the 5.0 library has not, with what `WKNDIS.SYS` supplies and the class of each |
| `demand.csv` | 127 | every import of a 1.20 or 5.1 name, and the class of the name's gap on each backend, in the three driver repositories read |

## 1. What was read

The kits, each file with its SHA-256:

| File | Kit | SHA-256 | What it gave |
|---|---|---|---|
| `lib/wxp/i386/wdm.lib` | Windows XP DDK 5.1.2600.1106 | `ba03eb11caa652940cec9d88146260fcd2a64aaef08158689d31bad5428cbe23` | 466 names: the 1.20 surface |
| `inc/ddk/wdm/wxp/wdm.h` | the same | `1d14187a396f66b9b74d50acaa7b6367fa9f28b5c48b79788f6895b9e16c6ba9` | `WDM_MAJORVERSION` 1 and `WDM_MINORVERSION` 20h, the level's own statement |
| `lib/wxp/i386/wdm.lib` | WDK 7.1, 7600.16385 | `20a009f9c34b3bbf464b82d51846ed10a063fda7958ed023d381b26f9926e887` | the same 466 names, a cross-check |
| `inc/ddk/wdm.h` | WDK 7.1 | `f9765604e76bdb36b3456b11ec5a22db4be09dbb5154563390aa0440781e148d` | `WDM_MAJORVERSION` 6, `WDM_MINORVERSION` 0: this kit's header is not the 1.20 statement |
| `lib/wxp/i386/ndis.lib` | WDK 7.1, 7600.16385 | `3048c32f6409be39d609a75847df5195c11152ae6bf37d71d2a7c3218f533df4` | 276 `NDIS.SYS` names: the requested XP-target 5.1 library, 22 above the 5.0 list |
| `lib/wxp/i386/ndis.lib` | Windows XP DDK 5.1.2600.1106 | `7052f1fbe1cffb3f6256efe96d4f840b691e04f4fde9ccb8dd11e54e9c2f24c5` | 275 names: the older 5.1 library, the 276 less `NdisDeregisterTdiCallBack`, measured separately |
| `libfre/i386/wdm.lib` | Windows 2000 DDK 5.00.2195 | `deaa3f2a63bfa4cb7f4ba641fc8529dd7758263709611abc67db904fb59f2fb0` | 354 names: the 1.10 surface of record 0005 |
| `libfre/i386/ndis.lib` | the same | `4f88d029853f32b1fdcc605cbaa30096f8d23b69726a64e1b13d9dc0b7a9e2a6` | 310 `NDIS.SYS` names: the 5.0 surface |

The names were read from the libraries themselves with `src/qa/wdm_level_surface.py`'s archive reader; nothing was parsed from a header, and no file of a kit was copied or tracked. The backends were read as record 0005 read them: `src/qa/wdm_level_surface.py` for `WINWDM.386`'s second-stage tables and the host's tables, and `src/qa/host_resolve.py` for where the host finds a name on NT 3.1, 3.5, 3.51 and 4.0, which needs each system's own `NTOSKRNL.EXE` and `HAL.DLL` supplied beside the tree. The method is checked against record 0005: of the 354 names of 1.10, the VMM backend supplies 349, the five structured-exception names absent, which agrees with the roadmap's note on task 1.4 after the file services came in; record 0005 read 344 before them.

The drivers' imports were read from three repositories, read only:

- **usb-wdm-free:** every `imports*.txt` list under `src/` (28 files) and every x86 image under `free/` (37 of its 52 `.sys` files).
- **usb-wdm-nonfree:** every x86 image under `non-free/` (102 of its 174 `.sys` files), each one's PE import table read by a reader written for this note and not tracked.
- **rdc-usb-class-drivers:** its 16 `scripts/imports/*.imports` lists and `scripts/imports/usbndis5.measure`; the repository builds no image.

The three repositories' commits and the hashes of the files read were not recorded when the readings were taken, and the reader is not tracked, so the demand figures are single readings that this note does not let a fresh clone reproduce exactly. For a re-reading, the heads of the three repositories when this note was merged were `8f8ad83c33aa0f3f916b4b37bfa3caf1bdbee30b` (usb-wdm-free), `fad7ca543eb8d5f08ac51d28b06dd05c59ce240d` (usb-wdm-nonfree) and `c7a00876e3f2b8d2aa63e71a71b19cfcaec472fe` (rdc-usb-class-drivers); whether the lane read those heads is not recorded.

**Not read, and not measured:** no guest; no behaviour of any name a backend would add, and none of the system's own routines that the host already resolves; nothing on Windows 3.0, 3.1 or Windows for Workgroups 3.11; no build, and no check that a driver would load. The demand from nonfree images is third-party binaries' imports; whether those images would run under WINWDM is not read. The usb-wdm-free NDIS 5.1 lists are x64 declarations; the x86 lists and images were read instead.

## 2. The WDM 1.20 surface

**466 names, 444 from `ntoskrnl.exe` and 22 from `hal.dll`.** All 354 names of the 1.10 library are in it, and no name of 1.10 is gone; 112 are new. The new names are 112 of the 466, and every one is imported from `ntoskrnl.exe`; no HAL name is new.

Grouped, the 112 are:

| Group | Names | Count |
|---|---|---|
| Executive resources (ERESOURCE) | the acquire and release forms, the two shared-acquire variants, the waiter counts, the owner pointer | 15 |
| Bitmaps (`Rtl*Bits*`, `RtlInitializeBitMap`) | the set, clear, find and count forms | 21 |
| WMI (`IoWMI*`, `Wmi*`) | open, query, set, execute and trace | 14 |
| Memory (`Mm*`) | MDL advance, mapping addresses, MDL pages, verifier queries | 11 |
| Kernel (`Ke*`) | interrupt spin locks, APC state, bugcheck callbacks, runtime, device queue | 9 |
| Security descriptors (`Ob*`, `Rtl*SecurityDescriptor`) | reference, query, length, validity | 10 |
| I/O manager (`Io*`) | cancel-safe queues, synchronization events, stack limits, reuse, asynchronous target-device notices, completion routines | 13 |
| Others | `Cm` callbacks 2, `ExAllocatePoolWithTagPriority`, `ExFreePoolWithTag`, `ExLocalTimeToSystemTime`, `ExSystemTimeToLocalTime`, `ExIsProcessorFeaturePresent`, `ExVerifySuite`, `InterlockedPop/PushEntrySList`, `PoRequestShutdownEvent`, `RtlHashUnicodeString`, `RtlInt64ToUnicodeString`, `RtlPrefetchMemoryNonTemporal`, `Zw` 5 | 19 |

The list is `wdm120-surface.csv`; the new ones are `wdm120-new.csv`.

## 3. Each backend's cover

| Backend | Of the 466 | Of the 112 new |
|---|---|---|
| `WINWDM.386`, second stage | 365 | 16 |
| Driver host, NT 3.1 | 409 | 55 |
| Driver host, NT 3.5 | 410 | 56 |
| Driver host, NT 3.51 | 410 | 56 |
| Driver host, NT 4.0 | 412 | 58 |

The VMM backend's 16 are 10 executive-resource names it took in design record 0025, `ExFreePoolWithTag`, `IoReuseIrp`, `KeAcquireInterruptSpinLock`, `KeReadStateEvent`, `KeReleaseInterruptSpinLock` and `ZwDeleteValueKey`. The host's own tables carry 28 of the 112; the rest it resolves are the systems' exports, or the host's tables where a release lacks the name. The host's small differences by release: NT 3.1 lacks `ZwSetInformationFile` and the host does not supply it there, and NT 4.0 exports `ObGetObjectSecurity` and `ObReleaseObjectSecurity`, so they are a gap only on the other three.

## 4. The gap, by class

Of the 112, a gap on at least one backend is 99 names: 68 trivial, 21 moderate, 10 hard. Counted per backend, a name supplied by the system on a release is no gap there:

| Backend | Missing | Trivial | Moderate | Hard |
|---|---|---|---|---|
| `WINWDM.386`, second stage | 96 | 67 | 22 | 7 |
| Driver host (union of the four releases) | 57 | 40 | 7 | 10 |

The classes are the task's: **trivial** a stub or simple wrapper, or code the tree already has and the tables do not name; **moderate** real logic that is pure, with no kernel facility behind it; **hard** needing a kernel facility the system lacks; **not possible** none is recorded. `wdm120-new.csv` gives the class and a line of why for every name on every backend. The groups:

- **Trivial, 67 on the VMM, 40 on the host.** `kernel/bitmap.c` already implements all 21 bitmap names and `kernel/csq.c` the four `IoCsq*` names, both host-tested (`bitmap_test`, `csq_test`), but neither is in the export tables a hosted image resolves; the host does not link either file. The WMI names are stubs by record 0005's WMI design; the verifier queries answer FALSE. The rest are short wrappers and constant answers: stack limits, the device queue by key, a tagged pool allocation with a priority, the interlocked S-lists, the security-descriptor reference stubs, `RtlPrefetchMemoryNonTemporal` and `ZwFlushKey`.
- **Moderate, 22 on the VMM, 7 on the host.** The executive-resource forms the VMM lacks, `CmRegisterCallback` and `CmUnRegisterCallback` over the VMM's own registry, the local-time conversions, the asynchronous target-device notice, bugcheck callback lists, MDL advance, object security, shutdown events, the pure security-descriptor builder and validator, symbolic-link objects, file information, and on the host the two interrupt spin-lock forms.
- **Hard, 7 on the VMM, 10 on the host.** `KeQueryRuntimeThread`; `MmAllocateMappingAddress`, `MmAllocatePagesForMdl`, `MmFreeMappingAddress`, `MmFreePagesFromMdl`, `MmMapLockedPagesWithReservedMapping` and `MmUnmapReservedMapping`; on the host also `CmRegisterCallback` and `CmUnRegisterCallback`, and `ZwSetInformationFile` on NT 3.1.

No name is classed not possible. The WMI group is the nearest: the systems collect no WMI data, so a driver that asks for data cannot be served, but the names themselves can be supplied as stubs, as record 0005 already does for `IoWMIWriteEvent` and `IoWMIRegistrationControl`.

## 5. NDIS 5.1

The WDK 7.1 XP-target `ndis.lib` has 276 `NDIS.SYS` names; the 5.0 library has 310. Twenty-two names are added and 56 dropped. Of the 22, `WKNDIS.SYS` exports one, `NdisGetVersion`, since section 10, and lacks 21; its 95 exports are 92 of the 276 names and three of the host's own (`DllInitialize`, `WkNdisAnchor`, `WkNdisNodes`); the 15 added to the 64 first measured are `NdisGetCurrentSystemTime`, `NdisGetSystemUpTime`, `NdisInterlockedIncrement`, `NdisInterlockedDecrement`, `NdisInterlockedInsertHeadList`, `NdisMRegisterAdapterShutdownHandler`, `NdisMDeregisterAdapterShutdownHandler`, `NdisInitializeEvent`, `NdisSetEvent`, `NdisResetEvent`, `NdisWaitEvent`, `NdisScheduleWorkItem`, `NdisInitUnicodeString`, `NdisInitializeString` and `NdisQueryBufferSafe`, each in the 276 (record 0030, section 3.4), and the 15 after them are `NdisMSetPeriodicTimer`, `NdisOpenFile`, `NdisMapFile`, `NdisUnmapFile`, `NdisCloseFile`, `NdisOpenConfigurationKeyByName`, `NdisMRegisterDevice`, `NdisMDeregisterDevice`, `NdisReadPciSlotInformation`, `NdisWritePciSlotInformation`, `NdisMSynchronizeWithInterrupt`, `NdisMCompleteBufferPhysicalMapping`, `NdisUnchainBufferAtBack`, `NdisMRegisterUnloadHandler` and `NdisMRemoveMiniport`, each in the 276 too (record 0030, section 3.4d); none of the 22 is among them. All 92 but `NdisGetVersion` are also among the 310 names of the 5.0 library. The 22, by class:

| Class | Names |
|---|---|
| trivial (11) | `NdisDeregisterTdiCallBack`, `NdisGeneratePartialCancelId`, `NdisGetPacketCancelId`, `NdisGetPoolFromPacket`, `NdisGetRoutineAddress`, `NdisGetSharedDataAlignment`, `NdisGetVersion`, `NdisMGetDmaAlignment`, `NdisPacketSize`, `NdisSetPacketCancelId`, `NdisSetPacketStatus` |
| moderate (11) | `NdisAllocateFromBlockPool`, `NdisCancelSendPackets`, `NdisCopyFromPacketToPacketSafe`, `NdisCreateBlockPool`, `NdisDestroyBlockPool`, `NdisFreeToBlockPool`, `NdisGetFirstBufferFromPacketSafe`, `NdisIMGetCurrentPacketStack`, `NdisIMNotifyPnPEvent`, `NdisQueryPendingIOCount`, `NdisSetTimerEx` |
| hard | none |

The older XP DDK's 5.1 library, 275 names, has the same 21 names and the same 56 dropped; `NdisDeregisterTdiCallBack` is its one difference from the WDK 7.1 library, and its 21-name delta is stated here separately, not counted twice. `NdisDeregisterTdiCallBack` is the removal half of a pair: `NdisRegisterTdiCallBack`, a 5.0 name the host also does not export, installs a TDI register callback and a PnP handler, and the deregister takes no arguments and clears the registration. With none registered it is a stub, which is why it is classed trivial; a host that supplied the registration half would owe its behaviour, and that gap is not sized here. No image or list read imports `NdisDeregisterTdiCallBack`.

The 56 dropped names are the `Eth*`/`Fddi*`/`Tr*` filter library and the older MAC and adapter services; a 5.1 miniport does not import them, and `WKNDIS.SYS` already supplies the few of that family a 5.0 miniport imports (`EthFilterDprIndicateReceive`, `EthFilterDprIndicateReceiveComplete`).

The names are necessary but not sufficient. Design record 0030, section 3.4, has the host accept NDIS 5.0 characteristics and refuse 5.1 with `NDIS_STATUS_BAD_VERSION` (question 204); a 5.1 host must accept 5.1, implement the 5.1 characteristics' handlers and the behaviour the 22 names imply. That work is not in a library's name list and is not measured here.

## 6. Demand: what the drivers import

**No image or declared list of usb-wdm-free or rdc-usb-class-drivers imports any of the 112 or the 22.** That is 37 x86 images and 28 lists of usb-wdm-free, and 16 lists and `usbndis5.measure` of rdc-usb-class-drivers. The RDC drivers' NDIS 5.1 lists are, in practice, 5.0 sets.

**The nonfree images do import new names**, all of them third-party binaries for Windows 2000, XP, Vista and 7. Ten distinct WDM names and one NDIS name, with the number of x86 images importing each and the backends that lack it:

| Name | Images | VMM backend | NT driver host | Class of the gap |
|---|---|---|---|---|
| `NDIS.SYS!NdisGetVersion` | 35 | not an NDIS name there | not an NDIS name there | trivial; `WKNDIS.SYS` lacks it |
| `NTOSKRNL.EXE!ExFreePoolWithTag` | 31 | supplied | supplied | none |
| `NTOSKRNL.EXE!IoReuseIrp` | 16 | supplied | missing | trivial |
| `NTOSKRNL.EXE!ExAllocatePoolWithTagPriority` | 7 | missing | missing | trivial |
| `NTOSKRNL.EXE!IoWMIOpenBlock` | 7 | missing | missing | trivial |
| `NTOSKRNL.EXE!IoWMIQueryAllData` | 7 | missing | missing | trivial |
| `NTOSKRNL.EXE!IoCsqInitialize` | 6 | missing | missing | trivial |
| `NTOSKRNL.EXE!IoCsqInsertIrp` | 6 | missing | missing | trivial |
| `NTOSKRNL.EXE!IoCsqRemoveNextIrp` | 6 | missing | missing | trivial |
| `NTOSKRNL.EXE!InterlockedPushEntrySList` | 4 | missing | supplied | trivial |
| `NTOSKRNL.EXE!InterlockedPopEntrySList` | 2 | missing | supplied | trivial |

The XP-target images among them import `ExFreePoolWithTag`, `IoReuseIrp`, `IoCsqInitialize`, `IoCsqInsertIrp`, `IoCsqRemoveNextIrp` and `NdisGetVersion`; the rest are Vista and 7 builds. `demand.csv` has one row per import, by image. Which image of a name's several was counted is the image's list under its own target folder.

The one NDIS 5.1 name real drivers import is `NdisGetVersion`, in 35 x86 images of the nonfree repository. None of the four NDIS 5.1 x64 lists usb-wdm-free declares names any of the 22, and `NdisDeregisterTdiCallBack` is imported by no image or list read.

## 7. What closing the gaps would take

The figures below are the counts above times three stated rates, not a plan and not a reading: **trivial 0.25 lane-day**, **moderate 1.5**, **hard 4**, each including a host test and review, and altered copies where logic changes. A name whose code the tree already has (the bitmap and CSQ groups) is counted at the trivial rate. Where one source serves both backends the name is counted once; where the two backends need separate code (the hard memory names), the per-backend counts are the better measure and the union is a lower bound.

| Work | Trivial | Moderate | Hard | Rough lane-days |
|---|---|---|---|---|
| WDM 1.20, every gap (99 names, union, worst class) | 68 | 21 | 10 | about 90 |
| WDM 1.20, the names real drivers import (9 names) | 9 | 0 | 0 | about 3 |
| NDIS 5.1, every gap (22 names) | 11 | 11 | 0 | about 19 |
| NDIS 5.1, the names real drivers import (1 name) | 1 | 0 | 0 | under 1 |

To these names-only figures must be added what a name list does not show: for WDM 1.20, the level a host reports and the behaviour of every name it would newly supply (record 0005's rule that a name supplied is not a level implemented), and, for a host to report 1.20, every name of the level on every host including Windows 3.x; for NDIS 5.1, the version gate and the 5.1 handlers; and, for both, the guest readings. Those are not sized here. Closing every WDM 1.20 name, about 90 lane-days, is not the same as implementing the level; closing the 9 WDM names real drivers import, about 3, would not make any host report 1.20 and would serve only third-party images, not an RDC driver.

What the figures say for the release question, not as a decision (it is the maintainers'): WDM 1.20 as a level is not affordable in the first release on its names alone, about 90 lane-days with the level's behaviour and readings on top, and no image or list of the RDC repositories read needs a 1.20-only name; the 9 names third-party images do import are about 3 lane-days, and a host would not report 1.20 for them. NDIS 5.1's full set of 22 names is about 19 lane-days, with the version gate and the 5.1 handlers on top; its one name with real demand, `NdisGetVersion`, is trivial. The roadmap already places WDM 1.20 in release 2 (question 246) and NDIS 5.0 first with 5.1 the target (Phase 6's levels); this note changes neither.

## 8. Open points

- The level of WDM 1.20 is the XP DDK's header; the WDK 7.1's own `wdm.h` is WDM 6.0, and its `wxp` library is the cross-check. The two `wxp` `wdm.lib` name lists agree exactly; the two `wxp` `ndis.lib`s differ by `NdisDeregisterTdiCallBack`, which the WDK 7.1 library has and the XP DDK's has not. The 5.1 gap is measured on the WDK 7.1 library the task names, and the XP DDK's 21-name delta is stated beside it.
- The host resolves many of the 112 from the systems' own kernels and HALs. Whether those routines answer a 1.20 driver as XP's do on these older kernels is not measured, and a host table entry does not make the system's routine a 1.20 one.
- `WINWDM.386` supplies 16 of the 112 but reports WDM 1.0 by the maintainers' decision, and nothing is read on Windows 3.x. The class of each gap is the same on every Windows 95/3.x image (one table set), but no driver start was read there for this note.
- The WMI names can be stubs, as record 0005's design already has WMI; a driver that needs WMI data cannot be served on these systems. That is a limit of the systems, not of the names.
- `NdisGetVersion` is the one 5.1 name with real demand; the rest of the 22 are not imported by any image read. Whether a 5.1 miniport that registers 5.1 would run under `WKNDIS.SYS` once the gate and the names are in is not measured.
- `NdisDeregisterTdiCallBack` is counted trivial because the host registers no TDI callback; `NdisRegisterTdiCallBack`, a 5.0 name `WKNDIS.SYS` also lacks, would be owed by a host that served the pair, and that 5.0 gap is not sized here. No driver read imports either.
- The nonfree images are third-party; the demand is theirs, and whether they load under WINWDM is not read. The usb-wdm-free NDIS 5.1 lists are x64 declarations; no x86 5.1 list or image was read, because the package's x86 images are the 5.0 builds.
- Nothing was built and no guest was run. The behaviour of any newly supplied name, and the readings task 1.5 and NDIS 5.1 would need, are owed.

## 9. Update: the trivial names closed

`docs/testing/wdm-120-trivial-names.md` closes the trivial names on both backends, names only and host-tested: 57 of the 67 on `WINWDM.386` and 33 of the 40 on `WDMHOST.SYS`, the nine names third-party images import among them (section 6), and none of the NDIS names. `IoSetStartIoAttributes` and the three security descriptor names (both), `IoGetStackLimits`, `IoGetInitialStack`, `ExSetResourceOwnerPointer`, `ZwFlushKey`, `ExIsProcessorFeaturePresent` and `ExConvertExclusiveToSharedLite` (the VMM backend), and `IoFreeErrorLogEntry`, `KeAreApcsDisabled` and `KeRemoveByKeyDeviceQueueIfBusy` (the host) are reclassed moderate there, for the reasons the record gives (roadmap question 316). The three lists beside this note were updated in place: the classes of the closed names read `supplied`, and their "Why" says by what. The measurement above (sections 3, 4 and 7) is the reading before that work and is kept as it was. No host reports WDM 1.20.

## 10. Update: the slice of NDIS 5.1 the vendor images use

Design record 0030, section 3.4e, takes of NDIS 5.1 what the vendor images of its section 3.4d's measure use: `WKNDIS.SYS` exports `NdisGetVersion`, which answers 5.0 on every system, and `NdisMRegisterMiniport` takes 5.1's characteristics and calls their `PnPEventNotifyHandler` as NDIS 5.1 does, the cancel and shutdown handlers kept and never called. Of the 22 names of section 5, `NdisGetVersion` is supplied and 21 are not; `ndis51-new.csv` and `demand.csv` were updated in place, its rows reading `supplied`. The host reports NDIS 5.0, not 5.1; the level stays the target of release 2.

Read again with each `NDIS.SYS` name the host lacks classed by the libraries that carry it (record 0030, section 2) rather than by name, the measure shows what section 6 did not separate: of the images importing `NdisGetVersion`, all but three Windows XP builds of Realtek's USB wireless driver also import names of NDIS 6, and `NdisMGetBusData`, `NdisMSetBusData` and `NdisMDeregisterScatterGatherDma`, which the measure of record 0030, section 3.4d, had left among the 5.x names, are in no XP library and imported only by NDIS 6 miniports. The images that now resolve whole are in `docs/testing/ndis-host.md`, section 9.

## 11. Update: the moderate names

`docs/testing/wdm-120-moderate-names.md` closes 15 of the VMM backend's 32 moderate names (the 22 of section 4 and the 10 that section 9's work reclassed there) on `WINWDM.386`, names only and host-tested, and none of the driver host's 14; its section 4 says why each name left stays (roadmap questions 368 to 371). The two lists `wdm120-surface.csv` and `wdm120-new.csv` were updated in place as for section 9; `demand.csv` has no row for any of them. The gap of the 112 names now stands:

| Backend | Supplied | Missing | Trivial | Moderate | Hard |
|---|---|---|---|---|---|
| `WINWDM.386`, second stage | 88 | 24 | 0 | 17 | 7 |
| Driver host (union of the four releases) | 88 | 24 | 0 | 14 | 10 |

The same work supplies a few names outside the 1.20 library, which are in none of these lists: the contiguous memory SpecifyCache pair that the drivers import, and seven names WDMEX supplies (that record's section 2). The measurement above is kept as it was. No host reports WDM 1.20.
