# 0119 - NDIS 6.20 miniports on Windows 98 Second Edition, Me and 98 first edition: route B in the 98 family's own driver world

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (`AGENTS.md`, "How work is
done"): the independent final review of its merge into v1.3 agreed it. Its questions (920 to 932; 933 and 934, added with the PCI and event-time work, and 1046, added with Windows 7 images' NDIS 5.1 and older kernel names, wait for an independent review) are decided by the recommended option under the maintainers' standing instruction and recorded as delegated, not as the maintainers' pick; the blanket decision covers the record once an independent review agrees (`AGENTS.md`, "How work is done"). It carries out route B of record 0085 (section 3.9) and record 0089 (sections 1 and 4) on the 98 family, and the 98 family's part of record 0112, section 5. Records 0085 and 0089 stay the design of the layer and of the other stubs. User-visible strings are drafts. Replaced by record 0172: rdc-winwdm keeps only WDM and KMDF from v1.4.

**Roadmap:** tasks 6.27 and 6.27-R, numbered for this record; their lines are written into `docs/roadmap.md` with the other phase 6 lines numbered for other branches, since the list check fails a number missing from a phase.

In v1.3, `N51/WKN6R.SYS` includes the Native 802.11 face on Windows 98 Second Edition and Me (maintainers). The claim is limited to the Intel 4965 with Windows 7 `netw5v32.sys`, on the emulator readings of trace builds with the USB tap in section 5. A reading of the v1.3 build is owed. The MT7612U reading on Windows 98 SE and Me is owed and needs the 98-family CNG integration, which comes in the next release (maintainers). The real T2UB reading on Windows 98 SE and Me is owed. Its driver has no `cng.sys` imports. Native Wi-Fi on Windows 98 First Edition and Vista comes in the next release (maintainers). The native Wireless Zero Configuration face on Windows XP and Server 2003 is also in v1.3 (maintainers). The v1.2 WPA/WPA2 supplicant for vendor NDIS 5 Wi-Fi cards stays in v1.3 on Windows 98 First Edition, Second Edition and Me (maintainers). On Windows 98 Second Edition and Me, v1.3 keeps RTL8111E translation, route B Ethernet for e1000 and USB RTL8157, and the Me teardown fix (maintainers). The adapter trials below are evidence for their respective builds.

## 1. What this record is

The maintainers decided that the NDIS 6 layer serves PCI and USB adapters on every supported system except Windows 3.x (maintainers, through main). Record 0085 names route B for Windows 98 Second Edition and Me ("the record 0044 stubs ... the layer's lower registration goes through them") and B-FE for Windows 98 first edition, and record 0089 builds route B for Windows 2000 only (its section 3a); on the 98 family route B is designed in one line and nothing of it is built. The handoff of the stub lane put the open question so: the layer would have to run in the VxD world, and needs the KMDF and WDM 6.00 names of the 98 family. Those names are merged (records 0083, 0084). This record compares the architectures that could carry the layer on the 98 family, decides one, and says how it serves USB and PCI adapters, how KMDF reaches the vendor image, the context and IRQL rules it keeps, timers and work items, packet translation, and what the first edition lacks.

## 2. What it rests on

- **Record 0085**, the layer: an NDIS 5 miniport made of translations, its core (`wkn6core.c`, `wkn6nbl.c`, `ndis6pure.c`) bound to a route through two tables, `WK6_BENEATH` (the lower NDIS 5 registration and its services) and `WK6_KERNEL` (pool, MDLs, time, timers, work items) (`src/ndis/wkn6core.h`). The core never calls a system name; every route is a binding of those two tables. The core's handles are its own records (0085, section 3.2), and a common name that takes a handle is a bridge wrapper that translates the layer's handle to the lower one.
- **Record 0089, section 3a**: route B on Windows 2000 is the NDIS 5.0 build of `WKN6.SYS` (`WKN6_NDIS50`): the same glue (`src/ndis/wkn6sys.c`) and loader (`src/ndis/wkn6load.c`) as route C, a lower NDIS 5.0 registration with no cancel-send, PnP-event or adapter-shutdown slot, one service per vendor image, the image read and bound by the binder (`src/kernel/pebind.c`) with the layer's resolver chosen per image by its import of `NdisMRegisterMiniportDriver`.
- **Record 0044, sections 3.2.1 and 3.3**, the routed NDIS 5.1 stub of 98 SE and Me, read in guests (`docs/testing/ndis-host.md`, section 22): `WKN51R.SYS` is an NT-format image that `NDIS.VXD` loads as the adapter's miniport (the Net instance's `NTMPDriver` names a copy of it per vendor image); it binds the vendor image itself, its overrides first, then the PE loader's bound native imports through a companion, then the supplement. The companion (`src/installer/wkn51probe.py`) is a PE file holding the vendor image's native imports as an import table and, as data, the image's bytes; `WKN51.VXD` opens it with `_PELDR_LoadModuleEx` so that the system's own loader binds those imports against its registered tables, and the stub reads each bound address through the VxD's service `WkN51NativeProbe`, which `WKN51.VXD` publishes under `ndis.sys`. The stub's own imports are held to names `NDIS.VXD` and `NTKERN.VXD` export on both systems (`scripts/imports/wkn51r.sys.allow`).
- **Record 0084, section 3.2**: on the 98 family a KMDF client "is loaded by the system, under `NTKERN.VXD` and the loader of `VXDLDR` ... so the framework must be in the same loader's world". `WKW120.VXD` maps `wdfldr.sys` with the system's loader at `Device_Init` and registers its entry points under `wdfldr.sys` with `_PELDR_AddExportTable`; `WdfVersionBind` and `WdfRegisterLibrary` returned 0 on 98 FE, 98 SE and Me (`docs/testing/kmdf-9x-readings.md`, section 2b). No KMDF client has been started on the 98 family yet and the data path of the emulated AX88179 carried no traffic (same record, section 2): that start is read for the first time by this record's readings.
- **Record 0039, section 3.6, and record 0084, question 719**: `_PELDR_GetModuleHandle` answers no handle for `ntoskrnl.exe`, `hal.dll` or `ndis.sys`, a table registered last wins a duplicate name, and VXDLDR offers no lookup of a name in the registered tables; so an image of the kit's own cannot look a system name up by name at run time, and only the system's loader binds a system name.
- **The systems' names**, from the catalogs of `scripts/imports/systems/` (record 0044, section 2), checked for this record with the import reader of `src/qa/check_nt_imports.py` and the 98 tables' list (`src/installer/wkw120list.py`):
  - The XP build of `WKN6.SYS` imports 17 kernel names 98 SE's `NTKERN.VXD` lacks (14 on Me, 22 on the first edition), among them `IoAllocateWorkItem` and its pair (present on Me only), `MmMapLockedPagesSpecifyCache`, `MmGetSystemRoutineAddress`, `ZwQuerySystemInformation`, `ExFreePoolWithTag`, the remove-lock names (absent on the first edition) and data names the DDK headers bring in. `NDIS.VXD` lacks `NdisGetVersion` on all three and, on the first edition, `NdisMRemoveMiniport`, `NdisMRegisterDevice` and `NdisMDeregisterDevice`.
  - All three `ntoskrnl.exe` catalogs export `IoConnectInterrupt`, `KeSynchronizeExecution`, `KeInsertQueueDpc`, `KeRemoveQueueDpc`, `KeInitializeTimer`, `KeSetTimer`, `ExQueueWorkItem`, `IoGetDmaAdapter`, `MmGetPhysicalAddress`, `MmMapLockedPages`, `IoAllocateMdl`, `IoBuildPartialMdl`, `MmBuildMdlForNonPagedPool`, `IoAttachDeviceToDeviceStack`, `KeQueryInterruptTime` and `KeQuerySystemTime`; `NDIS.VXD` exports `NdisMGetDeviceProperty`, `NdisMQueryAdapterResources`, `NdisMRegisterInterrupt`, `NdisMAllocateSharedMemory`, `NdisMAllocateMapRegisters`, `NdisMMapIoSpace`, `NdisMRegisterIoPortRange` and `NdisReadPciSlotInformation` on all three, and `NdisMInitializeScatterGatherDma` on 98 SE and Me only.
- **The reading subjects.** The RTL8157 Windows 7 driver of record 0085, `rtump62x86.sys` (SHA-256 `4c0a52dee73b38857085a56a5e930ca48510219b1c8686ba56a7156ecc6c9d1b`), a KMDF 1.9 client importing 32 `NDIS.SYS`, 50 `ntoskrnl.exe`, 3 `hal.dll` and 4 `wdfldr.sys` names. Of its kernel names, with the 98 family's own exports, the supplement's rows and the KMDF table, three bind on none of the three systems: `IoWMIOpenBlock` and `IoWMIQueryAllData`, which the supplement holds on the 98 family because the native provider interfaces belong to `WMIDRV` and `NTKERN.VXD` exposes neither its provider registry nor a way to make native WMI block objects (`wkw120list.py`, `WMI_CONSUMERS_98`), and `RtlRandomEx`, which no 98 table carries. Windows 7's Intel driver of record 0112, `E1G60I32.SYS` (SHA-256 `677f7b32c7a45c26f2f0db67ffb526e9742e4b3a8beaea7b814cbca2f56d6d5a`), not a KMDF client: all of its 14 kernel and 7 HAL names bind on the three systems.
- **xHCI98.** xHCI98 has no NDIS layer and loads no vendor image: not affected.

## 3. The architectures compared

What any architecture must meet on the 98 family: the vendor image's kernel and `wdfldr.sys` imports bind to the names the system's loader has registered (the KMDF table among them), because nothing else can find them (section 2, record 0039); its `ndis.sys` imports bind to the layer, per image, while every other NDIS driver of the system keeps the native names (records 0002 and 0044: no native name is replaced); the adapter is an ordinary miniport of `NDIS.VXD`, which owns the PnP device, its resources and the bindings of the protocols; and the USB device the vendor's framework talks to is the PDO of the system's own USB stack, an object of `NTKERN.VXD`.

| | Architecture | For | Against |
|---|---|---|---|
| (a) | **A routed stub in the system's driver world.** The layer is linked into an NT-format image, `WKN6R.SYS`, that `NDIS.VXD` loads as the adapter's miniport (a copy per vendor image, named by the Net instance's `NTMPDriver`), exactly where `WKN51R.SYS` sits today. It binds the vendor image itself: the layer's table first, then the image's native imports through the record 0044 companion, which the system's loader binds. Beneath, the layer registers an NDIS 5.0 miniport with `NDIS.VXD`, as route B does on Windows 2000. | Every piece exists and is read on these systems: the stub's load path, the companion and the VxD's probe service (record 0044, readings on 98 SE and Me), the KMDF table (record 0084), the 2000 build of the glue (record 0089). The vendor's framework, its USB target and the system's USB stack are objects of one world, `NTKERN.VXD`'s. Per-image binding keeps every native name for other drivers. | One stub copy and one companion per vendor image, made at adoption (as for NDIS 5.1 there). The glue's own imports must be cut to what all three systems export. |
| (b) | **Route A's host on the 98 family.** `WINWDM.386`, `WKNDIS.SYS` and a translator under the 98 family's `NDIS.VXD`, as on Windows 95. | The route A layer runs unchanged. | Record 0044: "Nothing of rdc-winwdm's host (`WKNDIS.SYS`, `WINWDM.386`, `WDMHOST.SYS`) runs on these systems", and `AGENTS.md` puts the 98 family outside the WDM hosts' scope. The vendor's framework would live in WINWDM's object world while the USB PDO and the KMDF pair live in `NTKERN.VXD`'s (record 0084, section 3.2), so a URB would cross from one object world into the other; the translator `WKNDIS95.SYS` speaks Windows 95's NDIS 3 binary interface, not the 98 family's 5.0; the host's PnP, resource and DMA providers would duplicate `NTKERN.VXD`'s on the same machine. |
| (c) | **A global library table.** `WKN51.VXD` loads the layer as a PE library and registers its names under `ndis.sys` with `_PELDR_AddExportTable`, as it registers the 5.1 supplement; `NDIS.VXD` then loads the vendor image natively and the system's loader binds everything. | No stub copy, no companion, no binder on these systems. | The ten common names that take a handle (`NdisReadConfiguration`, `NdisMGetDeviceProperty` and the rest, record 0085, section 3.2) must reach the layer for an NDIS 6 image and the native NDIS for every other, and a table is global: registering them would shadow the native names for every NDIS driver loaded later, which records 0002 and 0044 forbid; leaving them native hands the layer's handles to `NDIS.VXD`. The three kernel names the RTL8157 needs would have to be registered under `ntoskrnl.exe` for every image, where the supplement holds the WMI pair for a reason. A variant that makes the layer's adapter handle the native one would rework the core that routes A, B on 2000, C and D share. |
| (d) | **A VxD-resident layer.** The layer as LE code inside a VxD, calling `NDIS.VXD` and `NTKERN.VXD` through VxD services, the vendor image mapped by the VxD's own loader. | No NT-format image of the kit's in the miniport slot. | A loader of the VxD's own cannot bind the vendor image's 50 kernel names and its `wdfldr.sys` names (record 0084, question 719, rejected the same alternative for the KMDF pair for this reason); the layer's kernel table would have to be rebuilt over VxD services for what `NTKERN.VXD` already gives an NT-format image; the code would leave the build and import checks the other stubs share. |

**Decided: (a)** (question 920, recommended option, delegated). It is the only architecture in which the vendor image's imports are bound by the system's loader, the per-image `ndis.sys` routing holds, and the vendor's framework, its USB target and the system's USB stack are in one object world; and it reuses code already read on these systems. "The VxD world" of the stub lane's handoff is met this way: the layer runs as an NT-format image under `NTKERN.VXD` in the VMM, loaded by `NDIS.VXD` through VXDLDR's PE loader, the world the 98 family's WDM drivers and `WKN51R.SYS` run in; no new VxD is written, and `WKN51.VXD`'s existing services are used.

## 4. The design

### 4.1 The image and its sources

`WKN6R.SYS` is one x86 image for 98 SE and Me (the first edition's routed-stub entry points are next release, section 4.11), built with MSVC 6.0 and the Windows 2000 DDK like `WKN51R.SYS` (record 0028), from the route sources: `wkn6sys.c` with `WKN6_NDIS50` (the 5.0 lower registration of record 0089, section 3a) and a new switch `WKN6_ROUTE_9X`, a loader of its own, `wkn6load9x.c` (the 98 family's load differs from the file read and module list of `wkn6load.c` throughout), the core, the binder, and the 98-family parts of `wkn51.c` that the routed NDIS 5.1 stub already uses (the Net-instance key check, the companion name and alias, the companion extent check, the E9h trace writer), moved into a shared source so that both stubs build them from one text (question 921). `WKN51R.SYS` is rebuilt from the shared text with its behaviour and host tests unchanged. A separate image, not a mode of `WKN51R.SYS`, so that the NDIS 5.1 readings stay valid and the NDIS 6.20 choice is installed apart (the reasoning of record 0085, question 720).

Its imports are held to an allow list of its own, `scripts/imports/wkn6r.sys.allow`, every row a name both the 98 SE and Me catalogs export, or `ndis.sys!WkN51NativeProbe` (record 0044). The host check fails a row either system lacks. Section 4.11 records the names First Edition lacks. The `WKN6_ROUTE_9X` build therefore compiles out what the XP and 2000 builds take from the kernel and the 98 family lacks: the module list query and the export lookup in loaded modules (section 4.3 takes their place), `MmGetSystemRoutineAddress`, `IoAllocateWorkItem` and its pair (section 4.6), `MmMapLockedPagesSpecifyCache` (the layer's `DescribeMdl` uses the MDL's system mapping where the MDL has one, and otherwise `MmMapLockedPages`, the form these systems' DDK gives; a mapping that fails, as the supplement's notes allow (`src/kernel/wkw120opt.c`), is a null mapping, which `DescribeMdl` may return and the core treats as a refused buffer), `ExFreePoolWithTag` (`ExFreePool`), the remove-lock names (section 4.7), and the data names the DDK headers bring in.

For v1.3, the `ndis51vxd` and `wkn6r` groups build `N51/WKN6R.SYS` with
`WKN6_NATIVE_WIFI` defined and with `wkn6wglue.c` and `wkn6wifi.c`
linked (record 0122); `WKN51R.SYS` is unchanged.

### 4.2 Adoption and loading

As for the routed NDIS 5.1 stub (record 0044, section 3.2.1), one adapter's Net instance (`HKLM\System\CurrentControlSet\Services\Class\Net\NNNN`) is adopted: `NTMPDriver` and `DeviceVxDs` name a copy of `WKN6R.SYS` (a distinct file name per vendor image), `WkNdis6Image` (REG_SZ) keeps the vendor image's file name, and `WkNdis6Companion` its companion's DOS name when the companion has a long name. `NDIS.VXD` loads the copy and calls its `DriverEntry` with the Net instance's key as the registry path; the loader checks the key's form as `WKN51R.SYS` does, opens the companion through `WkN51NativeProbe` (`WK51_NATIVE_OPEN`), takes the vendor image's bytes from the validated extent inside it, binds them (section 4.3), reads the Setup level (section 4.8), and calls the vendor's `DriverEntry` with its own driver object and registry path, as route B on 2000 does. A failed vendor entry with a native withdrawal pending is kept as on 2000 (record 0089, section 3), the stub image staying loaded. The HOSTCTL verb and Setup's part are the installer's (section 6); the readings adopt by hand, as the NDIS 5.1 readings did. Two values NT's network class installer leaves in an adapter's driver key and a Windows 7 driver may require are not written by the 98 family's: the first readings found the RTL8157 driver reading `Ndi\Service` (its INF's own value, so a 9x INF made from the vendor's carries it) and `NetCfgInstanceId` (a GUID string NT's class installer gives each adapter), and failing its initialize without either. So the adoption writes `NetCfgInstanceId` where the Net key holds none (a GUID made at the adoption, kept), and the Net key is expected to hold the vendor INF's values (`Ndi\Service` and the default keywords), as the INF Converter's output writes them.

The stub's own file layout is its virtual layout. The 98 family's PELDR places each section of an image at the base plus the section's file offset, not its address (record 0084, section 3.1), discards the `INIT` section after the load, and leaves data past a section's file-backed bytes unzeroed (the Windows Me reading of `WKW69T.SYS` in the [WDM 6.00 9x readings](../testing/wdm-600-9x-readings.md)). The MSVC link put `WKN6R.SYS`'s zero-initialized data at the end of `.data`, past its file-backed bytes and into a page of its own, so `INIT` lay a page below its address in the file: on Me (`autoadopt-r1-me-pci`) the layer's driver list head at RVA 16454h, in that page, held text of another allocation (`"7230"`) when the vendor's `NdisMRegisterMiniportDriver` walked the list, a page fault 0E at `WKN6R.SYS`+12D0h (`findDriver`, CR2 30333243h). `build_msvc.py` now lays every N51 image the 98 family loads with each section's raw data at its own address, padded with zeros to its pages (`installer/pe_layout.py`), and the host check holds every built N51 image to that layout; an image already so laid keeps its bytes. The vendor image is not affected: the stub binds it into its own allocation at its virtual layout (section 4.3).

A failed `WKN6R.SYS` DriverEntry sets `DRVO_UNLOAD_INVOKED` around its stop and restores the prior value, so the system's `IoDeleteDevice` of its last device runs no unload inside DriverEntry (record 0083, section 3.3); host test `companionRefusedEntry`.

### 4.3 Binding the vendor image

The binder takes, in order:

1. the layer's own table, chosen per image when it imports `NdisMRegisterMiniportDriver` (record 0085, section 3.2; `WkN6SysSelectResolver`): the 48 added names and the bridge wrappers of the common names that take a handle;
2. the route's local kernel forms (question 923): `IoWMIOpenBlock` answers `STATUS_WMI_GUID_NOT_FOUND` with a NULL object and `IoWMIQueryAllData` `STATUS_INVALID_HANDLE`, the answers Windows gives when no provider has registered the block, which on the 98 family the kit cannot register, named in `docs/using/approximate-apis.md`; `RtlRandomEx` as its contract has it (a value in `[0, MAXLONG - 1]`, the caller's seed updated), exact. For the 98 and Me Wi-Fi import plan (record 0122, section 5.1; maintainers: "Plan it fully now", question 968) five more: `_aulldvrm` (unsigned 64-bit division, quotient in EDX:EAX and remainder in EBX:ECX, its 16 bytes of operands popped) and `_chkstk` (ESP lowered by EAX, each page touched from the top), the compiler helpers Microsoft's x86 compiler calls, naked assembly in `src/ndis/wkn6lmath.h`; `KeFlushQueuedDpcs` at `PASSIVE_LEVEL`, a marker DPC queued behind those already queued (a medium-importance DPC goes to the tail) and waited for, the 98 family running on one processor; and `KeRegisterBugCheckReasonCallback` answering FALSE, the answer for a record the system does not take, with `KeDeregisterBugCheckReasonCallback` answering FALSE, since `NTKERN.VXD` keeps no list of reason callbacks. And `KeGetCurrentProcessorNumberEx`, a Windows 7 name the WDM supplement registers only at the WDM 6.00 level, answering group 0, processor 0 (the 98 family runs on one processor): with the supplement at WDM 1.20 the RTL8157's companion carried the name and the 98 SE and Me loaders refused the companion as importing an undefined name (`companion loader status: fffffff7`, `PELDR_ERR_IMAGE_UNDEFINEDIMPORT`; the `wdfldr.sys` table was registered before the load, and an unknown module would have given -12), so the adapter never started. They bind only for the routed image: no table of the system changes and the supplement's refusal of the WMI pair for every other driver stands;
3. the image's other imports through the companion: kernel, HAL, `wdfldr.sys` (the KMDF table of record 0084) and `usbd.sys`. Each address is the one the system's loader bound into the companion, read with `WkN51NativeProbe` (`WK51_NATIVE_FIND`). An `ndis.sys` import the layer's table does not answer reaches the companion only when it is on the route's fixed list of native names that take no handle (`sysNativeNames` of `wkn6sys.c`: the memory, spin lock, event, string, time and file names, and on route B the current processor's CPU usage, and on route C the NDIS 5 timer names, which on this route are the layer's own, section 4.10), as on route C; any other `ndis.sys` name is refused, so no handle-taking native name can bind past the layer's checks. Three names of that list are not exported by the 98 family's `NDIS.VXD` (`NdisInitializeString` by the first edition and 98 SE; `NdisFreeString` and `NdisStallExecution` by none of the three, the DDKs making them macros), so on this route they are the layer's own, entries of its table that win over the list: the string's buffer from `NDIS.VXD`'s `NdisAllocateMemoryWithTag`, the ANSI characters widened one for one, `Length` without and `MaximumLength` with the terminator, nothing allocated for a NULL source or a failed allocation (the string left empty); the free through `NdisFreeMemory`, so a driver that frees as the DDK's macro does frees the buffer where it came from; the stall through `KeStallExecutionProcessor`. The route adds the reader-writer lock trio (`NdisInitializeReadWriteLock`, `NdisAcquireReadWriteLock`, `NdisReleaseReadWriteLock`, the caller's own lock storage) to its list, exported by 98 SE's and Me's `NDIS.VXD` and not the first edition's (section 4.11). The layer also gains `NdisCopyFromNetBufferToNetBuffer` on every route's table (`wkn6nbl.c`): the bytes asked from the source's data at its offset into the destination's at its offset, across both MDL chains, held to the data either buffer has, the count copied returned, `NDIS_STATUS_RESOURCES` with the count so far where an MDL has no system mapping. A host check, `src/qa/wkn6r_wifi_imports_test.py`, holds the imports of three Windows 7 Wi-Fi miniports (`netr28u.sys`, `netw5v32.sys`, `NETw4v32.sys`; names only, pinned with the files' SHA-256s in `src/qa/wkn6r9x/wifi-imports.txt`) to this binding order on 98 SE and Me: each name the layer, the local forms, the system's catalog, the supplement's rows, the KMDF table or the KMDF loader's four exports answers; the `cng.sys` names wait for the route's resolver over the kernel CNG's binder table (record 0116), and the PCI part's four names (section 4.10) are reported until the layer's table holds them.

The companion generator learns an NDIS 6 mode: given the layer's name list (generated by the build from the layer's table, `WKN6R.NAMES`), the native-forward list and the local forms, it leaves the layer's and the local names out of the companion's import table, and refuses an image importing an `ndis.sys` name on neither list, so that the system's loader never sees a name only the stub answers and the companion loads; it still refuses ordinal `ndis.sys` imports and delay imports (record 0044). An import no resolver answers refuses the load, logged with its module and name on the debug console, as on every route. With the 98-family tables as merged, every kernel and HAL import of `rtump62x86.sys` and of `E1G60I32.SYS` binds by this order on 98 SE and Me (section 2); their `ndis.sys` imports are checked against the layer's table and the native-forward list by a host check over the two images (with the images supplied, as `kmdf_98_imports_test.py` takes the KMDF pair), before the first reading; the first edition is section 4.11.

