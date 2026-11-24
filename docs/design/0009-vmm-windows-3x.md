# 0009 - The VMM backend on Windows 3.0, 3.1 and Windows for Workgroups 3.11

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed. Agreed once an independent review agrees it, under the maintainers' blanket decision (maintainers: "Existing and future"; (maintainers: "Yes, covers rdc-winwdm (Recommended)"), roadmap question 11). Its questions (section 7) are taken by the recommended option and recorded as delegated, not as the maintainers' picks; the name of the settings section (question 73) is user-visible and a draft.

## 1. What this record is

Roadmap task 2.2 asks for "A client for the VMM backend's PE loader on Windows 3.x", designed by a record; task 2.3 for unchanged WDM 1.0 binaries started on each system through it. Record 0004, section 3.13, sketches what that takes: "A Windows 3.x platform supplies the platform interface from VMM 3.x ..., finds PCI functions through the PCI BIOS or configuration mechanism 1 and keeps a device tree of its own in place of CONFIGMG's, takes its settings from a file in place of the registry, and is driven by a loader client". This record designs those four parts and the split of `src/kernel/vxd_pnp.c` that lets the Plug and Play manager run over either device tree.

The systems: Windows 3.00, 3.10, the standard 3.11 and Windows for Workgroups 3.11, each in 386 enhanced mode. What the imported tree read on them is the kernel image and its own test driver, not a WDM driver binary (`docs/testing/win3x-imported-readings.md`).

## 2. What it rests on

- **The VMM's service tables of the three kits** (read with a script that walks each `Begin_Service_Table VMM` block, taking `ifdef` blocks as the kit's build does): the Windows 3.0 DDK's `VMM.INC` (SHA-256 `28bd6edaba10434dfcad26bfcdab8dbd1a3cc28100cd6910c67397d8c05f92e9`) lists 209 VMM services, the last `Get_Last_Updated_VM_Exec_Time`; the Windows 3.1 DDK's (`37a636e5a3591cd7e29359a3606bf752236eea2eb930928d1fdafc6bc1c4d23b`) 242, the last `Get_Crit_Status_No_Block` (100F1h); the Windows 98 SE DDK's (`INC_WIN98_VMM.INC`, `713fa2d33e417ca553ce2aef64681dae26ca756ad90dc9bbd7401a044c5be072`, `docs/references/README.md`) 430 with its version blocks defined. Each table is a prefix of the next, so a service has one number in all three. VPICD's: 18 services in 3.0 (`VPICD.INC` `2727ec5678b3a6085958d95542764526b25e518070473dccd580334044db5661`), 21 in 3.1 (`71dc75cc9511c57a8cf298ac1eda70d1fbfbe462b18f46ab7e3841184257e968`), 32 in 98 SE, each a prefix of the next. The two older kits are not recorded in `docs/references/README.md` yet (section 6).
- **The platform interface** of record 0004 (`src/kernel/vxd_host.h`), and the Windows 95 platform that supplies it (`src/kernel/vxd_plat.c`, `vxd_plat.asm`), with the services each function calls (section 3.2).
- **Stage 2's start:** `vxd.asm` calls `WkStage2Init` at `Device_Init` and `WkStage2InitComplete` at `Init_Complete` on every system; `PNP_NEW_DEVNODE`, which carries every devnode to stage 2 on Windows 95, is a CONFIGMG message that Windows 3.x does not send (inferred: CONFIGMG is a Windows 95 VxD; not read on 3.x). On Windows 3.1 in QEMU, the image of `dev` reached `Init_Complete` with no devnode owned and Program Manager came up (section 5.1).
- **Image reads:** stage 2 reads a driver image through IFSMgr's ring-0 file services (`WkFileOpen` and its kin in `vxd_plat.asm`, service 32h of IFSMgr, device 0040h). IFSMgr is not a VxD of Windows 3.0 or 3.1 (inferred: the kits name no IFSMgr include; whether Windows for Workgroups 3.11's 32-bit file access carries it is not read).
- **Record 0008,** section 1: on Windows 3.x the five file names stay unsupplied.

