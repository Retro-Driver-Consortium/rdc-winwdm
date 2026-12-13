# 0087 - WDM 6.00 (the Windows 7 level) and KMDF 1.9 and 1.11 for adopted drivers on Windows 2000, Windows XP, Server 2003 and Windows Vista, x86 and x64

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Lane note:** this record passes to lane `wdm6-xp` (maintainers: more parallel lanes for rdc-winwdm); it was written by lane `wdm6-nt` as a design only, on the names of record 0086, which stay stable.

**Status:** proposed. Its questions (750 to 757) are decided by the recommended option under the maintainers' standing instruction and recorded as delegated, not as the maintainers' pick (`AGENTS.md`, "How work is done"); the blanket decision covers the record once an independent review agrees. Design only: no code of this record is written yet (section 8).

**Roadmap:** task 1.13 and its reading task 1.13-R (the fragment of lane `wdm6-nt` adds them).

## 1. What this record is

The maintainers added to v1.3 (maintainers: "Add XP + 2000 incl. XP x64"; "Windows 7 level (Recommended)"; "Have them all support OSes lower than them till NT 3.x.") that a driver built for the Windows 7 level, with KMDF up to 1.11, is to run on Windows 2000, XP, Server 2003 and Vista, x86 and x64, through rdc-winwdm. Those systems have a WDM of their own, so the route is the one records 0039, 0041 and 0044 built for Windows 2000 and the XP-only NDIS builds: a loader stub adopts one driver's service, loads the driver's image, binds its imports, supplies the names the system lacks and calls the entry. The system's own level is unchanged for every driver the stub does not adopt (maintainers: "Every driver we serve (Recommended)"; no native component is patched).

This record designs the stub's 6.00 supply on the five systems and the x64 build path it needs; record 0086 designs the same level for NT 3.1 to 4.0 under `WDMHOST.SYS`, and the two share one name list (0086, section 3.1) so that no system answers a name another does not.

## 2. What it rests on

