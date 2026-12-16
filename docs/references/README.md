# references

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The NDIS and supplicant references document work removed in v1.4 (record 0172).

Specifications, driver kits and other third-party documents are not tracked (`AGENTS.md`, "Third-party material and provenance"). This file records where to fetch each one: filename, version, SHA-256, URL. Anything placed in this folder but this file is git-ignored.

Named by the imported tree and not yet recorded with a SHA-256:

| What | Named in | Source |
|---|---|---|
| `wdm.h` of the Microsoft.Windows.WDK.x64 package, version 10.0.28000.2526 (WDM 6.0), the tree's reference for its version constants | `README.md`, first paragraph | https://www.nuget.org/packages/Microsoft.Windows.WDK.x64/10.0.28000.2526 |
| Microsoft's `IoIsWdmVersionAvailable` table of WDM versions | `README.md`, second paragraph | https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-ioiswdmversionavailable |
| `ScsiPortInitialize` | `docs/using/source-interface.md`, "Native NT SCSI miniports" | https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/srb/nf-srb-scsiportinitialize |
| `KsPinDataIntersection` | `docs/using/source-interface.md`, "Kernel Streaming on native NT" | https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ks/nf-ks-kspindataintersection |
| QEMU's `pci-testdev` specification | `docs/build.md`, "PCI test device" | https://www.qemu.org/docs/master/specs/pci-testdev.html |

The WDM 1.0 surface of roadmap task 1.1 and the NDIS documents of design record 0002 are recorded here, each with its SHA-256, when a record first cites a section of them. The toolchain's sources (NSIS 3.11, Open Watcom, JWlink) are named in `docs/build.md`, "Build on Linux", and are recorded with their versions and hashes by roadmap task 0.7; the kits of the kernel images, below.

## The Windows 98 Second Edition DDK, for the VMM backend's second stage

Design record 0004 takes the Windows 95 interfaces of the VMM, VPICD, CONFIGMG, IFSMgr and the VMM registry from this kit's headers: service numbers (with only `WIN40SERVICES` defined; CONFIGMG's up to `_CONFIGMG_Remove_Reinsert_All`, the last of version 4.0), structure layouts and constants. Facts are taken; no header is tracked or copied.

The kit: `win98se_ddk.exe`, 26,377,712 bytes, SHA-256 `08318354cbac0b17d2e976a70b901ceb336947e76e4af8c869efdc6327a6a5dc`, https://archive.org/download/win98se_ddk.exe/win98se_ddk.exe (the copy rdc-usb-windows records in its `docs/build-and-test.md`), its cabinet members extracted with their flattened names:

| Member | SHA-256 | Taken from it |
|---|---|---|
| `INC_WIN98_VMM.INC` | `713fa2d33e417ca553ce2aef64681dae26ca756ad90dc9bbd7401a044c5be072` | the device ids and the VMM's service table |
| `INC_WIN98_VMM.H` | `1c8a6f7637ffa7ba97b095cc543c6bb89092bbc41fa32b5a980870e219fc6727` | the control messages (`PNP_NEW_DEVNODE` 22h, `W32_DEVICEIOCONTROL` 23h), the page allocation flags and `VxD_Desc_Block` |
| `INC_WIN98_VPICD.INC` | `5ba7515008b9c43f9d72e021fc54711b1340a3559038fba751da75c98af40a82` | VPICD's service table, `VPICD_IRQ_Descriptor` |
| `INC_WIN98_VPICD.H` | `a17484ca17b0cdad4db6ee4f793a25a70c4bae066eeccb1cc5537048ecc8e645` | the `VPICD_OPT_` options |
| `INC_WIN98_CONFIGMG.INC` | `c024d6665cbd7c12819f3d523d04b8a305a432b10b1f3c23d340d2560e5ad9f7` | CONFIGMG's service table, including `_CONFIGMG_Disable_DevNode` (40h) and `_CONFIGMG_Enable_DevNode` (41h) |
| `INC_WIN98_CONFIGMG.H` | `e540ecb80a28f16f733be2280a3d99287aea1e9d3e89b473352d8ab40751d999` | `CMCONFIG`, the configuration handler's form, `CONFIGMG_VERSION` (040Ah outside `WIN40COMPAT`), `CONFIG_`, `DLVXD_LOAD_`, `CM_REGISTRY_`, `CR_` and `CM_PROB_` values, the ring-0 signatures, `CM_DISABLE_POLITE` and `DN_STARTED` |
| `INC_WIN98_CFG.H` | `de057bc2469cd6ae91861ca1da2d8e1c8415b1a61ff1bbfc134bc99c76c90780` | devnode status bits used by record 0004's resident devloader amendment |
| `INC_WIN98_IFSMGR.INC` | `1c3ab49e88b8a52a3a1c61786acbe98cbeabe6d7ac36fd79e032b59deed773a0` | `IFSMgr_Ring0_FileIO`'s number |
| `INC_WIN98_IFS.H` | `52f04543122759b2dd035652735802850ecbebdad7cefc4e3b188ec7021ecbb8` | the `R0_` file functions |
| `INC_WIN98_VMMREG.H` | `ab6eacce279df187d458d0cb7b639c8beb23f96d3fb03c4ff21795031017b83d` | the registry services' forms and the predefined keys |
| `INC_WIN98_VWIN32.H` | `6cb11cc1c498bd920d13a443179b2f07d8146792e5b1b521125f36b82239d651` | `DIOCParams`, including `dioc_IOCtlCode` at byte offset 12 |
| `INC_WIN98_VTD.INC` | `c777438fbb970919e7e31c0b66fb5d7daad829fec38754a71c8fa5c2c94511b6` | VTD's service table |
| `INC_WIN98_PCI.H` | `0acdf32afe0cc5baca1d74d08638f4f02f744d4f7ed54edb10764c136feb34f9` | the PCI bus information CONFIGMG gives |
| `INC_WIN98_CFGMGR32.H` | `a56f58eecaa4ab6a15b10c5770e4c017450daa5351df30e97a6b4e3853c89cb3` | `CR_NO_SUCH_DEVNODE` (0Dh) and `CR_ALREADY_SUCH_DEVNODE` (10h), for design record 0009's tree (`src/kernel/vxd_tree31.c`) |

