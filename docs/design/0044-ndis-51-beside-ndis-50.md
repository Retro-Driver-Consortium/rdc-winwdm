# 0044 - NDIS 5.1 miniports on Windows 98, Me and 2000, beside the systems' own NDIS

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"; (maintainers: "Yes, covers rdc-winwdm (Recommended)"), roadmap question 11), an independent review agreeing with it and with each of its questions, questions 460 to 473 (the gathered "Open questions" in `docs/roadmap.md`, including question 473 from `fragments/xp98-n51/docs/roadmap.md`), decided by the recommended option under the maintainers' standing instruction and recorded as delegated, not as the maintainers' pick (`AGENTS.md`, "How work is done"). Of its code, the binder (`src/kernel/pebind.c`) is written and host-tested; the 2000 stub is written and host-tested (`docs/testing/ndis-host.md`, section 11); the 98 and Me table is built and host-tested (section 3.3.1 and testing record `ndis-host.md`, section 13) and has had single QEMU readings on Second Edition and Me for the export-table gate, the fixture's `NdisGetVersion` import bound through the layer's table (5.0), the 5.1 registration refusal with the 5.0 fallback, and DHCP in both directions (`ndis-host.md`, sections 12 and 14). Ping through the table's own path and the miniport shutdown handler on it remain owed (section 5; `docs/testing/ndis-final-round-readings.md`, "Readings owed for 6.10-R"). Question 474 adds opt-in reporting and routing. The routed changes have host coverage and recorded Windows 98 SE and Me readings. The DOS image fallback and Windows 2000 shared-filename readings remain owed (section 5). Question 475 records the maintainer-directed First Edition supplement and its separate guest gate. An independent review agreed with the supplement design, with the follow-up findings addressed in this record and its implementation.

**Roadmap:** task 6.10 (release 1). The maintainers widened NDIS 5.1 to Windows 98 first edition and second edition, Me and 2000, beside those systems' own NDIS, by a thin layer rather than a full host (maintainers). This widens the scope `AGENTS.md` gives for these systems ("Windows 98 first edition and later carry WDM of their own and are not in the scope") for NDIS 5.1 alone; WDM 1.20 on the same systems is the work of design record 0039 (proposed, on its own branch).

## 1. What this record is

Windows 98 second edition, Me and 2000 carry NDIS 5.0, and Windows 98 first edition an NDIS between 4.0 and 5.0 (section 2): `NDIS.VXD` on 98 and Me, `NDIS.SYS` on 2000. Each loads an NDIS miniport of the NT image format itself. An NDIS 5.1 miniport, built for Windows XP, fails there in one of two ways: its registration of 5.1 characteristics is refused, which a miniport that registers 5.0 again on refusal survives, as the three Realtek images of design record 0030, section 3.4e, do; or it imports an `NDIS.SYS` name of 5.1's that the system does not export, and does not load. This record designs the layer that supplies what the system lacks, so that such a miniport loads and runs on the system's own NDIS, and says what cannot be given. Nothing of rdc-winwdm's host (`WKNDIS.SYS`, `WINWDM.386`, `WDMHOST.SYS`) runs on these systems.

## 2. What it rests on

- **The systems' names**, read from their own files on the installation media, not on a running system; each file, its cabinet, its SHA-256 and the method are in `docs/testing/ndis-51-catalogs.md`, and the lists are tracked under `scripts/imports/systems/`. Windows 2000's `NDIS.SYS`, `NTOSKRNL.EXE`, `HAL.DLL` (the uniprocessor one) and `USBD.SYS` from the RTM, SP1, SP3 and SP4 media, read from their PE export directories: `NDIS.SYS` 310 names on RTM and SP1, 312 on SP3 and SP4, the two added being `NdisGetVersion` and `NdisGetRoutineAddress`; `MmGetSystemRoutineAddress` exported by all four kernels. Windows 98's and Me's `NDIS.VXD` and `NTKERN.VXD` are LE VxDs with no export directory: the names each gives an NT-format image are inferred from the one run of name strings in each file, as record 0030 inferred Windows 95's (its section 3.7): `NDIS.VXD` 261 names on 98 first edition, 277 on second edition, 272 on Me; `NTKERN.VXD`'s run, 394 to 415 names, mixes `ntoskrnl.exe` and `hal.dll` names and C run-time helpers, and is followed in the file by the strings `ntoskrnl.exe`, `hal.dll` and `ntpnp.sys`. None of the three `NDIS.VXD` runs has any of the 22 names 5.1 adds (`docs/testing/wdm-120-ndis51-gap.md`, section 5), and no `NTKERN.VXD` run has `MmGetSystemRoutineAddress`.
- **Windows 98 First Edition's NDIS:** native 4.1. The registration array lacks the 16 names listed in the catalog record, and a single QEMU reading accepted a 5.0 characteristics block of `60h` bytes (`docs/testing/ndis-host.md`, section 15).
- **How 98 and Me bind an NT-format image's imports:** the Windows 98 DDK's `inc/win98/VXDLDR.H` (SHA-256 `a7ffaa5304b40c0ca180883b5127297d0450f6bc355a1138400df96614d38072`) declares the VxD loader's PE services, among them `_PELDR_AddExportTable (PHPEEXPORTTABLE pht, PSTR pszModuleName, ULONG cExportedFunctions, ULONG cExportedNames, ULONG ulOrdinalBase, PVOID *pExportNameList, PUSHORT pExportOrdinals, PVOID *pExportAddrs, PHLIST phetl)`, `_PELDR_GetModuleHandle (PSTR)`, `_PELDR_GetProcAddress (HPEMODULE, PVOID pFuncName, PHLIST phetl)` and `_PELDR_RemoveExportTable`, the error `PELDR_ERR_EXPORT_DUPLICATE`, and the load flag `PELDR_LOADFLAG_KEEP_INIT` "For NDIS 4.0 compatibility". A scan of the three systems' `NDIS.VXD` and `NTKERN.VXD` for `int 20h` followed by a dword of the VxD loader's device (0027h), by the service order of that header, finds in each `NDIS.VXD` one call of `_PELDR_AddExportTable`, one of `_PELDR_GetProcAddress` and one of `_PELDR_GetModuleHandle`, and in each `NTKERN.VXD` four of `_PELDR_AddExportTable`, one of `_PELDR_LoadModule2` and four of `_PELDR_RemoveExportTable`; the scan reads bytes, not the images' fixups, and is single. So `NDIS.VXD` registers its names as an export table of the PE loader and `NTKERN.VXD` loads images and registers its own tables, which is inferred to mean that an NDIS miniport's `NDIS.SYS` imports resolve through the loader's tables; how the loader orders two tables of one module name is not read.
- **Design record 0043**: the 5.1 names and their behaviour in the host; their pure parts (`src/ndis/ndis51.c`) are shared here, but nothing that rests on the host's own packets, pools or timers (section 3.2's table).
- **Design record 0039** (proposed): on 98 and Me a static VxD adds missing `ntoskrnl.exe` names by `_PELDR_AddExportTable`, each checked absent first; on 2000 a loader stub over the binder of section 3.4. The two records share the binder, and the mechanism on 98 and Me (section 3.3).
- **The WPA supplicant** (design record 0036, proposed): on these systems its door is a protocol of its own bound to the adapter through the system's NDIS, not this layer.

## 3. The design

### 3.1 The options