- **Records 0039, 0041, 0042, 0043, 0044 and 0071**: `WKW120L.SYS` and `WKW120U.SYS` (the 1.20 supplement's stubs for an adopted driver on Windows 2000, with and without `usbd.sys`), `WKN51.SYS`, `WKN51U.SYS` and `WKN51K.SYS` (NDIS 5.1 on Windows 2000; the last imports `wdfldr.sys`), `HOSTCTL wdm120 adopt SERVICE | release SERVICE | inuse | placed | mark`, the option REG_DWORD `WdmApproximate` under the kit's key, the supplement's `IoIsWdmVersionAvailable` replaced only for an adopted driver (0041, section 3.4).
- **Which of the 6.00 names each system exports.** Record 0086, section 3.1's table holds names the host supplies at 6.00; the figures below are counted over the 58 of them written as plain rows of `hwdm600.c`. Against the kit's own import libraries of WDK 7.1 (`ntoskrnl.lib` per target, as the system's exports as the kit knows them; the systems' own export tables of Windows XP, Server 2003 and Vista are not tracked here and the stub detects at run time what a system carries, record 0039, "Detect, do not assume"): Windows 2000 SP4 exports none of the 58 (the tracked catalog `scripts/imports/systems/w2k-sp4`); Windows XP x86 4 (`KeDeregisterBugCheckReasonCallback`, `KeFlushQueuedDpcs`, `KeRegisterBugCheckReasonCallback`, `RtlRandomEx`); Server 2003 x86 15 (those and the guarded mutexes and regions, `IoCsqInitializeEx`, `IoCsqInsertIrpEx`, `KeAreAllApcsDisabled`); Windows Vista x86 41 and Windows 7 x86 52; the x64 targets: Server 2003 and XP x64 16, Vista 41, Windows 7 52. The six names in no kit library are `IoGetDeviceInterfacePropertyData`, `IoSetDeviceInterfacePropertyData`, `IoReportInterruptActive`, `IoReportInterruptInactive`, `IoTryQueueWorkItem` and `RtlQueryRegistryValuesEx` (they are exported by Windows 7's kernel and reached by lookup there). So the stub supplies, per system, between 6 (Windows 7) and 58 (Windows 2000) names, never one a system exports.
- **KMDF**: the framework files are the user's (record 0086, sections 5 and 2); Windows Vista and Windows 7 carry `wdfldr.sys` and the 1.9 to 1.11 library natively (the Windows 7 servicing package inside the 1.11 coinstaller carries the files under `x86_microsoft-windows-wdf-kernellibrary`; what Vista and Windows 7 carry inbox, as against what that update installs, is not read here and is to be read in a guest), so on Vista the coinstaller runs as the vendor ships it (or the inbox files serve, to be read) and the stub only gives the Windows 7 kernel additions. Below Vista the coinstaller of 1.11 cannot run (record 0086, section 5.2).
- **WDK 7.1** (a git-ignored kit under the lane's tools) builds x64 for Windows XP x64 and Server 2003 x64 (`lib/wnet/amd64`) and for Vista and Windows 7 (`lib/wlh/amd64`, `lib/win7/amd64`).
- **xHCI98** (read-only): nothing to take; it builds its own 64-bit image but hosts no WDM level or framework.

## 3. The design

### 3.1 The stub

A stub per route, in the pattern of `WKW120L.SYS`: `WKW600L.SYS` (and `WKW600U.SYS` for an image that imports `usbd.sys`), a loader that, for an adopted driver only, (a) loads the vendor image, (b) binds each import first to the system's export, then to the 6.00 supplement of the names that system lacks (the shared name list), (c) answers `IoIsWdmVersionAvailable`, `RtlIsNtDdiVersionAvailable` and `RtlIsServicePackVersionInstalled` for the 6.00 level for the adopted driver alone, (d) calls the entry. The supplement's forms are `src/host/hwdm600.c`'s, moved to a portable `src/w120/wkw600.c` written once for the x86 and x64 builds (the file is the same logic; the processor, the interrupt and the work item routines use the system's own where it has them, which the stub detects). Choice of the option and of the stub is `HOSTCTL wdm120 adopt SERVICE` with a level argument (question 750).

### 3.2 Exact where the system allows

Proposed: on these systems the facilities the NT 3.1 to 4.0 host lacks exist, so the forms can be exact: Windows 2000 has `KeSetTargetProcessorDpc`, the fast mutex (guarded mutexes over it, as record 0086), `MmGetSystemRoutineAddress` (Windows XP and later; on 2000 the stub's own), the registry property store is the system's (`IoGetDeviceProperty`), and from XP the system carries `KeFlushQueuedDpcs`, bug check reason callbacks and `RtlRandomEx`. Each name the stub supplies is exact unless a system facility is missing, and then it is named in `docs/using/approximate-apis.md` (shared; main edits). A Windows 2000 stub cannot make `IoConnectInterruptEx` message based (no MSI on 2000: the fallback line, as on NT 3.1 to 4.0); from XP the system's own MSI support is used by the stub where it exports the routine.

### 3.3 x64 (question 751)

rdc-winwdm has no 64-bit build today (every image is a 32-bit PE; `src/installer/build_msvc.py`). The x64 stub needs: a 64-bit build group (WDK 7.1's `amd64` compiler and `wnet`, `wlh` libraries, the x64 calling convention and no `__fastcall` variants, 64-bit pointers in the work item and interrupt structures), a PE32+ loader and relocation of the vendor image (the host's loader is PE32), the x64 import binder (the import table is 64-bit; names are the same), and test signing: x64 Windows loads only a signed kernel image, so the packages are test signed by the lane with the test key and the guest runs in test-signing mode, which is a limit of every x64 reading; release signing is the maintainers'. The vendor image must itself load on x64 Windows: the maintainers' scope is drivers the user has as x64 builds. PatchGuard forbids the stub patching kernel tables on x64, and the design never does (it binds the adopted image's own imports).

### 3.4 Vista

Vista x86 and x64 carry WDM 6.0 natively; the stub supplies only the Windows 7 additions Vista lacks (the 11 names Windows 7 exports beyond Vista's 41), through the same adoption, and the KMDF runtime is the system's (the 1.9 and 1.11 runtimes laid by the coinstaller, which runs as shipped on Vista). On Vista the option is "6.00 plus the Windows 7 additions" and answers 6.1 for the adopted driver.

### 3.5 What stays

Every driver not adopted keeps the system's own answers; `WKW120L/U`, `WKN51*` and `WKN51K.SYS` keep their loads (the NDIS stubs and the 6.00 stubs are chosen by what the image imports and by the option, one stub per service, never two).

## 4. The matrix

Record 0086, section 7, holds the whole table; this record's rows are Windows 2000 SP4, XP SP3, Server 2003, Vista, each x86 and x64 where the system has both, by the route of section 3.1; the reading task 1.13-R names a WDM 6.00 test driver adopted on Windows 2000 SP4, XP SP3 and XP x64 SP2, then Server 2003 and Vista, and the vendor KMDF 1.9 and 1.11 clients adopted likewise (the adopted KMDF readings belong to task 1.13-R as well).

## 5. How it will be tested

Host: the supplement's logic through the host suites of `hwdm600_test` (shared by name), a stub-resolver suite in the style of `wkw120stub_test` (which names bind to the system's export, which to the supplement, per system); the x64 build of the stub checked by the import-list tool over PE32+ images. Guest, emulator readings: a WDM 6.00 test driver adopted on Windows 2000 SP4, XP SP3 and XP x64 SP2 (test signing on x64), reporting each name's call and `IoIsWdmVersionAvailable` (6,0), (6,1) for the adopted driver and the system's own answer for a second, not adopted driver on the same guest.

## 6. Questions

750. How the level is chosen for a stub: (a) `HOSTCTL wdm120 adopt SERVICE [on|600]`, the stub taking the level at adoption; (b) the stub reading `WdmApproximate` at load. Recommended (b) with (a)'s argument as the writer of the choice, so that Setup's one choice reaches every adopted driver (the maintainers' rule). Decided by the recommended option, delegated. The adopt shorthand in (a) is not implemented (maintainers): `HOSTCTL wdm120 600` is the only writer of level 6.00 and bare `adopt` is unchanged.

751. x64: (a) a 64-bit build group of the repository, test signed packages for readings; (b) x86 only. Recommended (a), the maintainers' scope. Decided by the recommended option, delegated.

752. The supplement's source for the two backends of the 6.00 stub: (a) one portable file moved from the host's; (b) a copy per system. Recommended (a), one logic. Decided by the recommended option, delegated.

753. Vista: (a) the Windows 7 additions through the stub; (b) nothing, Vista is native. Recommended (a), the maintainers' rule that adopted drivers get the Windows 7 additions. Decided by the recommended option, delegated.

754. Server 2003: (a) the XP-family stub; (b) none. Recommended (a), the maintainers' scope. Decided by the recommended option, delegated.

755. KMDF files below Vista on these systems: (a) the user's, laid by the vendor coinstaller for 1.9 and by the step of record 0086, section 5.2, for 1.11; (b) RDC lays them. Recommended (a). Decided by the recommended option, delegated.

756. Where the work goes: (a) this lane continues; (b) a separate lane takes this record, with record 0086's code as its base. Recommended (b): the 64-bit build group, the PE32+ loader, test signing and five more systems are a lane of their own beside the NT host and the KMDF readings. Decided by the recommended option, delegated; main to confirm.

757. The reading of `IoIsWdmVersionAvailable` (6,1) on a Windows 7 guest (record 0086, section 3.2): (a) taken once with the test driver on Windows 7 x86; (b) not taken. Recommended (a). Decided by the recommended option, delegated.

## 7. What is owed

All of section 3 as code; its readings; the Windows 7 reading of question 757. Nothing of this record is implemented in this lane's commits (section 9 of record 0086 lists what is owed there).

## 8. Steps (for the lane that takes it)

1. The portable `wkw600.c` from `hwdm600.c` and its host tests.
2. The stub, `HOSTCTL`'s argument and Setup's placing.
3. The 64-bit build group and the PE32+ binder.
4. The readings on Windows 2000 SP4, XP SP3, XP x64 SP2, Server 2003 and Vista, then the vendor KMDF clients.