## 3. The design

### 3.1 One image, the platform chosen at run time

`WINWDM.386` and the `W1xx.386` targets stay one image each for Windows 3.0 to Windows 95, as the kit installs them now (`bin/WIN3`). At `Device_Init`, before any other service, stage 2 reads `Get_VMM_Version` (service 0 in all three tables; `VMM.H`: "MUST REMAIN SERVICE 0") and chooses the platform: 4.00 and above the Windows 95 platform, as now; 3.00 to 3.FF the Windows 3.x platform of this record; anything else neither, stage 2 not started and the kit's own start unchanged. No service outside the 3.0 table is called before that choice, and the Windows 3.x platform calls none at all (section 3.2). This follows `AGENTS.md`, "Detect, do not assume": the version is the VMM's own answer, not the system's name. Question 70.

### 3.2 The platform functions on VMM 3.x

Every function of `vxd_host.h` and the services the Windows 95 platform calls for it, with what the Windows 3.x platform does:

| Function | Windows 95 platform | In the 3.0 table | Windows 3.x platform |
|---|---|---|---|
| `WkPlatMilliseconds` | `Get_System_Time` (1003Fh) | yes | the same |
| `WkPlatRequestPass`, `WkPlatArmTimer` | `Schedule_Global_Event` (1000Eh), `Cancel_Global_Event` (10012h), `Set_Global_Time_Out` (1003Ch), `Cancel_Time_Out` (1003Eh) | yes | the same |
| `WkPlatDisable`, `WkPlatRestore`, `WkPlatPortRead`, `WkPlatPortWrite` | CPU instructions | | the same |
| `WkPlatAllocate`, `WkPlatFree` | `_HeapAllocate` (1004Fh), `_HeapFree` (10051h) | yes | the same |
| `WkPlatAllocatePages`, `WkPlatFreePages` | `_PageAllocate` (10053h) with `PageZeroInit`, `PageUseAlign`, `PageContig`, `PageFixed`; `_PageFree` (10055h) | yes, the four flags with the same values in both kits | the same; whether VMM 3.x takes `PageUseAlign` after initialisation is not read (section 5.2) |
| `WkPlatLockPages`, `WkPlatUnlockPages` | `_LinPageLock` (10063h), `_LinPageUnLock` (10064h) | yes | the same |
| `WkPlatPageFrame` | `_CopyPageTable` (10061h) | yes | the same |
| `WkPlatMapPhysical` | `_MapPhysToLinear` (1006Ch) | yes | the same |
| `WkPlatMapFrames`, `WkPlatUnmapFrames` | `_PageReserve` (1011Dh), `_PageCommitPhys` (10128h), `_PageDecommit` (1011Fh) | no | question 71 |
| `WkPlatNewContext`, `WkPlatFreeContext`, `WkPlatSwitch` | pages of `WkPlatAllocatePages`, a stack switch in `vxd_plat.asm` | yes | the same |
| `WkPlatReg*` | the VMM's registry, `_RegOpenKey` (10148h) to `_RegSetValueEx` (10152h) | no | the settings of section 3.4 |
| `WkPlatFileWorkerStart`, `WkPlatFileWorkerWake`, `WkPlatFileCall` | `Get_DDB` (10146h), `_VWIN32_CreateRing0Thread`, `Signal_Semaphore_No_Switch` (10131h), IFSMgr | no | refused: `WkPlatFileWorkerStart` answers FALSE and nothing else is called (record 0008, section 1) |
| `WkPlatWindowsDirectory` | `Get_Config_Directory` (100B7h) | yes | the same |
| `WkPlatDebug` | port E9h | | the same |
| interrupts (`vxd_irq.c`) | `VPICD_Virtualize_IRQ`, `VPICD_Phys_EOI`, `VPICD_Physically_Mask`, `VPICD_Physically_Unmask`, `VPICD_Force_Default_Behavior` (30001h, 30004h, 30008h, 30009h, 30011h) | yes, all five in VPICD's 3.0 table | the same |

