# The name lists of Windows 98, Me and 2000 for the NDIS 5.1 layer

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What design record 0044 rests on for what each system gives an NT-format image (its section 2), and what `scripts/check-imports.py` holds the layer's images to (its section 3.6). The original lists were read from the systems' installation media on the build host. The module-qualified Windows 98 and Me lists come from rdc-usb-windows (section 2). The lists are under `scripts/imports/systems/<system>/`, one name a line, sorted.

## 1. What was read

| System | Medium (SHA-256 of the image) | File, where in the medium | SHA-256 of the file as read |
|---|---|---|---|
| `w98fe` | Windows 98 first edition, retail (`d8cc13d94cc749bb2ea55df9e612c4fa989cc132b9873293f498760c8ddbc69b`) | `NDIS.VXD`, in `WIN98\NET9.CAB`; `NTKERN.VXD`, in `WIN98\WIN98_48.CAB` | `01167350e00b94834137b9f3ca9782603516aa8b912b6f637f5dc9d23a5f9bd6`; `2feadb0da9cca62dceb0d326e32e59c685d424f3b3488ace05f5314ea5f98f60` |
| `w98se` | Windows 98 second edition, 4.10.2222 (`c048c31e414e3fe4fec1cdbba42c62452f7df5e9f3afd62464823de4def7f584`) | `NDIS.VXD`, in `WIN98\NET9.CAB`; `NTKERN.VXD`, in `WIN98\WIN98_54.CAB` | `71c52bc6aedd76aed7b6e3d87b413689c3c711a1d896da9fa36435ba1363ff94`; `fc635ee394f3bde5823c6b900e5ca4739a3f326b8fa611beb9122a0fc54e672e` |
| `me` | Windows Me, 4.90.3000 OEM (`aa7b36e0249e3fe4f100a976a98d2e06f94635cbd6b247610001a4f37ccb67c4`) | `NDIS.VXD` and `NTKERN.VXD`, in `WIN9X\WIN_20.CAB` | `9e0f9ada90bdc93985858d14a451ab706584ffc4e6f49ba69f48c00c7a332db2`; `ab2d01dd05f9dbd3c09970c4b69702826701c166684a53b72f221ee19a66b950` |
| `w2k-rtm` | Windows 2000 Professional 5.00.2195 (`0d901b135b29826e34588e3a9facd33dbed299be38a773fe36c75a13ea2740c1`) | `I386\NDIS.SY_`, `NTOSKRNL.EX_`, `HAL.DL_`, `USBD.SY_`, expanded | `273cfc323cec064e1168209ac4a3ec17fa947c57271f39613eaca70cba764c58`, `a89254608f243574e99210afc103d0e3f272d91a1277f8e4599e47343a042769`, `ad863d1b51d6d1f67c1b8150a097d4ee26aa2ae13e14c6121bbdb1e634df1501`, `3b32bb259b8906fa2b7ce532bdbb3adc4dcaf5031975c4b0f670de468e28dcb0` |
| `w2k-sp1` | Windows 2000 Professional with SP1, 5.00.2195.1620, OEM (`eb949ee8f03eb23c311a80e59792cba79c2944d1f74fde4dec2c56f7f5fc20ba`) | the same four | `584d219dee3f720ea04573fc711e0e65d953e80efeb80c8cbcce499a85c8db18`, `d08f9404507b439ddf29311a276608dffa152bcd7b896435dfcca4dc24310f21`, `ad863d1b51d6d1f67c1b8150a097d4ee26aa2ae13e14c6121bbdb1e634df1501`, `3b32bb259b8906fa2b7ce532bdbb3adc4dcaf5031975c4b0f670de468e28dcb0` |
| `w2k-sp3` | Windows 2000 Professional with SP3, OEM (`f6d880e6447933d224061897503055f5a6345ca3507f3b9f4c7ba2f6aa6fc2a5`) | the same four | `18d3ce579432568cdcb8d8ed527ab42c7326fc6609fbcba1f3ced40f55cc4f6d`, `5ea6eeda1732c4a1ad633d6442fbbc80c5fdce9357953a0c6d85a5deed13660a`, `741ebb68013e733807bd3b63afde6f9d265f1b34f3961721051b12510d029d50`, `70424f23296c171149f4eba714b22b07edbb3cf6b30aba7034d5fbe165bcfc61` |
| `w2k-sp4` | Windows 2000 Professional with SP4 (`e3816f6e80b66ff686ead03eeafffe9daf020a5e4717b8bd4736b7c51733ba22`) | the same four | `4e530757985dfdbe62519b6127e65eb2a8d760965e2a4e142a2c21c52fee9577`, `80a8ccf2aa9dfb05408ac35d97fdb227c29f81cb329417eb1c43451f33b6271e`, `7c040e3792dbbbccab173e845da9a86bb8e753f2de07f007efba625a18be0d1a`, `45ee7c3d552e31bd21512e7c1d0190512492a8adc9ee67b4a84d4a5d8eeb8927` |