| | How | For | Against |
|---|---|---|---|
| (a) an export table added to the system's PE loader | a static VxD loads the layer's library and adds its 5.1 names to the loader's tables under `ndis.sys` | no install change; the miniport loads through the system as it is | on 98 and Me only (2000 has no such hook); names only, the registration staying the system's; rests on the loader taking a second table of a module (section 2) |
| (b) a loader stub | the miniport's service points at the layer's stub, which loads the miniport's image itself, binds its imports, and calls its entry with the real driver object | works on 2000; the registration translated; the 5.1 handlers given what the system lets the stub see | an install change per miniport; on 98 and Me every `NTKERN.VXD` name a miniport may import would have to be one of the stub's own imports |
| (c) the full host | `WKNDIS.SYS` and a translator, as on Windows 95 | the most of 5.1 | WINWDM is not on these systems, and the maintainers asked for a thin layer |
| (d) the miniport's import table changed to name the layer | a copy of the vendor's image patched | simple | patches a binary not this project's own (`AGENTS.md`, "Third-party material and provenance"): not allowed |

**Recommended (question 460): (a) on Windows 98 second edition and Me, (b) on Windows 2000**. First Edition uses the gated supplement in section 3.3.2 (question 475). The gate on (a) required task 6.10-R to show that 98 second edition accepts a second `ndis.sys` export table and binds an import from it. The QEMU startup probe met that gate (`docs/testing/ndis-host.md`, section 12). The layer uses the separate static loader described in section 3.3.1, and the production table and miniport import were read on both systems (testing record section 14).

### 3.2 What each name is on each system

The 22 names of 5.1 (`docs/testing/wdm-120-ndis51-gap.md`, section 5), and the names the stubs take in place of the system's. The 98 SE and Me column describes their shared supplement path. Section 3.2.1 describes the additional routed path. "Own" is code of the layer's over the system's own NDIS calls; "refused" is a name the layer does not supply, so a miniport importing it fails its load by that name; "system" is the system's own export, where it has one.

