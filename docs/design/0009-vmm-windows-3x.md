# 0009 - The VMM backend on Windows 3.0, 3.1 and Windows for Workgroups 3.11

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"; (maintainers: "Yes, covers rdc-winwdm (Recommended)"), roadmap question 11), an independent review agreeing with the record as its commit `b838e43` left it. A later change is agreed once an independent review agrees it (`AGENTS.md`, "How work is done"). Its questions (section 7) are taken by the recommended option and recorded as delegated, not as the maintainers' picks; question 74's answer holds only if section 5.3's readings bear it out; the condition on which this record's code is merged is the maintainers' (question 107; maintainers: "Narrow the condition, merge (Recommended)"; section 5.4); the settings' section name and line form (question 73) are user-visible, with wording approval in roadmap question 566.

## 1. What this record is

Roadmap task 2.2 asks for "A client for the VMM backend's PE loader on Windows 3.x", designed by a record; task 2.3 for unchanged WDM 1.0 binaries started on each system through it. Record 0004, section 3.13, sketches what that takes: "A Windows 3.x platform supplies the platform interface from VMM 3.x ..., finds PCI functions through the PCI BIOS or configuration mechanism 1 and keeps a device tree of its own in place of CONFIGMG's, takes its settings from a file in place of the registry, and is driven by a loader client". This record designs those parts and the split of `src/kernel/vxd_pnp.c` that lets the Plug and Play manager run over either device tree.

The systems: Windows 3.00, 3.10, the standard 3.11 and Windows for Workgroups 3.11, each in 386 enhanced mode. What the imported tree read on them is the kernel image and its own test driver, not a WDM driver binary (`docs/testing/win3x-imported-readings.md`).

### 1.1. Release packaging (question 304 follow-up)

The experimental Windows 3.1 and Windows for Workgroups 3.11 hosts and the WIN3 installer are deferred to release 2 (maintainers). Release 1 stages the NT3 and DESKTOP installers. DESKTOP takes the Windows 95 VxD targets directly from the build. The WIN3 sources, shared VMM backend and development build remain available.

Check a release build with the WIN3 development outputs present and with them absent. In both cases the staged kit and its archive must omit the WIN3 folder, and the Explorer installer must still carry its Windows 95 VxD targets. The WIN3 installation and startup readings belong to release 2.

## 2. What it rests on