The 2000 `HAL.DLL` is the uniprocessor HAL of `HAL.DL_`; the media carry six others (`HALAACPI`, `HALACPI`, `HALAPIC`, `HALMACPI`, `HALMPS`, `HALSP`), not read. The cabinets were opened with 7-Zip; no file of a medium is tracked.

## 2. How each list was read

- **Windows 2000:** the named exports of each file's PE export directory, by a reader written for this reading and not tracked, of the form of `src/qa/check_nt_imports.py`'s `exports`. A forwarded export is listed by its name; `NDIS.SYS` has six (`NdisCompareAnsiString`, `NdisCompareUnicodeString`, `NdisEqualString`, `NdisInitAnsiString`, `NdisInitUnicodeString`, `NdisInterlockedAddLargeInterger`, to `NTOSKRNL`). Exports by ordinal only are not listed.
- **Windows 98 and Me string runs (`ndis.exp` and `ntkern.exp`).** `NDIS.VXD` and `NTKERN.VXD` are LE VxDs and have no PE export directory. Each file holds one run of names separated by NUL bytes; the list is that run, as record 0030 read Windows 95's (its section 3.7). `NDIS.VXD`'s run starts at `NdisAcquireSpinLock` (file offsets 246BCh, 26508h and 24418h on first edition, second edition and Me); four names of TCP/IP's registration that end the run on 98 (`IPAddInterface`, `IPDelInterface`, `IPRegisterARP`, `IPDeregisterARP`) are left out. `NTKERN.VXD`'s run, from `DbgBreakPoint` to `IoUnregisterPlugPlayNotification`, holds `ntoskrnl.exe` and `hal.dll` names and C run-time helpers together and is followed by the strings `ntoskrnl.exe`, `hal.dll` and `ntpnp.sys`; the four names prefixed `WMIDRV.` (the same names unprefixed are kept) and the module name `VPRINTF.VXD` are left out. A name in a run shows that the table holds it, not that the system's loader answers it; the string-run reading did not decode table order or ordinals. Section 5 records the later decoding of the Windows 98 Second Edition and Me NDIS registration arrays.
- **Windows 98 and Me module catalogs (`ntoskrnl.exp` and `hal.exp`).** These lists are projections of `docs/gap-analysis/wdm9x.csv` in rdc-usb-windows at commit `2a11a8e14abe78f5cc057148170753436e867d18`, Git blob `36904c256dd1d50307f95aa684bbff4fbd6f777f` (design record 0041, section 2). The import check uses these catalogs in preference to the inferred `ntkern.exp` list.
- **The VxD loader's calls:** each `NDIS.VXD` and `NTKERN.VXD` was scanned for `int 20h` followed by a dword of device 0027h, the VxD loader, the service taken by the order of the Windows 98 DDK's `inc/win98/VXDLDR.H` (design record 0044, section 2). The scan reads bytes; it does not read the images' fixups as `scripts/check-imports.py` does, and is single.

## 2a. To read them again

From a fresh clone, use the media in section 1 and 7-Zip for the file readings, and the cited rdc-usb-windows revision for the module catalogs.

- **Windows 2000:** `7z e <medium> I386/NDIS.SY_` (and `NTOSKRNL.EX_`, `HAL.DL_`, `USBD.SY_`), then `7z e NDIS.SY_` for the expanded `NDIS.SYS`; check its SHA-256 against section 1; then list its named exports with the tree's own reader: `python3 -I -c "import sys; sys.path.insert(0, 'src/qa'); from pathlib import Path; import check_nt_imports as c; print('\n'.join(sorted(n for n in c.exports(Path(sys.argv[1])) if not n.startswith('#'))))" NDIS.SYS`. Its output is the folder's file, but for the line endings.
- **Windows 98 and Me string runs:** `7z x` of the whole set of the medium's cabinets (`WIN98\*.CAB`, `WIN9X\*.CAB`), which are multi-volume, then for `NDIS.VXD`: find the first offset of the bytes `NdisAcquireSpinLock` followed by a NUL; from there take each string up to its NUL, skipping the NULs between strings, while the string is made only of letters, digits, `_`, `.` and `@`; the run ends at the first string that is not; leave out every string with a `.` in it and `IPAddInterface`, `IPDelInterface`, `IPRegisterARP` and `IPDeregisterARP`. For `NTKERN.VXD` the same from `DbgBreakPoint`, leaving out every string with a `.` in it. Sort and drop repeats. The procedure, not a tracked reader, is the record: the lists were first read by a reader written for this reading, and the procedure as written here, carried out again by a second one, gave all six string-run lists exactly.
- **Windows 98 and Me module catalogs:** follow the `98 FE`, `98 SE` and `ME` column selection and module filters in [the system catalog instructions](../../scripts/imports/systems/README.md).