| Name | 98 SE, Me | 2000 |
|---|---|---|
| `NdisCreateBlockPool`, `NdisDestroyBlockPool`, `NdisAllocateFromBlockPool`, `NdisFreeToBlockPool` | own: `ndis51.c`'s free list, the pool's record and blocks from `NdisAllocateMemoryWithTag`, its lock an `NDIS_SPIN_LOCK` of the system's | the same |
| `NdisGeneratePartialCancelId` | own: `ndis51.c`'s byte, never 0, over `NdisInterlockedIncrement` | the same |
| `NdisSetPacketCancelId`, `NdisGetPacketCancelId` | shared: set does nothing, get answers NULL (question 462). Routed: own descriptor slots (section 3.2.1) | routed descriptor slots |
| `NdisCancelSendPackets` | shared: no binding. Routed: cancel by native protocol binding and ID (section 3.2.1) | routed cancellation |
| `NdisQueryPendingIOCount` | own: failure, as record 0043 | the same |
| `NdisIMGetCurrentPacketStack`, `NdisIMNotifyPnPEvent` | own: as record 0043 | the same |
| `NdisSetPacketStatus` | own: the out-of-band block's `Status`, by `NDIS_PACKET_PRIVATE.NdisPacketOobOffset` and `NDIS_PACKET_OOB_DATA`, which the Windows 2000 DDK's `ndis.h` gives a miniport by macro | the same |
| `NdisGetFirstBufferFromPacketSafe`, `NdisCopyFromPacketToPacketSafe` | own: record 0043's rules over the packet's documented chain (`Private.Head`, the buffers' `Next`) and the system's `NdisQueryBufferSafe` on Me; on 98, whose runs lack `NdisQueryBufferSafe`, over `NdisQueryBuffer`, so a mapping there cannot fail | own, over the system's `NdisQueryBufferSafe` |
| `NdisGetPoolFromPacket` | own: `Private.Pool`, which the Windows 2000 DDK's `ndis.h` gives in `NDIS_PACKET_PRIVATE`; that it holds the pool handle on 98 and Me as on 2000 is not read, so it is refused on 98 and Me (question 463) | own: `Private.Pool` |
| `NdisPacketSize` | own: measure a native preallocated packet pool (section 3.2.1) | the same |
| `NdisSetTimerEx` | refused: a timer of the system's `NdisMInitializeTimer` cannot be told from an ordinary one there, the layer not standing in front of that system name (question 461) | own (question 471): the stub's `NdisMInitializeTimer` calls the system's and then reads the routine of the timer's DPC, `NDIS_MINIPORT_TIMER.Dpc.DeferredRoutine` (the Windows 2000 DDK's `ndis.h` gives the structure: `KTIMER Timer`, `KDPC Dpc`, `MiniportTimerFunction`, `MiniportTimerContext`, `Miniport`, `NextTimer`), as the routine every miniport timer shares; at `NdisSetTimerEx`, a timer whose DPC has that routine is a miniport timer, its `MiniportTimerContext` written and the system's `NdisMSetTimer` called, and any other is an ordinary `NDIS_TIMER` (`KTIMER Timer`, `KDPC Dpc`), its DPC's `DeferredContext` written and the system's `NdisSetTimer` called; the sampling promise of record 0043, section 3.1, the system's DPC routine never written. That every miniport timer of 2000's NDIS shares one DPC routine is assumed, as the host's own do, and read in task 6.10-R |
| `NdisGetSharedDataAlignment` | own: 64, as WINWDM answers (record 0043) | own: the system's `KeGetRecommendedSharedDataAlignment` is not in 2000's `ntoskrnl.exp`, so 64 likewise |
| `NdisMGetDmaAlignment` | own: the legacy x86 HAL's DMA alignment requirement (question 474) | the same |
| `NdisDeregisterTdiCallBack` | refused: the transport callback is outside the miniport interface (section 3.2.1) | refused: native NDIS owns the registration and exports no deregistration |
| `NdisGetVersion` | shared: 5.0 (question 464). Routed: per-image opt-in (section 3.2.1) | per-image opt-in |
| `NdisGetRoutineAddress` | own: the layer's names only (question 465) | own: the layer's names, then the system's names the stub reaches by its own imports (section 3.4) |
| `NdisMRegisterMiniport`, `NdisMSetAttributesEx`, `NdisMRegisterAdapterShutdownHandler`, `NdisMDeregisterAdapterShutdownHandler`, `NdisMInitializeTimer` | system (no name shadowed, question 461) | own, in front of the system's (section 3.4) |

**Inline forms** (question 462): in the XP DDK's `ndis.h`, `NdisSetPacketCancelId` and `NdisGetPacketCancelId` are macros over slot 8 of the packet's extension (`NDIS_SET_PACKET_CANCEL_ID` and `NDIS_GET_PACKET_CANCEL_ID`) whatever `BINARY_COMPATIBLE` says, their function declarations being commented out there; so a miniport built with that header reaches slot 8 directly. The Windows 2000 DDK calls that slot `NdisInternalExtension1` and reserves it for NDIS. Shared and native paths therefore require that a miniport leave the slot alone. On a routed pair the XP forms address WKN51-owned descriptors (section 3.2.1).

#### 3.2.1 Per-driver NDIS 5.1 (question 474)

The opt-in target is an NDIS 5.1 answer for routed drivers, with every
translated 5.1 registration submitted to native NDIS as 5.0. The default
is 5.0. A separate 98 SE and Me adoption path must resolve the routed
driver's imports without publishing overrides of native names. Unrouted
drivers continue to use the existing native load and supplement table.
The version override, including its address from `NdisGetRoutineAddress`,
uses the same per-image setting for both the bound import and the routine
address. The shared-table path retains 5.0. Unrouted 2000 callers
see the native exports available on their service pack. RTM and SP1
lack the version query.

`HOSTCTL ndis51 version SERVICE|NNNN 0|1` writes
`WkNdis51ReportVersion` (REG_DWORD) for a driver that is already adopted.
On 2000 write it under
`HKLM\System\CurrentControlSet\Services\<service>\Parameters`. On 98 SE
and Me write it in the adopted Net instance under
`HKLM\System\CurrentControlSet\Services\Class\Net\NNNN`. The stubs read
it at driver load. The value 1 requests 5.1. Missing, malformed and zero
values select 5.0.

On 98 SE and Me the adoption stub is `WKN51R.SYS`. The Net instance
names a copy in `NTMPDriver` and `DeviceVxDs` and keeps the original
filename in `WkNdis51Image` (REG_SZ). Use a distinct stub filename per
vendor image. The class key is normalized from the relative or machine
form, each with or without its leading backslash. Unrelated service
keys are refused because they do not identify one Net instance. The
stub tries the original filename under `\SystemRoot\System` first
and falls back to the DOS device path derived from the VMM's
`Get_Config_Directory` (Windows 98 DDK `VMM.H`). This is a
`VMM_ICODE` service. WKN51.VXD keeps a resident copy from
`Device_Init` for both routed paths.

The binder takes its overrides first, then the PE loader's bound native
imports, then the local supplement. Before adoption, run
`src/installer/wkn51probe.py` on the original image. It emits a
companion named by appending `.W51.SYS` to the original filename.
The companion contains a PE import table of the image's native imports
by module and name or ordinal, and a data export for each corresponding
IAT cell. It contains no vendor code. The VxD opens the companion from
the Windows SYSTEM directory with `_PELDR_LoadModuleEx` and retains
its handle for the routed image's lifetime. The native PE loader
resolves the imports against its own registered tables, as it does for
the detectors in section 3.3. WKN51 looks up the exported cell on the
companion handle and reads the bound address; it needs no handle for
NDIS.VXD's anonymous `ndis.sys` provider. The lookup can also serve
native routine queries for names bound in that companion. Unresolved
native imports prevent the routed driver from loading. The companion
generator runs on the build machine and reports NDIS ordinal imports
before it creates a companion. It also refuses delay imports.
HOSTCTL runs later on the target, checks that the companion exists, and
reads its DOS name from `WIN32_FIND_DATAA.cAlternateFileName` with
`FindFirstFileA`, using `cFileName` when no alternate is present.
The leaf must pass the DOS 8.3 check. VXDLDR may refuse the long
filename. HOSTCTL uses the file enumeration calls also used by NT 3
Setup so the same HOSTCTL image can load on NT 3.1.
HOSTCTL stores the short `.SYS` leaf as `WkNdis51Companion` (REG_SZ)
in the same Net key before switching the binding. WKN51.VXD opens it
in SYSTEM on the stub's request. Release removes that value along with
the saved binding. A
pre-existing adoption without it still uses the long name.
The routed stub deliberately retains its E9h loader trace in release
builds, following the VxD loader's use of the port. It identifies the
Net key, resolved files, native bind and entry status during emulator
readings. It also traces up to 24 prepared native send returns, 24
miniport send returns and 24 native send completions.
The routed fixture traces control dispatch, send status,
Ethernet indication and completion, and the entry to Halt.
Keep the companion beside the matching driver revision. The
fixture and third-party images use the same path.
No existing native name is replaced. Single QEMU readings at each
version setting on 98 SE and Me confirmed the registry argument,
short-name companion load and native bindings
(`docs/testing/ndis-host.md`, section 22). The DOS fallback for
opening the original image was covered on the host and still needs
a guest reading.

- `NdisMGetDmaAlignment` uses the legacy x86 DMA alignment requirement.
  The Me and Windows 2000 DDK `ndis.h` headers define the predecessor
  `NdisGetCacheFillSize` in terms of `HalGetDmaAlignmentRequirement`.
  The Windows 2000 DDK `ntddk.h` defines that macro as 1 on x86. This is
  the system requirement. Device-specific constraints remain the
  miniport's responsibility. The expected guest reading of
  `NdisMGetDmaAlignment` is 1 on all three x86 hosts.
- `NdisPacketSize` measures three descriptors in a fresh native packet
  pool with no overflow descriptors. The NDIS documentation for
  `NdisAllocatePacketPoolEx` describes the preallocated block of storage.
  The XP DDK's `ndis.h` declares the size query with one `UINT` argument.
  Report the equal spacing between the three allocation addresses when
  their documented out-of-band offsets agree and the spacing can hold
  the reserve and out-of-band block. An allocation failure or an
  unrecognized layout returns zero. Free each descriptor and the pool
  before returning. Guest readings must confirm the layout on each host.
- The XP DDK's `ndis.h` declares `NdisCancelSendPackets` with a
  protocol binding handle and declares the miniport's cancel handler in
  the 5.1 characteristics. For a routed pair, the sender allocates a
  native send packet, chains its buffers, and calls `WkN51PrepareSend`
  with the binding and native descriptor. Keep protocol-reserved storage and buffer-chain changes on the native
  descriptor. The protocol shadow is only a send/cancel handle and has
  no variable protocol reserve. It holds the original ID in the XP slot. Submit the shadow through the
  routed `NdisSend`. Protocol-side `NdisSendPackets` does not arm
  prepared shadows and is outside the routed contract. Native
  `NdisSend` can dispatch through the miniport's `SendPacketsHandler`.
  The batch bridge checks each descriptor against the global shadow
  list under its lock, so its lookup cost grows with batch size and
  outstanding shadows. If allocation of the translation array fails,
  the bridge returns `NDIS_STATUS_RESOURCES` in the native packet status
  for a serialized miniport, or completes the native packet with that
  same status for a deserialized miniport. A queued, canceled shadow
  still completes with `NDIS_STATUS_REQUEST_ABORTED` in either model.
  The deserialized completion releases the shadow's native ownership
  before the callback so the protocol can resubmit a resource-refused
  send. The fixture uses single submissions. Native NDIS takes the
  original descriptor and buffers. The miniport sees a separate shadow
  with a unique opaque token in the XP slot. The miniport returns pending
  sends through the routed `NdisMSendComplete` thunk or its address from
  the routine lookup. The native callback receives its original descriptor. The
  protocol releases the shadow with `WkN51ReleaseSend` after synchronous
  completion or in its native send-complete callback. Both sides of
  this opt-in path use the routed send and completion entry points.
  The DDK's inline completion macro calls native NDIS directly and
  requires a native descriptor.
- The cancel lookup matches the native binding and the protocol's ID.
  Before native dispatch the wrapper marks a matching send and returns
  the abort when native NDIS dispatches it. A send entering the
  miniport finishes entering before its cancel callback is called.
  A miniport-owned send is canceled by its opaque token, so the
  callback can complete it without touching a send with the same
  protocol ID on another binding. The wrapper calls the miniport once per
  matching packet, passing that packet's opaque token. A recipient
  that requires the original protocol ID, including a single callback
  for that ID, is outside the supported pairing. A pending native send holds a reference until
  completion, even after the sender releases its shadow reference.
  A synchronous resource refusal allows the same shadow to be resubmitted
  with its current cancel ID. Canceled sends complete with
  `NDIS_STATUS_REQUEST_ABORTED` (`C001000Ch` in the XP DDK's `ndis.h`).
  WKWLTEST opens two native bindings to the routed adapter, queues two
  A:X sends and one each of A:Y and B:X, cancels A:X, and logs each
  native protocol completion. Windows 98 SE and Me rejected the fixture's
  NDIS 3.0 protocol registration with `NDIS_STATUS_BAD_VERSION`.
  The fixture tries native 5.0 on that status, with the full 5.0
  characteristics block from the Windows 2000 and Me DDK `ndis.h`.
  The host test checks both characteristic sizes and limits the retry
  to the version refusal. Each probe event wait allows five
  seconds. On timeout the control request fails, leaving in-flight
  opens, sends and closes in fixture-owned storage until native NDIS
  completes them. A later run reaps them before opening new bindings.
  Unload waits for outstanding callbacks to avoid discarding their code.
  A close failure retains the protocol and never reuses the binding
  handle. See [NdisWaitEvent](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ndis/nf-ndis-ndiswaitevent)
  and [NdisCloseAdapter](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ndis/nf-ndis-ndiscloseadapter).
  To bind the fixture, the Me and 2000 DDK
  layouts both place `NDIS_MINIPORT_BLOCK.MiniportName` at byte 16 on
  x86. Use of that private name is confined to WKWLTEST. The related
  9x 5.0 registration reaches native OpenAdapter, which returns
  C0010006h for the wide name. The two native exports use the name
  buffer as a NUL-terminated byte string (testing record, section 22).
  After that refusal the fixture extracts the four-digit adapter
  instance from the wide `\Device\NNNN` name and retries with the
  counted byte name `NNNN` used by native NDIS. It keeps the descriptor
  and buffer through pending completion. Other open failures propagate
  unchanged. This QA retry accepts exactly four decimal digits, the
  Net instance format observed on both guests in section 22.
  The Me target header's identity is in [the reference catalog](../references/README.md#ndis-roadmap-tasks-62-to-69).
- `NdisGetPoolFromPacket` is available through the Windows 2000
  stub. The shared and routed 98 SE and Me paths both refuse it.
  The corresponding native pool field remains unread on those hosts.
  Routed 98 SE and Me drivers must import `ndis.sys` functions by name.
  The companion generator and routed resolver reject NDIS ordinal
  imports because they cannot apply the name-based overrides and
  refusals to those imports. Ordinals from other modules can still bind
  through the companion.
- The shared Me library uses `NdisQueryBufferSafe`. The routed stub
  shared by 98 SE and Me uses the legacy `NdisQueryBuffer` on both
  systems. Its safe packet helpers cannot report a failed mapping on
  either host. The native companion only supplies imports of the
  miniport image, so it cannot supply an optional mapper on demand.
- The requested gap list includes `NdisDeregisterTdiCallBack(void)`, declared
  by WDK 7.1's `inc/ddk/ndis.h` and exported by its XP import library.
  The original XP DDK's import library lacks it. The corresponding
  `NdisRegisterTdiCallBack` takes a TDI registration callback and TDI
  PnP handler. It is a transport-wide registration, with no miniport,
  adapter or protocol binding handle. All four 2000 native catalogs
  export registration and none exports deregistration. Both 9x
  catalogs lack the pair, so a driver importing registration also fails
  to load on 98 SE and Me. WKN51 registers no TDI handler and cannot
  revoke a system-owned transport registration. Its scope is the
  NDIS miniport and the associated send binding, so the resolver
  refuses the deregistration name on all three hosts. A driver built with
  WDK 7.1 that imports it fails to load. See the DDK
  readings in [the NDIS 5.1 gap](../testing/wdm-120-ndis51-gap.md),
  section 5, and the six `scripts/imports/systems/*/ndis.exp` catalogs.
- The routed 98 SE and Me timer path uses `NdisSetTimer` for both
  timer types, as the Me and XP DDKs' `NdisMSetTimer` macros do.
- Surprise removal and power profile changes are the two documented
  events in the requested 5.1 miniport callback. The stub delivers
  those events. Orderly query, cancel and remove values are never
  delivered to the 5.1 miniport handler. Surprise removal drains calls
  and retires sends even if the miniport has not opted into the event.
  The removal reference keeps each retired send's shadow recognizable
  until native NDIS halts the adapter, or until stub unload if it never
  halts. A queued send accepted by native NDIS but never dispatched to
  a miniport has no adapter handle. Adapter removal cannot identify it,
  so any such send still outstanding at unload is purged there.
  [NDIS 5.1 MiniportPnPEventNotify reference](https://learn.microsoft.com/en-us/previous-versions/windows/hardware/network/ff550487%28v%3Dvs.85%29).
- The Windows 2000 DDK's `ntddk.h` and driver reference document
  `\Callback\PowerState` and `PO_CB_AC_STATUS`. The routed stub
  opens the system callback if it exists and delivers AC and battery
  transitions to live adapters at PASSIVE_LEVEL using a work item.
  On 98 SE and Me, the VxD registers with VPOWERD and samples the AC
  line on `PF_POWER_STATUS_CHANGE` (7). The Windows 98 SE DDK's
  `VMM.INC` and `VPOWERD.INC` give device 0026h and the zero-based
  service ordinals 0Ah (register) and 0Ch (Win32 status query).
  The XP DDK's Me-target `vpowerd.h` declares the callback as
  `POWERRET (__cdecl *)(POWERFUNC, DWORD)` with EBX, ESI, EDI and EBP
  preserved and gives `PHPL_UNKNOWN` (80000000h) and the online,
  offline and unknown AC values. Member hashes and kit sources are
  in [the reference catalog](../references/README.md#ndis-roadmap-tasks-62-to-69). An unknown status keeps the
  prior profile. The shared library hands status changes to its
  subscribed routed stubs, which use the same passive worker as
  Windows 2000. Live notification delivery remains a guest reading.
- Microsoft's [removal IRP sequence](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/understanding-when-remove-irps-are-issued)
  documents that 98/Me WDM sends an unannounced REMOVE_DEVICE instead
  of a SURPRISE_REMOVAL IRP. Where NDIS installs a PnP dispatch entry,
  the 9x stub treats a remove without a preceding query or stop as
  unexpected. The fallback uses NDIS.VXD's registered miniport halt
  callback. For a live SURPRISE_REMOVE_OK adapter with no observed
  orderly transition, it gives the surprise event immediately before
  calling the miniport's halt. A halt that NDIS does not accompany
  with an orderly indication is ambiguous and can yield the same
  event even on an orderly stop. Guest readings on both systems must
  check unplug and orderly halt separately, and determine which path
  is taken. The earlier 2000 guest reading covers the initial profile
  and surprise IRP (section 5).

Host tests must read the setting on and off for routed drivers, retain
the native answer for unrouted drivers, inspect the translated block,
and exercise cancellation, timers and events with fake native NDIS.
Guest readings must exercise the same version matrix, traffic, removal,
and cancellation through the adopted path on all three systems.

### 3.3 Windows 98 and Me: the names added to `ndis.sys`

- **Windows 98 First Edition:** see section 3.3.2 and question 475.
- **The parts:** `WKN51L.SYS`, a PE kernel library of the NT image format exporting section 3.2's names and importing only names common to Windows 98 Second Edition and Me, and `WKN51.VXD`, a separate static instance of the table loader of design record 0039. Its table entry names `ndis.sys`, `WKN51L.SYS`, the library's initializer and section 3.2's names. The Me build of the library, `WKN51M.SYS`, also imports `NdisQueryBufferSafe`; its import list is held to Me. The VxD picks that build only when a native detector binds that export.
- **The window:** see section 3.3.1.
- **The table:** the VxD loads the library by the lifecycle contract of record 0039, section 3.5 (`_PELDR_LoadModuleEx` with `PELDR_LOADFLAG_KEEP_INIT`, then the entry's initializer called), so that the library's own imports are bound by the system's loader against the system's tables; takes each export's address by `_PELDR_GetProcAddress` on the library's handle; and keeps only the names the system lacks, found as record 0039, section 3.6, finds its own: a detector image importing the name from `ndis.sys` is loaded by `_PELDR_LoadModule`, and a load that fails to bind it means the name is absent. Record 0039's probe readings on 98 first and second edition and Me (single emulator readings of that lane) showed why: `_PELDR_GetModuleHandle` answers no handle for `ntoskrnl.exe`, `hal.dll` or `ndis.sys` at either point read, so a lookup by handle cannot show absence; `_PELDR_AddExportTable` takes a table under a module that already has one, a duplicate name included, and the table registered last wins, so a name the system has would be shadowed; an image importing the added names binds to them and calls them, and after `_PELDR_RemoveExportTable` the system's names bind again at their old addresses. Where a detector cannot be loaded, nothing is added: the layer is not set up, logged, and the system is as it was (question 461). It then calls `_PELDR_AddExportTable` with the module name `ndis.sys`, the kept names in ascending order, ordinals 0 to n-1 from base 1, their addresses, and a NULL list; the arrays and the strings are in the VxD's locked data, kept for the life of the system. A failure (`PELDR_ERR_EXPORT_DUPLICATE` among others) is handled by record 0039's rollback (its section 3.5): the tables already registered are taken out by `_PELDR_RemoveExportTable`, the library freed by `_PELDR_FreeModule` unless a removal failed, when the library is kept so that no registered address points at freed code, and the failure logged; the VxD's initialization still succeeds, so that a failure of the layer never stops the system's start.
- **Registration:** the system's. A 5.1 registration is refused by `NDIS.VXD`, and a miniport that registers 5.0 on refusal runs as a 5.0 miniport with 5.1's names; one that does not is not served.

#### 3.3.1 Startup order on Windows 98 Second Edition and Me

Use a separate static VxD descriptor at order `54002001h` (question
473). At that order both native providers answer imports. The QEMU
PCnet readings put the test table registration before the adapter's
initialization on both systems (testing record `ndis-host.md`, section
12). The earlier WDM descriptor still runs before CONFIGMG. The later
descriptor uses the same table loader. The system's miniport files,
import descriptors, and miniport registration remain the system's own.

The runtime gate is a detector for `NdisMRegisterDevice`, which both
systems publish and First Edition lacks. Once it binds, a second
detector selects the Me build if `NdisQueryBufferSafe` binds, or the
common build on an undefined-import answer. The VxD checks all the
table's detectors before registering it. A detector error other than
undefined import leaves the whole table out. Startup diagnostics identify
the gate or detector that stopped setup, a module the PE loader could
not release, and the library selected when detection succeeds. A name
that already binds is excluded. The library's routine lookup answers
only the names actually registered by this table.

The optional desktop NDIS component records ownership before copying the
static VxD, its libraries and detectors into the system folder. Setup
checks each copy and writes the static VxD registration after all copies
succeed. A matching registration and ownership mark identify an existing
installation. Setup can finish a marked installation with no registration,
replacing any incomplete copies there. It leaves an unmarked folder or a
foreign registration alone. Removal uses the mark and checks the registered
path when present, so an interrupted copy can also be removed. The
system's usual miniport installation suffices for this path. HOSTCTL's
service adoption applies to the Windows 2000 stubs.

#### 3.3.2 Windows 98 First Edition supplement

The same late static loader selects `WKN50F.SYS` when the native
`NdisMRegisterMiniport` and `NdisIMRegisterDevice` detectors bind and
the native `NdisMRegisterDevice` and `NdisQueryBufferSafe` detectors
answer absent. Unknown answers stop setup of the table. Detect each
candidate export before publishing, using the same rollback as the
Second Edition table. Log the native export whose detector failed or whose presence or
absence declines the table. Refuse the table if the native deregistration
entry is present, since it cannot consume the supplement's handles.
Use ordinal base 1000h for the supplement, above the native array's
ordinals 1 through 261. The First Edition table supplies `NdisBufferLength`
(the byte count reported by the system's `NdisQueryBuffer`), `NdisGetVersion` (00050000h to callers of the
supplement), and the control-device register and deregister pair. It also supplies
the common library's NDIS 5.1 names. Their shared buffer routines use the
system's `NdisQueryBuffer` for lengths, `NdisQueryBuffer` or Me's
`NdisQueryBufferSafe` for addresses, and the DDK's `NdisGetNextBuffer`
accessor for chain traversal.
Its routine lookup answers only the names actually published by the
First Edition table. Native NDIS takes the unchanged 5.0 registration
and owns adapters and traffic.

The other 13 names in the Second Edition delta remain unresolved:
`NdisInitializeReadWriteLock`, `NdisAcquireReadWriteLock`,
`NdisReleaseReadWriteLock`, `NdisSetProtocolFilter`,
`NdisCoAssignInstanceName`, `NdisGetReceivedPacket`,
`NdisCompletePnPEvent`, `NdisIMAssociateMiniport`,
`NdisMInitializeScatterGatherDma`, `NdisReEnumerateProtocolBindings`,
`NdisMPromoteMiniport`, `NdisMSetMiniportSecondary` and
`NdisMRemoveMiniport`. These require native synchronization, DMA,
binding or adapter semantics outside this connectionless subset.
First Edition supports only miniports that import none of these names.
A driver that imports any of them fails to bind. The First Edition
table has no routed adoption or 5.1 registration.

Control registration runs at PASSIVE_LEVEL after the miniport's native
registration, such as from MiniportInitialize. A call from DriverEntry
before NdisMRegisterMiniport is unsupported. Refuse a driver object
without a native CREATE entry. The retail registration writes that slot
(see the catalog record, section 6).
The First Edition wrapper points at its driver object
in its first word, as read in the catalog record. The DDK has no public
wrapper-to-driver accessor. Use that one field so that the provider
can make a standalone named network device and symbolic link through
First Edition NTKERN's `IoCreateDevice` and `IoCreateSymbolicLink`.
The native intermediate-driver pair expects a different handle, and
its deregistration leaves the symbolic link to its caller. Use no
native NDIS dispatch layout or miniport block fields.

For a driver's control devices, preserve its native dispatch entries
and use the supplied dispatch table only for the provider's own device
objects. Leave power and Plug and Play entries to native NDIS. Serialize
registration and deregistration, and protect dispatch lookup at
DISPATCH_LEVEL. If link creation fails, restore the native entries
when the last control device is removed and delete the device. Clear
the initializing flag after publishing all dispatch state and making
the link. As in the NDIS DDK contract, close control handles and drain
their requests before deregistering, including on driver-entry failure or unload. Dispatch relies on the I/O
manager's live device object for native forwarding and on the caller's
drain before control deregistration. Remove the link then the device,
restoring dispatch and the unload entry when the driver's last control
device goes away. Install a control cleanup unload entry while controls
remain, including when the saved entry is NULL. Call the saved routine
when present with dispatch still installed so native
teardown can deregister its controls. Refuse new registrations while
unloading. After the native routine returns, remove any surviving links
and devices and restore the saved entries before returning. Retry link
removal during unload if explicit deregistration previously failed.
Unload always removes the device and the hooks, even if a link deletion
fails. The drain requirement applies to all control dispatch callbacks.

Setup uses the existing owned static-loader registration and rollback
with an edition-specific payload. Setup offers the First Edition 5.0
choice following the readings in section 28 of the NDIS host record.
The NDIS51 gate for routed WKN51 applies to Second Edition, Me and 2000.
Its availability and follow-up guest readings are described in record
0006.

### 3.4 Windows 2000: the loader stub

- **The part:** `WKN51.SYS`, a kernel driver of the NT image format that the system loads as the miniport's service, importing only names of 2000 RTM's `NDIS.SYS`, `NTOSKRNL.EXE` and `HAL.DLL`; and `WKN51U.SYS`, the same stub built with a resolver of `usbd.sys` too, so importing every name of 2000 RTM's `USBD.SYS` list besides. A miniport whose image imports `usbd.sys` is adopted under `WKN51U.SYS`, any other under `WKN51.SYS` (question 466), so a miniport that imports no USB service does not make `USBD.SYS` a dependency; for one that does, the system's loader loads `USBD.SYS`, which every 2000 install carries in `System32\Drivers` (its media's `I386\USBD.SY_`), as an export driver of the stub, and a stub whose `USBD.SYS` is not there is not loaded, the system logging it as for any image; that the loader loads it so is assumed, and read in task 6.10-R.
- **The load:** `DriverEntry` reads `WkNdis51Image`, reads the file whole into non-paged pool (`ZwCreateFile`, `ZwQueryInformationFile`, `ZwReadFile`), and gives it to the binder (section 3.5), the resolvers in the order design record 0039 also takes: first an override list, the stub's own names that stand in front of the system's (`NdisMRegisterMiniport`, `NdisMSetAttributesEx`, the shutdown handler pair, `NdisMInitializeTimer`, and `NdisGetVersion` and `NdisGetRoutineAddress`, which 2000 SP3 and SP4 export); then the system's own names: for `ndis.sys` a table the build generates from 2000 RTM's `ndis.exp`, each entry a name and the address the system's loader bound to the stub's own import of it, so that the loader, not the stub, follows the six forwarders 2000's `NDIS.SYS` exports, and for `usbd.sys` `WKN51U.SYS`'s table; for `ntoskrnl.exe` and `hal.dll`, `MmGetSystemRoutineAddress`, the system's routine, which searches those two modules; then the supplement, the layer's 5.1 names of section 3.2; and nothing else, so an import of any other module, or a name no resolver answers, fails the load, logged by module and name, `DriverEntry` answering `STATUS_DRIVER_UNABLE_TO_LOAD`. No module's headers are searched for in memory. Then it calls the image's entry with the driver object and registry path it was given and answers what that answers; on failure the image is freed. The unload (question 467), the rule record 0039 takes: after the image's entry returns, the stub keeps the driver object's unload routine (NDIS's, for a miniport) and puts its own in its place; at an unload it calls the kept routine, then frees the image ; NDIS calls a miniport's unload only once its adapters are halted, so no code of the image runs after.
- **Registration** (question 468): the stub's `NdisMRegisterMiniport` takes 5.0 and 5.1 characteristics as record 0030, question 360, does, keeps a 5.1 miniport's three handlers, and registers 5.0 characteristics with the system: for each handler of the 5.0 part the miniport gave, the stub's own in its slot, calling the miniport's (the admission below); each slot the miniport left NULL left NULL, so that the system sees the interfaces the miniport has and no other (a miniport with `SendHandler` and no `SendPacketsHandler` is registered so), and the connection-oriented slots of 5.0 as the miniport gave them, unwrapped: the layer serves connectionless miniports, and one with a connection-oriented handler is refused at its registration with `NDIS_STATUS_BAD_CHARACTERISTICS` and logged. The initialize and halt are the stub's always, as below. Its `NdisMSetAttributesEx` notes the context and attributes in the adapter's entry and passes them on; its shutdown handler pair notes in the entry that the miniport registered one and passes the call on.
  - **The adapters:** a table of the stub's, under a spin lock, one entry per adapter from just before the miniport's initialize is called to its halt: the handle, the context, the functional device object (`NdisMGetDeviceProperty`), the attributes, whether the miniport registered a shutdown handler, a count of the stub's calls in progress into the miniport and of its references, and a state: initializing, live, removing, halting. An entry is found and referenced under the lock, used with the lock released, and freed only when its counts fall to 0.
  - **The initialize:** the stub's makes the entry, initializing, before it calls the miniport's, so that the calls the miniport makes from its initialize (attributes, the shutdown handler) are noted in it; on success it marks the entry live, registers a 5.1 shutdown handler with the system where the miniport registered none, and then, at `PASSIVE_LEVEL` in the initialize's thread, tells the miniport's `PnPEventNotifyHandler` `NdisDevicePnPEventPowerProfileChanged`, AC, as record 0030, section 3.4e, has it; on failure it deregisters whatever shutdown handler was registered during it and frees the entry. Several adapters of one miniport each have their entry.
  - **The admission:** each of the stub's 5.0 handlers takes the entry by its context under the lock and, while the state is live (or initializing, for the calls the initialize allows), counts itself in, calls the miniport's handler, and counts itself out, signalling the event a waiter waits on when the count falls to 0. While the state is removing, a send is failed without calling the miniport, by the form of the handler the system called: for a serialized miniport, its `SendHandler`'s wrapper returns `NDIS_STATUS_FAILURE`, and its `SendPacketsHandler`'s wrapper, which returns nothing, sets each packet's out-of-band status to `NDIS_STATUS_FAILURE`, as a serialized miniport tells the system of a packet it will not take; for a deserialized one, either wrapper completes each packet with `NdisMSendComplete` and `NDIS_STATUS_FAILURE`; the query, set and reset handlers answer `NDIS_STATUS_FAILURE`, and `CheckForHangHandler` answers `FALSE`; the miniport's timer functions, the giving back of its packets (`ReturnPacketHandler`) and `TransferDataHandler` are called as always, as beside the host's event (record 0030, section 3.4e).
  - **The halt:** the stub's marks the entry halting under the lock, waits for its counts to fall to 0, calls the miniport's halt, deregisters what it registered, and frees the entry.
  - **The surprise removal:** after the image's `DriverEntry` returns with the registration made, the stub keeps the `IRP_MJ_PNP` entry NDIS set in the driver object and puts its own in its place, only once and only when NDIS set one. At `IRP_MN_SURPRISE_REMOVAL` it finds the entry of the device, marks a live entry removing under the lock so no new traffic handler enters the miniport, and waits at `PASSIVE_LEVEL` for calls already in the miniport to return. It calls the miniport's `PnPEventNotifyHandler` with `NdisDevicePnPEventSurpriseRemoved` once if the miniport set `NDIS_ATTRIBUTE_SURPRISE_REMOVE_OK`, retires sends, drops its adapter reference, and passes the IRP to NDIS's entry, which is expected to halt the miniport. No spin lock is held across the wait or the event. Every other IRP goes to NDIS's entry unchanged. A call that the system's NDIS makes into a removing adapter is answered by the stub as above, so the miniport sees after its event what record 0030 has the host give it, nothing of its traffic. Task 6.10-R observed the surprise-removal callback on Windows 2000 RTM. When NDIS sets the entry and whether it halts the miniport after the callback remain unread.
  - **A restart:** a stop and start of the device is a halt and an initialize, each freeing or making its entry as above, the power profile told again.
  - `CancelSendPacketsHandler` is called for routed sends as in section 3.2.1.

### 3.5 The binder, shared with design record 0039

A pure unit, `src/kernel/pebind.c` with `pebind.h`, written once and host-tested: given an image's file bytes, their length and a destination of the image's size, it checks the PE32 x86 headers (machine 14Ch, the optional header's magic, sections within the file and within the image's size, the import and relocation directories within the image), copies headers and sections, the rest zero, applies the base relocations (`HIGHLOW` moved by the distance, `ABSOLUTE` skipped, any other type, or a site outside the image, failing), and walks the import descriptors, asking an array of resolvers in order for each module and name or ordinal and writing the first answer into the import address table; the first import no resolver answers fails the bind, reported by module and name. A resolver is a table of names and addresses for one module name or a callback. No export directory is read: the stub reaches the system's names by its own imports and `MmGetSystemRoutineAddress` (section 3.4).

### 3.6 The import checks against the systems

`scripts/check-imports.py` holds each image to its list as before, and a list may now name, on a line `# systems: ...`, the system catalogs under `scripts/imports/systems/` that every row of it must be in, one folder per system (`w98fe`, `w98se`, `me`, `w2k-rtm`, `w2k-sp1`, `w2k-sp3`, `w2k-sp4`). The catalogs and their modules: for 2000, `ndis.exp` for `ndis.sys`, `ntoskrnl.exp` for `ntoskrnl.exe`, `hal.exp` for `hal.dll` and `usbd.exp` for `usbd.sys`, each read from an export directory; for 98 and Me, `ndis.exp` for `ndis.sys` and `ntkern.exp` for both `ntoskrnl.exe` and `hal.dll`, each inferred from a string run (section 2), the folder's `README.md` saying so. These 98 and Me lists stand until record 0039's module-qualified lists are in (that record's section 5, step 1: `ntoskrnl.exp`, `hal.exp` and `ndis.exp` per system, built from the tables every VxD registers, the string runs counted as inferred only, with a check that `HAL.DLL!KeFlushWriteBuffer` is absent); the 98 and Me library's list is then held to those, and `ntkern.exp` goes. A row whose module has no catalog in a named system fails, so that a list cannot name a system it is not checked against. `WKN51L.SYS`'s list names Windows 98 Second Edition and Me, `WKN51.SYS`'s the four 2000 ones.

### 3.7 What cannot pass

- **98 second edition and Me:** the shared supplement leaves native registration, `NdisGetPoolFromPacket` and miniport timer classification to NDIS. The routed path is described in section 3.2.1. **98 first edition:** native 5.0 registration with the gated supplement in section 3.3.2 (question 475).
- **All routed hosts:** the stub gives an initial profile and follows AC/DC notifications where the system supplies them. The stub fails new sends given to a surprise-removed adapter. Section 3.2.1 describes the 9x halt fallback and its limits. Per-driver version reporting and the routed send boundary are in section 3.2.1.
- **All:** the 802.11 OIDs reach the miniport from whatever asks the system's NDIS; the systems' own protocols ask none, and the supplicant's protocol asks them (record 0036). No WMI mapping of 5.1's 802.11 GUIDs is given.

### 3.8 Routed lifecycle and 9x adoption

After the surprise callback, the wrapper leaves any outstanding native
completion to NDIS. The shadow carries a temporary reference through
halt to recognize and ignore a late miniport completion, without
claiming the native descriptor address. After HaltHandler returns,
the wrapper releases all native ownership and removal references for
that adapter. The sender can still release its own shadow reference. Native-owned
sends that have never reached a miniport have no adapter association.
Unload retires any of those that remain.
At unload, after the native unload returns, the wrapper also discards
unsubmitted shadows and any outstanding caller references.

On 98 Second Edition and Me, HOSTCTL adopts a four-digit Net class
instance with one native SYS image. It checks for the original image,
its generated companion, and the private stub named WK51NNNN.SYS in
SYSTEM. Setup supplies the stub template and the user stages the two
per-image copies. HOSTCTL saves the original NTMPDriver and DeviceVxDs
values and writes both routing values and WkNdis51Image. Release
restores both original values, including absence of DeviceVxDs, and
removes the adoption values. The version preference persists across release.
Each transaction rolls back writes on
failure. User steps and the persistent version setting are in
`docs/using/ndis.md`.

## 4. What changes, what stays

New: the separate static `WKN51.VXD` reusing record 0039's table loader, `WKN51L.SYS`, `WKN51M.SYS`, `WKN51R.SYS` and 22 detectors (17 original, two gates, three additions) for 98 Second Edition and Me, and their optional desktop NDIS installation path (section 3.3.1); WKN50F.SYS, its additional import detectors and First Edition Setup payload (section 3.3.2); `WKN51.SYS` and `WKN51U.SYS` for 2000; import lists for the VxD and libraries; `src/kernel/pebind.c`; the catalogs under `scripts/imports/systems/` and the check's `# systems:` line; `docs/testing/ndis-51-catalogs.md`; the per-image companion generator; the adoption and version settings in `docs/using/ndis.md` for all three systems. Unchanged: every system file, the systems' NDIS, the vendor's images and INFs, `WKNDIS.SYS` and its translators.

The routed registration uses the fixture's own registration status
output for guest readings. The stub logs registration refusals and
other load errors.

## 5. How it will be tested

- **Host tests** (`make check`): `src/qa/pebind_test.c`: images made in memory bound with resolvers in order, the first answer taken, a missing name failing with its module and name, ordinals, relocations moved by the distance, a bad relocation type, a site outside the image, a section past the file and a directory outside the image refused. The stub over a fake NDIS 5.0 and a fake driver object: 5.0 characteristics registered for a 5.1 miniport, each supplied connectionless handler wrapped, optional NULL slots preserved, initialize and halt handled as section 3.4 specifies, and a registration containing a connection-oriented handler refused; the entry made before the miniport's initialize, its attributes and a shutdown handler registered and deregistered during the initialize noted, a failed initialize leaving no entry and no registration, two adapters each with their entry; the power profile told after a successful initialize only; the 5.1 shutdown handler registered only where the miniport registered none, and deregistered at the halt; the surprise removal told before NDIS's entry for an adapter that asked it, once over two IRPs, not for one that did not, and not for a halting one; with a send handler of the miniport's already running on another processor when the surprise removal comes, the event called only after it returns, and a send, query, set, reset and hang check given meanwhile answered by the stub without entering the miniport, the sends failed by each of the three forms (a serialized `SendHandler`, a serialized `SendPacketsHandler`, a deserialized miniport's); a miniport with only `SendHandler`, one with `SendPacketsHandler`, and one with optional handlers absent, each registered with exactly its own slots; one with a connection-oriented handler refused; a halt waiting for an event in progress; a restart telling the profile again; the timer classification by the DPC's routine, an ordinary timer's deferred context and a miniport timer's context each written and the system's DPC routine left; every other IRP passed unchanged; the unload calling the kept routine before freeing the image. The 98 and Me table over a fake VxD loader: the `NdisMRegisterDevice` gate, the `NdisQueryBufferSafe` choice between the common and Me libraries, an unknown or unreleased detector leaving the table out, the kept names sorted and published, and a present name left out. Missing exports and a failed add release the library. The installer checks cover the edition gate, payload, ownership and per-copy failure branches. The names of section 3.2 over the pure tests of record 0043 and a fake system NDIS. Both 9x library builds read only published names and use their respective buffer mappers, including priority and a failed mapping on Me. `check-imports.py`'s cases gain a list naming systems: a row in every catalog passes, a row missing from one fails, a module with no catalog in a named system fails, `ntkern.exp` taken for both its modules. Altered copies of each rule show the tests catch a change.
- **Routed send and event host cases:** native single-send and batch resource retries,
  early shadow release, duplicate submission, and retirement at halt,
  surprise removal and unload. These cases also cover descriptor reuse,
  fixture open/send/close timeouts, Net adoption rollback and fake AC/DC transitions
  for two adapters, the 9x surprise event before halt, Net path
  normalization, and PE loader companion bindings for names and ordinals
  outside the fixture. The host cases cover the saved short leaf, an
  existing companion value, refusal and rollback, selection from the
  registry response including absent and malformed values, and the
  complete loader path with either form of the Windows directory.
  Altered copies cover these decisions.
- **Builds:** each image built with MSVC 6.0 (the VxD's assembly and link with the Windows 98 DDK's tools, recorded in `docs/build.md`), held to its list and its systems.
- **First Edition host tests**: `src/qa/wkn50fe_test.c` exercises registration ordering, rollback, native dispatch forwarding, explicit deregistration and unload cleanup. `src/qa/wkn51vxd_test.c` exercises the First Edition detectors, the 5.1 names the First Edition table now carries beside the control pair, and the separate ordinal base. `src/qa/wkn51vxd_alter.py` verifies that altered copies fail. Results are in `docs/testing/ndis-host.md`, section 28.
- **Guest readings** (task 6.10-R): QEMU on 98 Second Edition met the export-table gate of section 3.1. On Second Edition and Me the production table registered and a 5.1 fixture bound and called `NdisGetVersion`, registered through its 5.0 fallback and exchanged DHCP traffic (`docs/testing/ndis-host.md`, sections 12 and 14). A single QEMU reading on First Edition passed native major-5 registration (section 15 of that record). The gated provider still needs the fixture procedure in section 21 of that record (question 475). On 2000 RTM, single QEMU readings passed miniport adoption and restart, traffic, AC power profile, orderly shutdown, surprise removal, and a common nonzero DPC routine for two miniport timers. The control passed with `WKN51U.SYS` supplying the fixture's import from Windows `USBD.SYS`. See [the Windows 2000 RTM guest reading](../testing/ndis-final-round-readings.md#windows-2000-rtm-loader-stub).

- **Routed guest readings owed:** see the 98 SE and Me readings and
  open checks in `docs/testing/ndis-host.md`, section 22. On Windows
  2000, adopt two distinct services
  using the same stub filename, with different version settings.
  Start both, check that each binds its own miniport and reports its
  configured version, then halt or release one and verify the other
  still passes traffic. The stub keeps registration, adapters, image
  and version in image globals. A single-service reading leaves the
  shared-filename case open.

## 6. Questions

Questions 460 to 473, each decided by its recommended option under the maintainers' standing instruction, delegated: an export table on 98 second edition and Me behind a gate, a loader stub on 2000 (460); no system name shadowed, the layer not set up where absence cannot be shown (461); cancel ids not kept on the systems' packets, the macro forms excluded and to be read in each image named supported (462); `NdisPacketSize` refused, and `NdisGetPoolFromPacket` on 98 and Me (463, partly superseded by 474 below); `NdisGetVersion` 5.0 on 98 and Me (464); `NdisGetRoutineAddress` over the layer's names on 98 and Me (465); a miniport adopted by its service's image path and a value naming its file, under the stub built with or without `usbd.sys` by its imports (466); the binder, the resolvers in record 0039's order, and the image freed after the kept unload (467); registration translated on 2000, an adapter entry from before the initialize, each handler the miniport gave admitted, its NULL slots kept NULL, and the traffic of a removing adapter answered by the stub in the form of each handler, and the PnP entry of the miniport's driver object wrapped for the surprise removal (468); `NdisGetVersion` 5.0 under the stub, the layer not implementing all of 5.1 (469); the system catalogs tracked and held by the import check (470); `NdisSetTimerEx` on 2000 by the miniport timers' DPC routine, refused on 98 and Me (471); 98 first edition held for a native registration reading (472), since passed and followed by the gated supplement (475); a separate late static VxD with native import detectors on 98 Second Edition and Me (473, the roadmap fragment cited above).

Question 474 supersedes the earlier refusal of `NdisPacketSize` (463),
the fixed 5.0 version of routed images (464 and 469), and the timer
refusal for routed 98 SE and Me (471). The 98 SE and Me refusal of
`NdisGetPoolFromPacket` from question 463 still applies. The shared-table
restrictions and 5.0 default remain in effect. Section 3.2.1 gives the
routing and the remaining guest readings.

- **475: Which provider and control-device path does First Edition use?**
  (a) A separately built First Edition table behind the existing static
  loader, with native 5.0 miniport registration and NTKERN control-device
  services; (b) route the miniport through a translating stub and emulate
  control in that stub. **Recommended and selected: (a)**, under the
  maintainer instruction for this work. Native registration already
  passed, and First Edition's NTKERN exports the device and link
  operations. Limiting the private dependency to the wrapper's first
  word avoids using native adapter or intermediate-driver handle layouts.
  The installer availability gate still requires the guest reading.
  The maintainers then asked for NDIS 5.1 on First Edition (roadmap, note under question 580). Under (a), `WKN50F.SYS` also exports the 18 5.1 names of the common library `WKN51L.SYS` (every import of that library is in the First Edition catalogs), the legacy buffer mapper, with `NdisGetVersion` still 5.0 and the registration still native 5.0: the same split as Second Edition and Me. That the shared routines read the packet, out-of-band and MDL layouts correctly on First Edition's `NDIS.VXD` is shown only by the First Edition traffic reading. Delegated, not the maintainers' pick.

## 7. Open points

- The 98 Second Edition and Me registration arrays and the production PE import binding have been read (testing records `ndis-51-catalogs.md`, section 5, and `ndis-host.md`, sections 12 and 14). The native miniport registered as 5.0 and exchanged DHCP traffic on both systems (testing record `ndis-host.md`, section 14).
- First Edition's major-5 version and length checks were inspected offline and a native registration returned success on QEMU. The First Edition provider and fixture still need the guest reading in section 3.3.2 (testing record `ndis-host.md`, section 21).
- How the installer offers the adoption on 2000 is designed with task 7.4.
  Draft replacement for the Windows 2000 setup message's adoption
  instruction, for maintainer approval: "Install the miniport first, then
  run HOSTCTL ndis51 adopt SERVICE with the miniport's service name.
  HOSTCTL chooses the stub from the driver's imports. Adopt at most one
  service through WKN51.SYS and at most one through WKN51U.SYS."
  HOSTCTL checks the requested service. Any check across services needs
  an agreed design for adoption and release.
- Questions 475 to 479 are kept for this record.
