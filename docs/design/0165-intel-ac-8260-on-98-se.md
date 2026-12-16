# 0165 - Intel Wireless-AC 8260 and 8265 on routes A, B and C

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** proposed. Scope of v1.4, ship-if-ready (maintainers: make Intel's Windows 7 driver for the Wireless-AC 8260 and 8265 work on every system; the real target is an 8260 on Windows 98 Second Edition). Not a release gate. Amends record 0122, section 5. Replaced by record 0172: rdc-winwdm keeps only WDM and KMDF from v1.4.

## 1. What this record is

The Windows 7 driver of the Wireless-AC 8260 and 8265 (19.10.21.1, `Netwsn04.sys`, a PCIe NDIS 6.20 native 802.11 miniport) imports 79 `ntoskrnl.exe` names, 62 `NDIS.SYS` names and 8 `hal.dll` names. Against v1.4, route B (98 SE, Me) lacked three kernel names, and the INF Converter refused the vendor INF. This record gives the three names and adds a converter rule. Section 6 covers Windows 2000 and XP x86 on route C, including Server 2003 x86 with the XP loader. Section 7 covers NT 4.0 and Windows 95 import binding on route A. Support on Windows 95 is pending the 8260 guest reading. Section 8 covers XP x64 and Server 2003 x64.

## 2. The converter rule

Every install section of the vendor INF carries `DelReg = DelReg_Common`, and `[DelReg_Common]` holds the row `HKR, Ndi\`, which deletes the whole `Ndi` key of the device's software key. The adoption check refused this row because the generated adoption hook (`Ndi\NdiInstaller`, `Ndi\WkN6Adopt`, `Ndi\WkN51Adopt`) lives under `Ndi`.

On 98 SE and Me, rule W28 drops and reports this row from a `DelReg` list reached directly from an install section that receives the W9 or W25 adoption hook. This preserves the adopted adapter's identity under `Ndi` on reinstall (`WkN6BoundEnum` or `WkN51BoundEnum`), which record 0135 uses to prevent stale adoption when a Net instance is reused. The vendor delete clears stale `Ndi` parameters from older driver versions. The vendor's `AddReg` rewrites the parameters this version uses, so stale Advanced entries from an older version can remain.

Other `DelReg` rows and the list reference are kept, including a reference to an empty list. If an install without a hook shares the list, it keeps the original and the hooked install names a private filtered copy. A whole-key delete reached through `Needs` or `Include` or in a list also used by `AddReg`, named deletes of the hook values and absolute Net class writes still cause refusal for adoption. Windows 95 accepts the row as before because its `DevLoader` hook is outside `Ndi`. The existing rule drops and reports the vendor INF's `Include = netvwifibus.inf` and `Needs = VWiFiBus.CopyFiles`; the inbox virtual Wi-Fi bus is not needed for a station adapter.

## 3. The three names

Added to `WkN6RLocal`, after `memcmp`, for routed images only:

| Name | Form | Semantics |
|---|---|---|
| `IoWMISetNotificationCallback` | 3 arguments | approximate: `STATUS_INVALID_HANDLE`, nothing registered. `IoWMIOpenBlock` returns `STATUS_WMI_GUID_NOT_FOUND` with a NULL object on this route, so no valid block exists to subscribe to |
| `IoWMIExecuteMethod` | 6 arguments | approximate: `STATUS_INVALID_HANDLE`, output size and buffer untouched, for the same reason |
| `KeNumberProcessors` | data | exact: the import slot holds the address of a cell holding 1 (a `ULONG`, so a byte or dword load reads 1); the driver reads it as `movsx eax, byte ptr [slot value]`; the 98 family has one processor |

The rows are in `docs/using/approximate-apis.md`.

## 4. Firmware and what is not settled

The driver opens `Netwfw04.dat` (5,630,960 bytes) with `NdisOpenFile` by bare name and maps it with `NdisMapFile`, exact length required. The INF copies it to the drivers directory, which the converter maps to the system directory on 98 SE (as for record 0136's files); the name is 8.3. Route B forwards both calls to `NDIS.VXD`. The ten `*.bin` names the image also holds are long names and are tried only if the `.dat` read fails; they find no file, as on Windows without them. `NdisMapFile` before `Init_Complete` from a thread other than the initial one is refused at once by record 0158's amendment: whether the 8260's start-up maps the file on the initial thread is read only on the real card. The layer books additional ports as described in section 6.3. Whether this driver allocates a port on the station path is owed a reading. The map of the 5.6 MB file and the start of the card are read on the emulated 8260 (sections 6.2.1 and 6.2.2); the real card is not yet read.

Record 0158's second amendment proposes deferring the route B boot start on 98 SE and Me to `Init_Complete` so the firmware worker can use the native map path. On Windows Me, the Intel 4965 reading `rb4965me-4` (a route B deferral, recorded by the route A 98 lane) shows an NDIS-loaded Net devnode re-entering on the `Init_Complete` retry: "WKN6R: start deferred to Init_Complete", "WKN51: deferred start retry 1 status=00000000", a second "WKN6R: entry", and "image read status=0". On 98 SE the Intel 8260 runs (`98se-t4n-1`, `98se-r0-4`) show the deferred start, the second WKN6R entry, `DriverEntry` returning 0, initialize running and the firmware reporting ALIVE; only `98se-r0-4` has the "WKN51: deferred start retry 1 status=00000000" line, and neither run records R1's problem 0, because both end in a blue screen. Record 0080's appy-time retry after an import failure returned `CR_SUCCESS` on problem-2 Net devnodes on both systems without re-running the loader. R1 requires a second "WKN6R: entry" inside the retry, "WKN51: deferred start retry 1 status=00000000" and problem 0. A parent `CM_Reenumerate_DevNode` also failed in record 0080. The fallbacks are a one-time restart request after `Init_Complete`, option C (preload at a safe point), or the A98 route for these images.

## 5. Tests

Host: on 98 SE and Me the converter drops and reports the own-section whole-key delete, preserves the other deletes and the generated hook, and keeps a valid reference to an empty `DelReg` list. The output text models a reinstall over an adopted adapter by checking that it cannot delete the adoption identity through a whole-key `Ndi` delete. The converter still refuses the `Needs` form, named hook deletes and absolute Net class writes for adoption. Windows 95 and NT targets keep the row. Host fixtures also cover native and ambiguous NDIS 5 forms, a list shared by two hooked models and one native model, a quoted `Ndi\` subkey and a non-HKR root. Mutations exercise the hook and target gates, sharing, row removal, and the subkey, root and list-use checks. For W25, a generated `AddReg` line follows the last `DelReg` line if the install section has no `AddReg` of its own. Further host checks cover the table's names, order and count; the two functions' results with outputs untouched; the cell's value and address (mutations: wrong status, cell 0, missing entry, swapped order each fail). The retail package, converted for 98 SE and Me, resolves all 149 imports on route B (a check against the vendor files, which are not tracked). Real card: a single reading by the maintainers' tester, logs returned; until then the card is not claimed to work.

## 6. Route C on Windows 2000, XP and Server 2003 x86

### 6.1 Imports and WMI

Host conversions for `PCI\VEN_8086&DEV_24F3&SUBSYS_00108086` with
`/WKN6` resolved all 149 imports of the vendor image on each target.
In this reading against the untracked retail package and scratch-built
x86 loaders, WKN6 served 75 on Windows 2000 and 65 on XP and Server 2003
x86. XP's x86 loader is also the Server 2003 x86 loader. The full
conversion reported
one separate dependency on Windows 2000, `wdfldr.sys!KMDF`, from WKN6's
own import directory. In `infconv_core.c`, `import_name` reports that
dependency as missing on 2000 independently of the vendor scan. The
x86 route setup checks for the pinned framework pair and its library
service before installing WKN6 (`setup_wkn6xp.nsh`). The Server 2003
conversion report left the copied loader's native imports unchecked where the
general converter profile has no entry. The loader's import audit checks
both XP and Server 2003 x86 catalogs.

The Windows 2000 export catalogs lack all four WMI consumers below.
`WkXp2Lookup` already reaches `WkSvcExports` in the 2000 build after
native lookup (`wkn6xp2.c`, `wdmsvc.c`, and the `wkn6` build group).
XP and Server 2003 export all four. Their x86 loader binds them to the
native kernel. The XP DDK 5.1.2600.1106 `ntddk.h` specifies the argument
lists. The prototype assertions in `src/qa/wdmsvc_wmi_alter.py` check
the argument and return types. A separate reading of an untracked
scratch x86 object checked the decorated stdcall stack sizes.

| Name | x86 arguments | Windows 2000 route C |
|---|---:|---|
| `IoWMIOpenBlock` | 3 | Approximate. Clears the output object and returns `STATUS_WMI_GUID_NOT_FOUND` (C0000295h). |
| `IoWMIQueryAllData` | 3 | Approximate. Returns `STATUS_INVALID_HANDLE` and leaves the size and buffer untouched. |
| `IoWMISetNotificationCallback` | 3 | Approximate. Returns `STATUS_INVALID_HANDLE` and registers no callback. |
| `IoWMIExecuteMethod` | 6 | Approximate. Returns `STATUS_INVALID_HANDLE` and leaves the output size and buffer untouched. |

Windows 2000 exports the provider-side `IoWMIRegistrationControl`,
`IoWMIAllocateInstanceIds`, `IoWMISuggestInstanceName` and
`IoWMIWriteEvent` (`scripts/imports/systems/w2k-sp4/ntoskrnl.exp`).
The route passes ordinary device-object registration to the native
kernel (`registerWmi` in `wkn6xp2.c`). The provider exports supply no
documented equivalent of the XP consumer block-object interface. The
existing fallback models a missing block. In the untracked retail image,
the driver builds its two GUIDs before the `IoWMIOpenBlock` calls at
RVAs 0xDD4A7 and 0xDD4C1. At RVA 0xDD4FD it recognizes C0000295h and
takes its quiet path
(`Netwsn04.sys`, version 19.10.21.1).

### 6.2 Firmware file and memory

`NdisOpenFile`, `NdisMapFile`, `NdisUnmapFile` and `NdisCloseFile` are
all exact native forwards on route C. `sysResolveImport` in
`wkn6sys.c` accepts the file family through `sysNativeNames` and the
loader's `resolveNdis` in `wkn6load.c` looks it up in resident
`NDIS.SYS`. Initialization tracing wraps open and map with the same
arguments and outputs. In the retail-package reading, the Windows 2000
and XP conversions kept `Netwfw04.dat,,,2` in `[CopyFiles_Driver_WIN7]` and
`CopyFiles_Driver_WIN7=12` in `[DestinationDirs]`. DIRID 12 puts the
5,630,960-byte file in `%SystemRoot%\System32\Drivers`, the expected
native lookup directory for the bare name. ReactOS 0.4.16, commit
`822e8647792a2c43f033e3e00ed273d59f163c7b`,
`drivers/network/ndis/ndis/misc.c` (`NDIS_FILE_FOLDER`), shows that
same prefix in its compatible interface. Confirm the path actually
opened by native NDIS in the guest.

The Windows 2000 DDK `ndis.h` declares the file family. The XP DDK
5.1.2600.1106 `network.chm` entries `NdisOpenFile`, `NdisMapFile`,
`NdisUnmapFile` and `NdisCloseFile` describe storage obtained at open,
one mapping at a time, map at IRQL up to DISPATCH_LEVEL, and release of
the storage at close. Its open entry says that unmap can let the file
page out. It specifies neither the Windows 2000 allocator or mapping
type nor its size ceiling. ReactOS reads the full file into nonpaged
pool at open and map returns that buffer. That shows one implementation
of the interface. The actual Windows 2000 pool or section backing and
the ability to open and map the full firmware under memory pressure
remain unverified.

### 6.2.1 Windows 2000 memory

On Windows 2000 SP4 the Intel Wireless-AC 8260 driver asks `NdisMAllocateSharedMemory` for one 528,384-byte (516 KiB) buffer. The layer serves it with the HAL's `AllocateCommonBuffer` on a DMA adapter built from a description with `Master`, `ScatterGather` and `Dma32BitAddresses` set, so the HAL does not restrict it to the low 16 MB and the layer does not cap the size. In a 128 MB guest the HAL refuses the request every time (the layer logs "the common buffer was not allocated") and the driver retries until the start hangs; in a 256 MB guest the same request is served. The known limit is therefore that the 8260 on Windows 2000 needs at least 256 MB of RAM. Sizes between 128 MB and 256 MB are not read. There is no smaller-chunk fallback because the driver needs the buffer in one piece.

### 6.2.2 Extended configuration reads

The driver reads PCI Express extended capability headers at configuration offsets 0x144 and 0x148. On Windows XP the provider answers these with zero bytes, and the layer's emulation (record 0112, section 3.4.1) returns zeroed data; on Windows 2000 the provider already answers with four bytes. With the emulation in place, Windows XP and Windows 2000 still stop with 0xD1 (DRIVER_IRQL_NOT_LESS_OR_EQUAL) in the vendor's work item after initialization, so the extended read is not the cause of that stop; the cause is unread.

### 6.3 Other start conditions

- `NdisMAllocatePort` is a layer call. `wkn6sys.c` sends it to
  `NdisMAllocatePort` in `wkn6core.c`, which books the first free port
  from 1 through 31 and returns `NDIS_STATUS_SUCCESS` with its number.
  An exhausted bitmap returns `NDIS_STATUS_RESOURCES`. The lower NDIS
  binding sees only the default port. The route has no send, receive or
  request path for the booked ports (record 0115, section 3.2).
- In the retail-package reading, the emitted INF omitted the three
  `netvwifibus.inf` Includes and `VWiFiBus.CopyFiles`, `VWiFiBus.Services`
  and `VWiFiBus.PnPFilterRegistration` Needs. The converter reported all six
  removals as W7 for Windows 2000, XP and Server 2003.
- The untracked retail image has write-access `ZwCreateFile` calls.
  For example, RVAs 0xE987B and 0x19FC09 pass `GENERIC_WRITE` as the
  desired access.
  It also contains the hard-coded DOS-device path to
  `Intel\config\iwl_nvm.bin` on drive C (string at RVA 0x1E0BDC).
  `resolveKernel` in `wkn6load.c` and `WkXp2Lookup` in
  `wkn6xp2.c` bind `ZwCreateFile` to the native kernel export on all
  three targets. The exported routine receives the object's path and
  access flags unchanged. The native filesystem and the caller's
  arguments determine the result.

### 6.4 Tests and readings owed

Host checks cover all four names in the converter catalog, the 2000
services-table fallback, native precedence, exact failure statuses and
untouched outputs. Mutations that change the open status, remove the
callback row or point the method name at the three-argument handler fail
the checks. The last mutation fails the prototype assertion in
`src/qa/wdmsvc_wmi_alter.py`.

The route C import counts in section 6.1 come from the reading of the
untracked retail package with the rebuilt loaders. The decorated stdcall
stack sizes come from the scratch x86 object. The rebuilt x86 loader
imports passed the existing allow lists in the scratch build.

Windows 2000 needs at least 256 MB (section 6.2.1); read the band between 128 MB and 256 MB. Record the file path and length from open, the status and buffer
from map, resource use through unmap and close, and whether the miniport
starts. Read the XP x86 path as a control. During start, record the port
calls and whether the vendor's file operations succeed or affect start.

### 6.5 Section locks on the resident vendor image

WKN6 maps the x86 vendor image in nonpaged pool on Windows 2000, XP and
Server 2003. The native section routines find images through the kernel's
loaded-module list. A lookup of the private image can fault (see the NT
host's section-lock handling in `src/host/hkernel.c`).

WKN6 binds the two address locks, the handle lock and unlock, and the two
driver paging calls ahead of native lookup, for imports and run-time
lookup. For addresses in the mapped image, the locks return the supplied
address and `MmPageEntireDriver` returns the image base. Handle operations
and paging reset have no work for this resident image. Calls outside the
image use the native exports resolved before vendor entry.

The Windows 2000 DDK and XP DDK 5.1.2600.1106 `ntddk.h` declare the five
native routines with one pointer argument. The XP x86 `ntoskrnl.lib`
uses stdcall (`_Name@4`). On x86, `wdm.h` defines
`MmLockPagableCodeSection` as a macro for `MmLockPagableDataSection`,
which also serves the native code-lock path.

Host tests bind all six names on both x86 builds, exercise the two
boundaries of the mapped range and check native forwarding. The import
report classifies all six as WKN6.SYS loader on the three x86 targets.
A host test checks that detaching the table forgets the image, so its
addresses reach the kernel again. The x64 route keeps the kernel's own
section locks ([record 0121](0121-route-c-x64-carrier.md)).

### 6.6 Typed registry queries on legacy kernels

The Intel 8260 miniport reads Disable11ACForUkraine with a DIRECT table
entry and the WDK 8.1 `RTL_QUERY_REGISTRY_TYPECHECK` flag. The expected
`REG_SZ` occupies the high byte of `DefaultType`. The low 24 bits are
`REG_NONE`, so an absent value has no default. Windows 2000, and XP and
Server 2003 without the MS11-011 update (KB2393802), ignore the flag and
treat the entire field as a default type. A missing value
then makes the native query write a length, type and 512 bytes to a
`UNICODE_STRING`, overwriting the miniport's pointer table.

On route C, WKN6 binds the typed query shim before the native name on
x86 and x64, and the image's own run-time lookup of the name returns it
too (on x86 through the table's lookup, on x64 through a
`MmGetSystemRoutineAddress` of the loader's that answers this one name
and asks the system for the rest). The shim does not detect the MS11-011
update; on a kernel that has it, the shim's check replaces the kernel's. The shim forwards ordinary tables by pointer. It copies
mixed and typed tables, masks the default type, and uses a callback to
validate the raw types and bound the DIRECT writes. On Windows 98 SE and
Me, route B also uses the shim for the NTKERN routine bound through its
companion. The shared registry walk checks the same flag and masks the
default type. `RtlQueryRegistryValuesEx` still refuses these tables. Host tests
replay the absent, matching and mismatched value cases and check that
the string descriptor and its surroundings stay within bounds.

The replay uses the miniport's three-entry table with a 0x200-byte guard
after entry 0's descriptor, against a mock native query that stores a
length, type and data at a DIRECT context as the legacy kernels do. With
the value absent the guard is intact; as `REG_SZ` the descriptor is filled
within `MaximumLength`; as `REG_DWORD` the call returns
`STATUS_OBJECT_TYPE_MISMATCH`. A table without the flag reaches the native
routine as the same pointer. The replay fails with the default-type mask
removed and with typed tables passed straight to the native routine. The
same replay runs against the shared registry walk of the 98 build.

The shim's own stores follow the RtlQueryRegistryValues page:
- A DIRECT string goes into the caller's `UNICODE_STRING` within its
  `MaximumLength`, with a terminator added when the value has none; one
  that does not fit returns `STATUS_BUFFER_TOO_SMALL` and writes nothing.
  An odd trailing byte is dropped.
- DIRECT data of four bytes or fewer is stored in place. Larger data
  follows the documented sign rule. A negative first `LONG` is the
  buffer's size, and the data alone is stored. Otherwise the first `LONG`
  is the size, and the buffer takes the length, the type and the data, so
  it needs the data's size plus eight bytes.
- The table ends at the documented terminator, an entry with neither a
  routine nor a name. The copy ends with an entry cleared to zero, so a
  kernel that kept walking while a stray DIRECT or SUBKEY flag was set
  stops there instead of reading past the pool block. The copy is in
  nonpaged pool, as the documented table is.

Where the shim differs from Windows 8:
- A typed DIRECT `REG_EXPAND_SZ` value is stored unexpanded. A typed
  DIRECT `REG_MULTI_SZ` value goes whole into the one descriptor, bounded
  by its `MaximumLength`: the form without `NOEXPAND` fills one descriptor
  per string with no count the caller can give, which is the overflow the
  flag exists to stop.
- The shim reads typed entries with `NOEXPAND` so that the check sees the
  stored type. A typed entry with its own `QueryRoutine` therefore gets
  `REG_EXPAND_SZ` unexpanded and `REG_MULTI_SZ` whole, in one call.
- A typed entry with no `Name` enumerates the key and stops the query at
  the first value of another type, in the shim and in the shared walk.
  What Windows 8 does there is not documented.

Both stand-ins check the type of a stored value only. What Windows 8
does with a default whose type differs from the expected one has not
been read, and a refusal there would fail the caller's start on our
account. So when the value is absent the caller's default is applied as
given whatever its type, both in the route C shim and in the shared walk.
The shim recognises the default by its own data pointer: the 2000, XP and
2003 walks are taken to pass the caller's `DefaultData` to the callback.
That has not been read on those kernels either; a kernel that copied the
default first would see such a default refused. The Intel 8260's
defaults are all `REG_NONE` once masked, so it is not affected. A key
entry (`SUBKEY` or `TOPKEY`) with the flag loses the flag and stays a key
entry.

The host tests model the legacy walk from the same page (the terminator,
defaults, DIRECT stores, the `NOEXPAND` delivery, an unnamed entry and
`NOVALUE`). They cover strings at the exact bound and one character
short, with and without a stored terminator; both binary forms, with a
typed `REG_QWORD` read through a size of -8 and refused with a positive
size of 0 or 4; a `MULTI_SZ` stored without its final terminators; a stored value of the
default's type; the raw `REG_EXPAND_SZ` and `REG_MULTI_SZ` types; the
vendor's own routine on a typed entry; `NOVALUE`; a terminator with stray
flags; and the 98 walk's check of a typed entry without DIRECT.
`src/qa/wkn6reg_alter.py`, run by `make check`, builds 26 altered copies
of the shim, the table, the shared walk and the converter, and each must
fail its test.

## 7. NT 4.0 and Windows 95 import binding on route A

### 7.1 Import score and providers

The import counts and exit codes below come from host conversions of the
untracked x86 retail package for `PCI\VEN_8086&DEV_24F3&SUBSYS_00108086`
with `/os nt4` and `/os w95`.
Both conversions initially exited with code 1. The NT 4.0 conversion
reported the two reason callback imports below. The Windows 95 conversion
reported those two imports and `ZwDeviceIoControlFile`, down from 25
unknown names in the earlier scan. After the change, the NT 4.0
conversion exited with code 3 (options required). The score accounts
for all 149 imports at binding time. Miniport start on NT 4.0 is
unproven. Before the Windows 95 device-control binding, its conversion
exited with code 1 and reported only `ZwDeviceIoControlFile`
missing. With the 6.00 provider in the catalog, the Windows 95
retail conversion writes the INF and exits with code 3 (options
required). The score accounts for all 149 imports, with zero missing
or unchecked. The report lists `ZwDeviceIoControlFile` under the
WDM 6.00 option.

| Name | Route A disposition |
|---|---|
| `KeRegisterBugCheckReasonCallback`, `KeDeregisterBugCheckReasonCallback` | Approximate at 6.00. NT 4.0 keeps the registration and returns TRUE on valid registration and deregistration. Windows 95 returns FALSE for both calls and leaves the record untouched. Neither system calls the callback at bug check. |
| `memcpy_s`, `strcpy_s`, `strcat_s`, `strncpy_s` | Already served at 6.00 in `wdm600.c` and `hwdm600.c` using `wdmcrts.h`. The size and argument checks return EINVAL or ERANGE as appropriate; copy failure clears the destination for `memcpy_s`, and the string routines reset its first byte when applicable. |
| `sprintf_s` | Already served at 6.00. The secure buffer contract uses the kernel formatter, with limited conversions and no code-page translation (record 0086, amendment 8). |
| `EtwRegister`, `EtwWrite`, `EtwUnregister` | Already served at 6.00. A valid registration gets a handle, a write succeeds without emitting an event, and unregistration releases the handle. Windows 95 has no session controller. |
| `PcwRegister`, `PcwCreateInstance`, `PcwCloseInstance`, `PcwUnregister` | Already served at 6.00 by the registration and instance tables in `wdmpcw.h` (WDK 7.1 `wdm.h` and record 0086, amendment 8). There is no counter consumer. |
| `_chkstk`, `_aulldvrm` | Already served by the Windows 95 loader and NT host kernel tables (record 0122, section 5). |
| `ZwDeviceIoControlFile` | Native on NT 4.0. Approximate on Windows 95 at 6.00. See section 7.2. |

The WDK 7.1 `wdm.h` declares the reason callbacks as NTAPI returning
BOOLEAN. The kernel DDI references for
[registration](https://learn.microsoft.com/windows-hardware/drivers/ddi/wdm/nf-wdm-keregisterbugcheckreasoncallback)
and [deregistration](https://learn.microsoft.com/windows-hardware/drivers/ddi/wdm/nf-wdm-kederegisterbugcheckreasoncallback)
specify FALSE for a failed operation. On NT 4.0 the 6.00 host keeps
the existing NT 3.x and NT 4.0 bookkeeping. Valid registration links
the record and sets its state to inserted, and valid deregistration
unlinks it and clears the state. Both operations return TRUE when
they succeed. A driver may treat a failed registration as fatal.
There is no reason-callback dispatch at a bug check on NT 4.0, so a
registered callback never fires. The Windows 95 VMM provider has no
registration list. Its 6.00 provider resolves both imports and returns
FALSE because no registration was made. Record 0122, section 5.1,
records that the unchanged Intel 4965 driver continues after binding
this pair on both Windows 95 RTM and OSR2. The default and 1.20 profiles
lack the pair. Host checks exercise NT bookkeeping and the Windows 95
loader's bindings and level gate. The NT probe checks registration
and deregistration through the imported functions.

### 7.2 Windows 95 disposition

Windows 95 retail and OSR2 are pending the 8260 guest reading.
Route A requires every static import of an NDIS 6 miniport to bind
before the loader calls `DriverEntry`. WINWDM.386 resolves the kernel
names and uses the WKNDIS layer for NDIS names. The Windows 95
6.00 kernel table now resolves `ZwDeviceIoControlFile` so that its
import can bind.

The following are untracked readings of retail x86 `Netwsn04.sys`
19.10.21.1 (SHA-256
`f482fcbd29f1af9f133abfa925dae476c93dd4b6b5a9f23711c898ac8a970d34`).
Addresses are RVAs from preferred image base 0x400000.

- IAT slot 0x1A3120 has one executable reference, the indirect call
  at 0xE98A8. The same helper calls `ZwCreateFile` at 0xE987B
  with `GENERIC_WRITE`, `FILE_OPEN_IF` and
  `FILE_SYNCHRONOUS_IO_NONALERT` for `\Device\XboxGIP`
  (UTF-16 at 0x1C1E98). It uses the returned handle only if the
  open returns zero. The independent NVM path in section 6.3 uses
  `ZwOpenFile` at 0x18D79A. The other `ZwCreateFile` at
  0x19FC09 opens a generated log filename.
- The only code is 0x40001C40 (device type 0x4000, function 0x710,
  `METHOD_BUFFERED`, `FILE_ANY_ACCESS`). The call passes two
  channel bytes by address, input length 2, a NULL output pointer
  and output length 0. It passes a stack `IO_STATUS_BLOCK`,
  with Event, ApcRoutine and ApcContext all NULL. The helper checks
  the immediate return value and never reads the status block.
- `DriverEntry` at 0x2CF000 reaches miniport registration at
  0x219C, with `MiniportInitializeEx` at 0x5F098. The send is
  deferred to the Xbox channel-change work item
  at 0xE993B. The wireless event handler at 0x76176 reaches the
  notification helper at 0xE96D2 for event kinds 0 and 2. Its enable
  check and changed-byte comparison gate the work item, queued at
  0xE97B8. The notification can follow channel changes during
  adapter operation. The call is neither a synchronous load or
  start prerequisite nor confined to a diagnostic request.
- At 0xE98AE the helper tests for a zero return. A nonzero return
  takes the logging branch at 0xE98C2, closes the handle at 0xE98E7
  and returns its default `STATUS_UNSUCCESSFUL`. The callback tests
  that result at 0xE9981 and clears the two cached channel bytes
  on failure. The open-failure path returns the same default.
  This failure does not propagate back to miniport start.

The file table in `src/kernel/vxd_file.c` serves `IoCreateFile`,
`ZwCreateFile`, `ZwReadFile` and `ZwWriteFile` in two
domains. A system-file open stores an IFSMgr ring-0 handle and uses
the file worker for reads and writes. Those objects have no hosted
device stack. A hosted device open resolves a name in WINWDM's
namespace and sends `IRP_MJ_CREATE` to its stack. In the absence
of a hosted device for `\Device\XboxGIP`, the system-file name
translator rejects that path because it accepts drive paths under
`\??\` or `\DosDevices\` and paths under `\SystemRoot\`.
`IoBuildDeviceIoControlRequest` in `src/kernel/vxd_hio.c` can
build a buffered request given a device object. It does not resolve
a handle to a referenced file and target stack, check the control
code's access bits, or implement the handle-based completion contract
for Event, APC, the status block and buffer lifetimes. The existing
read/write path can signal an event and fill the status block, and
refuses an APC.

The vendor's `ZwCreateFile` for `\Device\XboxGIP` therefore fails on
Windows 95 and the helper skips the IOCTL. The 6.00 provider returns
`STATUS_NOT_SUPPORTED` immediately if called. It builds no IRP, uses
no handle and leaves the input and output buffers untouched. The
[device-control DDI](https://learn.microsoft.com/windows-hardware/drivers/ddi/ntifs/nf-ntifs-zwdeviceiocontrolfile)
uses the status block for completion status and bytes returned. The
[status-block DDI](https://learn.microsoft.com/windows-hardware/drivers/ddi/wdm/ns-wdm-_io_status_block)
makes the immediate error return authoritative and gives zero as the
usual `Information` value on failure. The stub writes
`STATUS_NOT_SUPPORTED` and zero when the caller supplies a status
block. The x86 `NTAPI` function takes ten arguments and removes 40
bytes from the stack on return. Host checks bind and call it through
the Windows 95 kernel lookup, check the level and module gates, and
exercise wrong status, wrong argument count and renewed refusal.

### 7.3 Firmware file and readings owed

WKNDIS6 binds the four file calls through `wkn6names.c` to WKNDIS.SYS.
WKNDIS adds `\SystemRoot\System32\Drivers\` to the bare name and
reads the whole file into one nonpaged allocation. The 5,630,960-byte
`Netwfw04.dat` is below the host's file-size limit (0x7FFFFF00).
Success at that size is unproven on NT 4.0 and Windows 95.

If allocation fails or the data pages exceed the caller's physical
address ceiling, WKNDIS returns `WKN_RESOURCES` to the miniport as
`NDIS_STATUS_RESOURCES` (0xC000009A) from `NdisOpenFile`. A short
read instead returns `NDIS_STATUS_ERROR_READING_FILE` (0xC001001C).
In either case the handle is NULL and the length is zero. A map
called with that NULL handle returns `NDIS_STATUS_FAILURE`
(0xC0000001) and a NULL buffer. On a successful open, `NdisMapFile`
returns the address of the existing copy and sets the handle's map
flag under the host lock. Another map on that handle returns
`NDIS_STATUS_ALREADY_MAPPED` and a NULL buffer until
`NdisUnmapFile` clears the flag. `NdisCloseFile` frees the copy.
In the untracked retail-package reading the NT 4.0 INF used DIRID 12
for this file. The Windows 95 INF used DIRID 10 with the
`system32\drivers` subdirectory.

With an 8260 model, read NT 4.0 and Windows 95 guests for installation,
image load and import binding, the actual firmware path and length,
allocation and map status under memory pressure, unmap and close,
and miniport start. On Windows 95 also confirm that the XboxGIP open
fails before the IOCTL.

Use the route A debug port trace from record 0112, section 3.11.1, to capture the Windows 95 miniport start.

## 8. Route C on Windows XP x64 and Server 2003 x64

### 8.1 Import score and providers

The untracked retail package reading uses `Netwsw04.sys` 19.10.21.1
and the `[Device.NTamd64.6.1]` model in `Netwsw04.inf` for
`PCI\VEN_8086&DEV_24F3&SUBSYS_00108086`. Run the console converter
with `/WKN6 /arch x64` and `/os xp` or `/os ws03`. The amd64 image
imports 133 names (69 kernel, 62 NDIS, two HAL). Both conversions emit
an INF and remove the three `netvwifibus.inf` Includes and the three
associated `VWiFiBus` Needs under W7.

The eight kernel imports present only in the x64 image are exported
natively on both targets, according to `scripts/imports/systems/xp-x64`
and `w2k3-x64` and the converter's x64 kernel catalog.

| Kernel name | Provider on both targets |
|---|---|
| `ExQueryDepthSList` | Native kernel |
| `ExpInterlockedPopEntrySList` | Native kernel |
| `ExpInterlockedPushEntrySList` | Native kernel |
| `InitializeSListHead` | Native kernel |
| `KeAcquireSpinLockRaiseToDpc` | Native kernel |
| `KeReleaseSpinLock` | Native kernel |
| `__chkstk` | Native kernel stack probe, with the size in RAX under the amd64 compiler convention |
| `strcmp` | Native kernel |

The loader uses `MmGetSystemRoutineAddress` first, then its WDM 6.00
supplement for a kernel miss (record 0121, section 4). The twelve
kernel names that bind to the supplement are `memcpy_s`, `sprintf_s`,
`strcat_s`, `strcpy_s`, `strncpy_s`, `EtwRegister`, `EtwUnregister`,
`EtwWrite`, `PcwRegister`, `PcwCreateInstance`, `PcwCloseInstance`
and `PcwUnregister`. Their existing exact and approximate contracts
are those of section 7.1 and record 0086, amendment 8. No amd64
helper is needed for the eight names above. The x86 `_chkstk` and
division helpers have their own calling conventions and providers.

The initial XP x64 catalog lacked its HAL and NDIS export lists.
Its conversion reported the following thirteen vendor imports missing.
The corresponding Server 2003 x64 catalog held all thirteen.

- HAL: `KeQueryPerformanceCounter` and `KeStallExecutionProcessor`.
- NDIS: `NdisMSleep`, `NdisOpenFile`, `NdisMapFile`, `NdisUnmapFile`,
  `NdisCloseFile`, `NdisInitializeString`, `NdisInitializeEvent`,
  `NdisSetEvent`, `NdisResetEvent`, `NdisWaitEvent` and `NdisFreeMemory`.

The shared Server 2003 and XP x64 SP2 package (KB914961) exports all
thirteen. The XP x64 catalog now includes the named exports of these
HAL and NDIS images. The regenerated converter catalog classifies
69 vendor imports as native on each target. It credits WKN6 with the
other 64 (12 kernel and 52 NDIS). Its NDIS count includes wrappers
that call native NDIS, such as `NdisFreeMemory`. The firmware file
family resolves to native NDIS.

| Target | Catalog-only exit before | Catalog-only exit after | Exit using SP2 exports before and after |
|---|---|---|---|
| XP x64 | 1 (13 vendor names missing) | 1 (no vendor names missing) | 0 |
| Server 2003 x64 | 1 (no vendor names missing) | 1 (no vendor names missing) | 0 |

The catalog-only runs also report all 125 ordinary imports of the
rebuilt WKN6.SYS as unchecked. The converter asks the target for these
ordinary imports. The host reading that supplies the SP2 export
directories through that callback covers them and reports no missing
names. The rebuilt amd64 loader passes the same 125-name allow list
against both system catalogs.
No converter refusal rule fired for the untracked retail INF.

### 8.2 Firmware file and memory

The untracked x64 conversion keeps `Netwfw04.dat,,,2` in
`[CopyFiles_Driver_WIN7_64]`, with DIRID 12 in `[DestinationDirs]`.
The untracked retail image contains the bare name `Netwfw04.dat`, and the
package file is 5,630,960 bytes. Route C passes the file family to native
`NDIS.SYS` through `sysResolveImport` and `resolveNdis`, with the
argument-preserving init wrappers for open and map when tracing.
The XP DDK file API contract and the expected drivers directory for
a bare name are described in section 6.2. Map exposes the file's
storage for one mapping at a time. Unmap releases the mapping and
close releases the file storage. The documentation gives no size
ceiling or allocator for the amd64 NDIS implementation. The firmware
bytes and the carrier consume separate storage. A successful import
score leaves open, the physical address ceiling, the map result and
the returned length to be read on the target.

### 8.3 Carrier admission and readings owed

In the untracked retail PE reading, the carrier plan and the bind
with placeholder import addresses both succeeded in host memory. The
plan has 10,019 exception entries and a 3,739,648-byte carrier image
for a 3,735,552-byte vendor image. The binder also needs a vendor-sized
temporary paged-pool image while it prepares the copy. A successful
host bind with placeholder addresses establishes layout and relocation,
with actual addresses established by native and WKN6 lookups.

`WkN6CarrierCheckCode` refused the bound image with `WKN6C_CODE`.
The first refusal is the entry beginning at RVA 0x4330, whose
`UNWIND_INFO` at RVA 0x24C2C4 has version 2. Record 0121's WKN6
path requires version 1. The translation in record 0127 is used by
the adopted WDM stub. WKN6's vendor-image path would need its own
verified use of a translated table. This finding leaves vendor
entry and firmware execution blocked on both systems.

Record 0121, section 8, examines the way out: record 0127's translator
turns all 10,019 records of the retail image into version 1 records
(untracked reading; the host frame model finds no difference at its
tested positions), and the carrier's check passes on that table. The
carrier keeps its refusal. A separate untracked retail scan of all
10,019 entries found exactly one handler-selection site, in the
function at RVA 0x1FB0A4. At the call return RVA 0x1FB185 the version
1 scan takes an epilog, whose version 2 start is RVA 0x1FB189.
[Record 0121, section 8](0121-route-c-x64-carrier.md#8-amendment-version-2-unwind-information-in-route-c)
gives the scan and the reading owed. Compare the handler, handler data
and recovered frame at both instruction addresses from the native
unwinders on XP x64 and Server 2003 x64 with the translated table
against the version-2-aware Windows 11 x64 RtlVirtualUnwind with the
retail table. XP x64 and Server 2003 x64 remain unsupported for this
driver pending that reading. The host tests of the translator and of
the carrier's refusal are tracked
(`wkunwv1_test`, `wkn6carrier_test`, `wkn6unwind_alter.py`).

After the carrier can admit the image, read installation, system
unwind lookup, vendor entry and miniport start on both SP2 guests.
When start reaches firmware, record the actual path, address ceiling,
length and status of open and map under memory pressure, then unmap
and close. Read adapter restart and removal, and association and traffic
with the native client and the RDC supplicant after a successful start.