## 3. What they hold

| System | `ndis.exp` | `ntoskrnl.exp` | `hal.exp` | `usbd.exp` | `ntkern.exp` |
|---|---|---|---|---|---|
| `w98fe` | 261 | 386 | 38 | | 394 |
| `w98se` | 277 | 400 | 39 | | 409 |
| `me` | 272 | 406 | 39 | | 415 |
| `w2k-rtm` | 310 | 1209 | 95 | 33 | |
| `w2k-sp1` | 310 | 1217 | 95 | 33 | |
| `w2k-sp3` | 312 | 1222 | 95 | 33 | |
| `w2k-sp4` | 312 | 1224 | 95 | 33 | |

Second edition's `NDIS.VXD` adds 16 names to first edition's and drops none: the three reader-writer lock names, `NdisSetProtocolFilter`, `NdisCoAssignInstanceName`, `NdisBufferLength`, `NdisGetReceivedPacket`, `NdisCompletePnPEvent`, `NdisIMAssociateMiniport`, `NdisMInitializeScatterGatherDma`, `NdisReEnumerateProtocolBindings`, `NdisMRegisterDevice`, `NdisMDeregisterDevice`, `NdisMPromoteMiniport`, `NdisMSetMiniportSecondary` and `NdisMRemoveMiniport`. Me's drops 22 of second edition's (the 18 FDDI filter names, the two ARCnet ones, `NdisIMRegisterDevice` and `NdisIMDeregisterDevice`) and adds 17, among them `NdisMSetTimer`, `NdisQueryBufferSafe` and `NdisMRegisterUnloadHandler`. 2000 SP3 adds `NdisGetVersion` and `NdisGetRoutineAddress` to RTM's and SP1's `NDIS.SYS`; SP4's is SP3's. Of the 22 names NDIS 5.1 adds (`docs/testing/wdm-120-ndis51-gap.md`, section 5), no 98 or Me list has any, and the 2000 lists those two from SP3 on. `MmGetSystemRoutineAddress` is in each 2000 `ntoskrnl.exp` and in no `ntkern.exp`.

## 4. Not read

These catalog readings used files on the build host. Whether each name resolves on a running system remains open, as do the other Windows 2000 HALs, exports by ordinal only, and the meaning of each table's order.

## 5. Windows 98 and Me registration arrays

A build-host reading of the three `NDIS.VXD` files in section 1 confirmed
their SHA-256s and decoded the name arrays referenced by the call sites
that pass `NDIS.SYS`. The direct-call scan in `vxd_export_tables.py tables`
prints no row for these three images. Use its `le_modules` and `LE` readers
instead, which apply the internal LE pointer fixups. The locations below
are object-relative hexadecimal offsets. The module operand is the
fixup on the immediate pointer to `NDIS.SYS` in the call's argument
sequence. The same sequence gives the arrays, the two equal counts and
ordinal base 1.

| System | Module operand (object:offset) | Array object | Name pointers | Ordinal indices | Address pointers | Count |
|---|---|---|---|---|---|---|
| Windows 98 First Edition | not read | 6 | 1484 | 1278 | 18A0 | 261 |
| Windows 98 Second Edition | 7:035D | 6 | 1A40 | 1814 | 1EA4 | 277 |
| Windows Me | 6:03CA | 5 | 1B98 | 1978 | 1FD8 | 272 |

For array object `k`, use `base = k * image.BASE`. For each index `i`
from 0 through count minus 1, read the name with
`image.cstr(image.dword(base + name_offset + 4*i))`. Both pointer arrays
have a fixup at each index. The little-endian 16-bit indices in each
ordinal array cover 0 through count minus 1. Sorting each name array
produced an exact match for that system's tracked `ndis.exp`. This
confirms the names from section 2 without using the string-run heuristic.