- **The VMM's and VPICD's service tables of three kits,** counted as the `VMM_Service` (and `VPICD_Service`) lines between `Begin_Service_Table VMM` and `End_Service_Table VMM` (and VPICD's), conditional blocks taken as a build takes them: no symbol defined for the 3.0 and 3.1 kits, `WIN40SERVICES`, `WIN403SERVICES` and `WIN41SERVICES` defined for the 98 SE kit. The Windows 3.0 DDK's `VMM.INC` lists 209 VMM services, the last `Get_Last_Updated_VM_Exec_Time` (100D0h); the Windows 3.1 DDK's 242, the last `Get_Crit_Status_No_Block` (100F1h); the Windows 98 SE DDK's 430. VPICD: 18, 21 and 32. Each table is a prefix of the next, so a service has one number in all three. The files and their SHA-256 are in `docs/references/README.md`, "Windows 3.x".
- **The platform interface** of record 0004 (`src/kernel/vxd_host.h`), and the Windows 95 platform that supplies it (`src/kernel/vxd_plat.c`, `vxd_plat.asm`, `vxd_irq.c`), with the services each function calls (section 3.2).
- **Stage 2's start:** `vxd.asm` calls `WkStage2Init` at `Device_Init` and `WkStage2InitComplete` at `Init_Complete` on every system; `PNP_NEW_DEVNODE`, which carries every devnode to stage 2 on Windows 95, is a CONFIGMG message that Windows 3.x does not send (inferred: CONFIGMG is a Windows 95 VxD; not read on 3.x). On Windows 3.1 in QEMU the image of `dev` reached `Init_Complete` with no devnode owned and Program Manager came up (section 5.1).
- **Image reads:** stage 2 reads a driver image when a queued start reaches it (`vxd_pnp.c`: `WkPnpInitComplete` queues `REQUEST_START`, the Plug and Play thread's `startNode` calls `loadImage`), through `vxd_file.c`'s `WkImageFileOpen`, `WkImageFileSize`, `WkImageFileRead` and `WkImageFileClose`, which go through the file worker where there is one and otherwise straight to IFSMgr's ring-0 file services (`WkFileOpen` and its kin in `vxd_plat.asm`, service 32h of IFSMgr, device 0040h). IFSMgr is not a VxD of Windows 3.0 or 3.1 (inferred: neither kit has an IFSMgr include; whether Windows for Workgroups 3.11's 32-bit file access carries it is not read). `loadImage` passes the node's software key to `DriverEntry` and looks for the image under `SYSTEM32\DRIVERS` and then `SYSTEM` of the Windows folder.
- **Nested execution** (the Windows 98 SE DDK's help, its pages for `Exec_VxD_Int` and for the examples of nested execution): `Begin_Nest_V86_Exec`, `Exec_Int` and `End_Nest_Exec` call MS-DOS in a VM's V86 mode, which the examples page gives as the prototypical case; `Exec_VxD_Int` does it from ring 0, but "In Windows 3.1, if you called Exec_VxD_Int at a time when there was no protected-mode app in the VM and if someone then did a Begin_Nest_Exec (not Begin_Nest_V86_Exec), the system VM would crash", and its translation of `int 21h` "is not ready until DOSMGR and IFSMGR complete their initialization". The examples page also warns against re-entering MS-DOS.
- **Record 0008,** section 1: on Windows 3.x the five file names stay unsupplied.

## 3. The design

### 3.1 One image, the platform chosen at run time

`WINWDM.386` and the `W1xx.386` targets stay one image each for Windows 3.0 to Windows 95, as the kit installs them now (`bin/WIN3`). At `Device_Init`, before any other service, stage 2 reads `Get_VMM_Version` (service 0 in all three tables; `VMM.H`: "MUST REMAIN SERVICE 0") and chooses the platform: 4.00 and above the Windows 95 platform, as now; 3.00 to 3.FF the Windows 3.x platform of this record; anything else neither, stage 2 not started and the kit's own start unchanged. No service outside the 3.0 tables is called before that choice, and the Windows 3.x platform calls none at all (section 3.2). This follows `AGENTS.md`, "Detect, do not assume": the version is the VMM's own answer, not the system's name. Question 70.

### 3.2 The platform functions on VMM 3.x

Every function of `vxd_host.h`, the services the Windows 95 platform calls for it, and what the Windows 3.x platform does:

| Function | Windows 95 platform | In the 3.0 tables | Windows 3.x platform |
|---|---|---|---|
| `WkPlatMilliseconds` | `Get_System_Time` (1003Fh) | yes | the same |
| `WkPlatBootSystemTime` | the CMOS clock read once at stage 2's start, kept | | the same |
| `WkPlatRequestPass`, `WkPlatArmTimer` | `Schedule_Global_Event` (1000Eh), `Cancel_Global_Event` (10012h), `Set_Global_Time_Out` (1003Ch), `Cancel_Time_Out` (1003Eh) | yes | the same |
| `WkPlatDisable`, `WkPlatRestore`, `WkPlatPortRead`, `WkPlatPortWrite` | CPU instructions | | the same |
| `WkPlatAllocate`, `WkPlatFree` | `_HeapAllocate` (1004Fh), `_HeapFree` (10051h) | yes | the same |
| `WkPlatAllocatePages`, `WkPlatFreePages` | `_PageAllocate` (10053h) with `PageZeroInit`, `PageUseAlign`, `PageContig`, `PageFixed`; `_PageFree` (10055h) | yes, the four flags with the same values in both kits | the same; whether VMM 3.x takes `PageUseAlign` after initialisation is not read (section 5.3) |
| `WkPlatLockPages`, `WkPlatUnlockPages` | `_LinPageLock` (10063h), `_LinPageUnLock` (10064h) | yes | the same |
| `WkPlatPageFrame` | `_CopyPageTable` (10061h) | yes | the same |
| `WkPlatMapPhysical` | `_MapPhysToLinear` (1006Ch) | yes | the same |
| `WkPlatMapFrames`, `WkPlatUnmapFrames` | `_PageReserve` (1011Dh), `_PageCommitPhys` (10128h), `_PageDecommit` (1011Fh) | no | question 71 |
| `WkPlatNewContext`, `WkPlatFreeContext`, `WkPlatSwitch` | pages of `WkPlatAllocatePages`, a stack switch in `vxd_plat.asm` | yes | the same |
| `WkPlatReg*` | the VMM's registry, `_RegOpenKey` (10148h) to `_RegSetValueEx` (10152h) | no | the settings of section 3.4 |
| `WkPlatFileWorkerStart`, `WkPlatFileWorkerWake`, `WkPlatFileCall` | `Get_DDB` (10146h), `_VWIN32_CreateRing0Thread`, `Signal_Semaphore_No_Switch` (10131h), IFSMgr | no | refused: `WkPlatFileWorkerStart` answers FALSE (record 0008, section 1) |
| image reads (`WkFileOpen`, `WkFileSize`, `WkFileRead`, `WkFileClose`, through `vxd_file.c`'s `WkImageFile*`) | IFSMgr service 32h | no | the images read at `Init_Complete` (section 3.5); IFSMgr's thunks never reached |
| `WkPlatWindowsDirectory` | `Get_Config_Directory` (100B7h) | yes | the same |
| `WkPlatDebug` | port E9h | | the same |
| interrupts (`vxd_irq.c`) | `VPICD_Virtualize_IRQ`, `VPICD_Phys_EOI`, `VPICD_Physically_Mask`, `VPICD_Physically_Unmask`, `VPICD_Force_Default_Behavior` (30001h, 30004h, 30008h, 30009h, 30011h), with a descriptor that sets `VPICD_OPT_REF_DATA` and `VID_Hw_Int_Ref`, the reference data handed to the handler in EDX | the five services yes; the reference data no: 3.0's and 3.1's `VPICD.INC` define only `VPICD_Opt_Read_Hw_IRR` and `VPICD_Opt_Can_Share`, and their descriptor ends at `VID_IRET_Time_Out` | a descriptor of the 3.x form (`VPICD_Opt_Can_Share`, no reference data) and a hardware-interrupt thunk that finds its line from the IRQ handle in EAX (the 98 SE DDK's page for `VID_Hw_Int_Proc`; the same on 3.x is inferred and read in section 5.3), by the table of lines `vxd_irq.c` keeps with the handle `VPICD_Virtualize_IRQ` returned |

So the Windows 3.x platform is the Windows 95 platform less mapping scattered frames, the registry, the file worker, IFSMgr and CONFIGMG (section 3.3), and with its own interrupt descriptor. Where the two platforms are the same, they are the same code; the Windows 3.x platform's own functions go in a new `src/kernel/vxd_plat31.c` and `vxd_plat31.asm`, their declarations in a new `vxd_plat31.h` (the plan's rule: `vxd_host.h` is the Windows 95 lane's, and this record adds no line to it).

What VMM 3.0 lacks against 3.1, for this backend: nothing in the table above, nor in the services sections 3.4 and 3.5 add (`Get_Profile_String`, `Get_Next_Profile_String`, `Begin_Nest_V86_Exec`, `Exec_Int`, `End_Nest_Exec`, `_Allocate_Global_V86_Data_Area` are in the 3.0 table). The 33 VMM services 3.1 added (100D1h to 100F1h) are not used.

### 3.3 A device tree of its own

On Windows 95 the manager of `vxd_pnp.c` learns of devices from CONFIGMG: `PNP_NEW_DEVNODE` for each devnode whose driver is `WINWDM.386`, the devnode's IDs, its allocated resources (`_CONFIGMG_Get_Alloc_Log_Conf`), its registry keys, and children created and removed through CONFIGMG. `vxd_pnp.c` calls 12 distinct CONFIGMG services (`vxd_plat.asm` declares 16 thunks, lines 76 to 91). On Windows 3.x there is no CONFIGMG.

**The split.** The manager's CONFIGMG calls move behind an interface of the tree, `WK_TREE` in a new `src/kernel/vxd_tree.h`: find a node by device ID, its device ID, create a child, remove a subtree, register a driver's configuration handler, reenumerate, its status, its allocated resources, and the values of its hardware and software keys. `src/kernel/vxd_cm95.c` supplies it over CONFIGMG, word for word what `vxd_pnp.c` calls now; `vmm_pnp_test` and `vmm_pnplife_test` pass unchanged after the split, as its regression test.

**The Windows 3.x tree,** `src/kernel/vxd_tree31.c`, supplies the same interface from:

- the PCI functions found at `Init_Complete` by configuration mechanism 1, through `vxd_pci.c`'s configuration access, every bus number up to the highest a bridge names; a function is a node when its hardware ID (`PCI\VEN_xxxx&DEV_xxxx&SUBSYS_xxxxxxxx&REV_xx` and the shorter forms, as Windows 95 forms them) has a hardware key in the settings (section 3.4) that names a driver;
- its resources, new logic of this tree (the Windows 95 platform takes them from CONFIGMG): the BARs as the BIOS left them, each sized by the write-ones probe with memory and I/O decoding off in the command register, the BAR and the command register written back as they were on every path out of the probe; a BAR above 4 GB, a 64-bit BAR whose high half is not zero, or an I/O BAR above FFFFh fails the node's start with the reason logged (`AGENTS.md`: no physical address above 4 GB is assumed usable); the interrupt line register as the interrupt; no arbiter (question 72). The node is the tree's from the walk on: nothing else of WINWDM probes or starts it;
- children a hosted bus driver reports (`IoInvalidateDeviceRelations`), kept in the tree under the parent's node, removed with it;
- the keys of section 3.4.

What is not supplied on Windows 3.x: root enumeration of anything but PCI functions (ISA devices, the BIOS's devices), though a hosted bus driver's children are kept; docking and hardware profiles; power messages from the system (APM on 3.1 is not routed to the tree).

### 3.4 Settings in place of the registry

VMM 3.x has no registry. Its initialisation services read `SYSTEM.INI`: `Get_Profile_String` (100B3h; ESI the section, EDI the entry name, EDX a default; carry clear and EDX the value when found) and `Get_Next_Profile_String` (100B4h; EDX the previous value, EDI the entry name; the next entry of the same name), both "only available during initialization" (the 98 SE DDK's pages for them) and in the 3.0 table. Neither lists a section's entry names: `Get_Next_Profile_String` finds the next entry with a name already known.

So every line of the section has one entry name, `Entry`, and the Windows 3.x platform reads them at `Device_Init` with `Get_Profile_String` and then `Get_Next_Profile_String` until the carry is set:

`Entry=<key path>\<value name>=<type>:<data>`

the key path from the settings root, the type `sz`, `dword` (hexadecimal) or `binary` (hexadecimal bytes). A line that does not parse is skipped and logged. The values go into a tree of keys in the VMM heap that `WkPlatReg*` serve, under the same roots the Windows 95 platform's registry has for stage 2: `System\CurrentControlSet\Services\Class\<class>\<nnnn>` for a node's software key, as record 0004's section 3.15 (R1) has it, and `Enum\PCI\<hardware ID>\<instance>` for its hardware key.

The relations between them are those of Windows 95, which the manager already relies on: a node's hardware key holds `Driver=<class>\<nnnn>`, the software key's path under `System\CurrentControlSet\Services\Class`, which `DevicePropertyDriverKeyName` returns (`vxd_pnp.c`, the `Driver` value read for that property); the software key holds `NTMPDriver`, the image's file name, which the manager reads for each devnode now (`vxd_pnp.c`, `WkPnpNewDevnode`); `DriverEntry` and `IoOpenDeviceRegistryKey` get the same software key, as `loadImage` passes it now; the image is found as section 3.5 says. A write by a hosted driver changes the tree in memory and is lost at the restart; nothing is written to the file. The section's name and the line form are user-visible (question 73, wording approval in roadmap question 566), and the installer (the GUI lane, task 7.4) writes them, as `AGENTS.md` asks of every value a driver reads.

### 3.5 The loader client

On Windows 95 stage 2 loads an image when CONFIGMG starts a devnode whose driver is `WINWDM.386`. On Windows 3.x the tree of section 3.3 is that client. At `Init_Complete`, in this order:

1. The tree walks the PCI functions and makes the nodes the settings name.
2. **Every image those nodes' software keys name (`NTMPDriver`) is read, at once and synchronously,** before any start is queued: the file `<Windows folder>\SYSTEM\<driver>`, the second place `loadImage` looks; the first, `SYSTEM32\DRIVERS`, has no meaning on Windows 3.x and is not looked in there. Each image is read whole into pages of the VMM heap, and on the Windows 3.x platform `WkImageFileOpen`, `WkImageFileSize`, `WkImageFileRead` and `WkImageFileClose` serve those bytes and never reach IFSMgr's thunks; an image that cannot be read fails its nodes' start with the reason logged, and its open fails as a missing file does now.
3. The nodes are given to the manager as `PNP_NEW_DEVNODE` gives a devnode now, and the manager queues their starts; `loadImage` then finds the image among the bytes read, and those bytes are freed once it is mapped.

No file is read after step 2. A device found later (a hosted bus driver's child) starts only if its driver's image was read in step 2; a child's driver is read there when the settings name it in a key `Preload\<n>` with the value `NTMPDriver`. Record 0004's rule that an image stays loaded for the session (section 3.15, R3) holds.

**Reading through MS-DOS.** In step 2 the files are read by nested execution in the System VM's V86 mode: the client state saved (`Push_Client_State`), `Begin_Nest_V86_Exec` (10082h), `Exec_Int` (10084h) with `int 21h` functions 3Dh (open, read only), 42h (seek, for the size), 3Fh (read) and 3Eh (close), `End_Nest_Exec` (10086h), the client state restored (`Pop_Client_State`); the path and the read buffer in a V86 buffer that `_Allocate_Global_V86_Data_Area` (100A8h, an initialisation service) reserves at `Device_Init`, the data copied out of it a block at a time. This is the form the 98 SE DDK's help gives as the prototypical case, and it avoids the conditional Windows 3.1 crash of `Exec_VxD_Int` that section 2 quotes; its safety at `Init_Complete` remains unverified. To be read (section 5.3): that MS-DOS may be entered there at `Init_Complete` without re-entering it, and that the System VM's TSRs (SMARTDrive among them) serve the reads there. Question 74. Read on Windows 3.1 and Windows for Workgroups 3.11, with SMARTDrive and without, single readings, on which the code is merged (section 5.4); not read on Windows 3.0 and the standard 3.11.

### 3.6 What is not changed

The services of `vxd_*.c` that are written against `vxd_host.h`; the Windows 95 platform's behaviour at 4.00 and above (its calls, their order; `WkPlatFileWorkerStart`'s version check stays); the kit's control device, its readings and `W16CHECK`; the NT backend and the driver host.

## 4. What changes, what stays

- **New:** `src/kernel/vxd_plat31.c`, `vxd_plat31.h`, `vxd_plat31.asm` (the nested execution of section 3.5 and the interrupt thunk of section 3.2), `vxd_tree.h`, `vxd_cm95.c`, `vxd_tree31.c`, `vxd_ini31.c` (the settings of section 3.4); host tests `src/qa/vmm_plat31_test.c`, `vmm_ini31_test.c`, `vmm_tree31_test.c`; `src/mk/w3x.mk`.
- **Changed:** `src/kernel/vxd_pnp.c` (its CONFIGMG calls through `WK_TREE`; `loadImage`'s folders by platform), `vxd_irq.c` (the descriptor and the handler's way to its line, by platform), `vxd_file.c` (`WkImageFile*` served from the bytes read on the Windows 3.x platform), `vxd_plat.c` (the version read once at `Device_Init`, the platform chosen), `vxd.lnk` (the new objects), `vxd.asm` only if a control message the 3.x tree needs is not passed now (none is foreseen: `Device_Init`, `Init_Complete` and `System_Exit` are passed).
- **Unchanged:** as section 3.6.

## 5. How it is tested

### 5.1 What has been read for this record

Windows 3.1 in QEMU (an overlay of an installed MS-DOS and Windows 3.1 disk; `WINWDM.386` added to `SYSTEM.INI`'s `[386Enh]`, `WIN /3` typed, port E9h captured), single readings: the image of `dev` wrote "WINWDM: stage 2 started" and "WINWDM PnP: Init_Complete: 0 devnode(s) owned", and Program Manager came up. With the file services' image before the `Get_DDB` check, Windows 3.1 stopped at `Init_Complete` with "Invalid VxD dynamic link call to device number 0001, service 0146."; with the check it came up as with `dev`'s (`docs/testing/vmm-file-services.md`, section 4). That is the reading behind section 3.1's rule that nothing outside the 3.0 tables is called before the platform is chosen.

### 5.2 Host tests

- `vmm_plat31_test`: the platform chosen by the version (2.FF, 3.00, 3.0A, 3.FF, 4.00); no service outside the 3.0 tables called by the Windows 3.x platform (the thunks replaced by stand-ins that record the service number), IFSMgr's thunks never reached; the 3.x interrupt descriptor's layout and options, and the handler finding its line from the IRQ handle.
- `vmm_ini31_test`: `Entry` lines into keys and values, each type, lines that do not parse skipped and logged, a write kept in memory, the tree freed at `System_Exit`; the stand-in of `Get_Next_Profile_String` returning the entries in order.
- `vmm_tree31_test`: a model configuration space (two buses behind a bridge, a multifunction device, BARs of each kind, a 64-bit BAR with a high half and without) walked; nodes only for named hardware IDs; the BAR and command registers as they were after every probe, a refused BAR failing the start; a child reported and removed with its parent; every image read before the first start is queued, and none after; `DriverEntry`, `IoOpenDeviceRegistryKey` and `DevicePropertyDriverKeyName` naming the same software key.
- `vmm_pnp_test` and `vmm_pnplife_test` unchanged, over `vxd_cm95.c`.

### 5.3 Guest readings

On Windows 3.00, 3.10, the standard 3.11 and Windows for Workgroups 3.11 in QEMU, each with QEMU's `edu` device or `pci-testdev` and a test driver built from this repository's source named in the settings: the platform chosen (E9h), the image read by nested execution at `Init_Complete` with SMARTDrive loaded and without, the device found and the driver started, its interrupt and a transfer, and the system's exit. Task 2.3: an unchanged WDM 1.0 driver binary started the same way, as the roadmap asks. Also read: whether VMM 3.x takes `PageUseAlign` after initialisation. If the read by nested execution at `Init_Complete` fails or harms the System VM on any of the four, question 74 is taken again. This record first asked for these readings before its code was merged; section 5.4 says what the code is merged on now.

### 5.4 What the code is merged on

The maintainers narrowed the condition on which this record's code is merged (question 107; maintainers: "Narrow the condition, merge (Recommended)"). Its two steps of code (the platform, sections 3.1, 3.2 and 3.4; the tree and the image reads, sections 3.3 and 3.5) are merged on what section 5.3 has read: the image-read path on Windows 3.1 and Windows for Workgroups 3.11 in QEMU, with SMARTDrive and without, the function found by the settings, the image read by nested execution at `Init_Complete` and mapped by `loadImage`, and Program Manager coming up (`docs/testing/vmm-win3x.md`, section 6). These stay open, as named follow-ups of section 5.3, and are not a condition of that merge:

- **The driver-start readings:** on Windows 3.x, with a WDM Plug and Play test driver, the driver started, its interrupt, a transfer and the system's exit.
- **Windows 3.0's return to MS-DOS:** Windows 3.0 went back to the MS-DOS prompt with the settings and in a control boot with no `[WINWDM]` section; what ends it is not shown.
- **The standard Windows 3.11:** not read; there is no base for it.
- **`PageUseAlign`:** whether VMM 3.x takes it after initialisation.

Question 74's answer (a) stays conditional on those readings: if one of them shows the read by nested execution failing or harming the System VM, question 74 is taken again.

## 6. Provenance

The Windows 3.0 and 3.1 DDKs are read as references and are not tracked. Their media and the files read, with SHA-256, are in `docs/references/README.md`, "Windows 3.x", from this record's commit on. Nothing is copied from them: service numbers, flag values, structure layouts and calling registers are facts read from them.

## 7. Questions

Questions 70 to 74: each is taken by the recommended option under the maintainers' standing instruction and recorded as delegated, an independent review agreeing; each is decided so, not by the maintainers' pick. Question 107 is the maintainers' own answer.

- **70. One image or two** (section 3.1). (a) One image for Windows 3.0 to Windows 95, the platform chosen by `Get_VMM_Version` at `Device_Init`; (b) a second image for Windows 3.x, chosen by the installer; (c) one image, the platform chosen by the presence of CONFIGMG. **Recommended: (a).** The kit installs one image on both now, and (b) would double the targets; (c) asks for a VxD by name, which on VMM 3.x is the service `Get_DDB` that 3.x lacks.
- **71. Mapping scattered frames on VMM 3.x** (section 3.2; `MmMapLockedPages` of an MDL whose pages are not contiguous). (a) Refused on Windows 3.x, `MmMapLockedPages` failing as it may, a contiguous MDL still mapped by `_MapPhysToLinear`; (b) a window of system pages allocated at `Device_Init` whose page table entries the platform rewrites; (c) copy through a contiguous bounce buffer. **Recommended: (a)** until a driver read on 3.x needs it: (b) writes page tables the VMM owns, which `AGENTS.md` asks to record as undocumented internals; (c) gives the caller a copy where it asked for a mapping.
- **72. The resources of a PCI function on Windows 3.x** (section 3.3). (a) As the BIOS programmed them; this backend supplies no PCI arbiter on Windows 3.x; an interrupt that VPICD refuses to virtualize fails the start; (b) also checked against `SYSTEM.INI`'s `EMMExclude` and the other VxDs' claims; (c) assigned by WINWDM. **Recommended: (a).** (b) reads claims that are not kept in one place; (c) moves what the BIOS and other drivers rely on.
- **73. Where the settings live and their form** (section 3.4). (a) A section `[WINWDM]` of `SYSTEM.INI` of repeated `Entry=` lines, read at `Device_Init`, writes kept in memory only; (b) a file of its own, `WINWDM.INI` in the Windows folder, read by nested execution; (c) both. **Recommended: (a).** The VMM reads `SYSTEM.INI` itself at initialisation and the installers already write it; (b) needs a file read at initialisation that (a) does not. Approval of the section's name and line form is recorded in roadmap question 566.
- **74. The loader client** (section 3.5). (a) The tree at `Init_Complete`, every image read at once by nested V86 execution of `int 21h` before any start; (b) a Win16 program that reads the image and gives its bytes to the VxD's API (as `WK_IOCTL_LOAD` does for a Win32 program on Windows 95); (c) both, the Win16 program kept for loads asked for explicitly. **Recommended: (a)**, conditional on section 5.3's readings, with (b) in its place if they fail: drivers start before any program runs, as on Windows 95; (b) starts them only once a user program has run; (c) keeps two load paths to test and keep in step where one serves the drivers named in the settings.
- **107. What this record's code is merged on** (sections 3.5, 5.3 and 5.4). Section 5.3 asked for its guest readings before the code was merged; what was read covers the image-read path on Windows 3.1 and Windows for Workgroups 3.11 only (`docs/testing/vmm-win3x.md`, section 6). **Answered** (maintainers: "Narrow the condition, merge (Recommended)"): the merge condition is narrowed, the platform and the tree with its image reads merged on what is read, the Windows 3.1 and Windows for Workgroups 3.11 image-read path; the driver-start readings (the driver started, its interrupt, a transfer and the system's exit on Windows 3.x with a WDM Plug and Play test driver), Windows 3.0's return to MS-DOS, the standard Windows 3.11 (no base) and the `PageUseAlign` reading stay open as named follow-ups (section 5.4).