For `cng.sys`, record 0116's `WkCngExports` table is searched after the local
kernel forms and before the companion. The generator leaves out only
`cng.sys` names present in that table. Both generators do so: the build's
`installer/wkn51probe.py` and the guest's companion writer of HOSTCTL and the
NetDi callback (`qa/hostctl_ndis6_probe.h`, `hcN6Cng`), which
`qa/hostctl_ndis6_probe_test.py` holds to the same table and to byte-equal
companions. A guest-written companion that kept the names imported `cng.sys`,
which no 98-family module exports, so it could not load at the first native
start (`WKN51: companion loader status: fffffff4`, then `WKN6R: image read
status=c000026c`, in SE readings of the kit's automatic adoption). A `cng.sys`
name the table lacks stays in the companion; the system loader then fails the
companion itself first (`fffffff4`), and the loader's refusal by name applies
only once the companion loads. Both kernel imports of the embedded provider,
`ExAllocatePool` and `ExFreePool`, are native on 98 SE and Me.

**Windows 7 images with NDIS 5.1 and older kernel names** (amendment, question 1046). Realtek's Windows 7 PCIe GbE driver, `rt86win7.sys` 7.154.1014.2022 (SHA-256 `80bbf53b6fd29c92f2bf215c107d1786cec8d65dd180254019a847067aa0831f`, the RTL8111F among its devices), imports four names that nothing on this route answered on 98 SE and Me, so the INF Converter refused it for `/WKN6` and the system's loader would have refused its companion. A count of the imports of 44 x86 NDIS 6 vendor images against this binding order (read-only, outside the tree) found six images with names unanswered on 98 SE and Me, eleven names in all; this amendment answers ten of them, for the routed image only, no table of the system changing:

- **The layer's table, every route that shares it** (`WkN6Exports`, `wkn6sys.c`: route B here and on 2000, route C, the x64 builds), since these are NDIS names and the table is the same text. `NdisMGetDmaAlignment` (`rt86win7.sys`, `rt630x86.sys`) answers 1, the x86 and x64 HALs' DMA alignment for a bus master, as records 0043 and 0044 answer it for the NDIS 5.1 supplement; it takes the miniport's handle, so it is never forwarded. `NdisGetSharedDataAlignment` (the same two) is the system's own on 2000, XP and Server 2003 where its NDIS exports it (XP and 2003, the processor's cache line; on the native-forward list there), else 64, the answer of records 0043 and 0044 (Windows 2000's kernel has no `KeGetRecommendedSharedDataAlignment`); on the 98 family, whose `NDIS.VXD` exports none, the layer's 64. `NdisGetRoutineAddress` (`e1q6032.sys`) answers the layer's own names, as a static import of the name binds them, and NULL for any other, the answer for a name the system lacks; the native lookup would hand out native names that take the native adapter's handles. `NdisGetDataBuffer` (`LANWIN6.SYS`) is the layer's on every route, route A's `WKNDIS6.SYS` included, over the `NET_BUFFER` cursor of `NdisCopyFromNetBufferToNetBuffer` (`wkn6nbl.c`): a pointer into the current MDL where the bytes lie there and the address meets the alignment asked, else a copy into the caller's storage, NULL with none, NULL for no bytes, for more than the data space holds and where an MDL to be read has no system mapping (WDK 7.1 `ndis.h`).
- **The native-forward list, every route.** `NdisSystemProcessorCount` (the Vista build of Atheros' `athur.sys`) takes no handle, and every system's NDIS exports it, the 98 family's included (`scripts/imports/systems`), so the system answers.
- **The route's local forms, the 98 family.** `IoVolumeDeviceToDosName` (`rt86win7.sys`, `rt630x86.sys`): the supplement holds the name on the 98 family (record 0090; `docs/using/approximate-apis.md`), and record 0094 found no file system manager service that ties a device object to a drive letter, so there is no 98-family provider to reuse. Windows asks the mount manager and returns the failure of that request when it cannot open one (ReactOS 0.4.16, `ntoskrnl/io/iomgr/volume.c`, returns the status of the open); the local form gives that answer, `STATUS_OBJECT_NAME_NOT_FOUND`, the caller's string untouched, as on a Windows system with no mount manager. `ObDereferenceObjectDeferDelete` (`rt86win7.sys`, `rt630x86.sys`, `arusb_win7.sys`): its contract is that the object's final delete never runs in the caller's context, at any IRQL, but later at `PASSIVE_LEVEL` in a worker, so a caller may drop the reference while holding a lock the delete needs. Every drop goes to the executive's delayed work queue (`ExQueueWorkItem`) through one of sixteen work items the stub holds in its own data, taken with an interlocked exchange and released after the worker drops the reference, so the hand-off allocates nothing. `stopLoader` scans `localDefer[]` before the native withdrawal and again after it, since the withdrawal can queue more drops. A busy slot on either scan keeps the vendor image, companion lease and work device. If `DriverUnload` meets a busy slot, it takes one `ObReferenceObject` reference on the driver object to keep the stub mapped, as on NT (record 0089). Later refusals keep that reference, and a successful unload retry releases it. A refusal for a pending native withdrawal still relies on the native NDIS hold. With all sixteen in use the drop is made in place and traced on the debug console (`WKN6R: deferred dereference in place`). Record 0086 keeps the name native-only on the NT backend because no allocation-free hand-off exists there for every hosted driver; here the items belong to one routed image's stub, `NTKERN.VXD` has no deferred form to forward to, and an image that imports the name would otherwise not load at all. `memcmp` (`rt630x86.sys`), which no 98-family `ntoskrnl.exe` exports: the C library's contract, the sign of the first differing pair of bytes read as unsigned. And a first local form of a `hal.dll` name, in a table of its own (`WkN6RLocalHal`) with its own resolver entry: `KeRaiseIrql` (`LANWIN6.SYS`), which the NT x86 HALs export and the 98 family's HAL does not (it exports `KfRaiseIrql`, which the DDK's `KeRaiseIrql` macro calls): the old level written, the new one set.

Route A's `WKNDIS6.SYS` (Windows 95 and NT 3.1 to 4.0) gains the same NDIS names over `WKNDIS.SYS` (record 0112, section 4, amendment); the kernel names there are `WDMHOST.SYS`'s and the VMM backend's, unchanged and named to main. Left out, for main and the maintainers (question 1046): `NdisMResetMiniport` (`rt630x86.sys`, a Windows 8, NDIS 6.30 name, outside the Windows 7 level). The route's own kernel imports do not change (`scripts/imports/wkn6r.sys.allow`).

`NdisMQueryAdapterInstanceName` (`e1q6032.sys`) takes the layer's miniport adapter handle and returns an allocated `UNICODE_STRING` (WDK 7.1 `ndis.h`). Route A forwards to `WKNDIS.SYS` with the lower adapter handle. The Windows 2000, XP and Server 2003 builds, including x64, pass the lower handle to the native NDIS export. Route B on the 98 family uses the UTF-16 `DriverDesc` already read from the adapter's Net class key, within the loader's existing description length limit. It allocates a terminated copy with `NdisAllocateMemoryWithTag`, sets `Length` without the terminator and `MaximumLength` with it, and returns `NDIS_STATUS_RESOURCES` when the allocation fails or `NDIS_STATUS_FAILURE` when no name is available. Both failures leave an empty string with a NULL buffer. The caller frees the successful allocation with `NdisFreeMemory`. The routed image binds the layer's entry, so the 98-family companion omits this import. Host tests exercise success, allocation failure and an unavailable name on routes A, B and the NT builds, and check that the INF converter accepts the name on route B.

The companion generator and HOSTCTL's companion writer leave the layer's and the local names out of the companion (`installer/wkn51probe.py`, `qa/hostctl_ndis6_names.h` with its new `hcN6LocalHal`, `qa/hostctl_ndis6_probe.h`), so the INF Converter writes the route B hook for these images on 98 SE and Me. A host check, `src/qa/wkn6r_pci_imports_test.py`, holds `rt86win7.sys`'s 143 imports (names only, pinned with its SHA-256 in `src/qa/wkn6r9x/pci-imports.txt`) to this binding order on 98 SE and Me; `wkn6sys_test` (route C and route B on 2000 builds) and `wkn6sys9x_test` the layer's names and the forward, `wkn6nbl_test` `NdisGetDataBuffer`, `wkn6load9x_test` the local forms, `wkn51probe_test` and `hostctl_ndis6_probe_test` the generators, and `infconv_test` the converter's acceptance of the alignment pair. The guest reading, Realtek's driver on QEMU's `rtl8168` model as an RTL8111F (`chip=8168f`) on 98 SE through the converter and Have Disk, is owed.

### 4.4 KMDF on the 98 family

The vendor image binds `WdfVersionBind`, `WdfVersionUnbind` and the class pair through the companion to the entry points `WKW120.VXD` registers under `wdfldr.sys`; its `DriverEntry` receives the stub's driver object, which `NTKERN.VXD` made when `NDIS.VXD` loaded the stub, and so carries `NTKERN.VXD`'s object header, as the framework expects of a driver object on these systems (record 0084, section 3.2). `WdfDriverCreate` (a miniport passes `WdfDriverInitNoDispatchOverride`, so the framework leaves the dispatch table alone) and, in `MiniportInitializeEx`, `WdfDeviceMiniportCreate` with the devices the layer's `NdisMGetDeviceProperty` wrapper returns from the native call (the PDO, the native FDO and the next lower device). The USB target the framework makes sends its URBs to that next lower device, the system's USB stack. The KMDF step must be on (WKWDFX has laid the pair, record 0084) and with it the 1.20 option; nothing else of KMDF is added here. This is the first start of a KMDF client on the 98 family, so the readings carry evidence of each step, not only of traffic: `WdfDriverCreate` and `WdfDeviceMiniportCreate` returning, the three device pointers the wrapper handed out (traced at the call), and the first URB completions on the USB stack. What the readings find in the framework's start path belongs to record 0084 and is fixed there, through main, not worked around in the layer.

On Millennium Edition the framework's control transfers failed with USBD status `80000600` (invalid pipe handle) and the vendor's initialize with `C0000001` (readings `n6b-me-r13`, `n6b-me-r14`): Me's hub answers the USBDI bus interface, so KMDF 1.9 sends its control transfers with `USBD_DEFAULT_PIPE_TRANSFER` and no handle, which Me's USBD refuses. The fix is in the KMDF host of the 98 family, for every KMDF USB driver, not in this route: `WKW120.SYS` gives such a transfer the device's default pipe handle (record 0084, section 3.4).

**Own KMDF pair on 98 SE and Me (record 0101).** With the 6.00 supplement
option and the KMDF bridge active, the companion and the own framework bind
their missing kernel imports through the supplement and its KMDF table.
The own framework additionally imports `RtlCaptureStackBackTrace` for its
verifier's tag tracker. The 98-family KMDF table supplies the empty capture
of record 0123, section 3.4: zero frames and a zero hash when requested.
The VMM cannot safely walk images without frame pointers or unwind data.
The host check compares both own images' imports with the two systems'
catalogs and the active tables, and checks the published capture routine.

### 4.5 Context and IRQL

The 98 family's NT-format images run under `NTKERN.VXD`'s emulation of the NT levels in the VMM: `PASSIVE_LEVEL` in an `NTKERN.VXD` thread of the system VM, where waits on dispatcher objects are allowed; `DISPATCH_LEVEL` for DPCs and under spin locks, with no wait and no paged memory; device level in the interrupt service routine that `NTKERN.VXD` calls from its VPICD handler. The route keeps the core's rules unchanged (record 0085, section 3.4: no bridge lock across a call into the image, state published before the call out): the lower handlers `NDIS.VXD` calls are entered at the level it calls them, the image's NDIS 6 handlers at the level the NDIS 6 contract gives, an accepted Query or Set from `NDIS.VXD` pends even at `PASSIVE_LEVEL`, and the halt and pause drains wait at `PASSIVE_LEVEL` only. The route calls no VxD service but `WkN51NativeProbe`, and that only at `PASSIVE_LEVEL`: while it loads and unloads, and for the devnode,
registration and removal-listener operations of section 4.7 (AddDevice, the lower
initialize, a removal and the bind); its trace writes the debug port directly (`NTKERN.VXD`'s `DbgPrint` does not reach the guest's debug console, record 0084, section 6). No undocumented internal of `NTKERN.VXD` or `NDIS.VXD` is used: the miniport block's handler fields the DDK's macros use (`NdisMIndicateReceivePacket`, `NdisMSendComplete` through the block) are the same ones every NDIS 5 miniport of these systems uses.

Me's native `NDIS.VXD` 4.90.3000 (SHA-1 `8a9057c3996fed3005cead18e9e24367a16e406f`) holds its serialization byte at `miniport+2Dh` around the request dispatch. In the unfixed route, the native PnP IRP dispatch entered through `sysDispatchDevice` could call Query or Set at `PASSIVE_LEVEL`. An inline answer then made native NDIS signal the request event through NTKERN's `KeSetEvent`, which could switch threads before the holder released the byte. Calling the vendor's OID handler there also allowed a wait. On the other thread, native binding-open completion (LE address 47BC0h) saves the byte, clears it, calls the protocol's `OpenAdapterComplete`, then restores the saved byte without an owner tag. If the original holder releases it during the callout, the restore leaves 1 with no owner. The next `CONFIG_STOP` or `CONFIG_REMOVE` waits for it before calling `sysHalt`.

Only the 98-family build sets `WK6_BENEATH.DeferRequests`. The lower Query and Set handlers (`query` and `set` in `wkn6core.c`) call `oid`, which queues every accepted request, including one the core can answer itself. While a reset is pending the entry returns `RESET_IN_PROGRESS`. It returns a failure during stop or halt if no reset is pending. Reset settlement and halt retire queued lower requests with `REQUEST_ABORTED`. For an accepted request, the entry returns `PENDING`, letting native NDIS release the byte. The entry asks `drainOids` to schedule the worker. For a lower OID the kick requires an available worker item, a free OID slot and no completion notification, reset, stop or halt in progress. The queue operation allocates nothing and returns no status.

The worker can submit the request and deliver its answer through `NdisMQueryInformationComplete` or `NdisMSetInformationComplete`. A late vendor completion keeps its direct notification path. Me's 4F630h completion takes no miniport byte, and NTKERN's `KeSetEvent` at `DISPATCH_LEVEL` skips the reschedule call. An accepted request issued by native NDIS during that notification pends again. The current worker drain checks the FIFO after its notification. The late vendor completion path requests a worker drain after notifying native NDIS.

The lower initialize (`sysInitialize` to `initialize`) allocates the OID worker item and its lower work item before publishing the adapter context with `NdisMSetAttributesEx`. It then calls `replaySettings` and, for a Wi-Fi adapter, `wifiBringUp`. `Wk6Restart` also calls `replaySettings` and is exercised by the host tests. The trace establishes byte ownership on the native Query/Set stack. Byte ownership on the initialize or replay stack is unverified. Replay and Wi-Fi bring-up can drain eligible queued lower requests before waiting, so a free OID slot with a queued request can make progress even if the caller is already on the NTKERN work queue. If a lower request arrives while a synchronous Wi-Fi pump request owns the slot, the same drain checks the FIFO again once the slot opens.

Deferral moves vendor submission and the immediate answer off the lower Query/Set stack. The worker kick still runs with the byte held and might itself wake a thread; the six traced Me readings of section 5 saw no thread switch inside the request-path hold but cannot mark the kick itself, so that question stays open (section 7).

### 4.6 Timers and work items

`WK6_KERNEL`'s one-shot timer is `KeInitializeTimer`, `KeInitializeDpc`, `KeSetTimer` and `KeCancelTimer` of `NTKERN.VXD`, as in the 2000 build; the layer's timer objects keep their rules over it (record 0085, section 3.8). The vendor image's work items are the layer's own records queued with `ExQueueWorkItem` on the delayed queue, on all three systems (question 924): `IoAllocateWorkItem` exists on Me only, and its point on NT, keeping the driver image loaded while an item is queued, is met on the 98 family by the stub's residence (`NDIS.VXD` halts adapters and keeps the driver image, record 0044, section 3.3.1; the stub never frees the vendor image while an adapter, a timer or an item is live). The vendor work-item allocator obtains the adapter FDO or the loader work device. The executive work item itself takes no device reference. The core's own deferred OID drain and hang check go on the critical queue instead (`CriticalWorkQueue`, which `WKW120.VXD`'s eject work also uses on these systems), on all three systems and for every adapter `WKN6R.SYS` hosts, Ethernet and Native 802.11 alike. The delayed queue is the vendor image's: when the image's items, or a thread none of them lets run, hold it, the core's items wait behind them, and with them every indication the OID worker carries up, a held request's completion and the hang check. On the real TP-Link T2UB under 98 SE (reading `t2ub98bsod-98se-97`, record 0115, section 3.7) the face's media connect waited 4.1 seconds there after a successful association, and the hang check's item of the check before was still pending in the same window. A trace build logs every work item that waits or runs 200 ms or more, with its function and whether it is the image's. An OID worker kick takes an adapter reference under the bridge lock and marks the item queued. The item stays marked queued while running, including across lower completion callbacks, until the final drain check and the release of its adapter reference under the same lock. Halt closes admission and can detach a queued OID item that has yet to start. Its callback later frees the detached item. The core waits for adapter references before freeing an attached OID work item. The native halt wrapper waits for the lower timer callbacks before returning, and driver deregistration drains the core's timer objects (record 0085, section 3.8). The vendor image, its companion lease and the stub's state are released only after every driver reference is gone, in the same order as the 2000 build's finalizer, run on the executive queue. `NdisAllocateIoWorkItem` and `NdisQueueIoWorkItem` are exact in effect (the item runs once at `PASSIVE_LEVEL` in a system thread, the image stays loaded); the difference from NT (no device reference) is named in the approximations page.

### 4.7 The lower registration, PnP and shutdown

The lower registration is the NDIS 5.0 one of record 0089, section 3a: `NdisMRegisterMiniport` with 5.0 characteristics, deserialized (`NdisMSetAttributesEx`), the shutdown handler through `NdisMRegisterAdapterShutdownHandler`, no cancel-send or PnP-event slot (so a send is cancelled only by the layer's own abort at a reset or withdrawal, record 0085, section 3.8a). A surprise removal reaches the image by the routed stub's rule of record 0044, section 3.2.1: the 98 family sends an unannounced remove, and a halt of a live adapter with no orderly stop before it is taken as a removal, `NdisDevicePnPEventSurpriseRemoved` delivered before the halt (`NdisHaltDeviceSurpriseRemoved`); readings check unplug and orderly disable apart. `ShutdownHandlerEx` is always given `NdisShutdownPowerOff`: `NDIS.VXD` calls the shutdown handler at the system's exit, and the 98 family has no bug-check callback through which it could be called otherwise (record 0085, section 3.4, "a route that cannot tell"; named in the approximations page). The `WKN6_ROUTE_9X` build replaces the 2000 and XP glue's choice of the action by the caller's level with that constant. Orderly disable, unplug and shutdown are read apart, since the routed stub's removal rule cannot tell an orderly halt NDIS does not announce from a removal.

The device record (question 930). On 2000 and XP the core's PnP device record, keyed by the PDO, is made in the route's `AddDevice`, before the start and the lower initialize, and the 2000 glue's lower initialize refuses an adapter with no record. The 98 family's `NDIS.VXD` creates the adapter for a Net instance itself and is not known to call a driver's `AddDevice`. So the `WKN6_ROUTE_9X` build makes the record in its lower initialize when none was made: it takes the PDO from the native `NdisMGetDeviceProperty`, calls `Wk6AddDevice` for it (the vendor's `MiniportAddDevice` runs there, at `PASSIVE_LEVEL`, before `MiniportInitializeEx`), and marks the record as the route's; a record the route made is removed (`Wk6RemoveDevice`, the vendor's `MiniportRemoveDevice`) at the halt that ends the adapter (a removal, or a halt with no start after it before the stub unloads), and a record an `AddDevice` made, if `NDIS.VXD` ever calls one, at its `IRP_MN_REMOVE_DEVICE`, as on 2000. A failed lower initialize after the route made the record removes it before the initialize returns. Readings trace which of the two paths ran.

The start and resource callbacks. They are not watched by a filter device as on 2000 and XP (the filter's remove lock is absent on the first edition). The route takes the `IRP_MJ_PNP` entry `NDIS.VXD` sets in the driver object after the vendor's entry, as `WKN51R.SYS` does, and, for a device that has a record (one made by `AddDevice`), calls `MiniportStartDevice` with `IRP_MN_START_DEVICE` before it passes the IRP on (the image's refusal completes the IRP); for a record the lower initialize makes, the start has already gone by, and `MiniportStartDevice` is called there, before `MiniportInitializeEx`, with no IRP to refuse (its failure fails the lower initialize). An initialize that the image answers with success but no registration attributes is a failed initialize, and `MiniportHaltEx` is not called, since the image named no adapter context to halt (the RTL8157 driver did so with `Ndi\Service` absent, and its halt, given the unset context, never returned). The start cycle ends with the lower initialize: one that does not run before the next stop or removal, or fails, clears the admission (the core's `Wk6PnpStartResult`), so no rollback waits on a completion the route cannot see. `MiniportFilterResourceRequirements` is not called on the 98 family: the hook shares `NDIS.VXD`'s stack location and so cannot see the IRP's completion, and the resources are the configuration manager's before the stack is built; named a limit.

The pause before a removal. `NDIS.VXD` closes the protocols' bindings inside the removal IRP, before it halts the miniport, and a close waits for the open's outstanding sends; NDIS 6 pauses a miniport before its bindings go and before a halt, and the pause is where an image completes the sends it holds (a USB image cancels its transfers there). So the route pauses the image when an initialized adapter's `IRP_MN_REMOVE_DEVICE` (or `IRP_MN_SURPRISE_REMOVAL`) reaches the PnP hook, after the surprise notice where the removal rule makes one, and before `NDIS.VXD`'s entry; the halt that follows finds the image paused. The route logs each PnP IRP of a known adapter on the debug port. An unplug on 98 SE does not come this way: the readings show no PnP IRP at the hook before `NDIS.VXD` closes the bindings (the configuration manager's removal reaches `NDIS.VXD` as a VxD configuration call), so there the RTL8157 driver's sends on the gone device stayed outstanding, the bindings never closed and the adapter was never halted; the removal notice for that path is the configuration call's.

The removal notice from the configuration manager. `WKN51.VXD` hooks `_CONFIGMG_Register_Device_Driver` (CONFIGMG service 0Eh, Windows 98 DDK `CONFIGMG.H`) when it publishes `ndis.sys`, once (a refused hook is not asked again), The route qualifies the PDO of a selected adapter before it calls native AddDevice, using NTKERN's PDO-to-devnode operation outside the registration hook. The VxD keeps up to 16 qualifications, withdrawn when their adapter records go. The hook looks up the registering devnode in that set without calling CONFIGMG services. An unknown or ambiguous devnode goes straight to the previous hook with its original stack, registers and flags. For a qualified devnode, WKW120's SEH selector sees the original handler, and WKN51 keeps the selected native or SEH-wrapped handler as its delegate. If the VxDs cannot coordinate that selection, the registration also passes through. The VxD hooks `_CONFIGMG_Get_DevNode_Handler` (CONFIGMG service 6Fh, Windows 98 DDK `CONFIGMG.H`) as well, before the registration hook and as its condition: with that hook refused no registration is hooked, no devnode qualifies and the image is told removals cannot reach it. The reason is how 98 SE's `NDIS.VXD` (4.10.2222, read in its code) takes a WDM Net devnode: `NTKERN.VXD` has registered its own handler for the devnode when the driver's device was added; `NDIS.VXD` then reads the devnode's handler with this service into its adapter record, registers its own handler, and its own handler calls the one it read, first, for every function but `CONFIG_STOP` and `CONFIG_REMOVE`, and for those two after its own work. Both registrations of a qualified devnode are the VxD's one thunk to CONFIGMG, and the thunk calls the newest handler kept for the devnode. Read as NTKERN's handler, the thunk led `NDIS.VXD`'s handler back to itself without end at the devnode's first configuration call, and the guest stopped at the Windows 98 screen after the route's `AddDevice` (section 5). So the hook passes the question on and, where CONFIGMG answers with the thunk, gives the asker the handler kept for that devnode at that moment, which is the one CONFIGMG would hold without this VxD (NTKERN's, as WKW120 selected it, until `NDIS.VXD` registers its own); any other answer, a refused question and a devnode with no kept handler are left as CONFIGMG gave them, and a thunk with no kept handler answers `CR_DEFAULT` and calls nothing. The first of these answers are logged on the debug port (`WKN51: handler asked devnode=`, with the handler given). Bounded debug-port markers report the devnode and original handler at entry and exit, where exit for a passthrough marks the handoff to the previous hook. Each configuration call reaches the kept handler with its own arguments and its answer is returned; before a `CONFIG_TEST`, a `CONFIG_TEST_FAILED`, a `CONFIG_PREREMOVE`, a `CONFIG_PREREMOVE2` or a `CONFIG_REMOVE` reaches it, the VxD calls the routed image's listener with the devnode, the function and the subfunction; after a `CONFIG_REMOVE` the handler accepted (`CR_SUCCESS`) the registration is forgotten, as CONFIGMG forgets it with the devnode. That qualification stops matching registrations until the old adapter releases it, in case CONFIGMG reuses the devnode first. A removal the handler refused keeps reaching it. For a substituted handler the hook calls its predecessor with a copy of the arguments and reads its answer: a wrapped registration CONFIGMG refuses leaves the table as it was. Each registration under way keeps its own record of what its slot held (eight at once, nested or interleaved calls included; past that the devnode keeps its own handler and its listener is suppressed), and each registration is numbered in its slot: a refused one puts the slot back if the slot still holds it, and otherwise hands what it found to the registration that took the slot after it, so that one's own refusal never brings the refused handler back (a removal that forgets a registration renumbers the slot). The VxD counts the listener's calls under way, read together with the listener under masked interrupts; the image's stop gives up the listener first and goes only when no call is under way, else it reports the withdrawal pending and is asked again. Outside the SE registration lifetime path below, `WKN6R.SYS` asks for the listener (`WK51_REMOVAL_LISTEN`, through `WkN51NativeProbe`) for each adapter at successful initialize and gives it up when the loader stops. The VxD accepts it for a qualified devnode only after its wrapped registration has succeeded. If the native registration arrived before qualification, the image reports the missed capture. The VxD translates each adapter's PDO by `_NtKernPhysicalDeviceObjectToDevNode` (NTKERN service 9, Windows 98 DDK `NTKERN.H`; `WK51_PDO_DEVNODE`). The listener applies the removal rule above to the configuration calls: `CONFIG_TEST` with `CONFIG_TEST_CAN_REMOVE` (the query-remove) makes the removal orderly and `CONFIG_TEST_FAILED` undoes it; the first removal call of a dynamic removal (`CONFIG_REMOVE_DYNAMIC`; a removal at shutdown or restart is left to `NDIS.VXD`) of an initialized adapter gives the image the surprise notice, unless orderly, and the pause (which the core makes only when no surprise notice came first), holding a route call while it does, at `PASSIVE_LEVEL` only (CONFIGMG calls the handlers in a thread, where `NDIS.VXD`'s own handler waits; a call above it is logged and not acted on), and marks the adapter so that neither a later configuration call nor a removal IRP tells it again. Told of the surprise removal, the image cancels its transfers and completes the sends it holds, so `NDIS.VXD`'s close of the bindings and its halt can proceed. The hook goes in with the publication, the early one where there is one, otherwise the one `Device_Init` makes: with the early publication (from inside `NDIS.VXD`'s `_CONFIGMG_Register_DevLoader`, section 4.8) the routed image loads, `NDIS.VXD` registers the Net devnode's handler and the image asks for the listener before `Device_Init`, and a hook installed at `Device_Init` (as before this change) missed all three: the 98 SE replug readings on that build log `WKN6R: removal listener=ffffffff` before `WKN51: Register_Device_Driver hooked`, and the unplug was never heard. A VxD whose hook was refused keeps no listener and answers none, and a VxD from before this change answers none either; the image is then not told, as before, and an earlier listener stays as it was. Host tests: `wkn51vxd_test` (qualified and unqualified registrations, capture and refusal, the order of the listener and the handler, the forgotten registration, a refused hook, the hook and a kept listener at the early publication before `Device_Init`, the handler question: the asker given the kept handler, a later handler calling it once from a start, a removal heard once, the answers left alone, a refused handler hook; mutation-checked by `wkn51vxd_alter.py`, the hook's code bytes included) and `wkn6sys9x_test` (another devnode, a removal at shutdown, a start, the query-remove and its failure, the unplug's first removal call and a second one).

The native registration lifetime on 98 SE. The native registration mask is 5 (AddDevice and PnP, with no unload entry). In 98 SE's NDIS.VXD 4.10.2222, the temporary boot reference is dropped at VMM INIT_COMPLETE (Windows 98 DDK VMM.H). The WDM attachment takes an adapter reference and dynamic CONFIG_REMOVE drops it after the delegated PDO removal. The final reference can retire the native miniport registration while NTKERN keeps the stub's driver object and its work device. On replug the system can call AddDevice again without calling DriverEntry. Me's mask is 7 and its separate driver-owned reference lasts until native unload. Me continues with its original registration.

WKN51 qualifies the SE path using its native export detectors (NdisMRegisterDevice present and NdisQueryBufferSafe absent); WKN6R also requires the initial mask 5. The VxD records INIT_COMPLETE after NDIS.VXD by its existing VMM initialization order. For this path the listener is associated with each qualified PDO before native AddDevice, including a PDO that never initializes. If the VxD cannot qualify the PDO and pair its removal listener, the route refuses the add with `STATUS_DEVICE_NOT_READY` before native AddDevice, even while the native registration is live. The host test checks refusal of a second PDO when all qualification slots are occupied and success on retry once a slot is free. A dynamic CONFIG_REMOVE brackets the delegate with listener calls. The route asks for the result when it has admitted a removal, and counts the native registration as expired only after the last attached PDO has a successful synchronous removal IRP within a successful dynamic CONFIG_REMOVE. STOP, shutdown and refused removal do not expire the registration. AddDevice and dynamic removal serialize at PASSIVE_LEVEL, and withdrawal drains the route calls. The route uses CONFIGMG notifications and its own PDO records.

After the final qualifying removal, the next AddDevice after INIT_COMPLETE calls NdisMRegisterMiniport with the retained wrapper and the same 5.0 characteristics before native AddDevice, once the new PDO has a listener. The route takes the new native entries and restores the live AddDevice, dispatch and unload entries, including the loader's outer unload, before it chains. A refused registration fails AddDevice and leaves the registration to be retried. If registration succeeds and native AddDevice then refuses, the route keeps that registration for the retry because there is no evidence of another native reference drop. The vendor mapping, companion lease, work device and NDIS 6 registration stay with the stub. The adapter still follows the ordinary halt, remove, add and initialize paths.

The configuration after the initialize. The shared glue keeps the adapter's driver key for the image's configuration calls after `MiniportInitializeEx` returns, when NDIS's handle is gone (record 0118's late configuration). On 2000 and XP it reopens the key `IoOpenDeviceRegistryKey` gives as a kernel handle through `ObOpenObjectByPointer`; the 98 family's kernel has no object behind a registry handle and no `ObOpenObjectByPointer`, and `NTKERN.VXD`'s key handles are the VMM's registry keys, which any thread may use, so the route keeps the handle `IoOpenDeviceRegistryKey` gives. The registry calls the late configuration makes (`ZwQueryValueKey`, `ZwSetValueKey`, `ZwEnumerateKey`, `ZwOpenKey`) are in all three systems' catalogs. Record 0118's PCI hardware code is not built into `WKN6R.SYS` until the 98 family's own PCI hooks (section 4.10) come with it.

#### Integer reads of four-byte configuration values

Agreed under the maintainers' blanket decision (`AGENTS.md`, "How work is done"). The Intel
4965AGN Windows Me emulator trace shows that NDIS.VXD returns integer 4
for the converter's four-byte binary FixedSupportedRates (FF 0F 00 00).
In Windows 98 SE NDIS.VXD 4.10.2222, NdisReadConfiguration at
10038BF4-10038C19 exposes the same union for binary and integer requests,
setting the returned type to the requested type. An integer caller
therefore sees the byte count. A trial writing decimal REG_SZ 4095
returned integer 4095 and reached open association on Me.

The Intel 4965AGN transmit trace on Windows Me found the same byte-count
answer for DefaultTtl, installed as FF FF FF FF under rule W10 of record
0111. The miniport reads 4 as a lifetime of 400 ns. In the single emulator
reading it dropped three small data echoes as expired before submitting
them to the device. FFFFFFFFh bypasses that expiry check. The upper send
completion had already reported success for those packets.

For NdisParameterInteger and NdisParameterHexInteger, WKN6R checks the
adapter's held driver key during Initialize. An exactly four-byte
REG_BINARY value takes precedence over native NDIS. If the key is
unavailable or has no matching
value, WKN6R keeps the native path: ask for NdisParameterBinary and decode
an answer of that type with four readable bytes, otherwise make the
original native request. In either case a decoded value has the requested
type and belongs to the configuration. The late registry path applies the
same conversion to the adapter key after Initialize and to route-owned
subkeys opened by name or index in either phase.
A binary request on a string entry is refused by NDIS.VXD (98 SE, the string conversion at 10039060 serves request types 0 to 3 only), so the binary probe leaves an integer read of a decimal string to the original request. Explicit binary reads keep their bytes. The RDC INF Converter keeps
rule W10 of record 0111, including its AddReg flag handling. The routed
caller supplies the type information required for the conversion.

The host fixture covers the value seen on Me, both integer request
types, explicit binary access, other binary lengths and a decimal string,
through the native handle and after Initialize. It also checks that a
failed allocation leaves the caller's parameter pointer intact. The
DefaultTtl fixture models native NDIS succeeding with the byte count
while its binary probe is unavailable. It reads the adapter key and a
named subkey during and after Initialize. The product guest reading
should use the original converted INF and check 4095, open association,
and DefaultTtl FFFFFFFFh with transmission past the expiry check.

### 4.8 The reported level

The level is the shared Setup setting of question 735 in the form Setup writes it on Windows 9x: `NdisMaxLevel` in the `[WINWDM]` section of `SYSTEM.INI` (`src/installer/desktop.nsi`), which the core reads with `WkN6ReportedLevelIni`. On 98 Second Edition and Me no Setup writes it; `HOSTCTL ndis6 version` writes and removes it. An NT-format image cannot read `SYSTEM.INI`; `WKN51.VXD` reads the value at `Device_Init` with the VMM's profile service and gives it to the stub through a new `WkN51NativeProbe` operation, and the uninstall key's `IgnoreLevels` (REG_DWORD 1) suppresses it. The stub reads it once, at load; a change applies at the next start of Windows. With no value the core answers 6.20; 6.0, 6.1 and 6.20 apply as set; an invalid value gets the core's answer. `NdisGetVersion`, which `NDIS.VXD` lacks, and the `NdisVersion` keyword of the layer's configuration handles answer the same; readings check both with the setting absent and with an explicit lower cap, apart from the upper registration (the RTL8157 registers 6.20 characteristics, the Intel driver 6.0) and from the lower 5.0 registration. Admission is independent of the level (record 0085, section 3.9).

### 4.9 Packets

Both directions copy on the 98 family (question 925), the settings record 0085, section 3.5, and record 0089, section 2, give: `CopyPackets` (the lower buffers are the system's `NDIS_BUFFER`s, read with `NdisQueryBuffer` as the routed 5.1 stub reads them on both systems, since `NdisQueryBufferSafe` is Me's only), `CopyReceivePackets` (every receive is copied into one host buffer: the 98 family's `NDIS.VXD` cannot take the miniport's MDLs) and `CopySendMdls` (a reset or withdrawal of `NDIS.VXD` can reclaim a borrowed buffer). The frame ceiling is the Ethernet frame of the accepted MTU, as on route A. This amends record 0089, section 2, which set `CopyPackets` to 0 for 98 SE and Me. The receive side gets a lower path of its own on these systems: the 2000 and XP glue chains the layer's MDL to the native packet, which the 98 family's `NDIS.VXD` cannot take; the `WKN6_ROUTE_9X` build copies the frame into a buffer from its own non-paged pool, describes it with an `NDIS_BUFFER` from a native buffer pool (`NdisAllocateBufferPool`, `NdisAllocateBuffer`), chains it to a packet of its native packet pool and indicates it; at the packet's return it frees the buffer descriptor and the copy. The packet head layout the macros use is checked at start as the 2000 build checks it (`SYS_PACKET_HEAD_MATCH`).

### 4.10 PCI adapters

The 98 family's PCI adapter is `NDIS.VXD`'s, its resources assigned by the configuration manager and handed to the miniport by the native NDIS. The route gives the layer's hardware part (`wkn6hw.c`, record 0112) what it needs through `WK6_BENEATH`'s `PrepareHardware`, `BusMaster` and `ReleaseHardware`:

- **Resources** (question 927): the raw and translated lists from the native `NdisMGetDeviceProperty` (its 5.0 form has the two list arguments), held to record 0112's checks (a first full descriptor on `PCIBus`, equal counts, an interrupt descriptor with a non-zero vector, a level above `DISPATCH_LEVEL` and at most `HIGH_LEVEL`, and a non-zero affinity). Where `NDIS.VXD` answers no full lists, the partial list of `NdisMQueryAdapterResources` is used only if its own interrupt descriptor passes the same checks as a translated descriptor and its port and memory descriptors are accepted by the native `NdisMRegisterIoPortRange` and `NdisMMapIoSpace` (which take bus addresses); one list is not copied into the other's role to make up missing interrupt data. A PCI adapter that meets neither is refused at its lower initialize with the reason traced; which adapter counts as PCI is the clarification of question 927 (section 8). Which form `NDIS.VXD` answers is read in the first PCI reading and recorded.
- **Interrupts** (question 926): the layer's own line interrupt over `NTKERN.VXD`'s `IoConnectInterrupt`, with its DPCs, synchronization and the closing rules of record 0112, section 3.5, so that the NDIS 6 semantics hold (a DPC during initialize, unserialized with sends and requests, connected through the halt), not the native `NdisMRegisterInterrupt`. `NTKERN.VXD`'s `IoConnectInterrupt` is the call the 98 family's WDM host controller drivers use for their PCI line interrupts. One processor: `NdisMQueueDpcEx` answers the current processor's bit (record 0084, `KeSetTargetProcessorDpc`).
- **Scatter-gather DMA** (question 928, superseded by question 933 for the 98 family, see "As built"): a provider is used only once it is verified at the registration; otherwise `NdisMRegisterScatterGatherDma` answers `NDIS_STATUS_NOT_SUPPORTED`, before any handle or shared memory exists, as record 0112 answers on Windows 95. The operations' `Size` alone does not prove a provider walks chains, so the route verifies by use: it takes the PDO's DMA adapter (`IoGetDmaAdapter`) and, when the four list operations are present, builds a list for a probe chain of two MDLs over its own non-paged pages crossing a page boundary and checks that the elements cover each page's physical address (`MmGetPhysicalAddress`) and length, then puts it back. Failing that, a page-frame provider of the route's own may serve, only when the same probe through the adapter's own `MapTransfer` shows identity mapping (the logical address returned for each probe page equals its physical address) and the adapter reports no alignment above the page and no segment limit below the miniport's maximum mapping; the elements then come from the MDL's pages, no map registers reserved, the cache flushed with the adapter's `FlushAdapterBuffers` as the DDK asks of a bus master on x86, elements above 4 GB refused (`AGENTS.md`). Which the system gives is read in the first PCI reading; host tests carry the verified, identity and refused cases.
- **Shared memory** (question 929): forwarded to the native `NdisMAllocateSharedMemory`, after the layer has passed the bus-master attribute down in its lower `NdisMSetAttributesEx` and, inside the lower initialize, set up the native DMA the 5.0 contract asks before shared memory (`NdisMInitializeScatterGatherDma` on 98 SE and Me, `NdisMAllocateMapRegisters` on the first edition), when the vendor registers scatter-gather. The registration gates the allocation as on route A. If the native set-up fails, the vendor's registration fails with its status and nothing is left registered; a free always reaches the native `NdisMFreeSharedMemory` with the size and address of the allocation; after `HaltHandlerEx` the layer frees what the vendor left (logged by size), then releases the native map registers (`NdisMFreeMapRegisters`, first edition) before the lower halt returns; the native scatter-gather set-up of 98 SE and Me needs no release.
- **Ports, memory space, bus data**: forwarded to the native `NdisMRegisterIoPortRange`, `NdisMMapIoSpace` and their releases with the lower handle; bus data through the PDO's standard bus interface where `NTKERN.VXD`'s PCI PDO answers it, else the native `NdisReadPciSlotInformation` and `NdisWritePciSlotInformation`, configuration space only.
- **Reader-writer locks and processor information**: the layer's own (record 0112, sections 3.7 and 3.8), one processor.

**As built (the PCI part).** Where the text above left a choice, and where the code differs from it:

- **Resources.** The full lists qualify only when they pass record 0112's list checks and carry an interrupt descriptor that passes them. Otherwise the adapter's bus is read (question 927 as clarified, section 8): PCI where the full lists name `PCIBus`, whether or not they pass the checks, or where the native `NdisReadPciSlotInformation`, read with the adapter's own handle, answers a vendor word neither 0 nor FFFFh; none where that read answers 0 or FFFFh (no PCI configuration space, a USB adapter); unknown where there is no slot name or the read fails. An adapter with no PCI configuration space, and one whose bus is unknown, is served without hardware resources (a USB adapter keeps every answer it had), each traced with its own line. For a PCI adapter the partial list is tried. `NdisMQueryAdapterResources` is asked with the lower initialize's wrapper configuration context, which the route keeps while that initialize runs. The partial list is served only once it is shown to be the adapter's own: each port and memory descriptor is one of the six BARs, and its one interrupt descriptor (bus-relative, level equal to vector) is the interrupt line, of the configuration header the slot names read. A PCI adapter with no usable list is refused at its lower initialize, before `MiniportInitializeEx`, rather than started with no resources, the trace naming the list absent (no query name, no wrapper context or slot name, or the query failed), empty (no port, memory or interrupt descriptor) or invalid (hardware descriptors that do not match, with the reason). The partial list's interrupt descriptor (level, vector, flags and share disposition as `NDIS.VXD` wrote them) is traced for the first PCI reading. Its interrupt is then translated by the HAL (`HalGetInterruptVector`, the translation every NT-format driver of these systems has); a refusal refuses the adapter. The raw copy keeps the bus-relative values and the translated copy the HAL's vector, level and affinity, the port and memory descriptors being the bus addresses in both (x86); in both copies the interrupt is marked level-sensitive and shared, as a PCI line is (PCI 2.1, section 2.2.6), whatever `NDIS.VXD` wrote. The native attributes are set (deserialized, PCI) before the native NDIS is asked to accept each port range and memory range by registering and deregistering, mapping and unmapping it, since the NDIS 5.0 contract sets them before resources are claimed. Either list is copied into the layer's pool, with the device-specific data that may follow its last descriptor, and kept for the hardware lifetime (as route C, record 0118, question 910); a 64-bit memory BAR is read as its pair of dwords, and a descriptor with no length or running past the I/O space or 4 GB matches no BAR. Once the bases and the line match, each BAR's aperture is sized as PCI 2.1, section 6.2.5.1, gives it (decoding off in the command register, all ones written and read back, the BAR and the command restored), and every port and memory descriptor must fit its BAR's aperture; a BAR that does not read the ones back gives no size, and the list is then not served. A readback that is not a contiguous mask gives no size (an unchanged readback is taken as it is, since a BAR based at the top of its space reads back its own value), and a 64-bit BAR counts as 4 GB or more only when its low dword's address bits read back zero. Every dword written is read back after its restore; a BAR that does not read back its original value leaves decoding off (rather than decode at a sizing address), is traced, and the adapter is refused.
- **The native DMA set-up** is `NdisMAllocateMapRegisters` (one base map register, 32-bit addresses, the miniport's maximum mapping) on all three systems, in place of `NdisMInitializeScatterGatherDma` on 98 SE and Me (maintainers, through main: no objection): the image's static imports are held to names all three systems export (section 4.1), and the first edition lacks `NdisMInitializeScatterGatherDma`. It is made at the first scatter-gather registration, once per hardware state; a refusal fails the registration with its status.
- **Contiguous shared-memory fallback** (maintainers). Direct vendor shared-memory requests keep using native NDIS first. Its VMM heap (Windows 98 DDK `vmm.h`, `HEAPCONTIG` and `HEAPLOCKEDLOW`) can refuse Intel's 1 MiB plus 4 KiB request. A refusal falls back to the same slicer as WKN51R (`src/ndis/wknchunk.h`, record 0129). Requests up to 32 KB take page-aligned slices from 64 KB chunks kept per adapter. A new chunk is taken through the below-1 MB hold only when no listed chunk has room. If another caller makes room while that allocation is in progress, the fresh chunk goes back without being listed. Larger requests keep a block of their own. NTKERN allocations use `MmAllocateContiguousMemory` and `MmGetPhysicalAddress` at PASSIVE_LEVEL. The three 98-family `ntoskrnl.exp` catalogs list these and `MmFreeContiguousMemory`. The whole physical span must fit below 4 GB. The ledger returns each allocation on a vendor free, a range rejection or halt. A chunk goes back to NTKERN when its last slice is returned. Scatter-gather bounce pages continue to come from native NDIS. `build/wkn6pci9x_test` covers native refusal, slice alignment and offsets, a full chunk, a large request, the last free, halt and range rejection, a competing allocation and failure of both allocators.
- **Scatter-gather lists through bounce pages** (question 933). No DMA provider of the 98 family is used: the guest readings on 98 SE and Me found none whose own lists cover a probe chain, and a page-frame provider would rest on identity mapping no probe can show for every buffer. At the first scatter-gather registration, after the native map registers, the hardware state takes a pool of page-sized blocks of native `NdisMAllocateSharedMemory` (twice the pages of the miniport's maximum mapping, at least 64, at most 512), each with the physical address the native NDIS gives and below 4 GB; too few for one list refuses the registration with `NDIS_STATUS_RESOURCES`, the pages given back, and with them the native map registers that registration took, so a later registration asks for its own; a maximum mapping larger than the pool's cap is refused before the native map registers are asked. `NdisMAllocateNetBufferSGList` takes the pages for the bytes from the start of `CurrentMdl` (the miniport skipping the offset, as on the other routes), copies the `NET_BUFFER`'s bytes in (whatever the direction flag says, so a send with the flag clear still carries its bytes), and calls the miniport's handler at `DISPATCH_LEVEL` before it returns, whatever level the miniport called at, with one element per page. A pool with too few free pages, a `NET_BUFFER` with no bytes, a span past the maximum mapping or an MDL with no mapping answers `NDIS_STATUS_RESOURCES`, nothing held, and the miniport may send again. `NdisMFreeNetBufferSGList` copies the bytes back out where the device wrote them (a list without the direction flag), returns the pages and ignores a list it did not make, which it tells by finding the address among the lists it has handed out before it reads anything of the list. A `NET_BUFFER` the layer built for a send is marked when it is built (`NdisReserved[1]`), and its list is never copied back whatever the flag says: a miniport can send with the flag clear and may complete the send, which frees the `NET_BUFFER` and its bytes, before it frees the list, so a copy back would write the send's bytes into freed pool. No DMA adapter is taken and nothing of the layer runs after the allocation returns, so no provider routine can outlive the stub. After the halt the free pages go back to the native NDIS before the map registers; pages still in lists (a miniport that broke the halt contract) are not given back, traced, and the pool goes with the last list freed. The cost is one copy of each send.
- **Shared memory.** Each block is listed with the size, caching and physical address the native NDIS gave, and a free passes those down; a free of an address the adapter does not hold is not passed down and is traced; a block that reaches 4 GB is given back and refused.
- **Processors.** The 98 build reads no `KeNumberProcessors` and looks up no routine (no `MmGetSystemRoutineAddress`): one processor, every DPC on it.
- **The NDIS 5 names of `E1G60I32.SYS`.** Its miniport timers use the layer's implementation shared with route C (record 0118, question 914). `NdisInitializeTimer`, `NdisSetTimer` and `NdisCancelTimer` use the same kernel timers, and none of the three reaches `NDIS.VXD`: the DDKs make `NdisMSetTimer` a macro over `NdisSetTimer`, so the image imports `NdisSetTimer` and sets the miniport timers it initialized through the layer with it. Forwarded, `NDIS.VXD`'s own timer service armed a timer that the layer's `NdisMCancelTimer` (the kernel's `KeCancelTimer`) never saw, so a timer set that way could still run after the image's halt had freed its storage. This was found while looking for the cause of two page faults at addresses in the system heap (`0028:C15228F3`, `0028:C1521B03`) during transfers in the 98 SE readings with that binding. Later 98 SE stress runs still faulted with those timer names handled by the layer. Section 4.12 explains the transfer faults (`docs/testing/ndis6-pci.md`, "Route B on the 98 family"). `src/qa/wkn6sys9x_test.c` holds every NDIS 5 timer name to the layer's table, ahead of a native answer, and a miniport timer set with `NdisSetTimer` to the one `NdisMCancelTimer` cancels. Its NDIS 5 reader-writer lock names take caller storage and no handle and are on the native-forward list; 98 SE and Me export them and the first edition does not, which the first edition step meets (section 4.11).
- **Tests**: `build/wkn6pci9x_test` (the full lists and the partial list with its interrupt made level-sensitive and shared, its configuration-space match and the refusals of a mismatch: a broken or other interrupt line, a port with no BAR, a 64-bit BAR with a high half, a descriptor past its aperture, a non-contiguous mask, a BAR not restored after sizing; a PCI adapter whose partial list is empty or absent refused, and one whose full lists name `PCIBus` but fail the checks refused when the slot read fails and served from a valid partial list when it works; a USB adapter that makes no resource query and no configuration write, served without hardware resources whether the slot read answers FFFFh or fails, each traced; lists through the bounce pages from either level, over MDL chains whose bytes cross pages, a frame of three pages, the bytes copied back from the device and never into a send the layer built, the pool exhausted and taken again after a free, frees out of order, a span past the maximum, a list not made here, the halt with lists still out, too few bounce pages (the native map registers given back with the refusal) and the native map registers refused; what the miniport left after its halt; bus data through the native slot names).

### 4.11 Windows 98 first edition

The first edition takes the same image (question 931), the 6.20 half of the routed stub the maintainers chose (maintainers: "Routed stub, shared with 6.20 (Recommended)"; record 0085, section 3.9a). What it lacks, and what the route does:

- **NDIS 4.1**: the lower registration is already 5.0, which the first edition accepts (record 0044, section 3.3.2; `docs/testing/ndis-host.md`, section 15).
- **`NdisGetVersion`**: the layer's own, as on the other two.
- **`NdisMRemoveMiniport`** (the RTL8157 imports it): the layer's wrapper has no native call beneath; on the first edition it asks for a reset of the adapter through the lower hang check (the route's `RequestReset`), the recovery the system offers, and logs it; named in the approximations page as approximate, the facility missing being the native removal.
- **`NdisMRegisterDevice` and `NdisMDeregisterDevice`**: the record 0044, section 3.3.2, supplement's control-device pair (`WKN50F.SYS`), when the first edition supplement is installed; without it `NdisRegisterDeviceEx` answers `NDIS_STATUS_NOT_SUPPORTED`.
- **The stub's own lower names and the probe**: the first edition table of `WKN51.VXD` (`WKN50F.SYS`) does not publish `WkN51NativeProbe` (`src/installer/wkn51list.py`), so the stub as described for 98 SE and Me would fail to load there before its entry runs; and once that table is published, a lookup of `NdisMRegisterDevice` cannot tell a native export from the supplement's. So the first edition step changes `WKN51.VXD`: its first edition table also publishes `WkN51NativeProbe`, and the VxD records the edition it found by its native detectors before it publishes any table, answered through a probe operation; the stub imports none of the four names the first edition lacks statically, asks the edition at load, and takes the control-device pair from the supplement's published addresses through the probe. The detail is an amendment of this record written with the first edition step, and shared through main with the NDIS 5.1 lane's record 0044 amendment for the 5.1 half.
- **Kernel**: the remove-lock names and `IoAllocateWorkItem` are absent and not used by this route (sections 4.6 and 4.7); the first edition's other gaps the RTL8157 meets bind through the supplement's first-edition rows and the KMDF table (section 2).
- **Reader-writer locks**: the first edition's `NDIS.VXD` lacks the trio that section 4.3 forwards on 98 SE and Me (MT7612U's `netr28u.sys` imports it); the first edition step gives the layer's own forms there or refuses the image by name, and the Wi-Fi import check prints the three as the first edition's open names until then.
- **PCI**: no `NdisMInitializeScatterGatherDma`; section 4.10's map-register form.

Question 1051, option (b), keeps `NdisMInitializeScatterGatherDma` and `NdisMRemoveMiniport` refused in the global First Edition NDIS 5 table (record 0044, section 3.3.2). Both implementations are written and host-tested. Publishing either name would let NT-form images that import it load and fault because the First Edition table has no MDL translation.

Readings show the upper 6.20 registration succeeding, the version the driver was told and the separate native 5.0 registration, so that traffic after a fall back to 5.0 is not taken for a pass (record 0089, section 4).

### 4.12 Event time

On the 98 family `NTKERN.VXD` runs a queued DPC when the interrupt that queued it returns, on the interrupted stack, whatever ring 0 code was interrupted, the native protocols' included; a kernel timer's DPC runs the same way. `NDIS.VXD` does not do that with a native miniport: its interrupt DPC and its timer functions run at event time, when no ring 0 code is interrupted, and the protocols of these systems rely on it. `MSTCP.VXD` of 98 SE keeps no interrupt out while it changes a connection's send queue: a memory image of a faulting guest shows the route's interrupt DPC running above the TCP module's send-request queuing, interrupted between the linking of a request at the queue's tail and the store of the connection's current request, and the receive it indicated (an acknowledgement) running the module's send routine on that half-updated connection, which read a stale link and faulted (`docs/testing/ndis6-pci.md`). The route's DPCs came from `NTKERN.VXD` (`IoConnectInterrupt` and `KeInsertQueueDpc` for the interrupt, section 4.10; `KeSetTimer` for the timers, section 4.6), so they ran there.

So on this route nothing of the image that can complete a send, indicate a receive or indicate status runs from a kernel DPC. The glue keeps one event-time queue (`sys9xLater`, `sys9xLaterCancel` in `wkn6sys.c`): an entry is two words in its owner's storage (`WK6_LATER`), queued at most once, and the queue is served by one native `NDIS.VXD` timer (`NdisInitializeTimer`, `NdisSetTimer` with no delay, both exported by all three systems), whose function, called by `NDIS.VXD` at event time like any native miniport's timer function, raises to `DISPATCH_LEVEL` and runs the entries in the order they were queued. The queue is changed at `DISPATCH_LEVEL`, where the kernel runs no DPC; the 98 family has one processor. Four users:

- **The interrupt DPC** (`wkn6hw.c`, the names `WkN6Sys9xLater` and `WkN6Sys9xLaterCancel` bound with the other names of section 4.10). The kernel's DPC queues the processor entry's run and returns; the run calls `MiniportInterruptDPC` with the context the DPC object was queued with, requeues on the 6.20 throttle flag as before, and gives back the count the queued DPC held. A DPC that runs while a run still waits is taken in by it, as a DPC object still queued takes a second insert, and its count is given back at once. `NdisMDeregisterInterruptEx` takes a waiting run off the queue with its count, beside the queued DPC objects, so the close waits for a running one only.
- **The Intel interrupt continuation.** For an image identified as NETW5V32.SYS by WkNdis6Image, the loader redirects its named KeInsertQueueDpc import from ntoskrnl.exe. The native KeInitializeDpc still initializes the image-owned object. The registered interrupt DPC and its continuation can submit the receive-ring continuation at DISPATCH_LEVEL to a slot in that interrupt registration. A repeat insert while the entry waits returns FALSE and preserves its first arguments. Dequeue clears the slot before calling the callback with the original object and context, so the callback may insert again. Interrupt close takes a waiting continuation off the queue and releases its count.
- **The miniport timers** (`NdisMInitializeTimer`, `NdisMSetTimer` and `NdisSetTimer`, `NdisMSetPeriodicTimer`, `NdisMCancelTimer`). The entry is the two words an `NDIS_MINIPORT_TIMER` ends with, which no image reads. The kernel timer's DPC queues the function's run; a timer that fires again before event time is taken in by the waiting run; `NdisMCancelTimer` answers cancelled for a waiting run it takes off (the function has not started and does not run), and an initialize of storage whose run waits takes it off first, found by address since the storage's content is not trusted.
- **The layer's own timers** (`WK6_KERNEL`'s one-shot timer, under the NDIS 6 timer objects): the run keeps the arm's reference until event time, a cancel takes a waiting run off as it takes an armed timer.

During HaltHandlerEx, a PASSIVE_LEVEL NdisMSleep drains queued NDIS 6 timer callbacks for halting adapters before and after the native sleep. These adapters have closed packet callbacks and still admit image callbacks. The drain runs at DISPATCH_LEVEL and leaves other entries for the native event. Shutdown cancels a remaining native timer wake with NdisCancelTimer once the queue is empty. In 98 SE NDIS.VXD, NdisCancelTimer (10004770) calls Cancel_Global_Event (VMM service 00010012h) when the timer's pending handle is set by a set with no delay, answers TRUE and clears the handle; the event's callback (100047D0) clears the handle before it calls the function, so FALSE means nothing is pending or the function has started. The stop is refused while the wake stays armed, and the image stays loaded. The Me and first edition files were not read for this.

A callback entered inside a native send or return downcall (the kernel also runs its DPCs when the IRQL drops there) is covered by the same rule, since the DPC only queues. The cost is the wait for the native timer: in the reading that ran every interrupt DPC this way the wait was under 0.1 ms in the mean and 14 ms at most, with at most two entries waiting.

The native timer is set from the kernel's DPC, that is, possibly above interrupted code of the VMM or of `NDIS.VXD` itself, and always with no delay. What `NdisSetTimer` does there is read from the code of `NDIS.VXD` of 98 SE (166029 bytes, SHA-256 `71c52bc6aedd76aed7b6e3d87b413689c3c711a1d896da9fa36435ba1363ff94`), of Me (157397 bytes, SHA-256 `9e0f9ada90bdc93985858d14a451ab706584ffc4e6f49ba69f48c00c7a332db2`) and of the first edition (157869 bytes, SHA-256 `01167350e00b94834137b9f3ca9782603516aa8b912b6f637f5dc9d23a5f9bd6`), the same code in all three: it returns at once while the timer's pending handle (the second dword of the `NDIS_TIMER`) is set; with no delay it schedules a global event through the VMM (`Schedule_Global_Event`, service 0001000Eh, an asynchronous service, which the VMM allows at interrupt time) and keeps the event's handle; the event's callback clears the pending handle and then calls the timer's function with the stack restored from its own frame, so the function's calling form does not matter. So the wake-up is safe from the kernel's DPC as long as it is a set with no delay, and the wake stays armed until the native event drain has run all entries still on the queue, including entries queued by callbacks during that drain. A set with a delay takes the other path, to a time-out: none of the three files calls `Set_Async_Time_Out`, and `Set_Global_Time_Out`, the time-out service they do call, is not one the VMM allows at interrupt time. The wake-up therefore stays a set with no delay (`wkn6sys9x_test`'s native timer refuses any other), and section 4.5's rule that the route calls no VxD service stands.

Not covered: an `NDIS_TIMER` of `NdisInitializeTimer` has no spare storage for an entry, so its function stays the kernel DPC's own routine (no image read so far uses it; section 7). The Intel continuation covers only the named import and interrupt context above. Other images retain native KeInsertQueueDpc. KeRemoveQueueDpc and KeFlushQueuedDpcs do not operate on the event-time slot. The USB part of the route receives its completions from the USB stack's DPCs, which this queue does not see; its first transfers on 98 SE are read with that in view.

## 5. What is tested, and how

- **Host** (`make -C src check`): the event-time queue of section 4.12 (`wkn6sys9x_test`: a miniport timer's function and a timer object's callback not run by the kernel's DPC and run once at event time, a second firing taken in, a waiting run cancelled or taken off by a new initialize, two timers in order and either taken off without harm to the other; `wkn6pci9x_test`: the miniport's interrupt DPC not run by the kernel's DPC, run at event time with the queued context, a second interrupt taken in, a waiting run taken off with its count at the close). The Intel extension checks the named import and native initializer in wkn6load9x_test, first-argument retention, reinsertion and cancellation at close in wkn6pci9x_test, and the two halt-time drains, an unrelated queued entry and wake cancellation in wkn6sys9x_test. The route's glue over fakes of the native NDIS 5.0 names and the companion probe (`wkn6sys9x_test`, the `wkn6sys50_test` suite built with `WKN6_ROUTE_9X`): registration, characteristics, the handler round trip, the copy settings, the work item on the executive queue and the stub's residence, the PnP hook (start callback called before the IRP goes on, its refusal completing it, the start cycle ended by a failed lower initialize), the unannounced removal, the shutdown action, the reported level after the setting only, restore on failure; the loader (`wkn6load9x_test`): the local forms, the companion resolver's refusal of `ndis.sys` names outside the layer, the image name rules, the level probe, the Net-key forms, the companion extent, the resolver order, the local forms, an unresolved import refused by name, a failed entry; the companion generator's NDIS 6 mode (names left out, ordinals and delay imports refused); `WKN51R.SYS`'s existing suites over the moved shared source, unchanged; the allow list against the three catalogs; the PCI resource checks and scatter-gather bounce-page cases (section 4.10). Each new case fails on the parent commit.
- **The Me teardown change**, read on the host with the Makefile targets under WSL GCC. The core tests check that vendor and core-answered OIDs pend and that replay drains an eligible lower request while the worker is still queued. The Wi-Fi build also checks that bring-up drains a lower request that arrived while the pump held the slot. The 98-family glue checks the native Query and Set entries, direct late notification, and a Set issued by native NDIS during that notification. The core and its Wi-Fi build passed 3,810 and 6,525 checks at `f535bea14`, and
3,938 and 6,658 after the review's cases (`b89b227f0`) and the v1.3 fold. The standalone Wi-Fi tests on x86 and x64 each reported OK. The route C and NDIS 5.0 glue passed 5,842 and 5,896, their trace builds passed 5,834 and 5,888, and the 98-family glue passed 2,726. Make and all nine tests exited zero. In the scratch control with `wkn6core.c` from `58e932caf` and the current header, route and tests, Make exited zero. Both core builds failed the vendor Query pending assertion and the 98-family glue found the image entered inline. Each test exited 134 and the runner exited 1.

- **Guests** (emulator readings, the QEMU build of the stub readings with its `usb-rtl8157` model, and `e1000`; each with the package, vendor driver, stub, layer and companion SHA-256s and the level the driver was told): in this order, each taking DHCP, ping (32, 1400 and 8000 bytes) and a 1 MiB transfer, then an orderly disable and enable and an unplug or removal: 98 SE with `rtump62x86.sys`, Me with it; 98 SE and Me with `E1G60I32.SYS` on `e1000`; the first edition with both. A Windows 7 control leg already stands for both subjects (records 0089 and 0112). Read so far with `rtump62x86.sys` on the `usb-rtl8157` model, `WKN51.VXD` SHA-256 `c2298f811767bb0e513976c0d3af1e1d4a6b09c6c652c6fc7678ee7d0527d1f9` and `WKN6R.SYS` `2960469ac20932567a99f42d8950f5cf5cdd640eabfcdd3ba192a454f79279d6` (emulator readings): Me (`n6b-me-u24`) passes whole, the cold start after the adoption, DHCP, the three pings, the unplug, the plug and DHCP and both pings after it. 98 SE (`n6b-98se-u24`) passes the cold start, DHCP and the three pings (8 of 8, 20 of 20, 4 of 4), and the unplug is heard and ends: the configuration calls `CONFIG_PREREMOVE`, `CONFIG_PREREMOVE2` and `CONFIG_REMOVE` reach the image first, the removal is taken as a surprise, and `IRP_MN_REMOVE_DEVICE` follows. Its debug console shows the handler question of section 4.7 between NTKERN's registration and `NDIS.VXD`'s at the cold start and again at the plug (`WKN51: handler asked devnode=`). The three readings before the handler hook (`n6b-98se-ut1`, `n6b-98se-u22`, `n6b-98se-u23`) stopped at the Windows 98 screen after the route's `AddDevice`, as section 4.7 explains. In u24 the replug failed on 98 SE. `AddDevice`, both registrations and the PnP IRPs of the start (minors 0Dh, 00h, 09h, 14h) are logged as at the cold start, but the lower initialize is not called, the devnode reports problem 0Ah (the start failed) and both pings after the plug get no reply; `WKN6R.SYS` is not entered again at the plug on either system (the stub stays loaded), and Me's start succeeds where 98 SE's does not. A reading of an experiment build that traces the answer of each configuration call and of each PnP IRP (`n6b-98se-u26t`, the build not kept) shows at the plug `CONFIG_FILTER` answered `CR_SUCCESS`, the start IRP and the two after it completed with success, and `CONFIG_START` answered `CR_FAILURE` (13h) by `NDIS.VXD`'s handler with no lower initialize: NTKERN's part of the start passes and `NDIS.VXD`'s own part refuses. The static reading of NDIS.VXD 4.10.2222 gives a missing driver registration as the cause to check (section 4.7). The trace does not identify the failed lookup. The SE host mock drops the registration at the delegated final dynamic removal, requires a fresh registration before native AddDevice, and exercises reinitialize, two PDOs, refused registration and attach retries, STOP and shutdown. Me's mock keeps one registration across replug. The VxD host test checks the notification order and delegate results, with a mutation for a missing notification. Read on 98 SE (QEMU `usb-rtl8157`): the experiment `n6b-98se-u27` showed one re-registration, a second initialize, one vendor entry, and DHCP and both pings after the plug.

  The product build of `89d26d933` (`n6b-98se-u28`) and the v1.3 fold build of `1735a79d1` (`n6b-98se-u29`) each passed three unplugs and replugs on 98 SE. Each re-registration succeeded before AddDevice. DHCP and both pings recovered after each replug. Both runs passed orderly disable and enable (STOP and START without re-registration) and 132 of 132 echoes of 8,000 bytes. Me was the single-registration control. `n6b-me-u28` passed the same legs without re-registration.

  On Me with the fold build, `n6b-me-u31`, `n6b-me-rM1` and `n6b-me-rM2` passed every leg. `n6b-me-u29` stopped after the third unplug's `CONFIG_REMOVE` without an `IRP_MN_REMOVE_DEVICE`. `n6b-me-u30` stopped after the orderly disable's `IRP_MN_QUERY_STOP_DEVICE` without an `IRP_MN_STOP_DEVICE`. Both reached the queue time limit. Those two readings captured only the console cutoff for the stall.

  The merge result was built in scratch from the resolved tree of `1735a79d1` with v1.3 through `abad8287b`. The resolved tree was uncommitted. On box 2, 98 SE passed all four teardowns (`n6b-98se-mr1`). It passed all three re-registrations, orderly disable and enable, and all 132 echoes. Me passed five of six runs (`n6b-me-sM1`, `n6b-me-sM2`, `n6b-me-sM4`, `n6b-me-sM5` and `n6b-me-sM6`). `n6b-me-sM3` stalled during orderly disable after all three replugs recovered. Me completed 23 of 24 attempted teardowns on this build.

  The Me build before the fold (`89d26d933`, u28) passed six settling runs on box 2 (`n6b-me-sB1` through `n6b-me-sB5` and `n6b-me-rB2`), completing 24 of 24 teardowns. The box 3 repeat `n6b-me-rB1` timed out during orderly disable after all three replugs recovered. It reached the same native wait as `n6b-me-sM3`. The stall predates the fold.

  The Me marker build stalled in three of six runs on box 2. `n6b-me-k2` and `n6b-me-k4` stalled on the third unplug. `n6b-me-k6` stalled on the second. `n6b-me-k1`, `n6b-me-k3` and `n6b-me-k5` passed. The marker runs completed 17 of 20 attempted teardowns.

  The saved wait stacks from `n6b-me-sM3`, `n6b-me-rB1` and the three marker stalls locate the wait in native Me `NDIS.VXD` (section 4.5). A read-only QEMU trace used execute breakpoints at LE 47BD5h and 47BEDh and a write watchpoint on the miniport's waiter and serialization bytes. In `n6b-me-wp6` and `n6b-me-wp12`, the open thread saved 1, the holding thread released the byte and cleared the owner tag at `miniport+394h`, and the open thread restored 1 with the tag still zero. The holder's stack in wp12 leads from `sysDispatchDevice` through NDIS's internal request dispatch and completion to `KeSetEvent` and the VMM scheduler. The holder was runnable when switched out, outside VMM's wait list. In wp6 the next unplug stalled at the native wait (LE 508ACh). The waiter was set after the byte was already orphaned and no release followed, ruling out a lost wakeup in the wait itself. The adapter registered as deserialized on every start, but the native request handlers still acquired the byte. Every captured write to the byte came from `NDIS.VXD`.

  The 98 and Me `WKN6R.SYS` guest readings before OID deferral include u24, the earlier 98 SE starts, the 98 SE replug experiments, u28 through the fold and merge readings, and the Me marker and watchpoint runs. The fixed build of `f535bea14` (`WKN6R.SYS` SHA-256 `85e41b390aa5fc2badf81884e995f9fd92f5da2ffadaeadc78f3f618f413c41b`, QEMU `01e2272023105f021b9c60f9bcdef88b497205f03127715c057babaf3060b390`, Me base `4578c938fb42e9732727039984d4c86ac80d044517e2d1b5afd4a5787749b7b2`) was read six times on Me with the gate tracer (`n6bfix-me-1` to `n6bfix-me-6`, emulator readings): each passed four of four teardowns (three unplugs and replugs with DHCP and both pings after each, and an orderly disable and enable with DHCP after it), the final transfer and a clean power-off, and the byte was clear at every halt entry. The tracer counted 240 request-path holds of the byte (`NDIS.VXD` LE 4386Dh to 43880h) with no thread switch inside them, and 24 switches inside the native halt hold (LE 508C7h to 50932h), none during a request. It has no marker for the worker kick, so how many of those holds included a kick is unknown. The same fixed build passed a single untraced 98 SE emulator reading (`n6bfix-98se-1`, same QEMU, 98 SE base SHA-256 `4fe54dfbb5df04cf8f3968e4a68a8279a503840b9df7f5c424ef1513d6e1c3c9`). All four teardowns passed with no observed stall: three unplugs and replugs, each with DHCP and 8 of 8 and 20 of 20 ping replies, and an orderly disable and enable with DHCP recovery. The final transfer passed with 132 of 132 echoes of 8,000 bytes, followed by a clean power-off. A reading of the merged image is owed (`WKN6R.SYS` `97094611e8db8af04819bd1420a82c6ab2efc18df4700f29f66f79a3f8ce17d7`).

  Product image SHA-256s for the u28, fold and scratch merge builds:

  | Build | WKN6R.SYS | WKN51.VXD | WKW120.VXD |
  |---|---|---|---|
  | u28 | `c1ecf8cf634e8a56a5e86dd90599dddf7cde0912c3d30dee231cf5faa55b488c` | `6b205d9ff45b59c3d97a7fa9e165ccefc0cb429d7112677629e8285e278ce661` | `8e03542c757cb86f5c80e900d6097636f1ab79cddf39c1b24d0ab3bbaa1dd40f` |
  | Fold | `8856fbeef583bb3dfaf3daa3636b990864ee9a649897e85e3e1c7292b95f17c7` | `5ef55f0783ed4e8d82b0dcf9dfb85daaa3fc28fd65f246ade5f43bdab8c207f3` | `6406470e18fbdadcc6c04876a482c3c1eae7802400cbd51f6b175f23d4e056b3` |
  | Scratch merge | `8856fbeef583bb3dfaf3daa3636b990864ee9a649897e85e3e1c7292b95f17c7` | `59d0dfdf52cd2ca701826e141d35c096177485a94d0cd9ea56f71847f360c445` | `5a61df3c00bc4a933cff015d5647699b03141037b8040b58d45952e3d31101f1` |

  The scratch merge kit manifest SHA-256 was `4647ead8e7d55caf1a919687350eb3e9a82c9f2ffc709f754cfd0e789ba80d49`. The settling runs used QEMU SHA-256 `01e2272023105f021b9c60f9bcdef88b497205f03127715c057babaf3060b390`. The Me base SHA-256 was `4578c938fb42e9732727039984d4c86ac80d044517e2d1b5afd4a5787749b7b2`. The 98 SE base SHA-256 was `4fe54dfbb5df04cf8f3968e4a68a8279a503840b9df7f5c424ef1513d6e1c3c9`.

  The marker images were `WKN6R.SYS` SHA-256 `856033700806c20b651ecc91abb0c2052d37ac2309cbdc0cdd1e01a3b4b50187` and `WKN51.VXD` SHA-256 `19789a5f6221011f399548ceb7de3a0bc0cc12b74195f39a743a582b94deaf1e`.

  The freed driver record still owes a debugger reading, as does removal between re-registration and the configuration manager's new reference. The echoes covered the requested volume. A 1 MiB file transfer and the level told to the vendor driver on the product console are still owed. The PCI readings with `E1G60I32.SYS` on `e1000` on 98 SE and Me are in `docs/testing/ndis6-pci.md` ("Route B on the 98 family" and "Route B PCI readings on Windows 98 SE and Me"): 98 SE g1, g2, Me g1 (on its next start), Me g2, and `n6bpci2-98se-h1`, `-h2`, `n6bpci2-me-h1`, `-h2` (`WKN6R.SYS` `d37bac06ff3b5372069e17208b059063447cceffd751d6393ffb5e9d20e1c350`) passed DHCP, the three pings, the 1 MiB get and 82 puts and the disable and enable, with no 9x message. Both drivers still owe a reading on Windows 98 first edition. The PCI and event-time work (`wt/ndis6bpci2`) changes the USB part too: the layer's and the image's timers wait for event time (section 4.12), the NDIS 5 timer names are the layer's own, and the lower initialize reads `NdisReadPciSlotInformation` with the USB adapter's handle (section 4.10). No USB reading has been made on an image of that work. A reading of `rtump62x86.sys` on `usb-rtl8157` on 98 SE and Me with the merged image (`WKN6R.SYS` `2834b1812b106b13b5bf13c275ca9117f5a2025dc356ee80d2bd19d04ec4c120` or later) is owed and gates the v1.3 tag. It must show the line `no PCI configuration space` or `the adapter's bus is unknown`, DHCP, the three pings, the 1 MiB transfer and the four teardowns. A reading of `E1G60I32.SYS` on `e1000` with that image is owed too.

- **Intel 4965** (emulator readings): the Windows 7 `netw5v32.sys` image
  was adopted on route B with face-enabled trace builds (trial branch) of `WKN6R.SYS`, which on route B also place the USB tap of `wkn6sys.c` between the vendor driver and the native lower device. The v1.3 build includes the face and omits tracing and the USB tap.
  Windows 98 SE passed open readings `iwl98-98se-e4` and `iwl98-98se-h5`.
  Me passed the open reading `iwl98-me-f5` and the WPA2 reading
  `iwl98-me-g5`. All four associated, took a DHCP lease, passed 8 of 8
  small pings and 20 of 20 pings at 1,400 bytes, and transferred 1 MiB
  in each direction with byte comparisons. The WPA2 handshake was
  observed in the AP log. The e4 stub SHA-256 is
  `c71b0a7228d699c3f9d41299feb84b3592b622405af44e750da01523ae48067f`;
  the h5, f5 and g5 stub SHA-256 is
  `7c121d5e4d21426f6c2991d52eac57ba0f0de9d9add76cf9e9c267e1feaba104`.
  Readings with the tagged allocation reserve of record 0134 (single
  emulator readings, jobs `i51a-me-wpa2-alloc` and `i51a-me-open-alloc`):
  the Intel 4965 WPA2 reading on Me passes its whole workload. The same
  4965 readings on 98 Second Edition (`i51a-98se-open-alloc-b`,
  `i51a-98se-wpa2-alloc-b`) do not pass: the adapter does not associate (issue 0015). The
  MT7612U and T2UB readings on both systems are owed.

## 6. What changes, what stays

- **Records 0085 and 0089**: the matrix row of 98 SE and Me (record 0085, section 3.9) reads `WKN6R.SYS` (the layer linked in) with `WKN51.VXD` and a companion, in place of `WKNDIS6.SYS` + `WKN51.VXD` + `WKN51R.SYS`, and that of the first edition, in the next release, `WKN6R.SYS` with the changed `WKN51.VXD` (section 4.11); record 0089, section 2, `CopyPackets` is 1 on the 98 family (section 4.9). Record 0085, section 3.9a, stands for the next release: the first edition route is the routed stub shared by 6.20 and 5.1, reporting the level with no HOSTCTL step; an adoption of the adapter (section 4.2) is the stub's install, as for any routed driver there, not a level step.
- **Code**: `src/ndis/wkn6sys.c` gains the `WKN6_ROUTE_9X` build; the new loader `src/ndis/wkn6load9x.c`; the shared 98-family source `src/ndis/wkn9xroute.h` moved from `wkn51.c`; `src/installer/build_msvc.py` gains the `WKN6R.SYS` image and its name list; `src/installer/wkn51probe.py` gains the NDIS 6 mode; `src/mk/ndis.mk` the host suites; `scripts/imports/wkn6r.sys.allow`; `WKN51.VXD` gains the level operation (section 4.8) and, with the first edition step, the probe in its first edition table and the edition answer (section 4.11). The core takes the 98-family OID deferral from the lower provider (section 4.5). `WKW120.VXD` adds the configuration handler and route operations (sections 4.7 and 4.8). It also publishes the supplement's `IofCallDriver` while binding the KMDF framework. `WKW120.SYS` supplies that KMDF USB call (section 4.4).
- **Named to main, as fragments** (`fragments/ndis6b/`): the roadmap's tasks 6.27 and 6.27-R and questions 920 to 934; the approximations page's rows (sections 4.3, 4.6, 4.7, 4.11); record 0117's table row for 98 SE and Me (route B, `WKN6R.SYS`) once the readings pass.
- **Setup and wired Ethernet adoption on 98 SE and Me**: ship the existing `WKN6R.SYS` in the optional WKN51 component (maintainers). Setup places the template and HOSTCTL in `SYSTEM\WKN51`. The existing 5.0 and 5.1 Setup choices keep their defaults. Have Disk installs the x86 INF prepared by INFCONV. `HOSTCTL ndis6 adopt NNNN VENDOR.SYS` makes the companion and private stub in `SYSTEM` and updates the adapter's bindings. `HOSTCTL ndis6 release NNNN` restores the saved bindings and removes the owned copies. Setup and Uninstall refuse removal of the NDIS component, WDM supplement or kit while an adoption remains. See route B adoption.
- **Stays**: routes A, B on 2000, C and D; `WKN51R.SYS`'s behaviour; the supplement's refusal of the WMI pair for every image but the routed one.

## 7. Limits

- The deferred-drop worker has a residual window after `localDeferredDrop`
  clears its `Busy` flag and before it returns (section 4.3). If `stopLoader`
  sees the cleared slot and NTKERN unmaps the stub before the worker returns,
  the worker can resume in unmapped code.
- The WMI consumer pair answers as with no provider (section 4.3); work items take no device reference (section 4.6); shutdown is always a power-off (section 4.7); one processor.
- `MiniportFilterResourceRequirements` is not called (section 4.7).
- An unplugged USB adapter on 98 Second Edition: `NDIS.VXD` closes the bindings from its configuration handler before any PnP IRP reaches the route; `WKN51.VXD` now passes the configuration manager's removal to the image first (section 4.7), and the removal ends. The baseline replug reaches CONFIG_START but does not initialize on 98 SE. The route now renews the lower registration after the confirmed last removal. The recovery was read on 98 SE (section 5). The interval between native AddDevice and the new CONFIGMG reference still owes a reading.
- On the unfixed Me images, unplug or orderly disable could stall before the route's halt. The cause and the route's OID deferral are in section 4.5. Six traced Me readings of the fixed build passed every teardown (section 5); the single untraced 98 SE reading also passed all four teardowns with no observed stall. A reading of the merged image and whether the worker kick can switch threads with the byte held are still owed and gate the v1.3 tag.
- Scatter-gather lists cost a copy of each send through the bounce pages, and a burst larger than the pool answers `NDIS_STATUS_RESOURCES` until lists are freed (section 4.10). Whether `NDIS.VXD`'s partial list is distinguished from a USB adapter's by anything beyond its descriptors (no port, memory or interrupt) remains to be read.
- `NdisMRemoveMiniport` on the first edition (section 4.11).
- An `NDIS_TIMER` set up with `NdisInitializeTimer` runs its function from the kernel's DPC, not at event time, and the USB stack's completion DPCs run directly. For an image-owned DPC, section 4.12 covers `KeInsertQueueDpc` from the Intel image's named `ntoskrnl.exe` imports when called from its registered interrupt DPC or continuation at DISPATCH_LEVEL. Other images, other submission contexts (an insert there is refused with FALSE and not queued), and the kernel remove and flush services are outside that coverage. A continuation that inserts itself again runs again in the same native event; the event ends when the image stops reinserting (its receive ring drained). The event-time queue is woken with `NdisSetTimer` of no delay from the kernel's DPC, which `NDIS.VXD` makes a global event of the VMM (read from its code, section 4.12); a set with a delay from there would not be safe.
- `IoVolumeDeviceToDosName` answers as with no mount manager, `ObDereferenceObjectDeferDelete` drops in place when its sixteen work items are all queued, and `NdisGetRoutineAddress` answers only the layer's own names (section 4.3, "Windows 7 images with NDIS 5.1 and older kernel names").
- DMA above 4 GB; the limits of records 0085 (section 6) and 0112 (section 7) stand.
- The shared-memory slicer (section 4, contiguous shared-memory fallback), two open points, neither seen in a reading nor a change from earlier builds: a chunk that lies partly above 4 GB keeps its refused pages listed in the chunk rather than returning them; and route B on the 98 family does not defer a free made above PASSIVE_LEVEL.

## 8. Questions

| Question | Options | Recommended option and reason |
|---|---|---|
| 920. The architecture of route B on the 98 family | (a) a routed stub, `WKN6R.SYS`, in the system's driver world over the native `NDIS.VXD` 5.0; (b) route A's host as on Windows 95; (c) the layer as a global table of the system's loader; (d) a VxD-resident layer | (a): the only one in which the system's loader binds the vendor image's kernel and KMDF names, the per-image routing of `ndis.sys` holds, and the framework, its USB target and the USB stack share one object world; its pieces are read on these systems (section 3) |
| 921. The image | (a) a new image from the route C and 2000 sources with `WKN6_ROUTE_9X`, the 98-family pieces of `WKN51R.SYS` moved to a shared source; (b) a mode of `WKN51R.SYS` | (a): one glue for routes B and C, and the NDIS 5.1 readings stay valid |
| 922. Binding the vendor's native imports | (a) the record 0044 companion, the layer's names left out of it; (b) the stub's own static imports only | (a): only the system's loader can bind the vendor's kernel and KMDF names, and the companion is read on these systems |
| 923. `IoWMIOpenBlock`, `IoWMIQueryAllData` and `RtlRandomEx`, which the RTL8157 imports and no 98 table gives | (a) forms local to the routed image; (b) new rows in the supplement's global tables; (c) the driver refused | (a): no system table changes, the supplement's reason for holding the WMI pair stands for every other image, and the driver loads |
| 924. Work items | (a) the layer's record on `ExQueueWorkItem`, the stub resident; (b) `IoAllocateWorkItem`, Me only, or the supplement's form | (a): one form on all three systems with the system's own names |
| 925. Packets | (a) copy both ways; (b) borrow where the lower side allows | (a): the 98 family's buffers are not MDLs and its NDIS can reclaim a borrowed buffer (records 0085 and 0089) |
| 926. The PCI interrupt | (a) the layer's own over `IoConnectInterrupt`; (b) the native `NdisMRegisterInterrupt` | (a): the NDIS 6 semantics of record 0112, section 3.5, which the native NDIS 5 interrupt does not give |
| 927. The PCI resource lists | (a) the native `NdisMGetDeviceProperty` lists, else `NdisMQueryAdapterResources` only where its own interrupt and bus descriptors pass record 0112's checks, else the adapter refused; (b) the configuration manager directly | (a): the native NDIS owns the adapter and hands its resources to the miniport; no list stands in for missing interrupt data. Clarified on Codex's recommendation at the maintainers' instruction (maintainers: "ask codex"), the conflict between this answer and the record's "As built" text being real for PCI only: both native sources are tried in the lower initialize, before `MiniportInitializeEx`; an adapter with positive PCI evidence (full lists that name `PCIBus`, or a PCI vendor word from the native `NdisReadPciSlotInformation` read with the adapter's own handle) and no usable list is refused, the list traced as absent, empty or invalid; an adapter with no PCI configuration space (a USB adapter) is served without hardware resources; one whose bus is unknown (no slot name, or the read fails) is served likewise and traced apart. |
| 928. Scatter-gather DMA | (a) a provider verified at registration by a probe chain (the PDO's DMA adapter, or the route's page-frame provider where identity mapping is shown), else the registration refused; (b) the native per-packet scatter-gather | (a): the NDIS 6 contract maps any `NET_BUFFER` the miniport holds, which the native per-packet form cannot, and nothing unverified carries DMA; superseded on the 98 family by question 933 |
| 929. Shared memory | (a) the native `NdisMAllocateSharedMemory` after the native DMA set-up; (b) the DMA adapter's common buffer | (a): the native NDIS keeps the adapter's DMA, and releases what a miniport left |
| 930. The start and resource callbacks | (a) the device record made by the lower initialize where no `AddDevice` ran, the start callback from the routed stub's PnP hook or the lower initialize, the cycle ended by the lower initialize, no resource-filter callback; (b) a filter device as on 2000 and XP | (a): one mechanism on all three systems, with no remove lock, which the first edition lacks, and no rollback waiting on a completion the route cannot see |
| 931. The first edition | (a) the same image, `WKN51.VXD`'s first edition table publishing the probe and the edition found before any table, the missing lower names taken at load; (b) an image of its own | (a): the maintainers' routed stub shared with 6.20, one glue |
| 932. The reading order | (a) USB on 98 SE and Me, then PCI on both, then the first edition; (b) all systems per subject at once | (a): the KMDF start and the companion's NDIS 6 mode are read first where the routed 5.1 stub is already read |
| 933. Scatter-gather lists with no verified provider | (a) the verified provider only, the registration refused without one; (b) the route's page-frame provider on the platform's identity of bus and physical addresses, the `MapTransfer` probe a sanity check; (c) bounce pages of native shared memory, each `NET_BUFFER` copied through them | (c): verified by construction (the native NDIS gives each page's physical address), the same on the three systems, no provider trusted and no routine outliving the call; (a) leaves every PCI adapter of the 98 family refused (the guest readings found no verified provider), (b) trusts what no probe can show for every buffer |
| 934. Where the image's interrupt DPC and timer functions run on the 98 family | (a) at event time, on one queue served by a native `NDIS.VXD` timer of no delay; (b) the native interrupt, `NdisMRegisterInterrupt`, whose DPC `NDIS.VXD` runs at event time; (c) only the DPCs that arrive inside a native send or return downcall put off | (a): the readings place the fault in DPCs the kernel runs above interrupted protocol code at no downcall depth, so (c) does not cure it (it was read and faulted); (b) loses record 0112's NDIS 6 interrupt semantics that question 926 kept; (a) keeps them and covers the timers with the same queue |
| 1046. Names of Windows 7 images that no 98-family table answers: `NdisMGetDmaAlignment`, `NdisGetSharedDataAlignment`, `NdisGetRoutineAddress`, `NdisGetDataBuffer`, `NdisSystemProcessorCount`, `NdisMQueryAdapterInstanceName`, `IoVolumeDeviceToDosName`, `ObDereferenceObjectDeferDelete`, `memcmp` and `hal.dll`'s `KeRaiseIrql` | (a) answered by the route for the routed image only: the NDIS names in the layer's table or on its native-forward list on every route that shares them, the kernel and HAL names as local forms; (b) new rows in the supplement's global tables; (c) the drivers refused | (a): as question 923, no system table changes and every other image keeps the supplement's answers; none of them needs a service the route lacks, and the drivers load (section 4.3) |

## Amendment - NdisGetCurrentProcessorCounts for v1.3

**Status:** waits for an independent review. Its question (1056) is decided by the recommended option under the maintainers' standing instruction and recorded as delegated.

The NDIS 6 layer serves `NdisGetCurrentProcessorCounts` on routes A, B and C for the Intel 5100, 6300 and 7260 Windows 7 x64 Wi-Fi images. The WDK 7.1 `ndis.h` form is `VOID (PULONG, PULONG, PULONG)`, stdcall with 12 bytes of arguments on x86, callable through DISPATCH_LEVEL. It returns the current processor's cumulative idle ticks, cumulative kernel and user ticks including idle, and processor index. NULL output pointers are accepted.

- Route A binds the kernel's `ExGetCurrentProcessorCounts` if `MmGetSystemRoutineAddress` finds it, using the route's lookup on NT 3.1 to 4.0 and Windows 95. Otherwise it uses the clock and processor sources below.
- Routes B on Windows 2000 and C on XP and Server 2003 cache the system NDIS export through the loader's native resolver when the miniport import binds. If it is absent, the layer tries `ExGetCurrentProcessorCounts` through `MmGetSystemRoutineAddress` before using the clock and processor sources below. The export catalogs in `scripts/imports/systems/` show the native NDIS name on 2000, XP x86 and 2003 x86 and x64, and the kernel name on XP and 2003 on both widths. Neither lookup runs in the miniport call.
- Route B on the 98 family always uses the clock approximation and processor 0. Me exports the NDIS name, but `installer/wkn51probe.py --ndis6` leaves the layer's names out of the companion import table, and the routed image cannot look up the system name at run time (section 2 and record 0039). The same code covers First Edition when its route loads (record 0128).

The fallback reads interrupt time in 100 ns units from the route's kernel hook and divides by the time increment before taking the low 32 bits. It uses `KeQueryTimeIncrement` where available to the image, otherwise 156250, including the 98 family where the name is outside the routed stub's static import list. Both counts get that value, reporting an idle processor as in record 0043, section 3.1. The hardware code supplies the current index, bounded by the layer's processor count and 32-processor limit. Route A uses its bound kernel processor query and the NT routed stub can use its existing inline read (record 0118). No image gains a static import.

The host suites check the route A manifest and both count sources, the routed resolver's native NDIS and kernel choices and its clock fallback, and the 98-family idle counts and index. The companion and driver-name header checks use the regenerated tables. Guest readings are pending.

| Question | Options | Recommended option and reason |
|---|---|---|
| 1056. Where the processor counts come from | (a) the best available source per route, as above; (b) the fixed fallback on every route; (c) release 2 | (a) preserves measured per-processor counts where the system supplies them and gives callers a moving tick total on older systems without new imports |

## Amendment - the easy NDIS 6 names for v1.3

**Status:** waits for an independent review. Its questions (1047 to 1049) are decided by the recommended option under the maintainers' standing instruction and recorded as delegated.

**The decision.** Of the 52 names an NDIS 6.20 miniport may call that the layer did not serve (the miniport-callable names of NDIS 6, 15; the `NET_BUFFER_LIST` and `NET_BUFFER` helpers, 24; the processor and group queries of 6.20, 13), the maintainers decided: "Easy ones in v1.3, rest release 2" (maintainers). A name is easy when it is thin over state the layer already keeps; one that needs new machinery waits for release 2 (task 7.16). The maintainers then asked, through main, that the easy names also work on NT 3.1 to 4.0 and Windows 95, route A of record 0112, each route answering for the system it runs on (maintainers). `NdisMGetDmaAlignment`, `NdisGetSharedDataAlignment`, `NdisSystemProcessorCount`, `NdisGetRoutineAddress`, `NdisGetDataBuffer`, `NdisMQueryAdapterInstanceName` and the kernel forms of the Realtek PCIe image belong to the amendment of question 1046, not to this one.

**What is served.** Twenty-four names, in one block of each route's table: `WkN6Exports` of `src/ndis/wkn6sys.c` (route B on 2000 and the 98 family, route C on XP and Server 2003, x86 and x64) and the lookup and export list of `WKNDIS6.SYS` (`src/ndis/wkndis6.c`, `src/ndis/wkndis6.def`, route A). The code is the core's (`src/ndis/wkn6nbl.c`), where it needs a route the route's (`wkn6sys.c`, `wkn6names.c`, `wkn6routea.c`), and the processor figures come from the hardware code (`src/ndis/wkn6hw.c`), which every built route links. The forms are WDK 7.1's `ndis.h` and `ntddndis.h`.

| Names | What each answers |
|---|---|
| `NdisActiveGroupCount`, `NdisMaxGroupCount` | 1: the layer runs every system as one processor group, group 0 |
| `NdisGroupActiveProcessorCount`, `NdisGroupMaxProcessorCount`, `NdisGroupActiveProcessorMask`, `NdisSystemActiveProcessorCount` | for group 0 the route's processor count and the mask of that many low bits (any other group: 0). The count is the hardware code's: route A the system's `KeNumberProcessors` (an NT 4.0 multiprocessor counts its processors; Windows 95 has one), route C the active set of `KeQueryActiveProcessors`, numbered from 0 without gaps (record 0118), the 98 family one (section 4.10); at most 32 |
| `NdisCurrentGroupAndProcessor`, `NdisCurrentProcessorIndex`, `NdisProcessorNumberToIndex`, `NdisProcessorIndexToNumber` | group 0 and the processor the hardware code reads (`KeGetCurrentProcessorNumber` where the system has it, record 0112, section 3.8; route C's inline read, record 0118; 0 on the 98 family); index and number are the same within group 0; a number outside group 0 or the count is `INVALID_PROCESSOR_INDEX`, an index outside the count `STATUS_INVALID_PARAMETER`. `PROCESSOR_NUMBER` is four bytes, returned in `EAX` or `RAX` and passed in one stack slot or register, so the layer carries it as a `ULONG` |
| `NdisGetProcessorInformation` | NDIS 6.0's form of `NdisGetProcessorInformationEx`: the same topology, every processor offered for receive-side scaling, and the caller's `RssProcessors` array filled where it gives one |
| `NdisGetRssProcessorInformation` | every active processor, in order, from node 0 and preference 0; the size asked first as `NdisGetProcessorInformationEx` does |
| `NdisGetHypervisorInfo` | no hypervisor, partition type unknown: the layer does not look for one |
| `NdisFreeMemoryWithTagPriority`, `NdisFreeMemoryWithTag` | the free of the allocator that made the block, whichever of the two, or `NdisFreeMemory`, the image calls (question 1047). Route A: `Wk6RouteFreeMemory`, which takes a mapping of `Wk6RouteAllocateMemory`'s fallback back as its own and gives any other block to the lower `NdisFreeMemory`, the kernel pool's free, which both the core and `WKNDIS.SYS` allocate from. Routes B and C: `NdisAllocateMemoryWithTagPriority`'s block is the layer's and has a separately allocated record; a recorded block goes back through the layer's free, any other is the system's (`NdisAllocateMemoryWithTag`, `NdisAllocateMemory`) and goes to the system's `NdisFreeMemory`, with the length the image gave or, for the two tagged names, 0: on 2000, XP and 2003 the system's own, found when the image's free is bound; on the 98 family the route's form of it (its reserve, its page records, else `NDIS.VXD`). The tag is not checked |
| `NdisSetPeriodicTimer` | Route A uses the lower `NdisSetPeriodicTimer` of `WKNDIS.SYS`, which handles miniport timer state and arms ordinary timers with `KeSetTimerEx` when available, else for one firing. With an older `WKNDIS.SYS`, route A uses `KeSetTimerEx` found at bind, else the lower `NdisSetTimer` for one firing. Routes B and C arm the ordinary timer with their static `KeSetTimerEx` import |
| `NdisSetCoalescableTimerObject` | `NdisSetTimerObject`, the tolerance not used: the timer runs at its due time, which the tolerance allows |
| `NdisGetPoolFromNetBufferList`, `NdisGetPoolFromNetBuffer` | the `NdisPoolHandle` the layer's pools and send lists set |
| `NdisGetNetBufferListProtocolId` | `NDIS_PROTOCOL_ID_DEFAULT` (0): the layer's pools take only that id, and its send lists carry NDIS 5 packets, which have none |
| `NdisQueryNetBufferPhysicalCount` | the pages the data spans, MDL by MDL from the current MDL's offset, the chain walked through the route's `DescribeMdl` and each MDL's first byte at its `ByteOffset` within a page |
| `NdisAdjustNetBufferCurrentMdl` | `CurrentMdl` and `CurrentMdlOffset` found again from `MdlChain` and `DataOffset` |
| `NdisAdvanceNetBufferListDataStart`, `NdisRetreatNetBufferListDataStart` | the `NET_BUFFER` forms on each `NET_BUFFER` of the list; a refused retreat advances back those already retreated, their new MDLs freed, and returns the refusal |

The less than exact answers are rows of the approximations page (`docs/using/approximate-apis.md`, "NDIS 6.20 layer"): the maximum processor count, the receive-side-scaling set and the 6.0 information, the hypervisor answer, the protocol id, the coalescing tolerance, the one firing of route A without `KeSetTimerEx`, the length the 98 family's free is given for a tagged block, and the first 32 processors on an x64 system with more.

**Deferred names (task 7.16).** Coverage phase 2 designs 17 of the
following 18 names for v1.3 on A, B and C. Fifteen are served. The earlier
amendment of question 1046 already supplies `NdisMQueryAdapterInstanceName`.
Three remain
held: the two shared memory names, whose design is not agreed, and one whose
contract is not established.

- `NdisAllocateSharedMemory`, `NdisFreeSharedMemory`: memory types, preferred node and scatter-gather list per block over each route's DMA provider.
- `NdisDprAcquireReadWriteLock`, `NdisDprReleaseReadWriteLock`: the system owns the NDIS 5 lock on routes B and C (question 1048).
- `NdisMQueueDpc`: translate the processor mask onto `NdisMQueueDpcEx` (record 0112, section 3.5). `NdisMRequestDpc` returns zero and queues nothing.
- `NdisMDirectOidRequestComplete`: inert completion while the layer issues no direct OIDs (record 0085, section 6).
- `NdisMGetMiniportInitAttributes`: Undocumented pre-Vista export. Held on A, B and C pending a caller contract and ABI evidence.
- `NdisAllocateNetBufferMdlAndData`, `NdisAllocateNetBufferListContext`, `NdisFreeNetBufferListContext`, `NdisAllocateGenericObject`, `NdisFreeGenericObject`, `NdisAllocateCloneOidRequest`, `NdisFreeCloneOidRequest`, `NdisCopySendNetBufferListInfo`, `NdisCopyReceiveNetBufferListInfo`, `NdisGetPacketFromNetBufferList`: core list, object and request ownership.

**Hard names (task 7.16).** The hard-names amendment serves the six derived list names, `NdisBuildScatterGatherList`, `NdisFreeScatterGatherList` and `NdisMConfigMSIXTableEntry` in v1.3. The raw DMA and MSI-X capability limits are listed in that amendment.

The earlier deferrals also remain:

- `NdisMResetMiniport` on routes B and C: a reset request through the lower NDIS 5 registration, which those routes do not offer (route A has it, record 0085); a Windows 8 name (`rt630x86.sys`).
- The 6.20-level names of this amendment on Windows Vista, route D: route D binds the native NDIS of Vista, and `WkN6VistaNeedsName` (`src/ndis/wkn6vista.c`) refuses a name above the system's level, so 14 of the 24 (the group names, `NdisCurrentGroupAndProcessor`, `NdisCurrentProcessorIndex`, the two index and number names, `NdisGetHypervisorInfo`, `NdisGetRssProcessorInformation`, `NdisFreeMemoryWithTag`, `NdisFreeMemoryWithTagPriority`, `NdisSetCoalescableTimerObject`) are refused there, while the 10 NDIS 6.0 names (`NdisSystemActiveProcessorCount`, `NdisGetProcessorInformation`, `NdisSetPeriodicTimer` and the seven list and buffer names) pass the gate and resolve only if the installed NDIS exports them. Serving the 14 on Vista is route D's step with the rest of Vista's Native Wi-Fi in the next release.

**Name tables.** The companion writers read the layer's names from `WkN6Exports` (`installer/wkn51probe.py --ndis6`), so the 98 family's companion leaves the 24 out of its import table; HOSTCTL's copy, `qa/hostctl_ndis6_names.h`, is regenerated from it and held to it by `qa/hostctl_ndis6_probe_test.py`. An `NdisGetRoutineAddress` that looks names up in the layer's table finds them with no change.

**How it is tested.** Host suites only; no guest reads these names yet, and no measured image imports one but those named above. `qa/wkn6nbl_test.c` (the core without the hardware code: one processor, the structures byte by byte on x86 and x64, the list and buffer names over the fake MDLs, the coalescable set, the tagged free); `qa/wkn6sys_test.c` through `wkn6sys_test`, `wkn6sys50_test`, `wkn6sys9x_test` and their trace and diagnostic builds (each of the 24 in the route's resolver, the Dpr pair refused, the periodic arm, each pairing of the two tagged allocators with the three frees, `NULL`, a tag that differs, a maximum-length request, a write one pointer past the requested length followed by a free to the layer, and 200 blocks freed out of order by every name, on 2000 and XP against a native NDIS of the test and on the 98 family against `NDIS.VXD`'s mocks); `qa/wkn6routea_test.c` (route A: a mapping of the fallback freed by either tagged free without the lower free, and a pool block of either allocator through either tagged free reaching the lower free once); `qa/wkndis6_test.c` (route A's export list held to `wkndis6.def`, the lower free and the lower periodic arm without the hardware code); `qa/wkn6pci_test.c` as `wkn6pci_test` (route A) and `wkn6pcic_test` (route C's hardware code) over two processors of the test kernel (counts, mask, the current processor on each, the RSS set, the lower periodic arm and the older-host kernel fallback); `qa/wkn6pci9x_test.c` (one processor on the 98 family, whatever the kernel's count).

### Questions of this amendment

| Question | Options | Recommended option and reason |
|---|---|---|
| 1047. Where `NdisFreeMemoryWithTag` and `NdisFreeMemoryWithTagPriority` free | (a) by each name's own allocator: route A the lower `NdisFreeMemory` for `NdisFreeMemoryWithTag`, `Wk6RouteFreeMemory` for the other; the 98 family the route's `NdisFreeMemory` form; 2000, XP and 2003 the layer's pool free; (b) by the block's origin, for all three frees (`NdisFreeMemory` too): route A `Wk6RouteFreeMemory`, its mapping list then the one kernel pool; routes B and C a separately allocated record kept for each block of the layer's `NdisAllocateMemoryWithTagPriority`, the layer's free for a recorded block and the system's `NdisFreeMemory` for any other; (c) the system's `NdisFreeMemory` with length 0 on every route; (d) release 2 | (b): each block goes back to the allocator that made it whichever free the image calls; images pair the names freely (NDIS 6.0 has only `NdisFreeMemory` for `NdisAllocateMemoryWithTagPriority`'s block), and (a) gave a mapping of route A's fallback, or a block of the 98 family's reserve, to the wrong free, and assumed on 2000, XP and 2003 that the system's tagged block is plain pool. The layer allocates the record separately and asks the allocator for the image's exact length. A write just past the block no longer hides it from the layer's free. The system's `NdisFreeMemory` ignores the length for a block allocated without flags (its documentation); on the 98 family `NDIS.VXD`'s is given length 0 for a tagged block, a row of the approximations page until a guest reads it. (a) was the first decision; an independent review found its wrong frees, and the maintainers, through main, asked for (b) |
| 1048. `NdisDprAcquireReadWriteLock` and `NdisDprReleaseReadWriteLock` | (a) release 2 with the rest; (b) static imports of the system's lock pair in the route B and C images now; (c) route A only | (a): the layer owns no NDIS 5 reader-writer lock on routes B and C, so it is new machinery there (five import lists, or an alias in both companion writers), and one route alone would split the name |
| 1049. The processor count behind the group names | (a) the route's own count, as its hardware code has it: `KeNumberProcessors` on route A, the active set on route C, one on the 98 family, at most 32; (b) one processor on every route | (a): the maintainers asked each route to answer for its system; the count is the one `NdisGetProcessorInformationEx` and the DPC targets already use, so every name agrees |

## Amendment - Spin-lock imports and current processor CPU usage for v1.3

**Status:** waits for an independent review.

The surveyed x86 images and their file versions and SHA-256s are:

| Image | File version | SHA-256 | Imports |
| --- | --- | --- | --- |
| `LANWIN6.SYS` | 1.1.0.0 | `f905dfd11cc1c59357c82ebaec718844d810fb1e7082db17c4afe3870ff8326e` | the six spin-lock names below |
| `b57nd60x.sys` | 12.2.0.3 | `ee4779c2ba2ac55080f6aee9a134dca03be25fbc51e56ec32e1146a8de5eaa0f` | `NdisGetCurrentProcessorCpuUsage` |
| `k57nd60x.sys` | 12.2.1.0 | `f2a75ef99574208e407a4f5db60bf4834a1c5a0c10693304c58547dd31af2926` | `NdisGetCurrentProcessorCpuUsage` |

The images come from `LANWIN-1.1.zip` (Vista/7 i386) and the Broadcom BCM57xxx 12.2.0.2 package `broadcom-bcm57xxx.zip` (both Broadcom images in `Vista_W7_IA32`).

The WDK 7.1 `ndis.h` gives the spin-lock operations on `NDIS_SPIN_LOCK` and declares
`NdisGetCurrentProcessorCpuUsage` as `VOID (PULONG)`. These calls use a
single pointer argument (stdcall with four argument bytes on x86).

| Name | Route | Provider and behaviour |
| --- | --- | --- |
| `NdisAcquireSpinLock` | A | Forward to the bound `WKNDIS.SYS` export. Acquire at IRQL <= DISPATCH_LEVEL and save the previous IRQL while raising it to DISPATCH_LEVEL. |
| `NdisAllocateSpinLock` | A | Forward to the bound `WKNDIS.SYS` export. Initialize the caller's lock. |
| `NdisDprAcquireSpinLock` | A | Forward to the bound `WKNDIS.SYS` export. Acquire at DISPATCH_LEVEL without changing IRQL. |
| `NdisDprReleaseSpinLock` | A | Forward to the bound `WKNDIS.SYS` export. Release at DISPATCH_LEVEL without changing IRQL. |
| `NdisFreeSpinLock` | A | Forward to the bound `WKNDIS.SYS` export. Free the caller's lock after release. |
| `NdisReleaseSpinLock` | A | Forward to the bound `WKNDIS.SYS` export. Release the lock and restore the IRQL saved at acquisition. |
| `NdisGetCurrentProcessorCpuUsage` | A | Write 0 to the output, matching the answer from `WKNDIS.SYS` (0043 section 3.1). |
| `NdisGetCurrentProcessorCpuUsage` | B | Forward through the companion to the native `NDIS.VXD` export, which supplies the current processor's usage as a percentage. |
| `NdisGetCurrentProcessorCpuUsage` | C | Bind the system NDIS export when available, yielding the current processor's usage as a percentage. Write 0 through the layer's fallback if the native resolver lacks the name. |

B and C continue to bind the six spin-lock names through their native-forward
list (on 98 SE and Me route B now answers them with its own forms: amendment
"Route B reader-writer and spin locks on the 98 family" below). Route B includes CPU usage in that list. The `ndis.exp` catalogs under
`scripts/imports/systems/` for `w98fe`, `w98se` and `me` all contain the
name, so the companion can import it on the same basis as the spin-lock
names. Earlier converters refused images importing CPU usage, so the converter
must be re-run for those images. The NT resolver still tries its native
resolver before returning the zero fallback.

The host tests hold the route A names to its export manifest and exercise the
six lower forwards, including IRQL changes in the test provider. Route A
rejects a lower lookup missing any of the six lock names, and its integration
test exercises both lock pairs through WKNDIS.SYS. The host tests check
the CPU-usage output through each route's resolver, the native binding on B
and C, and the companion's native import on B. The guest exerciser is to
check the ordinary lock pair entered at PASSIVE_LEVEL and the Dpr pair at
DISPATCH_LEVEL on A, and CPU usage from 0 to 100 on all routes, with 0
required on A. Guest readings are pending.

## Amendment - Requests at the lower halt

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"; (maintainers: "Yes, covers rdc-winwdm (Recommended)"), roadmap question 11), the independent reviews agreeing: two DeepSeek rounds, whose findings are folded in, and an Opus review, whose findings were Lows, folded in with it.

**What was seen.** On Me the replay rig's removal (action 3) blue-screened with exception 0E inside VMM's semaphore signal. A memory dump of the leg showed the chain: `MiniportHalt` (the loader's `sysHalt`), the core's halt, its retirement of the requests it still held, `NdisMQueryInformationComplete` of `NDIS.VXD`, and VMM's signal of a semaphore whose handle lay on a stack frame that had returned. Right after the lower initialize `NDIS.VXD` had asked `OID_GEN_MAXIMUM_LOOKAHEAD`; the route queues every request for the worker (section 4.5), and this one waited behind the Native 802.11 face's request, which held the image for about two seconds. The removal's halt came about a second after the query. `NDIS.VXD` had let its requester go before it called `MiniportHalt`, and the bridge's halt then completed the query, aborted, to a waiter that no longer existed.

**The rule.** Once the lower NDIS has called `MiniportHalt`, the bridge completes no request to it. The Me memory dump is the evidence for the 98 family. Route B on 2000 and route C on XP and Server 2003 share `sysHalt`, and there the rule follows from the NDIS 5 contract. If NDIS aborted its request, a late completion is wrong. If it waited, no halt comes with a request pending. This has yet to be read on a guest on those systems. One removal reading with a request pending is owed on 2000 (route B) and one on XP (route C). The bridge raises to `DISPATCH_LEVEL` before it reads the mark and completes in the same raised region, but the gap `NDIS.VXD` leaves between letting its requester go and calling `MiniportHalt` is `NDIS.VXD`'s own and the bridge cannot close it. The core marks the adapter halted below at the start of its halt, and the loader's `sysHalt` (route B on 2000 and the 98 family, route C) marks it, under the bridge lock, as its first step, before the surprise notification it may run ahead of the halt. From then on no query, set or reset completion goes down and nothing is written to a requester's buffer or byte counts: a request still queued for the worker is neither answered nor sent to the image but freed at the retirement, a replay waiting for the queue stops, a held SSID set is dropped, a request the image completes during the halt is finished in the bridge's storage only, and a request inside the image is retired as before, its late completion touching only the bridge's storage. The image's own requests (the face, the replay) never had a lower completion and are unchanged. A surprise removal heard before any halt still completes queued requests aborted, since NDIS still waits for them then. Route A's host waits for its pending requests before it halts (`Wk6BeforeDrain`), so the rule changes nothing there.

**What is tested.** `src/qa/wkn6core_test.c` (`deferredHaltTest`) queues a query on a deferring route and halts: no completion goes down and the queued request and its work item are freed. It does the same with the halt entered before a surprise notification, with a worker run between the mark and the notification that must answer nothing, and checks that a surprise removal ahead of any halt still completes the query aborted. The halt tests of the same file that expected the retired requests' aborted completions (`haltOidNotificationTest`, the surprise halt of `oidDrainTests`, the held SSID set at the stop of the Wi-Fi bring-up test) now expect none, and the first also expects the requester's buffer and counts untouched by an image completion inside the halt. The guest reading is the replay rig's removal leg on Me and 98 Second Edition.

## Amendment - NDIS 6.20 miniport coverage phase 2

**Status:** agreed under the maintainers' blanket decision after independent review.

**Decision.** The maintainers said "medium names belong in v1.3 and hard
names stay in release 2" (maintainers). The deferred list above assigns
17 of the 18 remaining medium names to subsequent v1.3 work and holds the nine hard
names for task 7.16. `NdisMGetMiniportInitAttributes` remains held on A, B
and C. This step serves the remaining easy names below.
The hold of the nine hard names is superseded by the amendment at "the
hard NDIS 6 names for v1.3" below, which serves them in v1.3.

The ABI follows the legacy forms in WDK 7.1 `ndis.h` (Memory, ANSI/Unicode
support routines, and Timers). The two compare exports are legacy counted
string comparisons returning signed `LONG`; the upcase macro takes two
Unicode string descriptors and calls `RtlUpcaseUnicodeString` with allocation
disabled. The x86 exports use stdcall. The WDK 7.1 Vista import libraries
(`lib/wlh/i386/ndis.lib` and `lib/wlh/amd64/ndis.lib`) give the decorated
x86 argument counts below and undecorated x64 names. Route C forwards
through the native ABI on each architecture. Route D applies its existing
name-level gate and resolves these names against the installed NDIS export
table. The Vista import libraries establish link symbols. Binding on Vista
remains unverified.

On route C the retail `NDIS.SYS` of Windows 2000, XP and Server 2003 (x86
and x64) exports `NdisCompareAnsiString` and `NdisCompareUnicodeString` only
as forwarders to `NTOSKRNL.RtlCompareString` and
`NTOSKRNL.RtlCompareUnicodeString`, and the binder's export lookup does not
follow a forwarder: the guest exerciser on XP, Server 2003 and XP x64 showed
the image refused on both names. The route answers each forwarded name with
the kernel routine its forwarder names, through `MmGetSystemRoutineAddress`,
which is the routine the system's own import reaches. The same holds for
`NdisEqualString`, `NdisInitAnsiString`, `NdisInitUnicodeString` and
`NdisInterlockedAddLargeInterger`. `NdisFreeString` and `NdisStallExecution`,
which those systems do not export (`ndis.h` makes them macros on NT), get
the macros' bodies: `NdisFreeMemory` of the string's buffer and
`KeStallExecutionProcessor`. `NdisUpcaseUnicodeString` is a real export and
stays the system's. `wkn6sys_test` checks the eight answers against a native
table that lacks them.

The `ndis.exp` catalogs under `scripts/imports/systems` list the six
forwarded names as ordinary exports and do not mark forwarders, so a
check against them cannot tell a forwarder from a direct export. The six
forwarder targets, all in `NTOSKRNL`, are `NdisCompareAnsiString` to
`RtlCompareString`, `NdisCompareUnicodeString` to `RtlCompareUnicodeString`,
`NdisEqualString` to `RtlEqualUnicodeString`, `NdisInitAnsiString` to
`RtlInitAnsiString`, `NdisInitUnicodeString` to `RtlInitUnicodeString` and
`NdisInterlockedAddLargeInterger` to `ExInterlockedAddLargeInteger`.

Route D (Vista) resolves names against the installed NDIS export table and
may meet the same forwarders there. This is unverified, and a guest check
on Vista is owed.

| Name | Route | x86 bytes | Provider and behaviour |
| --- | --- | --- | --- |
| `NdisAllocateMemory` | A | 20 | `WKNDIS.SYS` allocates nonpaged pool for an ordinary request. Its legacy allocator refuses contiguous and noncached flags and ignores the highest physical address. Free through the route's `NdisFreeMemory`. |
| `NdisCancelTimer` | A | 8 | `WKNDIS.SYS` returns `VOID`, writes the cancellation result through the caller's `PBOOLEAN`, and applies its adapter-loop rules to a miniport timer. |
| `NdisEqualString` | A | 12 | `WKNDIS.SYS` compares counted Unicode through the backend's `RtlEqualUnicodeString`. |
| `NdisInitAnsiString` | A | 8 | `WKNDIS.SYS` initializes a counted ANSI descriptor over the caller's text. |
| `NdisInitUnicodeString` | A | 8 | `WKNDIS.SYS` initializes a counted Unicode descriptor over the caller's text. |
| `NdisInitializeTimer` | A | 12 | `WKNDIS.SYS` initializes the caller's timer and DPC with the supplied function and context. |
| `NdisMSetTimer` | A | 8 | `WKNDIS.SYS` arms the caller's miniport timer once. The existing `NdisMInitializeTimer` wrapper checks and translates the adapter handle, and the timer retains the lower handle used by the adapter loop. |
| `NdisCompareAnsiString` | B, C | 12 | B compares counted bytes including embedded zeroes, with ASCII folding for the insensitive form. C uses system NDIS. |
| `NdisCompareUnicodeString` | B, C | 12 | B uses the 98-family kernel's `RtlCompareUnicodeString` for counted UTF-16 ordering and case handling. C uses system NDIS. |
| `NdisUpcaseUnicodeString` | B, C | 8 | B uses the layer's XP simple uppercase mapping, with caller storage, no implicit terminator, and `STATUS_BUFFER_OVERFLOW` if capacity is too small. C uses system NDIS. |

The route A `NdisEqualString` and route B `NdisCompareUnicodeString` paths
use the underlying RTL Unicode routines at `PASSIVE_LEVEL`.
[RtlEqualUnicodeString](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-rtlequalunicodestring)
[RtlCompareUnicodeString](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-rtlcompareunicodestring)

On route A, the NT and Windows 95 import linkers bind the upper table to
`WKNDIS.SYS`, whose public manifest and name table already have all seven
entries. `WKNDIS95.SYS`, `WKNDIS3.SYS` and `WKNDIS31.SYS` are translators
with their own system-NDIS imports. They are not providers in either vendor
resolver path. Timer storage goes through the same lower provider for
initialization, arming and cancellation. The lower allow list gains no
adapter-handle entry.

The `scripts/imports/systems/*/ndis.exp` catalogs for 2000, XP and Server
2003, including the x64 carrier catalog, have all three string names. The
98 FE, 98 SE and Me catalogs have neither compare export; only Me has the
upcase export. Route B uses local entries for all three and the companion
leaves all three out of its native import table. The first-edition companion
follows the same rule when used for existing first-edition coverage. The
local ANSI case handling, native Unicode comparison's case repertoire
and XP uppercase mapping have rows in `docs/using/approximate-apis.md`.

Host tests check the route A exports against its manifest and exercise
the forwarding arguments, including the timer handle boundary. The 98
family tests exercise counted strings with case, length, embedded zeroes
and short destination storage. The NT resolver tests verify native binding
for all three string names. The companion tests check that all three stay
out of its 98-family import table. Guest calls for these entries remain
to be added to the exerciser.

## Amendment - NDIS 6.20 miniport coverage phase 2: list, buffer and object helpers

**Status:** agreed under the maintainers' blanket decision after independent review.

The phase 2 decision assigns these ten names to v1.3. Routes A, B and C
will use the same core implementations because each route creates its own
NDIS 6 objects over its lower NDIS. In particular, the seven matching
exports in Server 2003 are for system objects. Route D applies its existing
name-level gate and resolves these names against the installed NDIS export
table. The Vista i386 and amd64 import libraries establish link symbols
for all ten names. Binding on Vista remains unverified.

The signatures and layouts are from WDK 7.1 `ndis.h` and `ntddndis.h`.
The x86 stack sizes are from `lib/wlh/i386/ndis.lib`. The corresponding
amd64 names in `lib/wlh/amd64/ndis.lib` use the native x64 convention.
The packet lookup has no declaration in that header. It has two x86 stack
arguments and a pointer return. The Windows 7 SP1 x86 `ndis.sys` version
6.1.7601.17514, SHA-256
`c8a6fc1957fa29a3b372132fea9145538bc767044a11d77316d3d1a3eaa60630`,
returns NULL without using the arguments (RVA 0x37275). The Server 2003 SP2
x86 ndis.sys version 5.2.3790.3959, SHA-256
f1abb83000a419c3a0deff77830186b586a9997faa49a619a67eb58786c5b831,
uses the second argument to populate a native packet wrapper and returns
that wrapper (RVA 0x9d02). The amd64 import library establishes the
name only. The undocumented x64 call contract needs reference evidence.

The documented context, buffer, metadata-copy, OID-clone and generic-object
helpers support calls through DISPATCH_LEVEL. On A, B and C, keep their
state nonpaged and use allocation, locking, release and failure unwind
safe at DISPATCH_LEVEL, including the buffer's MDL allocation and
`NdisFreeNetBuffer` cleanup. The packet lookup's IRQL contract is unknown.
[Buffer allocation](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/nblapi/nf-nblapi-ndisallocatenetbuffermdlanddata)
[OID clone allocation](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ndis/nf-ndis-ndisallocatecloneoidrequest)
[OID clone free](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ndis/nf-ndis-ndisfreecloneoidrequest)
[Generic-object allocation](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ndis/nf-ndis-ndisallocategenericobject)
[Generic-object free](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ndis/nf-ndis-ndisfreegenericobject)

| Name | x86 bytes | Contract and core implementation |
| --- | --- | --- |
| `NdisAllocateNetBufferListContext` | 16 | Zero size succeeds without allocation. For every nonzero request validate both sizes before reuse or allocation. Consume room from the head offset when Size fits. Otherwise link a new aligned MDL-less head using the caller's tag. Public Size includes backfill and Offset locates the live data. |
| `NdisFreeNetBufferListContext` | 8 | Preflight the release against the chain's live byte count in a wider type. An oversized release leaves the chain unchanged. Consume a valid release across heads, discarding exhausted dynamic headers and retaining the inline header. |
| `NdisAllocateNetBufferMdlAndData` | 4 | Use a dedicated checkout mode for standalone NET_BUFFER pools with nonzero DataSize. Preserve ordinary `NdisAllocateNetBuffer` pool checks. Set MdlChain and CurrentMdl to the private MDL, DataOffset and CurrentMdlOffset to DataSize, and DataLength to zero. The hosted entry keeps the `NET_BUFFER` and backing bytes together and allocates the MDL separately on checkout. `NdisFreeNetBuffer` frees the MDL once and caches the entry. |
| `NdisCopySendNetBufferListInfo` | 8 | Copy checksum, IPsec offload, large-send, classification, 802.1Q, cancel ID, media-specific information and the IPsec V2 tunnel and header slots. Write the source's effective protocol ID to the low nibble of the destination's frame-type slot, preserving its other bits. Use the same rule as the hosted getter below. |
| `NdisCopyReceiveNetBufferListInfo` | 8 | Copy checksum, IPsec offload, the receive-no-push/large-send slot, classification, 802.1Q, media-specific information, frame type, hash value, hash information, IPsec V2 tunnel and header, and TCP receive bytes transferred. |
| `NdisAllocateCloneOidRequest` | 16 | Accept a live upper miniport adapter handle as SourceHandle for allocation only. Require a valid output pointer and clear it before validating the source handle and the source Header.Type (`NDIS_OBJECT_TYPE_OID_REQUEST`), revision and minimum size for that revision. Reject invalid handle or header before reading beyond the header. Reject unsupported RequestType before reading the union. Each rejection returns INVALID_PARAMETER. Allocate a tagged revision-1 clone, including for valid revision-2 input. Copy request type, port, timeout, IDs, handle, SupportedRevision and the active query (including query-statistics), set or method fields within revision 1. Share the original information buffer and zero all clone-private reserved storage. The layer supplies no native filter or protocol dispatch. |
| `NdisFreeCloneOidRequest` | 8 | Accept only a live clone returned by this allocator. Pass the original SourceHandle value even after adapter teardown. Free neither looks up nor dereferences that handle. The original owner must keep the information buffer valid through the clone's last use. Freeing the clone releases only the clone allocation. |
| `NdisAllocateGenericObject` | 12 | Allocate the fixed WDK object (16 bytes x86, 32 bytes x64) plus Size trailing bytes using Tag. Set type 1, revision 1 and total allocation size in the header. Reject totals that cannot fit in Header.Size. Store DriverObject as an association without taking a reference. Caller and CallersCaller are zero. |
| `NdisFreeGenericObject` | 4 | Return the tagged allocation through the core allocator. |
| `NdisGetPacketFromNetBufferList` | 8 | Return NULL for every list on A, B and C, matching Windows 7 x86. Keep the two-argument x86 entry. Neither argument is used. |

The context layout is Next, 16-bit Size and 16-bit Offset, followed by
data at the next allocation-aligned boundary (8 bytes on x86 and 16 on
x64). The public data macros must address the data using the public header
size and Offset. Offset also represents how much space remains before the
current allocation. A new head takes Size plus BackFill bytes of capacity.
Reuse is based on existing room for Size. WDK pointer-size multiples
are 4 bytes on x86 and 8 on x64, separate from header alignment. Check
both Size and BackFill and their combined capacity in a wider type
before narrowing, even on reuse. Allocation failure leaves the chain
unchanged.
Preserve combined list/buffer initialization and identify the inline
context by its entry, so the free path never returns the inline header to
the allocator. Drain dynamic headers before recycling the list or freeing
a translated send, including rejected sends. Clear recycled context
metadata before reuse.

The copy lists above use the WDK 7.1 `NDIS_NET_BUFFER_LIST_INFO` enum
and the ordinary send and receive paths at RVAs 0x2c764 and 0x2c841 of
the Windows 7 reference. They copy borrowed metadata values and leave the
other slots untouched. The layer has no Windows NDIS tracing state.
On A, B and C, `NdisGetNetBufferListProtocolId` and send-copy use the
low nibble of the source's `NetBufferListProtocolId` slot (the frame-type
alias in WDK 7.1) when nonzero. Otherwise use the list's default, zero for
all hosted pools and translated lists, without dereferencing a pool on
the fallback path. The Windows 7 send-copy path calls its getter at
RVA 0x2bb67. Keep the hosted getter's NULL result at zero.

The buffer checkout unwinds its live count if data or MDL allocation
fails, including during pool close. WDK 7.1 declares OID request revision 1.
The accepted minimum header sizes are 140 bytes on x86 and 236 on x64
for revision 1, and 152 on x86 and 248 on x64 for revision 2. Revision 2
comes from the later-version layout in `src/ndis/ndis6abi.h`
(`WKN6_SIZE_OID_REQUEST_2`), with both revisions checked in
`src/qa/ndis6_pure_test.c`. Hold the adapter reference through clone
validation and allocation. The clone and generic object retain no send
credit, pool live count or adapter reference.

Microsoft's `NDIS_GENERIC_OBJECT` page describes Header.Size as the fixed
structure size. The Windows 7 x86 instruction sequence at RVA 0x11c33
writes type 1, revision 1 and total allocation size, which this design
uses. The WDK layouts establish the fixed sizes independently.
[NDIS_GENERIC_OBJECT](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ndis/ns-ndis-_ndis_generic_object)

Append the names to route A's resolver and export manifest and to the
local export table used by B and C. They need no native imports on A, B
or C. The 98-family companion must leave them out of the native import
table. Regenerate the HOSTCTL and INF converter name tables. The
approximations page will record the separate MDL allocation on checkout,
the generic header and diagnostic fields, the clone handle and revision
rules, and the legacy packet-wrapper difference.

Host tests cover each name, resolver entries on A, B and C, the x86
export sizes, the 98-family companion and route D's level gate and
export lookup, with present and absent exports in the resolver fixture.
Test nested and inline contexts, misaligned backfill on a reuse hit,
oversized releases across dynamic and inline heads, and cleanup and reuse.
Test the initial MDL window, full retreat, recycled entries and MDL
failure during pool close. Check allocation, free and failure unwind at DISPATCH_LEVEL
on all three hosted routes. Compare the getter and send-copy for a nonzero
explicit ID with nonzero high bits and a default-zero list, including a
translated list. Check
every destination slot and the preserved bytes of the protocol slot.
Test bad clone handles and headers, short revision-2 headers, unsupported
request types, revision-2 reduction, query including query-statistics, set
and method requests, the borrowed buffer and clone free after adapter
teardown. Check the generic header, tag and driver association. Check
NULL for ordinary lists, live translated sends and settled copied sends.

## Amendment - NDIS 6.20 miniport coverage phase 2, locks, interrupts, names and shared memory

**Status:** agreed under the maintainers' blanket decision after independent
review for the Dpr lock pair, the two DPC entries and
direct OID completion. Not agreed for `NdisAllocateSharedMemory`,
`NdisFreeSharedMemory` and their DMA registration and rundown rules, which
are not implemented and are held. Two points are open: on route C an
accepted scatter-gather request can wait for map registers that only the
post-halt drain would release; and a forced release after halt can reach
SG-list storage or backing the miniport has already freed.

This amendment designs seven entries on A (WKNDIS6.SYS over WKNDIS.SYS),
B (WKN6R on Windows 98 SE and Me), and C (WKN6 on Windows 2000, XP and
Server 2003, including the x64 carrier). The two shared-memory entries and
`NdisMGetMiniportInitAttributes` are held. The 98 First
Edition build refuses Dpr imports because the native ordinary pair is
absent. The spin-lock and processor-usage entries belong to their own
amendment.

### ABI and reference readings

The signatures below use WDK 7.1 `inc/ddk/ndis.h` and
`inc/api/ntddndis.h` (hashes in 0112 section 2). WDK 8.1
`Include/km/ndis.h`, SHA-256
`dbd6d140859c8ef28ade4ea1701c3327d6619b16e558de1e94329a3df2c84200`,
confirms the lock and shared-memory IRQL requirements. The `@N` names in
`lib/{wnet,wlh,win7}/i386/ndis.lib` give x86 stdcall stack bytes,
including four bytes for a BOOLEAN argument. The matching amd64 import
libraries use the undecorated name and the native x64 calling convention.
The old DDK's Network Devices and Protocols help documents
`NdisAcquireReadWriteLock` and `NdisReleaseReadWriteLock`.
The binary observations are from
`objdump -p` and `objdump -d -Mintel`, using the export RVAs below.

- Windows 7 SP1 x86, ndis.sys 6.1.7601.17514, SHA-256
  `c8a6fc1957fa29a3b372132fea9145538bc767044a11d77316d3d1a3eaa60630`.
- Server 2003 SP2 x86, ndis.sys 5.2.3790.3959, SHA-256
  `f1abb83000a419c3a0deff77830186b586a9997faa49a619a67eb58786c5b831`.

| Name | Call and return | x86 bytes | Route D minimum name level |
| --- | --- | --- | --- |
| `NdisDprAcquireReadWriteLock` | VOID (PNDIS_RW_LOCK, BOOLEAN, PLOCK_STATE) | 12 | 0, present in Vista libraries |
| `NdisDprReleaseReadWriteLock` | VOID (PNDIS_RW_LOCK, PLOCK_STATE) | 8 | 0, present in Vista libraries |
| `NdisMQueueDpc` | ULONG (NDIS_HANDLE interrupt, ULONG message, ULONG mask, PVOID context) | 16 | 0, NDIS 6.0-compatible |
| `NdisMRequestDpc` | Hosted `ULONG (NDIS_HANDLE interrupt, ULONG mask)`. The x86 reference clears EAX and pops 8 stack bytes. Argument types and the x64 body are unverified. | 8 | 0, pre-Vista export |
| `NdisMGetMiniportInitAttributes` | Two arguments and 32-bit status observed. Full declaration unknown. | 8 | 0, pre-Vista export |
| `NdisMDirectOidRequestComplete` | VOID (NDIS_HANDLE adapter, PNDIS_OID_REQUEST, NDIS_STATUS) | 12 | 6.1 |
| `NdisAllocateSharedMemory` | NDIS_STATUS (NDIS_HANDLE, PNDIS_SHARED_MEMORY_PARAMETERS, PNDIS_HANDLE allocation) | 12 | 6.20 |
| `NdisFreeSharedMemory` | VOID (NDIS_HANDLE, NDIS_HANDLE allocation) | 8 | 6.20 |

Zero is the default of `WkN6VistaNeedsName`. The nonzero rows already
have gates. Route D applies its existing name-level gate and resolves
these names against the installed NDIS export table. The WDK 7.1
`wlh` libraries establish link symbols for the six lock, interrupt,
query and completion entries. The two shared-memory link symbols
are present in `win7`. Vista binding remains unverified.
The x64 implementation bodies were not read.

### The reader-writer lock pair

Windows 7 RVAs 0x18ba and 0x189f pass the DPC flag to the same acquire
and release bodies used by the ordinary pair. The DPC entries require
DISPATCH_LEVEL (WDK 8.1) and do not raise or restore IRQL. The lock is caller
storage initialized by `NdisInitializeReadWriteLock`. FALSE acquires
for reading, TRUE for writing. Each acquire uses its own opaque
`LOCK_STATE` and has a matched release. The ordinary NDIS 5 acquire
saves the current level and raises to DISPATCH_LEVEL, and its release
restores that saved level. At DISPATCH_LEVEL the ordinary pair can serve
the DPC pair with the same lock and net IRQL. Check this invariant with
the lower providers. No code reads or fabricates native lock state.

On A append the pair to the lower-provider list and the route A table
and manifest. The DPC entries call the existing WKNDIS.SYS acquire and
release, sharing the same initialized lock and the same state as
its ordinary entries. On B and C use wrappers over the system's ordinary
pair. Both wrappers always forward once bound, so an out-of-contract
acquire below DISPATCH_LEVEL still has a matching release that restores
the entry level. The system export catalogs show the ordinary trio on
98 SE, Me, 2000, XP and Server 2003, and neither Dpr name there. They also show the trio absent on 98 First
Edition. Static imports of the Dpr names cannot bind on those targets.

For B, when a vendor imports either Dpr name, both companion writers
(`wkn51probe.py` and HOSTCTL) pull in the system acquire and release
names as dependencies, even if the vendor imports neither ordinary
name. The vendor still binds the Dpr names to wrappers. C uses its
existing resolver for both dependencies. Resolve both from the same
provider before admitting either wrapper. Retain the binding under
the same lifetime as the native resolver, with no rebinding of a live
image to another provider. Leave the ordinary trio on
`sysNativeNames`. On B this amendment requires the native NDIS provider.
Windows 98 First Edition's native NDIS lacks the trio. Its supplement
`WKN50F.SYS` supplies it. Supplement-backed Dpr wrappers are outside this
amendment, so refuse either Dpr import there even with the supplement
present. This avoids new static NDIS imports in five B/C images and keeps every operation on an initialized lock
with its original provider. Interleave matched ordinary acquire/release
pairs with matched Dpr pairs on the same initialized lock, using a
separate LOCK_STATE per acquisition. Check reader overlap, writer
exclusion, ordinary release restoring the entry IRQL, and unchanged
DPC IRQL on every route. Also exercise a Dpr pair entered below
DISPATCH_LEVEL and verify that release restores the entry IRQL. Test
a companion whose vendor imports only one Dpr name, missing native
dependencies, and no companion dependency without a Dpr import. On 98 First Edition with `WKN50F.SYS` present,
confirm the supplement supplies the trio and each Dpr import is refused.
Record the ordinary-pair IRQL bookkeeping in the approximations page. Native
lock-state encodings, fairness and DPC timing on 98 SE, Me and each NT
build were not verified by execution.

### The legacy DPC entries

WDK 7.1 annotates `NdisMQueueDpc` through DISPATCH_LEVEL. Microsoft
documents calls from the ISR. Serve both `NdisMQueueDpc` and
`NdisMQueueDpcEx` through the shared queue path's supported DIRQL ceiling
(0112 section 3.5).
[Microsoft's ISR guidance](https://learn.microsoft.com/en-us/windows-hardware/drivers/network/handling-an-msi-interrupt)

The Windows 7 x86 body at RVA 0x1ba2 builds a group-0 affinity and calls
the Ex queue helper. Zero-extend the 32-bit mask on x64, clear the
affinity's reserved words, and forward message and context. Walk the
mask low bit first and return successful insertion bits. Only line
interrupt message 0 is served. Unsupported processors, pending duplicates
and closing interrupts contribute no bits. Insert order does not specify
execution order across processors. A host without the target
service serves only the current processor. The 98 family serves
processor 0.

Use one interrupt registry lock on A, B and C for registration, handle
admission and close. Every acquisition excludes local interrupts through
the highest supported DIRQL, serializes across CPUs and restores the
entry state. Use opaque handle values that cannot name a later record.
Both queue entries and `NdisMSynchronizeWithInterruptEx` look up the
handle by value and take their respective producer or synchronize
reference under the lock before using the record. A producer holds its
reference across the entire mask walk, independently of per-DPC counts.
A synchronize caller holds its reference through the return from
`KeSynchronizeExecution`. Check closing inside the synchronized thunk
before invoking the callback. A callback already admitted may finish.

Reserve the registry capacity and the adapter's interrupt slot before
connecting, while the registration retains the hardware. The ISR may
run and queue through its initialized private context during connect.
Publish the handle under the registry lock only after successful connect
and while registration admission remains open. Return that handle. If connect
fails, keep the output NULL and close the private context. The provider
withdraws ISR admission before returning failure. Count service routine
entries at DIRQL and wait for admitted ISR entries to finish before
draining deferred work, freeing the record and releasing the reservation.
`IoConnectInterrupt` rollback and `IoDisconnectInterrupt` cover the window
between ISR dispatch and its first instruction, as for any WDM driver.
Disconnect only a successfully connected object. Hardware teardown closes
registration admission under the same lock and waits for a reserved
registration to finish. If teardown wins before publication, the
registrar rolls back even a successful connection. If publication wins,
teardown closes the published registration.

Explicit deregistration and hardware teardown use the same close claim.
Under the registry lock, atomically remove the public handle, mark the
record closing and give one caller ownership of rundown. A losing public
close returns without using the record. Hardware teardown waits for a
close already in progress before releasing hardware. Keep the adapter
slot reserved and its hardware alive until the winner finishes. Preserve
the miniport's opportunity to synchronize and deregister in HaltEx.
Release the registry lock before synchronizing with the ISR, invoking
callbacks, calling providers or waiting.

Once closing is marked, late handle lookups refuse without dereferencing
the record. Synchronize with the connected ISR to let an ISR already
inside finish. Drain admitted synchronize callers before disconnecting
and wait for the service routine count to reach zero after disconnect.
Drain admitted producers before draining the DPC queues. An insertion
already past its closing check may finish. Later ISR, queue and DPC
dispatch checks suppress new miniport work. Each service routine drops
its count after its last use of the record. DPC dispatch, throttled
requeue, route B event-time handoff and private continuation use their
existing counted ownership. Each successful enqueue holds a count until
its last use or confirmed cancellation, including event-slot restoration. Drop failed insertion
counts immediately. Use the existing route rundown for kernel and event
queues, including the NT rule against treating a concurrent dequeue as
a confirmed removal. Only after all counts reach zero may close free the
record and complete hardware rundown.

`NdisMRequestDpc` follows Windows 7 x86 at RVA 0x37275 on A, B and C.
Return zero immediately without using either argument, inserting a DPC
or calling back. Server 2003 x86 jumps from RVA 0x80b9 to 0x803a and
queues DPCs. The headers give no declaration or IRQL contract. The amd64
import symbol establishes the name only.

Test QueueDpc at and below DISPATCH_LEVEL with zero and sparse masks,
duplicates and no target service. From a line ISR at DIRQL, check the
returned mask and the DPC's target, callback context and IRQL. Race
close before producer admission, after admission before the first
insertion, and between selected processors on both queue entries at DIRQL.
Race competing public closes in either order and each ordering of
public close versus hardware teardown. Race synchronize against close
before admission, after admission before callback entry, and with a
callback executing. Force connect failure with private deferred work
and with an ISR still running. Hold an active ISR during normal close
and verify that disconnect waits for it. Race teardown on either side
of publication and check stale handles after registration again. Exercise ISR, kernel DPC, throttled requeue
and route B event and private-continuation rundown. Check that
RequestDpc leaves queues and callback counts unchanged.
Record the legacy Windows difference for RequestDpc and the hosted
ceiling and per-route limits for QueueDpc in the approximations page.

### Initialization attributes

**Hold `NdisMGetMiniportInitAttributes`.** This pre-Vista export is in the
Server 2003 x86/x64 catalogs and WDK 7.1's Server 2003, Vista and Windows 7
libraries. The WDK 7.1 and 8.1 NDIS headers omit its declaration.
Server 2003 x86 RVA 0x79f0 writes native miniport state and fields
through the second pointer and can return 0xC00000BB. Windows 7
x86 RVA 0x37268 returns 0xC00000BB without using either argument.
Those readings establish export availability, stack size and the
observed status, but not the parameter types, output layout,
lifetime, IRQL or a supported NDIS miniport contract. No surveyed
vendor imports it. Leave it unresolved on A, B and C and test that
refusal. D can still bind the native export subject to the existing
resolver.

### Direct OID completion

The WDK declares the entry from NDIS 6.1 at or below DISPATCH_LEVEL.
Windows 7 x86 exports it at RVA 0x2a6a4. The hosted layer issues
no direct OIDs (0085 section 6), so there is no outstanding request
to complete. Accept the call, trace it at a trace-safe IRQL, and
return without touching the request or the ordinary OID path,
calling a lower provider, or altering adapter state. Test with a
sentinel request and with an ordinary request pending. Give the
ignored completion its own approximations row.

### Shared memory and the allocation handle

The WDK 7.1 revision-1 parameter layout ends at SGListBuffer
(40 bytes x86, 64 bytes x64). It includes QueueId in addition to
Flags, SharedMemoryHandle, PreferredNode, Usage, Length,
VirtualAddress, SGListBufferLength and SGListBuffer. Use the layout
and size-through-field macros, and the WDK `wdm.h` layout of
SCATTER_GATHER_LIST and SCATTER_GATHER_ELEMENT. A list with one
element takes 24 bytes on x86 and 40 on x64. The contiguous flag
is 0x1, spelled `NDIS_SHARED_MEM_PARAMETERS_CONTIGOUS` in this kit.
The Windows 7 x86 allocator at RVA 0x2b01b has provider and common
or contiguous-memory paths. Its common/contiguous path writes one
SG element with the device address and requested length, sets
SharedMemoryHandle to NULL, and returns a separate allocation token
for the free at RVA 0x2b45a. The contiguous allocator asks for cached
memory. The preference path recognizes the WDK `MM_ANY_NODE_OK`
value 0x80000000 and falls back for an out-of-range node. The WDK
7.1 declarations have no IRQL annotation for this pair. WDK 8.1
requires PASSIVE_LEVEL for both calls. Native minimum
header acceptance, short-buffer results and all provider or VMQ
variants were not established from the reference. The validation
and failure rules below define the hosted subset.

Serve a live upper miniport adapter handle with a usable bus-master
scatter-gather registration. Validate an `NDIS_OBJECT_TYPE_DEFAULT`
revision-1 header of at least the declared revision size before
accessing its fields. Accept flags 0 or contiguous and validate
Usage as a member of the WDK enumeration below its Max sentinel.
The layer uses the same common-buffer allocator for all accepted
usage categories. QueueId must be the default queue (0). PreferredNode
is advisory. Node 0 and ANY use the normal allocation; other
preferences fall back without changing thread affinity. The
layer has no queue-provider or NUMA-placement service.

Allocate synchronously at PASSIVE_LEVEL, using the same matched
provider as the existing `NdisMAllocateSharedMemory` pair.
The Async/AsyncEx path in record 0149 establishes how a higher-IRQL
legacy request reaches that allocator from a worker, with a
completion callback. This synchronous API has no such callback.
On A use the WKNDIS.SYS lower miniport provider and its DMA ops.
An old NT HAL or Windows 95 without the required allocation and
free capability refuses the allocation; Windows 95 can ignore
caching where its provider already does. On B use the tracked
native-backed common allocation of 0119 section 4.10. The 98-family
SG bounce pages carry transient MDL mappings and their copy-back
state; never lend those pages as persistent common memory. On C
use the same tracked HAL common-buffer operation already used by
`NdisMAllocateSharedMemory`. Native Windows 2000 also exports two
names spelled `NdisAllocateSharedMemory` and `NdisFreeSharedMemory`;
their presence does not establish the 6.20 ABI and these calls
stay in the layer. A backend that cannot supply real DMA-visible
storage cannot substitute nonpaged pool or a synthesized address.

Require a writable caller SG buffer and check SGListBufferLength
for a full list header and one element before asking the provider
for memory. Zero the reserved fields. After obtaining a non-NULL
virtual address and a whole contiguous bus span below 4 GB, write
one element with the provider's DMA address and Length, set
VirtualAddress and return a live opaque allocation token in the
third argument. Keep SharedMemoryHandle NULL, the WDK's
`NDIS_SHARED_MEM_HANDLE_HAL_ALLOCATED` sentinel. The caller owns
the SG buffer throughout; its address and contents are never needed
by free or halt. Clear writable outputs on refusal once their
fields are known to fit. Leave the SG buffer alone unless the
allocation commits. INVALID_PARAMETER covers a bad handle, missing
pointer, wrong IRQL, malformed header or zero Length.
BUFFER_TOO_SHORT covers insufficient caller SG storage.
NOT_SUPPORTED covers unsupported flags, revision, queue, usage or
a missing DMA provider, including non-PCI adapters. RESOURCES covers
record or provider exhaustion and an unusable physical span. Use the
matching provider free before returning if storage was acquired.

Give each block one authoritative ownership record for its owner,
allocation kind, provider, VA, DMA address, length and cache policy.
On B and C, provider tracking distinguishes token blocks from legacy
VA blocks without a second ownership record for the same block. On A
keep any lower-provider bookkeeping for a token block inaccessible
through the vendor-facing legacy free. Only token free and teardown
may claim a token block.

#### DMA registration, ownership and rundown on A, B and C

Use one lock for DMA registration, call and free admission in `wkn6hw.c`,
B's bounce provider (`wkn6hw9x.c`) and the B/C resolver wrappers and aliases.
Run provider operations, miniport callbacks and waits outside the lock.
Release each call's references on return or rollback.

- **Register and deregister.** `NdisMRegisterScatterGatherDma` reserves
  the adapter's slot before setup and holds hardware through publication
  or rollback. Recheck the stop gate before publishing. If stop wins,
  roll back with a NULL output handle. `NdisMDeregisterScatterGatherDma` and teardown claim and detach
  the live registration under the lock. Lookup uses the opaque handle
  value, which cannot name a later registration.
  Only the detach winner drops the published reference.
  Deregistration ends new admission without waiting for calls, callbacks
  or frees. Their references keep the resources they need live.
- **Synchronous allocation.** Admit `NdisMAllocateSharedMemory` and
  `NdisAllocateSharedMemory` by live upper adapter and current SG
  registration. Under the lock, check the stop gate and pin the original
  registration, provider and hardware through publication or rollback,
  including output writes. Deregistration before admission takes the
  entry's refusal path (NOT_SUPPORTED for token allocation). After
  admission the call may finish against its retained provider. A block
  owns the provider reference needed for its eventual free.
- **Async allocation.** Admit `NdisMAllocateSharedMemoryAsync` and its
  `AsyncEx` alias by live DMA handle and the stop gate. At worker admission,
  recheck that same registration and take run references under the lock.
  Deregistration before the worker claims the request yields the failure
  completion of record 0149. A worker that wins may allocate against its
  pinned provider and publishes any block before completion so it can be
  freed inline. The worker uses its run references through completion
  without a second admission through the public synchronous entry.
- **SG submission and callback.** Admit `NdisMAllocateNetBufferSGList`
  by live DMA handle and the stop gate. Pin the original registration,
  provider and hardware under the lock, and reserve counted callback
  admission before calling the provider (including C's `SgCalls` with
  the owner lookup). Deregistration after admission leaves submission
  and delivery intact. A refusal with no callback releases the reservation.
  The provider callback publishes the mapping before entering
  `MiniportProcessSGList`, including inline delivery on B. The mapping
  retains its own registration, provider and backing references through
  release, even if the layer completes the send first. The miniport keeps
  caller-supplied backing and SG storage valid through release. Hold the
  call and callback references separately for inline free and completion.
- **Matching frees.** Under the lock, check free admission and claim
  the live record once. `NdisMFreeNetBufferSGList` matches the DMA handle,
  SG-list pointer and original `NET_BUFFER` identity. Compare the buffer
  pointer without dereferencing it. Release with the recorded direction.
  B keeps copy-back disabled for layer-owned sends. Token free checks
  the owner, opaque token and PASSIVE_LEVEL. Legacy free uses its own VA record.
  Token values are independent of record addresses and cannot name a
  later block after retirement. Ignore unmatched, duplicate and late
  frees. Trace a wrong-IRQL token free where safe and leave the block
  live. A claimed free keeps hardware and provider references through
  release. Deregistration leaves matching frees open.

Halt and failed initialization use the same stop gate and rundown.
Only one path owns teardown.

1. Close admission for registration, both synchronous allocators, new
   async requests and worker runs, and SG submissions. Keep reserved SG
   callbacks eligible through send and translated-list drain and the
   subsequent join, even after general callback admission closes.
   Join setup, admitted synchronous calls, SG submissions and callbacks,
   and running async workers before `MiniportHaltEx` or the corresponding
   failed-initialization cleanup.
2. On halt, claim queued async requests and deliver the record 0149
   failure completion before `MiniportHaltEx`. On failed initialization
   with no halt callback, orphan queued requests without completion as
   in record 0149. In either case, a later work item only disposes of
   its request. Teardown never waits for a queued worker on its own queue.
3. Once the device is quiescent after `MiniportHaltEx` or failed
   initialization, close free admission under the lock and join frees
   already in flight, including detached records. Claim and release each
   leftover mapping once through its original provider before releasing
   its backing or DMA adapter. On A and C use `PutScatterGatherList` at
   DISPATCH_LEVEL. On B return all native bounce pages at PASSIVE_LEVEL
   while the lower adapter and map registers are live, without copy-back.
   Then drain shared-memory blocks through their recorded providers and
   release the remaining DMA and hardware resources. This supersedes
   section 4.10's bounce-pool teardown rule. Trace leaks without reading
   caller parameter storage.

Document the restrictions and teardown for both shared-memory names in
the approximations page.
[SG free contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ndis/nf-ndis-ndismfreenetbuffersglist)
[PutScatterGatherList](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nc-wdm-pput_scatter_gather_list)
[PutDmaAdapter](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nc-wdm-pput_dma_adapter)

### Integration and verification

Append tables and manifest entries, preserving earlier rows. Test
the five resolver successes and the three held names on A, B and C,
the 98-family companion's dependency set and matching HOSTCTL
output, and the level and native lookup on D. Regenerate
`src/qa/hostctl_ndis6_names.h` and `src/qa/infconv/drvnames.h`
with the existing generators. Check the route A export decorations,
the B image and C carriers against their allow lists and system
catalogs, and both companion writers' generated imports. If B adds
the device property import, append it to the WKN6R allow list and
check 98 First Edition as well.

Use the existing route resolver, manifest and PCI host suites in
`src/mk/ndis.mk`, including x86 and x64 ABI layout checks. For
shared memory test every validation status, exact and short SG
buffers with sentinels, real backing on A/B/C, a no-provider build,
resource exhaustion, rollback, cross-adapter and double free, both
cross-API free attempts, and free after SG deregistration and from
HaltEx.
On A, B and C, exercise both orders of stop and deregistration against
registration, both synchronous allocators, both async names and worker
admission, and SG submission.
Hold each synchronous provider call after admission and verify that halt
joins its publication or rollback, including output writes, before
`MiniportHaltEx`. Check SG registration rollback and delay an accepted
SG callback until halt with its send outstanding. Verify that the send
drains and halt joins the callback, including C's callback count.
Test an inline callback that frees its list and completes the send, and
a free with the right handle and list but a different buffer. Verify that
post-deregistration publications can be freed and that queued and running
async requests settle once. On each route, leave a mapping outstanding
and race a matching free with the final drain in both orders. Verify
one release through the original provider at its required IRQL before
backing and adapter release, B's no-copy-back cases, and late refusal.
Repeat the rundown on failed initialization without a halt callback.
Confirm that shared blocks return their recorded VA, size, cache policy
and DMA address once and that wrong-IRQL token free leaves them live.
The guest exerciser will check the named entries, including the 95 DMA
limit and 98-family backing.
No guest claims are made by this amendment.

## Amendment - the hard NDIS 6 names for v1.3

**Status:** agreed under the maintainers' blanket decision after independent review.

Of the names deferred in the easy-names amendment and task 7.16, the maintainers chose "all 9 now, best effort" for the hard set. Route A serves them through WKNDIS6 on NT 3.1 to 4.0 and Windows 95, route B through WKN6R on Windows 98 SE and Me, and route C through the routed NT core on Windows 2000, XP and Server 2003, including the x64 carrier. This amendment uses the existing per-system pool, MDL and DMA providers. No new static imports are needed.

| Name | x86 argument bytes | Design |
|---|---|---|
| `NdisAllocateCloneNetBufferList` | 16 | Allocate one buffer per source buffer. With flag 2, borrow the original chain and preserve its window and offsets. Otherwise build partial MDLs for the visible window and recompute offsets. Copy SourceHandle. |
| `NdisFreeCloneNetBufferList` | 8 | Release clone descriptors, private partial MDLs and owned retreat allocations. The caller supplies the allocation flags. |
| `NdisAllocateFragmentNetBufferList` | 32 | Skip StartOffset within each source buffer, omit exhausted buffers and split each remaining window at MaximumLength. Reject zero MaximumLength. Give each fragment a prefix and backfill. Leave SourceHandle clear. |
| `NdisFreeFragmentNetBufferList` | 12 | Release fragment descriptors, private partial MDLs, prefixes and owned retreat allocations. The caller supplies the allocation flags and original delta. |
| `NdisAllocateReassembledNetBufferList` | 24 | Skip StartOffset within each fragment of the supplied list, and concatenate the remaining windows in order with partial MDLs. Add the prefix and backfill once. Leave SourceHandle clear. |
| `NdisFreeReassembledNetBufferList` | 12 | Release the result's descriptors, partial MDLs, prefix and owned retreat allocations. The caller supplies the allocation flags and original delta. |
| `NdisBuildScatterGatherList(NdisHandle, SGListParameters)` | 8 | Resolve the current DMA registration through the hosted miniport adapter handle. Build the exact MDL window into caller storage and invoke the request's callback. |
| `NdisFreeScatterGatherList(NdisHandle, ScatterGatherListBuffer, WriteToDevice)` | 12 | Consume the original mapping once by adapter and caller buffer and return it with its recorded direction even if the BOOLEAN argument differs. |
| `NdisMConfigMSIXTableEntry` | 8 | Return NDIS_STATUS_NOT_SUPPORTED (0xC00000BB) for a valid miniport adapter and revision-1 NDIS_MSIX_CONFIG_PARAMETERS (NDIS_OBJECT_TYPE_DEFAULT, 16 bytes through MessageNumber, Set, Mask or Unmask). Return NDIS_STATUS_INVALID_PARAMETER (0xC000000D) for a malformed request or unknown handle. Handle recognition needs neither a line interrupt nor PCI state. Neither line interrupts nor MSI grant MSI-X. Above DISPATCH_LEVEL, validate the parameter block and non-NULL handle without acquiring the core lock. This supports callers at device IRQL. The refusal leaves interrupt and PCI state untouched. |

The declarations and structure layouts come from WDK 7.1 `inc/ddk/ndis.h` (SHA-256 `37ff0dc9b015978834936b8a5dd5b1d9551a66341da1cc85279e1d0ae190867c`), including the optional pool handles, the value 2 of `NDIS_CLONE_FLAGS_USE_ORIGINAL_MDLS`, and the x64 native ABI. The six list functions are NDIS 6.0 and use Vista's own NDIS on route D, including Vista RTM. The raw scatter-gather pair is NDIS 6.20 and the MSI-X name is NDIS 6.1. Route D continues to require those levels in `WkN6VistaNeedsName`. The WDK 7.1 `lib/wlh/{i386,amd64}/ndis.lib` libraries publish the six list names and the MSI-X name. The raw scatter-gather pair is present in `lib/win7/{i386,amd64}/ndis.lib`. The i386 libraries confirm the argument bytes in the table.

The list functions run through DISPATCH_LEVEL. Use the supplied pools and the core allocator for omitted pools. Entries from the core allocator report a NULL pool handle. Without a separate NB pool, an NBL pool configured to allocate an NB supplies the first buffer. Extra buffers use the chosen NB pool or the core allocator. An empty clone input yields an empty list. Fragmentation and reassembly return NULL when StartOffset exhausts every input buffer, as observed in the native routines. A successful reassembly produces one buffer. DataOffsetDelta exposes that many new prefix bytes and DataBackFill reserves headroom when a prefix allocation is needed. Zero delta needs no prefix storage. Reject reserved allocation flags and check lengths, offsets and allocation sizes before use.

All three allocators start with ParentNetBufferList NULL, ChildRefCount zero and a clear information array except for the scalar NblOriginalInterfaceIfIndex slot copied from the input when the WFP information slot is clear and the value fits in 32 bits. WDK 7.1 also aliases the index slot as a WFP flow context. The caller controls linkage and counts, keeps borrowed MDLs and payload live, and supplies the originating handle before submitting or indicating a list as its own. Free routines do not follow parent links, change the parent's count, free the parent or acquire ownership of metadata. WDK 7.1 inc/ddk/ndis.h lines 4414-4492 and 5100-5167 declare the fields and calls without guaranteeing metadata inheritance. The scalar slot and clone SourceHandle copy match a local native observation. WFP metadata has its own ownership logic, and WFP state, media pointers, cancel IDs, checksum and segmentation state remain clear. This subset is an approximation.

Track the combined or separate pool entries, borrowed and partial MDLs, prefix storage and owned retreat allocations in a private ledger. Retain pool references until return and unwind on every failure. Use the existing route partial-MDL operations, including route A provenance. NdisAllocateMdl builds for nonpaged pool and only serves newly allocated prefix and retreat storage here. Release the recorded allocations even after a window moves. Retreat MDLs from a caller's allocator stay with that caller unless it provides its free handler when advancing the window. The NDIS 5 receive bridge validates DataOffset and the current MDL, makes a partial MDL for a single span where possible, and copies multi-MDL windows. Accounting returns the indicated list, and send completion still matches the original pending list. The miniport returns retained receive ownership and releases its derived lists before adapter and image teardown.

The raw DMA ABI is WDK 7.1 inc/ddk/ndis.h lines 4216-4271. The names have no M prefix. Build returns NDIS_STATUS and takes NDIS_HANDLE and PNDIS_SCATTER_GATHER_LIST_PARAMETERS. Free returns VOID and takes NDIS_HANDLE, PSCATTER_GATHER_LIST and BOOLEAN. The BOOLEAN occupies one x86 stack slot. The NET_BUFFER DMA pair is separate. Validate the revision-1 header through the last field (48 bytes x86, 72 x64), flags, queue, usage, locked or nonpaged MDLs, exact Mdl/CurrentVa/Length window, caller buffer and callback. Accept NDIS_DEFAULT_RECEIVE_QUEUE_ID (0) and flags zero or NDIS_SG_LIST_WRITE_TO_DEVICE (1). The raw path supports NdisSharedMemoryUsageUndefined for an ordinary caller buffer. Refuse nondefault queues and requests for dedicated shared memory. Invoke ProcessSGListHandler with the device object, NULL reserved argument, caller buffer and request Context. Caller storage is nonpaged and pointer-aligned (4 bytes on x86, 8 on x64; the maintainers chose pointer alignment over 8 bytes, since the DDI states no alignment and a list embedded in caller storage may sit at a 4-byte offset on x86); less aligned storage returns NDIS_STATUS_INVALID_PARAMETER. The adapter must have a DMA registration with a device object. For a short buffer write ScatterGatherListBufferSizeNeeded and return NDIS_STATUS_BUFFER_TOO_SHORT (0xC0010016), with no mapping or callback. Malformed requests get NDIS_STATUS_INVALID_PARAMETER, unsupported operations NDIS_STATUS_NOT_SUPPORTED and transient exhaustion NDIS_STATUS_RESOURCES.

- Route A on NT 3.1 to 4.0 uses WDMHOST's chain-aware Calculate/Build/Put in src/host/hdma.c when supported by the registration. Windows 95 uses those operations in src/kernel/vxd_dma.c (record 0120). Both enforce runtime capability and reject a window containing page frames above 4 GB before calling the provider. The accepted windows use direct page frames and need no map registers. Keep the provider's sizing result including any private tail.
- Route B on Windows 98 SE and Me uses the native shared-memory bounce pool. The same provider contract applies if the NDIS 6.20 route is enabled on Windows 98 First Edition, where the current supplement serves NDIS 5. A separate raw mapping record saves the exact window and direction and emits elements into caller storage. Validate spans first, copy to bounce pages to preserve bytes the device leaves untouched and copy back only for device writes, retain the source or target storage through free, enforce the below-4-GB limit and report finite-pool failure. The existing NET_BUFFER helper's ownership and callback contract do not fit this DDI.
- Route C on Windows 2000 refuses the build when only version-1 HAL Get/Put with HAL-owned storage are available. XP and Server 2003 on x86 and x64 use Calculate/Build/Put when the HAL exposes adequately sized version-2 operations, and otherwise give the same refusal. Respect the registered maximum and the map register count from IoGetDmaAdapter. A narrow registration rejects a window containing page frames above 4 GB before submission. A wide registration uses the HAL's advertised addressing capability. Every accepted submission delivers its callback.

Hold the provider, device and image before submission. Count provider calls, pending callbacks and outstanding mappings separately and publish ownership before inline callbacks can free the list. Close admission at deregistration and halt under the acquisition lock. Record the original provider, adapter, caller buffer, direction and any bounce pages, and consume the record once without reclaiming caller storage. The native free forwards the request to the DMA provider without a direction-match gate. The layer uses the direction saved at build so the provider gets the direction it expects and the bounce path copies back only when needed. Once an address is reused, a free identifies the new mapping. The provider call and callback holds use the core adapter rundown, which keeps the device and image alive through both operations. Free after deregistration or re-registration uses the original provider while the adapter remains live. The miniport returns mappings while it owns the buffer and MDLs and callbacks drain before unload. Route B halt releases available bounce pages and native map registers. If a miniport leaves a mapping at halt, discard its lookup record, drop its DMA registration reference and diagnose the abandonment. Route A's direct providers reserve no map registers for these lists. Route B keeps the checked-out pages out of circulation and releases the pool bookkeeping. Route C keeps the HAL adapter with its unreturned mapping, since returning it could access the miniport's former storage.

The MSI-X header and status definitions are in WDK 7.1 inc/ddk/ndis.h lines 10661-10699 and inc/api/ntstatus.h. WDK 8.1 Include/km/ndis.h annotates this call through HIGH_LEVEL. A refusal above DISPATCH_LEVEL does not do a live-adapter lookup because the core lock may be held by the interrupted thread. A spot check of amd64 ndis.sys version 10.0.26100.10248 (SHA-256 `731e2b1a2f305bfc666561a94dbed67920a306eec11ed5f484c8c72560bb9585`) found 0xC00000BB for all three valid requests with the operation dispatch absent. This was also the binary used for the list metadata and raw DMA status observations. On routes A, B and C, NdisMRegisterInterruptEx connects a line interrupt when one is available. The successful result sets InterruptType to NDIS_CONNECT_LINE_BASED and clears MessageInfoTable even when the miniport requested MSI. Set, Mask and Unmask recognize a miniport handle independently of the interrupt registration, and there is no allocated MSI-X table against which to bound TableEntry or MessageNumber. Native spot checks and import-library presence are separate from guest readings.

Add the nine names to route A's name and argument manifest and static exports and to routes B and C's normal resolvers and companion handling, including initialization and the native x64 call path. Keep the route D 6.0, 6.1 and 6.20 gates. Check the built image import allow-lists without adding static imports.

Host-test field initialization, caller-managed parent counts across success, failure and free, metadata sentinels, both clone modes, mixed and closing pools, rollback, offsets, backfill, moved windows and RESOURCES and retained receive indication and return. Test DMA adapter versus DMA handle, exact and short buffers, nondefault queue refusal, per-call callback and context, inline and delayed completion, reentrant free, both directions and bounce copyback, version-1 refusal, a pending callback racing halt, and one-time free across deregistration and re-registration. Test all three valid MSI-X operations and malformed requests. Put supported subsets in docs/using/approximate-apis.md and any guest readings in docs/testing/.

## Amendment - Route B reader-writer and spin locks on the 98 family

The guest exerciser's NDIS 6.20 leg on 98 SE showed the ordinary NDIS 5 lock pair leaving the IRQL where it was: its `NdisDprReleaseReadWriteLock` line `ordinary-restore.work` read the level at entry, while held and after the release as zero all three times. The route forwarded `NdisAcquireReadWriteLock` and `NdisReleaseReadWriteLock` to the system's `NDIS.VXD`, and the Dpr wrappers of the locks amendment above called the same pair. In 98 SE's `NDIS.VXD` (the file of section 4.12, SHA-256 `71c52bc6aedd76aed7b6e3d87b413689c3c711a1d896da9fa36435ba1363ff94`) the acquire, at file offset B150h, only writes the write flag into the first word of the caller's `LOCK_STATE` and returns; the release, at B170h, is `ret 8`. Neither raises the IRQL and neither excludes anyone. The NDIS 6 callers are built to the documented contract of the ordinary pair (Microsoft Learn, `NdisAcquireReadWriteLock`): the acquire raises to DISPATCH_LEVEL and keeps the entry level in the `LOCK_STATE`, the release restores it, as the locks amendment's reference readings of the NT systems have it. A holder below DISPATCH_LEVEL on 98 could be entered by a DPC that takes the same lock.

On 98 SE and Me (where `WkN6Sys9xNativeRwLock` holds) the route now answers both ordinary names with its own forms (`sys9xAcquireReadWriteLock` and `sys9xReleaseReadWriteLock` of `src/ndis/wkn6sys.c`), and the Dpr wrappers call those forms in place of the system's pair. The 98 family runs one processor, so DISPATCH_LEVEL is the exclusion. The acquire reads the current level and, below DISPATCH_LEVEL, raises to it with `KeRaiseIrql` (the DDK's macro over HAL's `KfRaiseIrql`, which the route's loader already calls); it stores the write flag in `LockState`, as 98 SE's own acquire does, and the entry level in `OldIrql` (the Windows 2000 DDK's `LOCK_STATE` layout, whose offsets a compile-time check holds in the route's own structure). The release clears `LockState` and, when the saved level is below DISPATCH_LEVEL, lowers to it with `KeLowerIrql`. At DISPATCH_LEVEL, the Dpr entries' contract, neither entry changes the IRQL and the `LOCK_STATE` bookkeeping is the same; a Dpr pair entered below DISPATCH_LEVEL, outside its contract, still holds the processor at DISPATCH_LEVEL and restores the entry level, as the locks amendment asks of every route. Above DISPATCH_LEVEL, outside both contracts, nothing is raised or lowered. The caller's `NDIS_RW_LOCK` storage is not touched: `NdisInitializeReadWriteLock` stays the system's, on the native-forward list, and both ordinary names stay there too, so a provider that lacks either still refuses the import. The Dpr wrappers still require the system's pair from the same provider before they bind (the companion writers keep pulling it in). The first edition keeps `WKN50F.SYS`'s pair, which raises and restores (record 0044, section 3.3.2), and keeps the Dpr names refused. This replaces, for these two names on 98 SE and Me, the choice of record 0128 question 1031 to keep the native pair where it exists: the native pair exists but does not give the contract its callers are built to.

The spin locks have the same fault. The exerciser's `NdisAcquireSpinLock` line `raises.init` failed on 98 SE as well. The six spin-lock names of the spin-lock amendment above went to `NDIS.VXD` through the native-forward list. Each of the six bodies is `ret 4` in all three editions' `NDIS.VXD`: the first edition's (157869 bytes, SHA-256 `01167350e00b94834137b9f3ca9782603516aa8b912b6f637f5dc9d23a5f9bd6`), 98 SE's and Me's (the files of section 4.12). The bodies were found through each file's own `ndis.sys` name and address arrays, read from its LE fixups. 98 SE's acquire is at file offset B0E0h and its release at B0F0h. On the 98 family the route now answers `NdisAcquireSpinLock` and `NdisReleaseSpinLock` with its own forms (`sys9xAcquireSpinLock` and `sys9xReleaseSpinLock`). The acquire raises to DISPATCH_LEVEL when it is called below it, and keeps the entry level in the caller's `NDIS_SPIN_LOCK` (`OldIrql` after the `KSPIN_LOCK`, the DDK layout). The release restores that level when it is below DISPATCH_LEVEL. On one processor that is what an NT spin lock does. `NdisAllocateSpinLock`, `NdisFreeSpinLock`, `NdisDprAcquireSpinLock` and `NdisDprReleaseSpinLock` stay the system's. The Dpr pair changes no IRQL under its contract, and the system's no-op meets that. Both ordinary names stay on the native-forward list, so a provider without them still refuses the import.

Route C (2000, XP and Server 2003) and route A are unchanged. Route C forwards both lock families to the system's NDIS, and route A uses `WKNDIS.SYS`'s.

Approximation: readers and writers are not counted, so a write acquire while the same processor holds the lock for read, or a nested write, returns at once where NT would wait without end; on one processor at DISPATCH_LEVEL no other holder can run, so the exclusion the callers rely on stands. `docs/using/approximate-apis.md` carries it.

Host tests: `wkn6sys9x_test` (and its watch and diagnostic builds) resolves both ordinary reader-writer names to the route's forms on SE and Me and to the supplement's on the first edition, and checks the raise from PASSIVE_LEVEL and APC_LEVEL with the entry level restored, a nested acquire that saves and keeps DISPATCH_LEVEL, Dpr pairs at DISPATCH_LEVEL with no IRQL change and the state written, a Dpr pair inside an ordinary hold, a Dpr pair below DISPATCH_LEVEL, a Dpr acquire released by the ordinary release, and the caller's storage left alone. For the spin locks it resolves the ordinary pair to the route's forms and the other four to the system's. It also checks a provider without the names refusing them, the raise from PASSIVE_LEVEL and APC_LEVEL with the entry level restored, a nested acquire, and no IRQL change at DISPATCH_LEVEL. 98 SE and Me exerciser readings of the `ordinary-restore.work` and `raises.init` lines are owed.

## Amendment - Stall polls at PASSIVE_LEVEL

The emulator readings of the MT7612U model on 98 SE and Me (Windows 7 `netr28u.sys`, 1742512 bytes, SHA-256 `ced3a6d673d4604629dfa1980a7493fda45a1d1320db183b4afbe1d427a2d4c6`) passed the join, the transfers and the leave, then spun without end after the rejoin's connect request in some runs, on more than one kit. A physical memory dump taken in the spin, with its registers, read the same on both systems. The thread that issued `OID_DOT11_CONNECT_REQUEST` (or, in an earlier run, the disconnect request) was in the vendor's command-queue gate: it waits until the queue's busy flag clears or the queue is empty, taking and releasing the gate's spin lock and calling `KeStallExecutionProcessor(50)` between checks, at PASSIVE_LEVEL. The busy flag belonged to the vendor's own worker thread. That thread had taken a command off the queue and was blocked in `KeWaitForSingleObject`, under a synchronous KMDF control transfer with a 1 s timeout. On NT the polling thread is preempted when its quantum ends, and the worker runs. The 98 family preempts no ring-0 code but for interrupts (record 0004 says the same of Windows 95), so the worker never ran again, though its timeout had long passed, and the poll spun for ever. Whether a run hangs depends on whether the connect request meets a command in flight.

The route now binds `hal.dll`'s `KeStallExecutionProcessor` in the routed image to a form of its own (`localStallExecutionProcessor` in `src/ndis/wkn6load9x.c`, answered by its own resolver entry after the pool wrappers). The form always makes the stall. At PASSIVE_LEVEL it also tracks the run of stalls: stalls with no more than 1 ms of other time between them form one run, measured both by `KeQueryInterruptTime` and by the microseconds asked for. When the run reaches 10 ms, about an NT quantum, the form waits once with `KeDelayExecutionThread` (1 ms, relative), which lets any ready thread run, and starts a new run. The glue's `NdisStallExecution` on the 98 family (`sys9xStallExecution` in `src/ndis/wkn6sys.c`) calls the same form (`WkN6Sys9xStall`), so a poll through NDIS waits as one through `hal.dll` does. While the glue calls the image's `ShutdownHandlerEx` at the system's exit (`sysShutdown`), it holds the form quiet (`WkN6Sys9xStallQuiet`): every stall is made, with no wait and no run, since the system is going down. Above PASSIVE_LEVEL it is only the stall, as on NT, where a stall at DISPATCH_LEVEL or above is not preempted either. `ntddk.h` allows the wait at PASSIVE_LEVEL. The vendor code already blocks in the same contexts, since its synchronous transfers wait there, so the route meets no thread interleaving it did not meet before. A stall separated from the next by more than 1 ms of blocking or other work starts a new run.

The name stays out of `WkN6RLocalHal`. The companion keeps binding the system's export, and the name sets of `src/installer/wkn51probe.py`, `HOSTCTL` and the converter do not change; `WKN6R.SYS` already imported `KeStallExecutionProcessor`, `KeGetCurrentIrql`, `KeQueryInterruptTime` and `KeDelayExecutionThread`. Route C and route A are unchanged.

Host tests: `wkn6load9x_test` and its route 0150 build check the resolver (this one `hal.dll` name only, kept out of `WkN6RLocalHal`), the bound IAT cell on both resolver tails before the companion is asked, one wait per 10 ms of back-to-back 50 us stalls with every stall made, a single long stall, stalls far apart that never wait, a gap of exactly 1 ms that continues a run, a clock that goes back and starts a new one, a clock that does not move while stalling, no wait and no run above PASSIVE_LEVEL, `WkN6Sys9xStall` waiting as the form does, and no wait while quiet with the wait back after; `wkn6sys9x_test` resolves `NdisStallExecution` to the glue's form and checks that it calls `WkN6Sys9xStall`, not the system's stall, and that the image's shutdown handler runs with the form quiet and the hold released after. `qa/wkn6stall_alter.py` builds altered copies of the loader into the loader's test and of the glue into the glue's test, each caught.