Neither table contains any of the 22 additions in
[the NDIS 5.1 inventory](wdm-120-ndis51-gap.md#5-ndis-51). Under
the original design record 0044, section 3.2, the layer supplied these 17:
`NdisAllocateFromBlockPool`, `NdisCancelSendPackets`,
`NdisCopyFromPacketToPacketSafe`, `NdisCreateBlockPool`,
`NdisDestroyBlockPool`, `NdisFreeToBlockPool`,
`NdisGeneratePartialCancelId`, `NdisGetFirstBufferFromPacketSafe`,
`NdisGetPacketCancelId`, `NdisGetRoutineAddress`,
`NdisGetSharedDataAlignment`, `NdisGetVersion`,
`NdisIMGetCurrentPacketStack`, `NdisIMNotifyPnPEvent`,
`NdisQueryPendingIOCount`, `NdisSetPacketCancelId` and
`NdisSetPacketStatus`. Question 474 adds `NdisMGetDmaAlignment` and `NdisPacketSize` to that
shared table, for 19 of the 22 additions. The routed stub also supplies
`NdisSetTimerEx` on 98 SE and Me. The Windows 2000 stub also
supplies `NdisGetPoolFromPacket`, which both 9x paths refuse. All paths leave
`NdisDeregisterTdiCallBack` unresolved.
`NdisQueryBufferSafe` is in Me's table. Both contain `NdisQueryBuffer`
and `NdisMRegisterMiniport`; registration remains with the system.

## 6. First Edition control-device interface

The First Edition array in section 5 matches all 261 names in
`scripts/imports/systems/w98fe/ndis.exp`. Using the same fixup reader
and zero-based offsets in LE object 4, `NdisInitializeWrapper` starts
at 6CD0h and stores its second argument (the driver object) at byte
zero of the returned wrapper at 6DF2h. `NdisMRegisterMiniport`
reads it back at 6AC9h and writes driver-object offset 38h at 6AD9h.
The x86 `DRIVER_OBJECT` in the Windows 2000 DDK's `ntddk.h` places
`MajorFunction[IRP_MJ_CREATE]` at that offset. The `NDIS_HANDLE` declaration in the
Windows 2000 DDK's `ndis.h` gives no public accessor for that object.

The native `NdisIMRegisterDevice` and `NdisIMDeregisterDevice` targets
are 6860h and 6910h. The former obtains a wrapper through byte 78h of
its first argument, makes a named device and links it to the driver's
control-device list. It takes six arguments and returns with
`ret 18h`. The latter removes the entry and calls the same import
used to delete a device elsewhere in the image. It takes one argument
and returns with `ret 4`. It makes no separate link deletion call.
These are observations of the retail binary from section 1. The FE
provider uses the module-qualified NTKERN name catalog for its own
device-object calls.

## 7. Native miniport unload registration

Read the retail images from section 1 using the LE object reader from
section 5 and x86 disassembly, with the Windows 98 DDK's `VXDLDR.H`
service numbers. First and Second Edition's native `NdisTerminateWrapper`
entries (LE object 4, 6ED0h and 7BA0h) each return immediately with
`ret 8`. Me's `NdisMRegisterUnloadHandler` (4:8060h) stores its second
argument at offset 1Ch of the block from the wrapper's second word.
Me's NDIS cleanup at 4:11AB0h has a guarded call through that slot
(4:11ACCh). The direct caller at 4:11287h passes zero for the guard.

The retail First and Second Edition `NDIS.VXD` images have no direct
`_PELDR_FreeModule` call in their executable objects. Their VXDLDR
service 2 call is `VXDLDR_UnloadDevice`, the VxD unload service.
`NTKERN.VXD` does have a general PE release path (First Edition
8:0652h to 8:03CEh) and a general worker at 8:740Ah that can call the
driver object's unload slot. These sites do not establish a call to
the slot for an NDIS-owned `NTMPDriver` miniport. The First Edition
miniport registration writes its CREATE dispatch at 4:6AD9h and
leaves the x86 `DRIVER_OBJECT.DriverUnload` slot at offset 34h alone.
The First Edition traffic readings in `ndis-host.md`, section 28,
observe adapter halt and reinitialization on unplug and replug.
They do not show a driver-wide unload. The layer uses the
registration-only approximation for 98 and leaves native Me in charge.

In the single QEMU reading `kmdf-9x-98fe-4`, `run2-debug.log` lines
2019 and 2020 show `LoadModule2` returning FFFFFFF7h on
`AX88179.SYS` with missing import `NdisMRegisterUnloadHandler`, after
`WKN51.VXD` selected `WKN50F.SYS` and published `ndis.sys` through
`Register_DevLoader`. The retail native catalogs lack the name on
both editions of Windows 98 and include it on Me.