Record 0004's resident devloader amendment also reads `INC32/CONFIGMG.INC`
from the Windows 95 DDK (see [provenance](../legal-provenance.md#ndis)).
Its SHA-256 is `29b832e30e186d4f5c51151c078ba0b84836bc40b06449ea27e3b0b07b2ab07c`.
It gives `CONFIGMG_VERSION` as 0400h and the CONFIGMG service table.

### Reporting a deferred start failure

The Windows 95 DDK's INC32/CONFIGMG.H (SHA-256
842f909f1adaa0cc7ec7532481d580cdfbe071a4d9857a37abea2c9701a3abc4)
and INC32/CONFIGMG.INC omit a public problem-code setter.
They declare _CONFIGMG_Set_Private_Problem at index 50h, with a driver
reference value instead of a CM_PROB_ argument. DOCS/PROGUIDE/PNP.DOC
(SHA-256 5f350a4e3bb2777155745f188fc006a0bc72d6805ea592c708fe41634a039157)
describes the installer callback that receives the private reference
and says the service leaves the devnode enabled.

The Windows 98 SE DDK's INC_WIN98_CONFIGMG.INC lists
_CONFIGMG_Set_DevNode_Problem at index 7Ah, in the 4.1 service group.
INC_WIN98_CONFIGMG.H declares a DEVNODE followed by the ULONG problem
and flags. INC_WIN98_CFGMGR32.H defines normal flags as zero, retaining
an existing problem, and override as one. INC_WIN98_CFG.H labels code
0Ah (CM_PROB_FAILED_START) Windows 95 only. Native CONFIGMG on Windows
98 SE returned that code after a failed WDM start in the QEMU reading
identified in [record 0057](../design/0057-async-start-problem.md).

The CONFIGMG.VXD service counts below were read from the device
descriptor at the given file offset, using DDB_Service_Table_Size at
offset 34h from INC_WIN98_VMM.H. Index 7Ah requires a count above 7Ah.

| Installation media | DDB file offset | Service count | CONFIGMG.VXD SHA-256 |
|---|---|---|---|
| Windows 95 retail (4.00.950) | 1D9Ch | 5Bh | 05b092cd693b79c1f52e9b29370fdf4471504f23ed7895fcbe5a20bea9122ef4 |
| Windows 95 OSR2 (4.00.1111) | 1DB4h | 6Dh | 7a52ddb1f73e2b0b711413543371dc46e848ac5f73870c0c1c23b1c339414851 |
| Windows 98 FE (4.10.1998) | 2FF0h | 7Ch | 14e5da851af083fc44655616aeb2e792451ce905dd8e4ce5c61a940064e23fc0 |
| Windows 98 SE (4.10.2222) | 31F4h | 7Dh | 568f800c9633f1ebaf48204fe2c5e6b5cffaee25f00191b9c29e762a0e154162 |


Design record 0005 reads which names a WDM driver can import from two kits' import libraries, and the calling forms of those names from the first kit's `wdm.h`. Facts are taken; nothing is tracked or copied.

| File | Kit | SHA-256 | Taken from it |
|---|---|---|---|
| `libfre/i386/wdm.lib` | the Windows 2000 DDK, 5.00.2195 | `deaa3f2a63bfa4cb7f4ba641fc8529dd7758263709611abc67db904fb59f2fb0` | the 354 names of WDM 1.10 |
| `inc/wdm.h` | the same | `abd023148d741609f266f7f15f8fdb855ac54c9a17b62e9cda8a893d9f739e85` | `WDM_MAJORVERSION` and `WDM_MINORVERSION`, calling forms |
| `bin/i386mk.inc` | the same | `5be727e7e8185146547ece852b2f4967d5463ee253d3acae2227469bafb73702` | `MSC_CALL_TYPE=/Gz`, the calling convention of a routine the header declares with none (record 0005, section 3.8) |
| `HELP_WIN98DDK.CHM` | the Windows 98 Second Edition DDK above | `3992be16cbefb6e40c1ebc34b3904dca6d7c5db542cf6d177d91f663e081926b` | the documented behaviour of the services of record 0005's sections 3.6 to 3.8 |
| `HELP_OTHER.CHM` | the same | `e9c3e8ec6e5042661dbd6c04dd762238a33ece80b295013c1f9a37cd5e283d6f` | `Install_Exception_Handler` |
| `LIB_I386_FREE_WDM.LIB` | the Windows 98 Second Edition DDK above | `e5be9c5bb3b7b7b26109b49f4c9146212dbff63d9c9daffd5841430a076ae21a` | the 336 names of the floor's nearest kit |

The Windows 2000 DDK: `WIN2KDDK.EXE`, 68,905,688 bytes, the copy rdc-usb-windows records with its SHA-256 and source in its `docs/build-and-test.md`.

## The WDM 1.0 surface (roadmap task 1.1)

Design record 0022 takes names from the files below, read by `src/qa/vxd_export_tables.py`; nothing is tracked or copied. The sources are the maintainers' answer to roadmap question 121.

Windows 98 first edition's retail CD, `win98fe-retail.iso`, SHA-256 `d8cc13d94cc749bb2ea55df9e612c4fa989cc132b9873293f498760c8ddbc69b` (rdc-usb-windows' `docs/media-and-kits.md` lists it as held), its CAB set in `win98\`:

| File | Version | SHA-256 | Taken from it |
|---|---|---|---|
| `ntkern.vxd` | 4.10.0.1998 | `2feadb0da9cca62dceb0d326e32e59c685d424f3b3488ace05f5314ea5f98f60` | the names it registers under `ntoskrnl.exe` and `hal.dll` |
| `vmm32.vxd` (W3, module `VMM`) | | `c243a63ab3e4b4c2ac20a93a3f80715e1f0cdacc24b392d0707dfd39866f7eec` | the same |
| `vtd.vxd` | | `2f832d8d34ca111994e0389520f3080fbf0f3dd2624a52ba60a38f791ba1b80c` | the same |
| `vwin32.vxd` | | `8adac86c820ef449e00316a1601aafdb90f72e06ba83e214b277f62e0c550bfd` | the same |
| `vxdldr.vxd` | | `3a474ecd8dff7342301a845b3c653f57123b46913a43b3b5c84203badb3cc484` | the same |
| `vmcpd.vxd` | | `1da14f9ea7e56c36280d6a25ac90ab47d5f3b10c84754e61066e9986d8429553` | the same |

No DDK of Windows 98 first edition's own release is held. `wdm.h` and `WDM.LIB` are those of the kit at hand, the Windows 98 DDK recorded above as the Second Edition DDK. Its `BUILD.TXT` (SHA-256 `1badf154ca9ec186bab23de303ad9eb8d0f0386155b8f52038fb70ccc8775783`) says "This DDK Release is synched to Windows98 Build bld1998.6".

| Member | SHA-256 | Taken from it |
|---|---|---|
| `INC_WIN98_WDM.H` | `f6f768f802190b32066cb55acd1483aadcc498e5c7d9f2f03fc932f1bae28703` | `WDM_MAJORVERSION` 0x01, `WDM_MINORVERSION` 0x00; which names it spells |
| `LIB_I386_FREE_WDM.LIB` | `e5be9c5bb3b7b7b26109b49f4c9146212dbff63d9c9daffd5841430a076ae21a` | the 336 names it imports (the row above) |
| `INC_WIN98_VXDLDR.H` | `a7ffaa5304b40c0ca180883b5127297d0450f6bc355a1138400df96614d38072` | `_PELDR_AddExportTable`: VXDLDR's service 0Ch (its place in the service table), its nine arguments and their push order |
| `INC_WIN98_VMM.INC` | (the row above) | `VXDLDR_DEVICE_ID` 27h |

## The second stage's names beyond WDM 1.0 (roadmap task 3.2)

Design record 0025 takes the calling forms and the documented behaviour of the names it adds from these headers; facts only, nothing copied.

| File | Kit | SHA-256 | Taken from it |
|---|---|---|---|
| `inc/ddk/ntddk.h` | the Windows 2000 DDK above, 5.00.2195 | `dbe255b02daeaeb9b2b0f01186782f6eeafea62b6e37e79b4a077200e75310d4` | the executive resource routines, `HalGetInterruptVector`, `HalTranslateBusAddress`, `IoGetConfigurationInformation` and `CONFIGURATION_INFORMATION`, `HalGetAdapter` and the HAL's adapter routines; which of the 98 SE set's names it declares |
| `inc/wdm.h` | the same | (the row of record 0005 above) | `KeRaiseIrql` and `KeLowerIrql` (their non-x86 declarations), `ExInterlockedFlushSList`; which names it declares |
| `inc/ddk/wdm.h` | WDK 7.1.0, 7600.16385 (`GRMWDK_EN_7600_1.ISO`, the copy rdc-usb-windows records with its SHA-256 and source in its `docs/build-and-test.md`) | `f9765604e76bdb36b3456b11ec5a22db4be09dbb5154563390aa0440781e148d` | `ZwOpenEvent`; which names it declares |
| `inc/ddk/ntifs.h` | the same | `e550436a26e8df53460434778a26073dcfab00b462c7f426fb40bcc4217e3fc2` | `ZwCreateEvent`, `ZwSetEvent`; which names it declares |
| `inc/ddk/ntddk.h` | the same | `5e2f8a81e82ae74bbbafaaf4e0ab9712e123d13ee751e4dee55c0941eff1e39c` | which names it declares |
| `ExAcquireResourceSharedLite` reference page | https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-exacquireresourcesharedlite | (a web page) | "Remarks": when shared access is granted; IRQL at or below APC_LEVEL |

## The WDM 1.20 surface (roadmap task 1.5)

The Windows XP DDK 5.1.2600.1106 is recorded under "The stream class" below.
The headers and XP-target libraries read for task 1.7 are listed by hash in
[`docs/testing/xp-surface-audit.md`](../testing/xp-surface-audit.md).

WDMEX 0.3, read for the names it supplies and facts about them (`docs/testing/wdm-120-moderate-names.md`, section 2): https://rloewelectronics.com/distribute/WDMEX/0.3/ (also linked from lonecrusader.x10host.com/rloew/wdmex.html). It states a copyright line and no licence grant, so it is read only and nothing of it is tracked.

| File | SHA-256 |
|---|---|
| `WDMEX.ZIP` (0.3) | `be1dbbdf1b7e3d38adde640a619a9165349019f7e5d1fa6ed454ecaa5e235897` |
| `README-0.3.TXT` | `c6722e8e8728e66d0a274465cc8159c17483e6696053d53402c1125ff72827bc` |
| `FORCE/WDMEX.VXD` (16825 bytes) | `7807f0823024c4bcdb7e34c8f24825e0519e8c1387e1d1395ba5ed81439ff690` |
| `STANDARD/WDMEX.VXD` (16877 bytes) | `c99e4d628c35ef357cf43be719ffa7927da5b2608d4596935981fcf7b61d3b8b` |
| `GETPELDR.EXE` (32768 bytes) | `b025e3e65ddebf82a1406839e0b61adaa41301d2fcb15aa26c65c320a59ee5f1` |
| `DISPPE32.EXE` (45056 bytes) | `6cb4006c981b765dcaed52d7a0a1795c3be741f97fc514f72d2ff61b9e2b86f8` |

## Windows 3.x (roadmap tasks 2.2 and 2.3)

The interfaces of the VMM of Windows 3.0 and 3.1 and their PCI access. Design record 0009 takes from these kits the VMM's and VPICD's service numbers (each table counted as a build of the kit takes it, no symbol defined), the page allocation flags and `VPICD_IRQ_Descriptor`'s fields and options; facts only, nothing copied.

The Windows 3.0 DDK: ten 5.25-inch floppy images, `Vdk1.img` (SHA-256 `a74dff200c5a9be7a2a35d7c7f2198f57980106a188ab8d7988f40a3e5590d88`, 1,228,800 bytes) and `Vdk2.img`, `disk01.img` to `disk08.img`; the Windows 3.0 DDK prerelease, from https://winworldpc.com/product/windows-sdk-ddk/windows-30 ; the note that comes with the set names https://archive.org/details/ibm-wgam-wbiz-collection as its source and says it was not dumped from original media. The files are compressed (SZDD) on the images and were expanded with 7-Zip.

The Windows 3.1 DDK: `win31-ddk.iso`, 483,975,168 bytes, SHA-256 `1d8ee1917880c6ea5ea7f77e8075dfa864fe0872abb0d0cde45b0e9d00e5e523`, from https://winworldpc.com/product/windows-sdk-ddk/windows-31 .

| Kit | File | SHA-256 | Taken from it |
|---|---|---|---|
| 3.0 | `INCLUDE\VMM.INC` on `Vdk1.img`, expanded | `28bd6edaba10434dfcad26bfcdab8dbd1a3cc28100cd6910c67397d8c05f92e9` | the VMM's service table (209 services), the page allocation flags |
| 3.0 | `INCLUDE\VPICD.INC` on `Vdk1.img`, expanded | `2727ec5678b3a6085958d95542764526b25e518070473dccd580334044db5661` | VPICD's service table (18 services), `VPICD_IRQ_Descriptor` and its options |
| 3.0 | `INCLUDE\PDB.INC` on `Vdk1.img`, expanded | `98e37dcd1a64d452455221606cf7411826ab58edc995eb6f504fa5a4954e7075` | `PDB_User_stack` at 2Eh in the PSP, for design record 0009 (`src/kernel/vxd_plat31.asm`) |
| 3.0 | `PAGESWAP\PAGESWAP.ASM` on `Vdk1.img`, expanded | `c5d327d0afa62b409e7da7c754175a60b020fe909d252ee08d37d791936635a3` | the order of calls for MS-DOS by nested V86 execution, the current PSP read and its saved user stack put back after the call, which `vxd_plat31.asm` follows; no code taken |
| 3.1 | `WIN31\DDK\386\INCLUDE\VMM.INC` | `37a636e5a3591cd7e29359a3606bf752236eea2eb930928d1fdafc6bc1c4d23b` | the VMM's service table (242 services), the page allocation flags |
| 3.1 | `WIN31\DDK\386\INCLUDE\VPICD.INC` | `71dc75cc9511c57a8cf298ac1eda70d1fbfbe462b18f46ab7e3841184257e968` | VPICD's service table (21 services), `VPICD_IRQ_Descriptor` and its options |

## NDIS (roadmap tasks 6.2 to 6.9)

The NDIS documents of design record 0002 and the translators' records: NDIS 5.0 and 5.1, each host system's NDIS 3.0 to 4.0, and the 802.11 OIDs of the supplicant. Design record 0030 takes facts from the files and pages below; nothing is tracked or copied.

| File | Kit | SHA-256 | Taken from it |
|---|---|---|---|
| `inc/ddk/ndis.h` | the Windows 2000 DDK above, 5.00.2195 (its `inc/ddk/ntddk.h` of the hash recorded above) | `085a281a519d69c4ca890b00f44379365ff15e0931a2d0a851365a19bb61f483` | the NDIS 5.0 declarations: `BINARY_COMPATIBLE` for x86 miniports, the layout of the part of `NDIS_MINIPORT_BLOCK` that macros reach, `NDIS_PACKET`, `NDIS_PACKET_PRIVATE`, `NDIS_SPIN_LOCK`, `NDIS_TIMER`, `NDIS_MINIPORT_TIMER`, the miniport characteristics; `NDIS_STATUS_REQUEST_ABORTED` and `NDIS_STATUS_RESET_IN_PROGRESS`, the `NDIS_ATTRIBUTE_` values, `NdisMSetTimer` defined as `NdisSetTimer`; for section 3.4d, the calling forms of its names and the values of `NDIS_STATUS_FILE_NOT_FOUND`, `NDIS_STATUS_ERROR_READING_FILE` and `NDIS_STATUS_ALREADY_MAPPED` |
| `libfre/i386/ndis.lib` | the Windows 2000 DDK above, 5.00.2195 | `4f88d029853f32b1fdcc605cbaa30096f8d23b69726a64e1b13d9dc0b7a9e2a6` | the 310 `NDIS.SYS` names of NDIS 5.0, by which record 0030, section 3.4d, classes a vendor image's names |
| `bin/i386mk.inc` | the Windows 2000 DDK above, 5.00.2195 | `5be727e7e8185146547ece852b2f4967d5463ee253d3acae2227469bafb73702` | `MSC_CALL_TYPE=/Gz`, the stdcall default of an x86 driver's build (record 0030, section 3.4d) |
| `inc/ntddndis.h` | the Windows 2000 DDK above, 5.00.2195 | `c6d605f2babdcc1d5b346ddaf4b3f2f07541338ddabf6ec799be0f1202d6e19f` | the values of `OID_GEN_CURRENT_PACKET_FILTER`, `OID_GEN_CURRENT_LOOKAHEAD`, `OID_802_3_PERMANENT_ADDRESS` and `OID_802_3_MULTICAST_LIST` |
| `INC32/NDIS.H` | the Windows 95 DDK (`docs/legal-provenance.md`, "NDIS") | `15a6f3232bb11663428f64a8d7111ce6fa84222b7bf3c89def5cf67b02e88d65` | NDIS 3.1's `NDIS_BUFFER` (its `Next` first) and `NDIS_PACKET_PRIVATE` (its `Head` third), the values of `NDIS_STATUS_UNSUPPORTED_MEDIA`, `NDIS_ERROR_CODE_ADAPTER_NOT_FOUND` and `NDIS_ERROR_CODE_DRIVER_FAILURE`, `OID_GEN_DRIVER_VERSION` and `OID_GEN_MAC_OPTIONS`, the four `NDIS_MAC_OPTION_` bits it defines, `NDIS_PARAMETER_TYPE` |
| `INC32/CONFIGMG.H` | the Windows 95 DDK | `842f909f1adaa0cc7ec7532481d580cdfbe071a4d9857a37abea2c9701a3abc4` | `CM_REGISTRY_HARDWARE` and `CM_REGISTRY_SOFTWARE` |
| `INC32/VMM.INC` | the Windows 95 DDK | `ea693fa43c663dc4b3b8d02e162e15e6484402991bc6dbcdec49573fb586c3f1` | the VMM service number of `Schedule_Global_Event` (record 0061) |
| `DOCS/KERNEL/KERNEL.DOC` | the Windows 95 DDK | `d483b856a83c8e5f1b4cc07fd00fa9b493b6cd69efa661b258f9e2635aba5444` | the queued callback and cancellation handle of the global event service (record 0061) |
| `DEBUG/NDIS.VXD` | the Windows 95 DDK | `bf63b0031933ef69ddf6db891dc5b74c72986e177f11cd527304a12bc6d17143` | a run of names from `NdisAcquireSpinLock` to `WRITE_REGISTER_ULONG`, inferred to be the names it gives an image of the NT format (not read on a system), and its message "NdisMSendComplete: Out of order SendComplete" |
| `inc/ddk/efilter.h` | the Windows 2000 DDK above, 5.00.2195 | `518bd753937d64d700cdf7006f43bb2e542c3adadc65789fa301745e5978cda6` | for the NT translators (record 0030, section 3.7a): the Ethernet filter library's routines and its three actions, and that the actions are called with the filter's lock held |
| `inc/netevent.h` | the Windows 2000 DDK above, 5.00.2195 | `a6b481cdc1ca9200c8c69f771259e4115083d83f77684e92a9e80688c1a20e4d` | the value of `EVENT_NDIS_ADAPTER_NOT_FOUND`, which `ndis.h` gives `NDIS_ERROR_CODE_ADAPTER_NOT_FOUND` |

Three pages of the NDIS 5 documentation, archived on Microsoft Learn, are cited by design record 0030 for what NDIS promises a miniport, read for facts only: "NdisMIndicateReceivePacket function", https://learn.microsoft.com/en-us/previous-versions/windows/hardware/network/ff553533(v=vs.85) (when a miniport has an indicated packet back), and "W_SEND_HANDLER callback function", https://learn.microsoft.com/en-us/previous-versions/windows/hardware/network/ff550518(v=vs.85) (a deserialized miniport's `NDIS_STATUS_RESOURCES` from its send handler), and "W_RESET_HANDLER callback function", https://learn.microsoft.com/en-us/previous-versions/windows/hardware/network/ff550502(v=vs.85) (operations pending at a reset, and the time-outs that lead to one for a driver without a hang check). They are web pages, identified by their addresses; no copy is held.

For NDIS 5.1 (design record 0030, section 3.4e): the Windows XP DDK's `inc/ddk/wxp/ndis.h` (5.1.2600.1106, the kit below), SHA-256 `f85b439db1e363bdd3238b168dddaa4200e150057dd164a5a244deca24dad052`, for `NDIS51_MINIPORT_CHARACTERISTICS`, `NDIS_DEVICE_PNP_EVENT`, `NDIS_POWER_PROFILE` and `NdisGetVersion`'s form; the `ndis.lib`s of that kit (`lib/w2k/i386`, `78f2264d685cc75ae2c99b16af230e1ec54224944bdb8298718db9dcfe09f311`; `lib/wxp/i386`, `7052f1fbe1cffb3f6256efe96d4f840b691e04f4fde9ccb8dd11e54e9c2f24c5`) and of WDK 7.1 (`lib/wxp/i386`, `3048c32f6409be39d609a75847df5195c11152ae6bf37d71d2a7c3218f533df4`; `lib/wnet/i386`, `cdf2ddf79f8fbcbf7de689cb968dd8aa6f0cd922577c460d05b334bc5d199c1a`; `lib/wlh/i386`, `c10525b85f48c75f1b1494da18d937ceac8d32f594fe5a694b169eafadc02d1f`) for which library carries each name, and WDK 7.1's `inc/ddk/ndis.h`, `37ff0dc9b015978834936b8a5dd5b1d9551a66341da1cc85279e1d0ae190867c`, for the forms of `NdisMGetBusData`, `NdisMSetBusData` and `NdisMDeregisterScatterGatherDma`; and two pages of the NDIS 5.1 documentation archived on Microsoft Learn, "W_PNP_EVENT_NOTIFY_HANDLER callback function", https://learn.microsoft.com/en-us/previous-versions/windows/hardware/network/ff550487(v=vs.85) (when NDIS 5.1 calls the handler, at what level and with what buffer, and what a miniport with a WDM lower edge does at a surprise removal), and "NdisGetVersion (NDIS 5.1) function", https://learn.microsoft.com/en-us/previous-versions/windows/hardware/network/ff552120(v=vs.85) (the form of the version it answers). Web pages, identified by their addresses; no copy is held.

Each host system's own NDIS documents are not held; the host versions of record 0030, section 3.6, are as RLTKLAN 1.1 states them, cited there with the hashes of its files.

For the supplicant (design record 0036, section 2), read for facts only, nothing tracked or copied: WDK 7.1's `inc/api/ntddndis.h` (the kit above), SHA-256 `8e725bdb64314365435aa30b09b210b4d9bfd8c86e7ac5eead3ff7a9ea785b61`, for the WPA OIDs `OID_802_11_ADD_KEY` to `OID_802_11_PMKID`, `NDIS_802_11_KEY`, the 802.11 status types and authentication request flags, the authentication and encryption modes and `NDIS_ETH_TYPE_802_1X`; its `inc/ddk/ndis.h`, SHA-256 `37ff0dc9b015978834936b8a5dd5b1d9551a66341da1cc85279e1d0ae190867c`, for `NDIS_STATUS_MEDIA_SPECIFIC_INDICATION`; the Windows XP DDK's `inc/wxp/ntddndis.h` (2600.1106, the kit below), SHA-256 `7cb6ffe560cb1d9ad5ba6bac5f210dec399c03ea8cf0db7f8c78e5358ad47c48`, which defines the 802.11 OIDs up to `OID_802_11_RELOAD_DEFAULTS` and no WPA OID; that kit's `src/network/ndis/ndisuio/sys/nuiouser.h`, SHA-256 `4500b56c20ccac27977a4458c033e3fb25d182c822c99e677210a80a10f47036`, for the `IOCTL_NDISUIO_` controls; the Windows 98 DDK's `src/net/ndis3/packet/README.TXT`, SHA-256 `b8e1d4af536ef7088aeec635f395acfb133c387928ff114fcb165f56abea92da`, for its NDIS 3.1 protocol VxD sample. wpa_supplicant 2.11's release archive, `wpa_supplicant-2.11.tar.gz` from https://w1.fi/releases/, SHA-256 `912ea06f74e30a8e36fbb68064d6cdff218d8d591db0fc5d75dee6c81ac7fc0a`, was read for the same record, its files named there by their hashes; nothing of it is in the tree (`docs/legal-provenance.md`, "The supplicant"). The NDIS version of each Windows release, Windows 98 first edition's 4.1 and SE's and ME's 5.0 among them, is taken from "Overview of NDIS versions", https://learn.microsoft.com/en-us/windows-hardware/drivers/network/overview-of-ndis-versions, read for facts only.

For routed 9x NDIS (design record 0044, section 3.2.1), the same
Windows XP DDK 5.1.2600.1106 archive and mirror named below carry the
Me-target members `inc/win_me/vpowerd.h` (SHA-256
`9544bcbc46254443519090a10149075f577d740be72d78d5412a5bc9740c9505`)
and `inc/win_me/ndis.h` (SHA-256
`59f0d3c1946ee20859624dd2fe37a8388990e80a0296a619f7b92e2596137e35`).
Read `POWER_HANDLER`, `PHPL_UNKNOWN`, `PF_POWER_STATUS_CHANGE`,
`WIN32_SYSTEM_POWER_STATUS`, the `AC_LINE_` values and the
register and status-query declarations in the first. Read
`NDIS_MINIPORT_BLOCK.MiniportName` in the second. The Windows 98 SE
DDK archive above supplies its member `INC_WIN98_VPOWERD.INC`
(SHA-256 `78f1f67d5d99ad618faa7028b5c21e8ba5b83e992964d0d7cfa8282a69e9af04`)
for the service ordinals. The listed `INC_WIN98_VMM.INC` gives
`VPOWERD_DEVICE_ID` as `APM_DEVICE_ID` (0026h).

## The stream class (roadmap task 5.3)

Design record 0033 takes facts from these files; nothing is tracked or copied.

| File | Kit | SHA-256 | Taken from it |
|---|---|---|---|
| `inc/ddk/wdm/strmini.h` | the Windows 2000 DDK, 5.00.2195 | `ffa01a7694edd5e09885709e5cac93d4c2ddfe8164eb9dfe7274320d341555bb` | the layouts of the stream class structures, the `SRB_` codes, the notification types, the priorities, the flags and the routines' declarations |
| `inc/ks.h` | the same | `48c999f605262b1ce58335c285735c8a6f4fbfb9b696b5da82cf003866f5bf49` | the KS structures the class answers with |
| `libfre/i386/stream.lib` | the same | `df3db4b00ec77928ed8553e06144fc4183f4b0290868b9b17621b0886b1f2967` | its 19 `StreamClass` names, read as text |
| `inc/win98/STRMINI.H` | the Windows 98 DDK | `7e8d328362884c2938ffcdea3ba0cdaa0433ae115a576810bb1bf6db74507fda` | the same interface, compared |
| `help/stream.chm` | the Windows XP DDK, 2600.1106 (below) | `a5208cd2579440824f36804dda428c0b88e3e3a2783ec980da6034668797498f` | the stream class's documentation: synchronization, initialization, the routines, the structures and the SRBs record 0033 cites |
| `help/kmarch.chm` | the same | `6dd16102ab74adfc47aea45d700c5a20d056c77001a5919adc96b5bffb8bf32c` | the kernel-mode architecture: "Setting Device Object Flags for Power Management" and "IRP_MN_SET_POWER", for record 0033's device power requests (its section 3.3) |

The Windows XP DDK is the archive `Microsoft Windows XP DDK (5.1.2600.1106).7z`, SHA-256 `32ff9a3936911f5ba6a2edc77eb7dc2ccf01b09eb79c86ab6a72ee6fbd438bee`, holding the disc image `winxp_ddk.2600.1106.iso`, volume `WINXP_SP1_DDK`, SHA-256 `3df627416b71d62a987e86fa2ec625f76383a860706b84a454feb37cb10d33b4`. The Internet Archive item `microsoft-windows-xp-service-pack-1-driver-development-kit-ddk-english` (https://archive.org/details/microsoft-windows-xp-service-pack-1-driver-development-kit-ddk-english) holds `en_winxp_sp1_ddk.exe`, by its name the same kit; it has not been checked against these hashes, against which any copy of the kit can be checked.

## The device lists' class and capabilities (design record 0034)

Design record 0034 takes the capability word from these files; nothing is tracked or copied.

| File | Kit | SHA-256 | Taken from it |
|---|---|---|---|
| `inc/cfgmgr32.h` | the Windows 2000 DDK, 5.00.2195 | `330d29a76fb3891923120020ed57e464179e9ce0d86568b3d0ed9d2546e690c6` | `CM_DRP_CAPABILITIES` and the ten `CM_DEVCAP_` values its comment gives for it |
| `inc/wdm.h` | the same | `abd023148d741609f266f7f15f8fdb855ac54c9a17b62e9cda8a893d9f739e85` | the fields of `DEVICE_CAPABILITIES` |

## The kernel images' kits (design record 0028)

The kernel images and the test drivers are built with these kits by `src/installer/build_msvc.py` on a Windows build host (`docs/build.md`, "Build on Linux"). None is tracked; the files below are the ones whose hashes the record reads, each in the kit as rdc-usb-windows records it (file, version, SHA-256 and source in its `docs/build-and-test.md`).

| File | Kit | SHA-256 |
|---|---|---|
| `VC98/BIN/CL.EXE` (`cl` 12.00.8804) | MSVC 6.0 (`MSVC600.zip`) | `1bf99f206271ecdbd13da2829192ea2c02e2a44c740b8d72935d5d9cb753b156` |
| `VC98/BIN/LINK.EXE` | the same | `9672e578fdfaa43bdb8e9c16071682988665cb90bba2904bf02f6a5576d8ffbc` |
| `VC98/BIN/LIB.EXE` | the same | `2a2b5c23b1ca784f6b62fdd2e9d29ce10bc85e95f47117bda03767f02d68f2f6` |
| `inc/wdm.h` | the Windows 2000 DDK above, 5.00.2195 | `abd023148d741609f266f7f15f8fdb855ac54c9a17b62e9cda8a893d9f739e85` |
| `inc/ddk/ntddk.h` | the same | `dbe255b02daeaeb9b2b0f01186782f6eeafea62b6e37e79b4a077200e75310d4` |
| `inc/ks.h` | the same | `48c999f605262b1ce58335c285735c8a6f4fbfb9b696b5da82cf003866f5bf49` |
| `inc/portcls.h` | the same | `5b2e60e4996352acb5341a4d9f7744655429e46f92af01846847f3016c5f1c59` |
| `inc/usbdi.h` | the same | `9bae54984cb0a16e61f5310fb943cb899729f948ca0ed680ee12aff655e4736f` |
| `libfre/i386/usbd.lib` | the same | `80ebb4b92b5962cb6d7512743c6ff003250f205d6b8aa6712a96bf53c86f44d0` |
| `ddk/inc/ntddk.h` | the Windows NT 4.0 DDK, 4.00.1381 (`winnt40-ddk-4.00.1381.iso`) | `b05518d5d2009dccebe4b5523cba342687c1e8f6d6cdd4f78fe4a42ed816b799` |
| `ddk/lib/i386/free/ntoskrnl.lib` | the same | `f70bd66cd5a2740349311b20a0e666947bd5994d7bb3b43dd29fd697d50b7125` |
| `ddk/lib/i386/free/hal.lib` | the same | `0e92f70f59d4a9df5cb269a1e606907e8e4b12b034bcbc76f66c30af80c25041` |
| `ddk/lib/i386/free/scsiport.lib` | the same | `c2468dcb492353d6ccb8a0501742044be839579a7934a8e9a1ec2c6fb8f28069` |
| `nasm.exe` | NASM 3.02 for Windows, the build rdc-usb-windows records | `04ec2385879f7e1c45dbe76c4020970555de48eeb97c23f59620ede061328f51` |

JWlink for Windows is built from source, not fetched as a binary (record 0028, section 4.2; question 197): https://github.com/JWasm/JWlink at commit `0613199039ec83adab3a9422523eabb991b7131b`, the archive of that commit SHA-256 `24d0cc5235d54eccf92b7edfa08b494d2c8a13e4930caa665af830a3984a2210`, built by `wmake` of the archive's own makefile with Open Watcom 2's Windows tools, line 80 of `c/libr.c` changed from `unsigned long` to `size_t` (the file's SHA-256 `82c43c3d41cc9180ff35e6c217e19c6192169ac62afa412dac841c84b4e40521` before, `75febdf8b288c5582c1e3bf0150976eb9da6800247c6b0c199723c5586b9bc76` after). The executable: 306176 bytes, banner "JWlink Version 1.9beta 13", SHA-256 `0e6fbcb520744ae2c41f5dc1da5bb2b6b7f18c5edfdb687beb1aafa13bde0c0f` (`docs/testing/kernel-images-msvc.md`, section 8).

The supplicant library's compiler, the i686 MinGW-w64 GCC freestanding (roadmap question 496; design record 0036, section 7, step 4): Ubuntu's `gcc-mingw-w64-i686-win32` 13.2.0-6ubuntu1+26.1, `binutils-mingw-w64-i686` 2.45.90.20260125-1ubuntu1+13.3 and `mingw-w64-i686-dev` 13.0.0-2ubuntu1. The tools, by SHA-256: the gcc driver `adac5e5dd0cc701ad89a45d5fe36d56656b85d30d8e0df1f61c614fd4ed6041d`, `cc1` `f299e251e15ca2573ce4819ed4ca66008647b404bd232e6d4788805a182f8506`, `ld.bfd` `84b8daf967f5f7b4d829278873666c77924f64e4ad6080502247886f3484da45`, `ar` `c39a56509b0a5eb225a7231a634e2f82721b5972bb2f206e9eea52e1a81bc26c` (`docs/testing/wpa-port.md`, section 2).

To check a copy: `sha256sum <file>`, or `certutil -hashfile <file> SHA256`.