So the Windows 3.x platform is the Windows 95 platform less four groups: mapping scattered frames, the registry, the file worker and CONFIGMG (section 3.3). Where the two platforms are the same, they are the same code; the Windows 3.x platform's own functions go in a new `src/kernel/vxd_plat31.c` with their declarations in a new `vxd_plat31.h` (the plan's rule: `vxd_host.h` is the Windows 95 lane's, and this record adds no line to it).

What VMM 3.0 lacks against 3.1, for this backend: nothing in the table above; of the services section 3.5 adds, none either. The 33 VMM services 3.1 added (100D1h to 100F1h) are not used.

### 3.3 A device tree of its own

On Windows 95 the manager of `vxd_pnp.c` learns of devices from CONFIGMG: `PNP_NEW_DEVNODE` for each devnode whose driver is `WINWDM.386`, the devnode's IDs, its allocated resources (`_CONFIGMG_Get_Alloc_Log_Conf`), its registry keys, and children created and removed through CONFIGMG. It calls 14 CONFIGMG services (`vxd_pnp.c`; `vxd_plat.asm` lines 76 to 91). On Windows 3.x there is no CONFIGMG.

**The split.** The manager's CONFIGMG calls move behind an interface of the tree, `WK_TREE` in a new `src/kernel/vxd_tree.h`: find a node by device ID, a node's parent, child and sibling, its device ID, create a child, remove a subtree, register a driver's configuration handler, reenumerate, its status, its allocated resources, and the values of its hardware and software keys. `src/kernel/vxd_cm95.c` supplies it over CONFIGMG, word for word what `vxd_pnp.c` calls now; `vxd_pnp_test` and `vxd_pnplife_test` pass unchanged after the split, as its regression test.

**The Windows 3.x tree,** `src/kernel/vxd_tree31.c`, supplies the same interface from:

- the PCI functions found at `Init_Complete` by configuration mechanism 1, through `vxd_pci.c`'s configuration access, every bus number up to the highest a bridge names; a function is a node when its hardware ID (`PCI\VEN_xxxx&DEV_xxxx&SUBSYS_xxxxxxxx&REV_xx` and the shorter forms, as Windows 95 forms them) is named in the settings (section 3.4) with a driver;
- its resources: the BARs as the BIOS left them (memory and I/O, their sizes read by the write-ones probe with decoding off, as `vxd_pci.c`'s callers do now) and the interrupt line register; no arbitration with other VxDs (question 72);
- children a hosted bus driver reports (`IoInvalidateDeviceRelations`), kept in the tree with the parent's node, removed with it;
- the keys: a node's software key and hardware key are subtrees of the settings of section 3.4, `Enum\<device ID>` and `Class\<driver>`, so that `IoOpenDeviceRegistryKey` and the registry names of the hosted driver read what the user wrote.

What is not supplied on Windows 3.x: devices other than PCI functions (ISA, the BIOS's devices); docking and hardware profiles; power messages from the system (APM on 3.1 is not routed to the tree). A driver whose device is not a PCI function is not started there.

### 3.4 Settings in place of the registry

VMM 3.x has no registry. Its initialisation services read `SYSTEM.INI`: `Get_Profile_String` (100B3h) and `Get_Next_Profile_String` (100B4h), both in the 3.0 table and marked `VMM_ICODE`, that is, callable during initialisation only (inferred from the segment: the kits' text on when `VMM_ICODE` services may be called is not read).

At `Device_Init` the Windows 3.x platform reads one section of `SYSTEM.INI` into a tree of keys and values in the VMM heap, and `WkPlatReg*` serve that tree. A line of the section is `<key path>\<value name>=<type>:<data>`, the key path from the settings root, the type `sz`, `dword` or `binary` (hexadecimal bytes); the root holds the `Enum` and `Class` keys of section 3.3 and the `Services\<driver>` keys a driver's `DriverEntry` is given. A write by a hosted driver (`ZwSetValueKey`, `IoSetDeviceInterfaceState`'s keys) changes the tree in memory and is lost at the restart; nothing is written to the file. The section's name and the line form are user-visible, drafts (question 73), and the installer (the GUI lane, task 7.4) writes them, as `AGENTS.md` asks of every value a driver reads.

### 3.5 The loader client

On Windows 95 stage 2 loads an image when CONFIGMG starts a devnode whose driver is `WINWDM.386`. On Windows 3.x the tree of section 3.3 is that client: at `Init_Complete` it walks the PCI functions, and for each node whose driver the settings name it gives the manager the node as `PNP_NEW_DEVNODE` gives a devnode now, so that the load, `DriverEntry`, `AddDevice` and the start are the manager's existing code.

**Reading the image.** IFSMgr is absent (section 2). The image is read through MS-DOS in the System VM: `Exec_VxD_Int` (1008Fh, in the 3.0 table) with `int 21h` functions 3Dh (open, read only), 42h (seek to the end for the size), 3Fh (read) and 3Eh (close), the buffer in the System VM's V86 data area that `_Allocate_Global_V86_Data_Area` (100A8h, in the 3.0 table, `VMM_ICODE`) reserves at `Device_Init`, copied out a block at a time. When `Exec_VxD_Int` may be called (at `Init_Complete`, as the walk is) is not read in the kits' text (section 5.2). The image path is the driver's `ImagePath` in its `Services` key of the settings, or `<Windows folder>\SYSTEM\<driver>.SYS`. Question 74.

No image is loaded after `Init_Complete`: a device found later (a hosted bus driver's child) is started only if its driver's image is already loaded; record 0004's rule that an image stays loaded for the session (section 3.15, R3) holds.

### 3.6 What is not changed

The services of `vxd_*.c` that are written against `vxd_host.h`; the Windows 95 platform's behaviour at 4.00 and above (its calls, their order; `WkPlatFileWorkerStart`'s version check stays); the kit's control device, its readings and `W16CHECK`; the NT backend and the driver host.

## 4. What changes, what stays

- **New:** `src/kernel/vxd_plat31.c`, `vxd_plat31.h`, `vxd_plat31.asm` (the thunks of section 3.5), `vxd_tree.h`, `vxd_cm95.c`, `vxd_tree31.c`, `vxd_ini31.c` (the settings of section 3.4); host tests `src/qa/vmm_plat31_test.c`, `vmm_ini31_test.c`, `vmm_tree31_test.c`; `src/mk/w3x.mk`.
- **Changed:** `src/kernel/vxd_pnp.c` (its CONFIGMG calls through `WK_TREE`), `vxd_plat.c` (the version read once at `Device_Init`, the platform chosen), `vxd.lnk` (the new objects), `vxd.asm` only if a control message the 3.x tree needs is not passed now (none is foreseen: `Device_Init`, `Init_Complete` and `System_Exit` are passed).
- **Unchanged:** as section 3.6.

## 5. How it is tested

### 5.1 What has been read for this record

Windows 3.1 in QEMU (the base disk of the DOS lanes, an overlay; `WINWDM.386` added to `SYSTEM.INI`'s `[386Enh]`, `WIN /3` typed, port E9h captured), single readings: the image of `dev` wrote "WINWDM: stage 2 started" and "WINWDM PnP: Init_Complete: 0 devnode(s) owned", and Program Manager came up. With the file services' image before the `Get_DDB` check, Windows 3.1 stopped at `Init_Complete` with "Invalid VxD dynamic link call to device number 0001, service 0146."; with the check it came up as with `dev`'s (`docs/testing/vmm-file-services.md`, section 4). That is the reading behind section 3.1's rule that nothing outside the 3.0 table is called before the platform is chosen.

### 5.2 Host tests

- `vmm_plat31_test`: the platform chosen by the version (2.FF, 3.00, 3.0A, 3.FF, 4.00), and no service outside the 3.0 table called by the Windows 3.x platform (the thunks replaced by stand-ins that record the service number).
- `vmm_ini31_test`: the section's lines into keys and values, each type, malformed lines refused and logged, a write kept in memory, the tree freed at `System_Exit`.
- `vmm_tree31_test`: a model configuration space (two buses behind a bridge, a multifunction device, BARs of each kind, a 64-bit BAR) walked; nodes only for named hardware IDs; resources as the BARs give them; a child reported and removed with its parent.
- `vmm_pnp_test` and `vmm_pnplife_test` unchanged, over `vxd_cm95.c`.

### 5.3 Guest readings

On Windows 3.00, 3.10, the standard 3.11 and Windows for Workgroups 3.11 in QEMU, each with QEMU's `edu` device or `pci-testdev` and a test driver built from this repository's source named in the settings: the platform chosen (E9h), the device found and the driver started, its interrupt and a transfer, and the system's exit. Task 2.3: an unchanged WDM 1.0 driver binary started the same way, as the roadmap asks. Also read: whether VMM 3.x takes `PageUseAlign` after initialisation, and `Exec_VxD_Int` at `Init_Complete`; if either is refused, the record is corrected before its code is merged.

## 6. Provenance

The Windows 3.0 and 3.1 DDKs are read as references and are not tracked. Their files and SHA-256 go into `docs/references/README.md`, under its heading "Windows 3.x", with this record's code. Nothing is copied from them: service numbers, flag values and calling registers are facts read from them.

## 7. Questions

Each is taken by the recommended option under the maintainers' standing instruction and recorded as delegated once an independent review agrees; not the maintainers' pick.

- **70. One image or two** (section 3.1). (a) One image for Windows 3.0 to Windows 95, the platform chosen by `Get_VMM_Version` at `Device_Init`; (b) a second image for Windows 3.x, chosen by the installer; (c) one image, the platform chosen by the presence of CONFIGMG. **Recommended: (a).** The kit installs one image on both now, and (b) would double the targets; (c) asks for a VxD by name, which on VMM 3.x is the service `Get_DDB` that 3.x lacks.
- **71. Mapping scattered frames on VMM 3.x** (section 3.2; `MmMapLockedPages` of an MDL whose pages are not contiguous). (a) Refused on Windows 3.x, `MmMapLockedPages` failing as it may, a contiguous MDL still mapped by `_MapPhysToLinear`; (b) a window of system pages allocated at `Device_Init` whose page table entries the platform rewrites; (c) copy through a contiguous bounce buffer. **Recommended: (a)** until a driver read on 3.x needs it: (b) writes page tables the VMM owns, which `AGENTS.md` asks to record as undocumented internals; (c) gives the caller a copy where it asked for a mapping.
- **72. The resources of a PCI function on Windows 3.x** (section 3.3). (a) As the BIOS programmed them, no arbitration; an interrupt that VPICD refuses to virtualize fails the start; (b) also checked against `SYSTEM.INI`'s `EMMExclude` and the other VxDs' claims; (c) assigned by WINWDM. **Recommended: (a).** Windows 3.x itself arbitrates nothing for PCI; (b) reads claims that are not kept in one place; (c) moves what the BIOS and other drivers rely on.
- **73. Where the settings live and their form** (section 3.4). (a) A section `[WINWDM]` of `SYSTEM.INI`, read at `Device_Init`, writes kept in memory only; (b) a file of its own, `WINWDM.INI` in the Windows folder, read through `Exec_VxD_Int`; (c) both. **Recommended: (a).** The VMM reads `SYSTEM.INI` itself at initialisation and the installers already write it; (b) needs a file read at initialisation that (a) does not. The section's name and line form are drafts for the maintainers.
- **74. The loader client** (section 3.5). (a) The tree at `Init_Complete`, images read through MS-DOS with `Exec_VxD_Int`; (b) a Win16 program that reads the image and gives its bytes to the VxD's API (as `WK_IOCTL_LOAD` does for a Win32 program on Windows 95); (c) both. **Recommended: (a).** Drivers start before any program runs, as on Windows 95; (b) starts them only once a user program has run and keeps the image's bytes in the Win16 program's memory first. (b) may be added later for tests.
