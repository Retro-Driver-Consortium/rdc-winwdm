# 0044 - NDIS 5.1 miniports on Windows 98, Me and 2000, beside the systems' own NDIS

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"; (maintainers: "Yes, covers rdc-winwdm (Recommended)"), roadmap question 11), an independent review agreeing with it and with each of its questions, questions 460 to 473 (the gathered "Open questions" in `docs/roadmap.md`, including question 473 from `fragments/xp98-n51/docs/roadmap.md`), decided by the recommended option under the maintainers' standing instruction and recorded as delegated, not as the maintainers' pick (`AGENTS.md`, "How work is done"). Of its code, the binder (`src/kernel/pebind.c`) is written and host-tested; the 2000 stub is written and host-tested (`docs/testing/ndis-host.md`, section 11); the 98 and Me table is built and host-tested (section 3.3.1 and testing record `ndis-host.md`, section 13) and has had single QEMU readings on Second Edition and Me for the export-table gate, the fixture's `NdisGetVersion` import bound through the layer's table (5.0), the 5.1 registration refusal with the 5.0 fallback, and DHCP in both directions (`ndis-host.md`, sections 12 and 14). Ping through the table's own path and the miniport shutdown handler on it remain owed (section 5; `docs/testing/ndis-final-round-readings.md`, "Readings owed for 6.10-R"). Question 474 adds opt-in reporting and routing. The routed changes have host coverage and recorded Windows 98 SE and Me readings. The DOS image fallback and Windows 2000 shared-filename readings remain owed (section 5). Question 475 records the maintainer-directed First Edition supplement and its separate guest gate. An independent review agreed with the supplement design, with the follow-up findings addressed in this record and its implementation. Question 718 adds the unload-handler registration
approximation for the 98 family. A guest reading of the new export is owed. Replaced by record 0172: rdc-winwdm keeps only WDM and KMDF from v1.4.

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
| `NdisSetTimerEx` | Refused by the shared layer (questions 461 and 471). The routed stub supplies it as described in section 3.2.1. | Own (question 471). The stub records the context per arm for a tracked timer. For a native timer it uses the DPC routines sampled at native miniport initialization to distinguish a miniport timer's `MiniportTimerContext` from an ordinary timer's `Dpc.DeferredContext`, then calls native `NdisSetTimer`. The Windows 2000 DDK's `ndis.h` declares both timer layouts. |
| `NdisGetSharedDataAlignment` | own: 64, as WINWDM answers (record 0043) | own: the system's `KeGetRecommendedSharedDataAlignment` is not in 2000's `ntoskrnl.exp`, so 64 likewise |
| `NdisMGetDmaAlignment` | own: the legacy x86 HAL's DMA alignment requirement (question 474) | the same |
| `NdisDeregisterTdiCallBack` | refused: the transport callback is outside the miniport interface (section 3.2.1) | refused: native NDIS owns the registration and exports no deregistration |
| `NdisGetVersion` | shared: 5.0 (question 464). Routed: kit level with a per-image override (section 3.2.1) | kit level with a per-image override |
| `NdisGetRoutineAddress` | own: the layer's names only (question 465) | own: the layer's names, then the system's names the stub reaches by its own imports (section 3.4) |
| `NdisMRegisterMiniport`, `NdisMSetAttributesEx`, `NdisMRegisterAdapterShutdownHandler`, `NdisMDeregisterAdapterShutdownHandler`, `NdisMInitializeTimer` | system (no name shadowed, question 461) | own, in front of the system's (section 3.4) |

**Inline forms** (question 462): in the XP DDK's `ndis.h`, `NdisSetPacketCancelId` and `NdisGetPacketCancelId` are macros over slot 8 of the packet's extension (`NDIS_SET_PACKET_CANCEL_ID` and `NDIS_GET_PACKET_CANCEL_ID`) whatever `BINARY_COMPATIBLE` says, their function declarations being commented out there; so a miniport built with that header reaches slot 8 directly. The Windows 2000 DDK calls that slot `NdisInternalExtension1` and reserves it for NDIS. Shared and native paths therefore require that a miniport leave the slot alone. On a routed pair the XP forms address WKN51-owned descriptors (section 3.2.1).

#### 3.2.1 Per-driver NDIS 5.1 (question 474)

Windows 98 Second Edition's shared and routed supplements supply
`NdisClGetProtocolVcContextFromTapiCallId`, `NdisMCmRequest`,
`NdisIMCancelInitializeDeviceInstance` and `NdisQueryBindInstanceName`
when native lookup confirms absence. The context parser takes counted
UTF-16 by value, accepts leading controls and spaces and one sign, and
accumulates ASCII hexadecimal digits modulo 2^32. This matches Me's
conversion for valid nonempty buffers. The supplement refuses
`Length > MaximumLength` with `NDIS_STATUS_FAILURE` (C0000001h), while Me
ignores `MaximumLength`. The supplement returns a zero context when
`Length` is zero. Me can read past the counted buffer in that case.

`NdisMCmRequest` and `NdisQueryBindInstanceName` return
`NDIS_STATUS_FAILURE` synchronously with no dispatch or allocated name.
On First and Second Edition, `NdisIMCancelInitializeDeviceInstance`
returns `NDIS_STATUS_SUCCESS` (0), as native Me does, with both arguments
untouched and no allocation. This lets passthru-style unbind proceed
without waiting indefinitely for an initialization event. The 9x
configuration path normally does not deliver `MiniportInitialize` for
the instance after cancellation. If it arrives late, the driver may see
an initialization it believed cancelled. The system's entries take
precedence. The routed fallback requires a confirmed Second Edition
provider. Adopted NT-form MDL images still cannot resolve
`NdisGetReceivedPacket`. Native-form Second Edition and Me images use
the system's definition.

Setup's NDIS 5.1 choice applies to every driver the kit routes or adopts
(maintainers: "Every driver we serve"). On 98 SE, Me and 2000, the
Reported levels page and unattended Setup write
`HKLM\System\CurrentControlSet\Control\WdmKit\Ndis51ReportVersion`
(REG_DWORD) when the optional layer is selected; on Windows 2000 Setup
hands the level to HOSTCTL, which writes it under the NDIS 5.1
transaction lock (section 3.4), and does not write it itself. The value is 1 for
5.1 and 0 for 5.0. Windows 2000 can load an adopted miniport before
the SOFTWARE hive is available, so the stubs use the SYSTEM hive on
all three systems. The NT stub logs the machine key's open status
and the value it reads.

Kit 1.2 recorded the choice differently: its Setup wrote
`WkNdis51ReportVersion` in the one recorded service and read it back
during maintenance. This Setup carries that preference forward only if
the machine value is absent: it then takes the current level from the
recorded service's `WkNdis51ReportVersion`, and after a successful write
of the machine value that per-service value is deleted, so the old
choice cannot override a new one. On 98 SE and Me Setup takes the
NDIS 5.1 transaction mutex (`WINWDM-NDIS51-Transaction`, up to 60
seconds) that HOSTCTL's `version`, `adopt` and `release` take there
before it writes anything, and holds it while it decides the level,
writes the machine value and deletes the per-service value, so that none
of them runs in between; a timeout writes nothing and fails Setup (exit
code 2). A level Setup left as it found it, which neither `/NDISLEVEL=`
nor the levels page chose (a choice equal to the level found counts as
chosen), is read again under the mutex (the machine value, else the
recorded adapter's per-service value), so that a change HOSTCTL made since
Setup started is migrated rather than lost; a value read again that cannot
be read or is not 0 or 1 releases the mutex and fails Setup (exit code 2)
before anything is written or deleted, and only absence falls through. A
chosen level is written as chosen. On Windows 2000
Setup does neither: HOSTCTL writes the machine value and deletes the
per-service value of the adopted or recorded service in one journaled
write under its transaction lock, before it enables any adapter again,
and puts both back when the write does not take place (section 3.4,
"Setup stops the miniport"). A loaded stub reads both only when it
loads, so Setup asks for a restart after every successful level
transaction there (exit 0 or 3). A delete that fails for any reason but
a missing value fails Setup (exit code 2). Removing the owned layer
deletes the machine value, with the same checks. Kit 1.2 itself is
not maintained: the kit version is 1.3, a record of another version is
refused with exit code 2 and no change (the existing refusal), so that
the new machine value is never saved beside the older stubs, which read
only the per-adapter value, or beside the older uninstaller, which
cannot remove the machine value. The user removes the older kit with its
own uninstaller first; the stale per-service value it leaves is deleted
by the next adoption (below). Kit 1.2's uninstaller also leaves
`WKN51K.SYS` in `System32\Drivers` on Windows 2000: it reads the kit's
`Ndis51K` mark after deleting the kit's record, so the mark always
reads absent. When this kit's Setup first installs the NDIS component
it would then refuse the layer, since it never places a stub over a
file already there. Setup therefore asks `HOSTCTL ndis51 oldstub` about
a `WKN51K.SYS` it finds with neither of the other two stubs; only that
kit's exact file (57344 bytes, SHA-256
e367b08b1a4ed5c85ea6860b54ba83c2aea480b4f364582cdb322e42533ccf24, the
payload of `DESKTOP\SETUP.EXE` of the tagged 1.2 release) is deleted so
that this kit's can be placed; any other file, one that cannot be read
or one that cannot be deleted is refused as before. HOSTCTL closes the
file before Setup deletes it by name; Setup's own lock keeps other kit
runs out of that interval, and a change made by another program in it
is not guarded against (recorded approximation; a staged move and check
would close it). This kit's uninstaller reads the mark before it deletes
the record.
Setup's optional adoption of a named
service on 2000 retains its existing ownership rules. Host checks cover
machine and adapter precedence, both NT and 9x key forms, and Setup's
carry-forward, version refusal and cleanup.

The stubs read the level at driver load using the same registry calls
as the per-adapter read, including on 98 SE and Me. The bound import
and the address returned by `NdisGetRoutineAddress` use the same
per-image answer. Translated 5.1 registrations are submitted to native
NDIS as 5.0. The shared 98 SE and Me supplement retains its 5.0 answer.
Unrouted drivers keep their native loader and NDIS answers. Windows
2000 RTM and SP1 lack the native version query. First Edition retains
its existing supplement and has no 5.1 choice.

`HOSTCTL ndis51 version SERVICE|NNNN 0|1` writes the explicit override
`WkNdis51ReportVersion` (REG_DWORD) for an already adopted driver. On
2000 it is under `HKLM\System\CurrentControlSet\Services\<service>\Parameters`.
On 98 SE and Me it is under
`HKLM\System\CurrentControlSet\Services\Class\Net\NNNN`.
A well-formed override of 0 or 1 wins. Otherwise the stub uses the
machine value. A missing, malformed or zero machine value selects 5.0.
Adoption alone inherits the machine choice. The override lives only
while the service is adopted: HOSTCTL release deletes it, and HOSTCTL
adopt deletes one left by an earlier kit's release, both with the same
rollback as the other adoption values.

Host checks exercise both entry points in the 2000 and 9x stubs with
machine and adapter inputs, and check Setup's writes and removal.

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
- On adopted images the timer route overrides miniport timer initialization,
  one-shot and periodic arms, and cancellation. For a deserialized adapter
  with a timer record, WKN51 keeps the per-arm context and deadline, drives
  periodic delivery with native one-shot arms, and drains the timer on halt.
  Serialized adapters and timers without a record use native storage. The
  companion leaves the routed timer names to the stub. On Windows 2000 the
  native setters retain their existing behaviour.
- On the 98 SE and Me route, every set on a timer without a record cancels
  the pending native arm before setting, including a zero-delay set.
  The `NDIS.VXD` of 98 SE returns from `NdisSetTimer` and
  `NdisMSetPeriodicTimer` while a time-out or zero-delay event is pending.
  An XP miniport that sets the same timer at zero delay and then periodically
  (the RTL8153 XP driver's link poll does this) would otherwise lose the
  period. `NdisSetTimer`, `NdisMSetTimer` and `NdisSetTimerEx` use the native
  `NdisCancelTimer` and `NdisSetTimer`. This also serves the XP DDK's
  `NdisMSetTimer` export on 98 SE, where it is absent.
  `NdisMSetPeriodicTimer` uses the native `NdisMCancelTimer` before setting
  the period, including zero. In 98 SE's `NDIS.VXD` (166,029 bytes) both
  cancels use the routine at object 1 + 4790h, which removes the pending
  event and clears the period at +24h. This lets a one-shot set replace a
  periodic set, including from the timer's own callback. The shared
  98 SE and Me layer stands in front of no system name (question 461).
  Host cases cover independent native timers, zero-period replacement,
  native context and cancellation, and context and halt rundown for
  owned timers. Guest readings of the combined timer route remain owed.
- `NdisMRegisterUnloadHandler` (Windows 2000 DDK `ndis.h`, 10368) is an
  NDIS 5.0 name that 98 first edition's and Second Edition's `NDIS.VXD`
  do not export; Me's and 2000's do. The routed stub answers it with an
  override, so the companion never asks the system for it: the stub keeps
  the routine (the last one registered; one image per stub) and, at the
  driver's unload, calls it with the driver object after the system's
  unload routine has returned, so after the adapters are halted, and before
  the image is freed, the order in which Windows XP's NDIS calls a
  miniport's unload handler. A failed image entry or a restart of the stub
  forgets it. The driver is unloaded only where the system's NDIS set an
  unload routine for it; where it set none, neither routine is called, as
  for any driver that is never unloaded. A routine that the miniport also
  put in the driver object's unload entry, replacing NDIS's, is called
  once, as the system's unload: on XP the I/O manager then calls it and
  NDIS's unload, which would call the registered routine, never runs. A
  miniport that put a different routine of its own there still has the
  registered one called after it: the stub cannot tell NDIS's routine from
  the miniport's, and no XP-era miniport known here does so. The
  stub takes the registered routine before any unload code of the driver
  runs, so a registration made while the driver unloads is dropped. On Me the
  routed stub's override is used too, beside the system's own export,
  which unrouted drivers keep. On the shared path of 98 first edition and
  Second Edition the supplement's approximation of section 3.3 answers the
  name (`WKD00027.SYS`): it keeps the routine and never calls it, since
  that path has no driver-wide unload hook. The 2000 stubs leave the name to the
  system's NDIS. Whether 98 SE's and Me's NDIS unload a routed miniport is
  a guest reading.
- The stubs answer `ntoskrnl.exe!_vsnwprintf`, which 98 SE, Me and 2000 do
  not export, from a kernel table of their own (`Wk51Kernel`) with the
  shared formatter `src/kernel/wdmfmt.h` in the Windows XP mode that
  `src/kernel/wdmrtl.c` gives the supplement's `_vsnwprintf` (testing record
  `xp-debug-print.md`), with no code page converter: the count in
  characters, no terminator when the text fills the buffer exactly, -1 with
  the buffer filled when it does not fit. On 2000 the table follows the system's lookup, so a kernel that
  exports the name keeps its own. On the routed path the companion
  generator leaves the table's names out of the companion, as it leaves the
  overrides out, so a routed image imports the name with no supplement.
- The same kernel table answers five more names an XP miniport imports
  (`src/ndis/wkn51kern.c`, host-tested by `src/qa/wkn51kern_test.c`):
  `ExFreePoolWithTag` (the pool's own free, the tag unchecked, as XP's
  free builds), `InterlockedPopEntrySList` and `InterlockedPushEntrySList`
  (the system's `ExInterlockedPopEntrySList` and `ExInterlockedPushEntrySList`
  over one lock of the stub's, on the header those keep, as the WDM
  supplement delegates them, record 0041, section 4.1), `IoReuseIrp`
  (`IoInitializeIrp` keeping the allocation flags, as `src/kernel/irp.c`)
  and `ZwQuerySystemInformation`, which answers `STATUS_INVALID_INFO_CLASS`
  with nothing written for every class (approximate,
  `docs/using/approximate-apis.md`): XP's own answer for the firmware table
  class 76 that Broadcom's `b57xp32.sys` and `k57xp32.sys` ask, a class XP
  does not have. 2000 exports all but the S-list pair, and its own names
  are bound first; 98 SE and Me lack all five. Like `_vsnwprintf` they are
  left out of the companion, so on the routed path the stub's form is used
  even where the WDM supplement also registers the name. The table also
  gives the routed-image forms record 0119 gives `WKN6R.SYS` (section 4.3,
  question 923), for the same reason: `IoWMIOpenBlock`
  (`STATUS_WMI_GUID_NOT_FOUND`, no object) and `IoWMIQueryAllData`
  (`STATUS_INVALID_HANDLE`), the answers for a block no provider has
  registered; `KeRegisterBugCheckReasonCallback` refused (FALSE) and its
  deregistration finding nothing, no kernel of these keeping a reason
  list; and the compiler helpers `_aulldvrm` and `_chkstk`
  (`src/ndis/wkn6lmath.h`, exact). Records 0109 and the supplement's
  holds on the WMI and reason-callback names stand for every image the
  stubs do not load. Names the
  supplement gives with page-table or registration work of its own stay
  the supplement's and are not in the table: `MmMapLockedPagesSpecifyCache`
  (this section's buffer form and record 0129 resolve it through an
  installed supplement), `MmGetSystemRoutineAddress` (record 0109, section
  3, ties its answers to the supplement's registrations), and the held
  contiguous pair `MmAllocateContiguousMemorySpecifyCache` and
  `MmFreeContiguousMemorySpecifyCache` (`src/installer/wkw120list.py`,
  `XP_CONTIGUOUS`).
- The kernel table also answers the four plain cancel-safe queue names
  missing from 98 SE, Me and 2000: `IoCsqInitialize`, `IoCsqInsertIrp`,
  `IoCsqRemoveIrp` and `IoCsqRemoveNextIrp`. The stubs use the XP DDK
  contract and the layouts in `src/include/wdm_csq.h`. As in
  `src/kernel/csq.c`, the driver's callbacks lock and manage the queue.
  An atomic exchange of the cancel routine gives either removal or
  cancellation ownership of the IRP. The cancel routine uses the system's
  `IoReleaseCancelSpinLock` before acquiring the driver's queue lock and
  invokes `CsqCompleteCanceledIrp` after releasing the queue lock.
  `src/qa/wkn51kern_test.c` exercises FIFO and filtered removal, context
  removal and cancellation, including an IRP cancelled before insertion.
- The routed stub's supplement adds three `ndis.sys` names that 98 SE's
  `NDIS.VXD` lacks and Me's has, each marked for Me so that the companion
  keeps Me's own cell and the system's own is bound first there:
  `NdisQueryBufferSafe` (the system's safe query where it has one, else
  `NdisQueryBuffer`, which maps nothing and cannot fail; the buffer-form
  route keeps its own), `NdisGetCurrentProcessorCounts` (as `WKNDIS.SYS`,
  record 0043, section 3.1: idle and kernel-and-user time one running
  count, `NdisGetSystemUpTime`, processor 0; approximate) and
  `NdisMQueryAdapterInstanceName` (the Net instance's `DriverDesc`, read
  with `WkNdis51Image` when the image loads, with " #2" and on for each
  later adapter of the image, as XP numbers instances of one description;
  "WKN51 adapter" where there is none or it is longer than 127
  characters; the buffer from the stub's `NdisAllocateMemoryWithTag`
  route, freed by the caller with `NdisFreeMemory`; approximate). Host
  tests: `src/qa/wkn51_test.c` (`routeSupplementNameCases`) and
  `src/qa/wkn51probe_test.py`.
- **The buffer form.** On 98 SE and Me, the routed stub classifies the
  vendor PE's imports before binding it. An image that imports
  `ndis.sys!NdisAllocateBuffer` and `ntoskrnl.exe!IoFreeMdl` without
  `ndis.sys!NdisFreeBuffer` takes the NT-form route when the translation
  providers are available. The miniport sees MDLs, and native NDIS sees
  its own buffer descriptors over the same bytes. The native
  `BINARY_COMPATIBLE` route continues to pass native buffers through.
  Windows 2000's buffers are already MDLs.

  The 98 and Me DDKs build x86 miniports with `BINARY_COMPATIBLE` set
  (`ndis.h`), with buffer access through NDIS functions. On 98 SE,
  `NdisAllocateBuffer` in `NDIS.VXD` (object 1 + 2DC0h) returns a
  14h-byte descriptor with the next buffer, virtual address, pool,
  length and signature `NBUF`. Me uses the same layout. An XP DDK
  miniport built with `BINARY_COMPATIBLE` 0 uses inline MDL access:
  `NdisQueryBufferSafe` reads `MdlFlags` and `MappedSystemVa` or calls
  `MmMapLockedPagesSpecifyCache`, `NdisAdjustBufferLength` writes
  `ByteCount` at +14h, and `NdisFreeBuffer` is `IoFreeMdl`. In an
  earlier 98 SE reading without translation, the RTL8153 XP miniport
  sent frames with the right length and zero data, then Windows
  reported a protection error. See the [original reading and import
  survey](../testing/ndis-51-buffer-form.md).

  Record [0129](0129-wkn51r-mdl-buffers.md) specifies admission,
  descriptor ownership and the classifier's limits. If the classifier
  rejects the import form or the NT-form translation cannot initialize,
  the stub traces `WKN51R: buffer ABI refused c000026c` and returns
  `STATUS_DRIVER_UNABLE_TO_LOAD` before binding or calling the vendor entry.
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

The four Second Edition names in section 3.2.1 each have a detector.
A native answer excludes the name and an unknown answer prevents table
publication. Me supplies all four natively.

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

| Additional name | Candidate providers | Native precedence |
|---|---|---|
| `NdisMRegisterUnloadHandler` (stdcall, 8 argument bytes) | `WKN51L.SYS`, `WKN51M.SYS`, `WKN50F.SYS` | `WKD00027.SYS` tests the name. Second Edition and First Edition lack it. Me's export wins. |

Question 718 records the approximation for missing native providers.
The layer registers the callback per wrapper and never calls it. The 98
NDIS path observed here halts individual adapters and reuses the driver
image. The layer has no established driver-wide unload call on that
path. It leaves the driver object's dispatch and unload entries alone.
The opaque wrapper value keys a separate nonpaged record so native
`NdisTerminateWrapper` and a failed `DriverEntry` cannot clear it.
Registration replaces the previous callback for that wrapper. Passing
a NULL callback clears it. The layer keeps the remaining records for
the lifetime of its export table and never dereferences the wrapper
or calls a retained pointer. If it cannot allocate a first record, it
returns as required by the void registration ABI.

The Windows 98 DDK's `ndis.h` defines the opaque `NDIS_HANDLE`.
Microsoft's [registration contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ndis/nf-ndis-ndismregisterunloadhandler)
takes that handle and a `PDRIVER_UNLOAD` at PASSIVE_LEVEL, after miniport
registration. See the retail offsets and guest observations in
`docs/testing/ndis-51-catalogs.md`, section 7.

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
the common library's NDIS 5.1 names and the unload registration in
section 3.3.1. On First Edition the shared buffer routines use the
system's `NdisQueryBuffer` for addresses and lengths and the DDK's
`NdisGetNextBuffer` accessor for chain traversal.
`NdisInitializeString`, which First Edition's NDIS lacks and XP-era
miniports import (23 of the surveyed Wi-Fi images), is in the table too,
its detector numbered after every earlier one so that no kit file name
moves (`src/installer/wkn51list.py`, `FE_STRING_EXPORTS`): the ANSI text
widened byte by byte into a buffer from the system's
`NdisAllocateMemoryWithTag`, which the caller frees with `NdisFreeString`;
a missing source, a refused allocation or a text that does not fit a
`UNICODE_STRING` leaves the destination empty, as the routed 98 SE form
does (`src/ndis/wkn50fe.c`; host test `src/qa/wkn50fe_test.c`).
The table also supplies `NdisQueryBufferSafe` to miniports through
`WkN50QueryBufferSafe`. The system's `NdisQueryBuffer` reads the buffer's
existing address and length and maps nothing, so the query cannot fail
and the priority is ignored. The address and length outputs are each
optional. The export reuses the already numbered Me gate detector, so
no kit file name moves (`src/installer/wkn51list.py`, `FE_EXPORTS`).
Its routine lookup answers only the names actually published by the
First Edition table. Native NDIS takes the unchanged 5.0 registration
and owns adapters and traffic.

The table also gives four names of the Second Edition delta, each
with its own detector (`WKD00029.SYS` to `WKD00032.SYS`), a native export
winning:

- **The reader-writer lock trio** (`NdisInitializeReadWriteLock`,
  `NdisAcquireReadWriteLock`, `NdisReleaseReadWriteLock`; question 1052):
  the supplement's own forms over the caller's storage, in the Windows
  2000 DDK's `NDIS_RW_LOCK` (a 16-byte prefix and 32 per-processor counts
  of 16 bytes) and `LOCK_STATE` layouts. The initializer zeroes the whole
  object, as NT's does. On First Edition's one processor the prefix's
  spin lock, its context word (the writer) and the first count (the
  readers) serve; readers nest and overlap, a writer excludes all, and
  each acquisition holds `DISPATCH_LEVEL` until its release restores the
  level its `LOCK_STATE` saved (record 0043, section 3.1; record 0128,
  section 3.6, for the same forms under the routed NDIS 6 stub). A write
  asked while the same processor holds the lock spins, as NT's does.
  The values the forms write into `LOCK_STATE` are their own; 98 Second
  Edition's native has not been read for them, and no caller reads them.
- **`NdisMSetMiniportSecondary`** (question 1054): a bundle is the
  system's binding of protocols to one primary of several adapters, and
  First Edition's NDIS, which owns the bindings, has none, so the
  supplement answers `NDIS_STATUS_NOT_SUPPORTED` (`NDIS_STATUS_FAILURE`
  for a NULL handle or a miniport named as its own primary), and the
  miniport goes on as an adapter of its own.

The implementations of `NdisMInitializeScatterGatherDma` and
`NdisMRemoveMiniport` are written and host-tested in `wkn50fe_test`.
Question 1051, option (b), keeps both imports refused on First Edition.
Publishing either name would let NT-form images that import it load and
fault because the First Edition table has no MDL translation. The global
table cannot select a row by image format (record 0129, section 2), and
First Edition has no routed NDIS 5 path.

- **`NdisMInitializeScatterGatherDma`** (question 1050): answers
  `NDIS_STATUS_NOT_SUPPORTED` (`0xC00000BB`) without reading the handle,
  as Second Edition's own `NDIS.VXD` does (record 0129, section 3).
  Providing a real list would require the NDIS send path to fill the
  per-packet information and free the list at completion.
- **`NdisMRemoveMiniport`** (question 1053): implements NT's request with what First
  Edition gives. The adapter's PDO and FDO come from the native
  `NdisMGetDeviceProperty` (a call that gives neither answers
  `NDIS_STATUS_FAILURE`); the FDO is marked failed, its driver object's
  Plug and Play entry is wrapped for the first marked device of that
  driver, and `IoInvalidateDeviceState` is called for the PDO. When
  `IRP_MN_QUERY_PNP_DEVICE_STATE` reaches a marked FDO, `PNP_DEVICE_FAILED`
  is ORed into the IRP's `Information` and its status set to success
  before the system's NDIS gets it, the DDK's rule for each driver of a
  stack. At `IRP_MN_START_DEVICE` or `IRP_MN_REMOVE_DEVICE` the mark goes
  and, with the driver's last mark, its entry is put back before the IRP
  goes on. Every other
  IRP passes untouched. The driver's unload entry is wrapped with the
  first mark, beneath the control devices' cleanup entry when that is
  there, so that either may be put back first and the driver's own entry
  runs once; at unload the wrapper drops the driver's marks, puts both
  entries back and calls the saved entry, so no mark outlives its driver
  object when the system removes the device without an IRP the wrapper
  sees (record 0128, section 3.5, saw 98 Second Edition's unplug reach
  `NDIS.VXD` that way). The call answers `NDIS_STATUS_SUCCESS` once the request
  is made, as NDIS does. Above `PASSIVE_LEVEL`, it queues the lookup,
  mark and invalidation. The queued request holds the miniport handle
  unreferenced; before the name is published, the miniport's halt must cancel
  or wait for that handle's queued request (a HaltHandler wrapper at the gated
  NdisMRegisterMiniport). Whether First Edition's NTKERN sends the query
  to a devnode of `NDIS.VXD` is unread (record 0128, section 3.5); where
  it does not, the adapter runs on as before the call. These are the only
  places the supplement writes a Plug and Play or unload entry for a
  removal, for the duration of a requested removal only.

The maintainers lifted the hold for this group
(maintainers: "start now, best effort"). First Edition supplies the four
names in section 3.2.1 and, when absent, `NdisSetProtocolFilter` with the native
`NDIS_STATUS_NOT_SUPPORTED` output, and `NdisIMAssociateMiniport` and
`NdisReEnumerateProtocolBindings` with Second Edition's no-op behavior.
`NdisGetReceivedPacket` returns NULL so a legacy receive handler can use
lookahead and transfer data. `NdisCoAssignInstanceName` returns
`NDIS_STATUS_RESOURCES` without changing the VC or output descriptor.

The `NdisCompletePnPEvent` forwarder is deferred. It requires a
qualified native VxD service 0028009Dh and a guest demonstration of
completion of a native pending event. This amendment does not change
`NdisMInitializeScatterGatherDma`, `NdisMRemoveMiniport` or
`NdisMPromoteMiniport`.

On First and Second Edition, `NdisCoGetTapiCallId` and `NdisMCmDeleteVc`
require VC ownership and lifetime that the supplement cannot establish.
`NdisGetDriverHandle` requires a proven binding layout and
`NdisMatchPdoWithPacket` requires a live native receive context. These
imports remain unresolved, as do the four full-MAC PE imports whose VxD
services use incompatible objects. The First Edition table has no
routed adoption or 5.1 registration. No new class is hosted.

The scope follows static readings of the native export arrays and x86
entry points using the XP DDK `inc/ddk/wxp/ndis.h` declarations and WDK
7.1 `inc/ddk/ndis.h`. The static and host readings are in
[`ndis-host.md`](../testing/ndis-host.md#first-and-second-edition-binding-supplement).
WKX5H is scoped to name binding and call-site ABI and status. Guest
qualification still owes paired IM bind and teardown on First and
Second Edition, including cancellation before initialization, and a
legacy receive that transfers beyond lookahead. Failed-call cleanup,
native priority and the NT-form MDL receive refusal also need guest
coverage.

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

#### 3.3.3 Surveyed NDIS 5 imports and their kernel companions

Status of this amendment: agreed (maintainers).

Phase 1 covers easy and medium gaps imported by at least one surveyed
miniport. It keeps the refusals and held names of sections 3.2.1 and
3.3.2. First Edition keeps its gate, native 5.0 registration and
WKN50F.SYS filename. The native NDIS ordinals and the supplement's
ordinal base stay in place. The other routes keep their adoption and
native lookup order.

| Import module | Names | Routes that need a new answer |
|---|---|---|
| `ndis.sys` | `NdisGetCurrentProcessorCounts`, `NdisMQueryAdapterInstanceName`, `NdisIMCopySendPerPacketInfo` | First Edition |
| `ntoskrnl.exe` | `IoReuseIrp`, `InterlockedPopEntrySList`, `InterlockedPushEntrySList`, `ExFreePoolWithTag`, `IoCsqInitialize`, `IoCsqInsertIrp`, `IoCsqRemoveNextIrp`, `_aulldvrm`, `ZwQuerySystemInformation` | First Edition |
| `hal.dll` | `KeLowerIrql`, `KeRaiseIrqlToDpcLevel` | First Edition, Second Edition, Me |
| `ntoskrnl.exe` | `KeBugCheck`, `ZwOpenFile`, `RtlCharToInteger` | First Edition, Second Edition, Me |
| `ntoskrnl.exe` | `WmiQueryTraceInformation`, `WmiTraceMessage` | First Edition, Second Edition, Me, 2000 |

First Edition uses the same gated WKN50F.SYS provider for three
module-qualified PELDR export tables. The additional kernel and HAL
entries have detectors built against their own import modules. Every
detector runs before the library is loaded. A present name suppresses
its row and an unknown result stops publication. The kernel and HAL
tables use ordinal bases 1100h and 1200h, above the WKW120 ranges.
The NDIS table is registered last at 1000h. The shared table loader
withdraws earlier tables on a later registration failure. The NDIS
ready flag and CONFIGMG hook follow successful publication. The tables
are visible to other PELDR consumers because First Edition has no
per-image binder. Its three supplement catalogs carry separate module
names for the INF converter, which retains native and default WinWDM
priority.

On Second Edition and Me, the per-image binder tries native and
configured companion exports before the new kernel and HAL fallbacks.
Add the HAL lookup to the ordinary resolver and the MDL translation
callback. Windows 2000 adds only the trace pair to its kernel
fallback. Preserve the kernel/HAL import module names independently
in the companion exclusions, converter, and host fixtures.

The new calls follow these contracts.

- The processor counts use NdisGetSystemUpTime as in section 3.2.1.
  Both counts are uptime in milliseconds and the processor number is
  zero. Each output is optional.
- At PASSIVE_LEVEL, get the live PDO with NdisMGetDeviceProperty and
  open its software key using IoOpenDeviceRegistryKey with
  PLUGPLAY_REGKEY_DRIVER. Try the Net instance's installed DriverDesc,
  validate a bounded REG_SZ answer and close the key on every path.
  Return an allocated Unicode string owned by the caller and freed
  via NdisFreeMemory. If the key cannot supply a usable description,
  fail with an empty result. A DriverDesc alone does not establish the
  operating system's per-instance suffix. The retail FE `NDIS.VXD`
  identified below tests each optional output in
  `NdisMGetDeviceProperty` (LE object 4:9F60h), so this call can
  request the PDO alone.
- `NdisIMCopySendPerPacketInfo` is approximate. Copy send slots 0
  through 3 for two qualified native descriptors. First Edition has no
  space for the 802.1Q slot, slot 6 of the five-slot copy in record
  0138, section 1.1. Leave the OOB block and other packet bytes alone.
  Calls with a NULL packet, a self-copy or a layout that does not
  qualify leave the destination untouched.
  The XP DDK's `inc/ddk/wxp/ndis.h` puts the extension after the 20h-byte
  OOB block. The retail First Edition `NDIS.VXD` identified in
  [the catalog reading](../testing/ndis-51-catalogs.md#5-windows-98-and-me-registration-arrays)
  stores the descriptor stride at pool offset 10h in
  `NdisAllocatePacketPoolEx` (LE object 4:9AC0h, store at 9B24h).
  `NdisAllocatePacketPool` (4:9AA0h) calls it with zero overflow.
  `NdisAllocatePacket` (object 1:25A0h) uses the same stride on the
  free-list and overflow paths. The overflow allocator takes that
  stride at 25F1h and sets bit 0 of the pool pointer at 2607h.
  Both paths set the allocated-by-NDIS flag at 263Dh, put `NPAK`
  at packet offset 34h and write the OOB offset as stride minus
  30h at 2654h-2658h. This gives 10h bytes after OOB.
  To repeat the reading, apply the internal fixups as in the catalog
  record, then disassemble objects 4 and 1 with
  `objdump -D -b binary -m i386 -Mintel`.
- Reuse the WKN51 IRP reset, tagged free, S-list, plain cancel-safe
  queue, division helper, and system-information answers. Keep
  IoCsqRemoveIrp outside the new First Edition surface. Keep the x86
  S-list fastcall entries and compiler division helper's register
  results and stack cleanup. The 98 system-information answer remains
  STATUS_INVALID_INFO_CLASS with a returned length of zero if supplied
  and leaves the output buffer untouched.
- Follow the existing WKW120 wrappers for IRQL changes, fatal error
  dispatch, and ZwOpenFile as FILE_OPEN through ZwCreateFile. Reuse
  the repository's RtlCharToInteger conversion rules for base
  detection, sign, and the first non-digit.
- Follow the existing WDM trace forms for each system. On the 98
  family the query answers STATUS_NOT_SUPPORTED and leaves the outputs
  untouched. The variadic message call answers STATUS_INVALID_HANDLE.
  On 2000 the query answers STATUS_NOT_FOUND, with zero required bytes
  if supplied, and leaves the buffer untouched. The message call
  succeeds without emitting an event. The 2000 answers are
  approximate. Keep the variadic x86 entry cdecl.

Host checks cover the wrapper calls and their boundary behavior,
including invalid input with a defined answer. The resolver and catalog
checks verify export modules and x86 decoration. The First Edition
loader checks cover native suppression, detector failure, rollback and
the old detector filenames. Guest readings are owed on every route.
Exercise KeBugCheck in a separate disposable guest run because its
native path is terminal.

#### 3.3.4 The FDDI filter library on Me

Status of this amendment: written under the maintainers' decision to
give Me the `Fddi*` names by a clean-room implementation, best effort
for rdc-winwdm v1.3; agreed under the maintainers' blanket decision,
the independent Opus merge reviews of covn5bcr and of the int6 fold
agreeing.

What is missing. Second Edition's `NDIS.VXD` registers all 18 `Fddi*`
names under `ndis.sys`; Me's registers none, and its file holds no
`Fddi` string at all (`docs/testing/ndis-51-catalogs.md`, the `w98se`
and `me` catalogs). Before this amendment the layer answered none of
them on Me, and the INF converter's Me column had no entry for any.
First Edition has all 18 natively. So Me has no native body to forward
to: the 18 are the layer's own, an approximation of the kind "own
library", not an exact binding.

Sources. Only these: the DDK's `ffilter.h` (the XP DDK's `inc/win_me`
copy; the 98 and 2000 DDKs carry the same interface) for the
prototypes, the layout its macros read and the filter classes; the
Windows 2000 DDK's `ndis.lib`, as `src/ndis/wkn51sys.c`'s generated
argument blocks give it, for the stdcall widths; Second Edition's and
Me's retail `NDIS.VXD`, read as files (their ndis.sys export tables
through `src/qa/vxd_export_tables.py`'s LE reader, the bodies
disassembled), for what the header leaves open. ReactOS has no FDDI
filter. No other source was used. The 98 DDK's `FFILTER.H` lays the
filter out differently (`CombinedPacketFilter` at 14h, the address
counts at 30h and 34h, the adapter's addresses from 3Ch); the code
follows the layout of the 2000, XP and Me headers, which Second
Edition's own bodies use.

The names, their stdcall argument bytes and their bodies in
`src/ndis/ndisfddi.c` (plain C over the caller's memory routines, so the
host test runs the code the images run; the 98-family layer's wrappers
in `src/ndis/wkn51.c` give it `NdisAllocateMemoryWithTag` and
`NdisFreeMemory`):

| Name | Bytes | Behaviour |
|---|---|---|
| `FddiCreateFilter` | 36 | A zeroed filter; the adapter's 6- and 2-byte addresses, the lock, the three actions and both maxima kept; `*Filter` NULL and FALSE when the allocation fails |
| `FddiDeleteFilter` | 4 | The global lists and the filter freed; open bindings not inspected |
| `FddiNoteFilterOpenAdapter` | 16 | A zeroed binding with one reference, first on the open list; the handle is the binding |
| `FddiDeleteFilterOpenAdapter` | 12 | Classes to 0, then long and short lists to none (a later non-zero status replaces an earlier one); on success or pending the reference goes, and at zero the binding goes without the close action; a reference still held (an indication to this binding in progress) answers `NDIS_STATUS_CLOSING_INDICATING` (C001000Eh), and the close action follows at the indication's end; any other status keeps the binding |
| `FddiFilterAdjust` | 20 | The combined filter is the OR of the bindings'; the filter change action is called when the combined value changes in any bit but `ALL_LOCAL`, with that bit cleared; a refusal restores |
| `FddiChangeFilterLongAddresses`, `FddiChangeFilterShortAddresses` | 24 | The binding's list sorted by the header's address compare, duplicates dropped; the global list the sorted union; over the maximum `NDIS_STATUS_MULTICAST_FULL` and nothing changes; an allocation failure `NDIS_STATUS_RESOURCES`; an unchanged union calls nothing; else the address change action with old and new lists of that length and the other length's current list as both; a refusal restores |
| `FddiNumberOfOpenFilterLongAddresses`, `...ShortAddresses` | 8 | The binding's count |
| `FddiQueryGlobalFilterLongAddresses`, `...ShortAddresses` | 20 | The size is in bytes; too small: `NDIS_STATUS_FAILURE` and a count of 0 |
| `FddiQueryOpenFilterLongAddresses`, `...ShortAddresses` | 24 | The same over the binding's list |
| `FddiShouldAddressLoopBack` | 12 | TRUE under `PROMISCUOUS` or `ALL_LOCAL`; broadcast (first byte FFh) under `BROADCAST`; another group under `ALL_MULTICAST`, or `MULTICAST` with the address in the global list of its length; a directed address when it is the adapter's |
| `FddiFilterIndicateReceive`, `FddiFilterDprIndicateReceive` | 36 | Runt (header no longer than two addresses, or an empty packet): bindings with `PROMISCUOUS` or `ALL_LOCAL` only; SMT frame (frame control 4xh): `SMT`; group: `BROADCAST` or `MULTICAST` by the first byte; directed: bindings with `DIRECTED`, `PROMISCUOUS` or `ALL_LOCAL`, the address compared with the adapter's only when the combined filter has `PROMISCUOUS`, `ALL_LOCAL` or `ALL_MULTICAST`. Delivery holds a reference across the protocol's receive handler |
| `FddiFilterIndicateReceiveComplete`, `FddiFilterDprIndicateReceiveComplete` | 4 | The receive-complete handler of each binding that received |

The open block. A binding's context is the protocol's open block: the
protocol's context at byte 24h, its receive handler at 4Ch and its
receive-complete handler at 50h. Me's own `EthFilterIndicateReceive`
and `...Complete` call through exactly these offsets, as do Second
Edition's (the public `inc/win_me/ndis.h` lists the open block
differently; the retail files decide).

A close during an indication. A binding deleted while its own
indication runs keeps its last reference until the indication ends;
the delete answers `NDIS_STATUS_CLOSING_INDICATING`, so the MAC keeps
its open until the close action; then the binding leaves the open
list, the close action is called with its MAC binding handle, and it
is freed (Second Edition does the same).

Where it differs from Second Edition, on purpose:

- A pending address change takes effect at once. Second Edition keeps
  the old list until a completion routine of its own that it does not
  export; nothing outside its NDIS could call ours.
- `FddiQueryOpenFilterShortAddresses` returns the binding's short list.
  Second Edition's reads the binding's long count and long list.
- The Dpr forms share the plain forms' bodies and change no IRQL: the
  caller holds the filter's spin lock. Second Edition's larger Dpr body
  serves its own miniport path, which Me's NDIS does not give FDDI.
- Bindings are walked on the open list with the class masks Second
  Edition uses for its two side lists (`DIRECTED`, `PROMISCUOUS`,
  `ALL_LOCAL`; and `MULTICAST`, `ALL_MULTICAST`, `BROADCAST`, `SMT`,
  `PROMISCUOUS`, `ALL_LOCAL`); only the order among bindings can differ.

Wiring. `WKN51L.SYS` and `WKN51M.SYS` export the 18
(`src/installer/wkn51list.py`, `FDDI_EXPORTS`), each with a detector:
on Second Edition the detector loads and the native name stays; on Me
it fails and the layer's name is published. The FDDI detectors are
numbered 80 to 97 (`FDDI_FIRST_DETECTOR`), clear of the numbers 1 to 52
in use and of 70 to 78, which the coverage branch for First and Second
Edition names and the binding names it adds (covn5h) holds, so no
detector file name moves; the numbers between stay unused and `WKN51_DETECTOR_COUNT`
is the highest number. The routed stub `WKN51R.SYS` lists the 18 in its
supplement, marked `se`, after the native lookup, so Second Edition's
own answer wins there too: the routed image's companion
(`src/installer/wkn51probe.py` and HOSTCTL's copy of its filter) keeps
an `se` name among the native imports on Second Edition and drops it
on Me, the reverse of the `me` names. The INF converter's Me column reads `A` for
the 18. First Edition's table (`WKN50F.SYS`) has none of them.

What it cannot do. Me's NDIS has no FDDI medium of its own and exports
no `NdisRegisterMac`, so an FDDI miniport on Me gets no filter from the
system; these names serve a driver that builds and drives its own
filter through them. A protocol whose receive handler closes a
different binding of the same filter during an indication is unsafe,
as on Second Edition: the walk has already read that binding as the
next one. Readings: host only so far (`src/qa/ndisfddi_test.c`,
64- and 32-bit x86, the latter checking the header's offsets;
`wkn51vxd_test` for the table and detectors; `wkn51vxd_alter.py` for
the export definition against the 2000 DDK widths). A Me guest reading
of an image importing the names, and a Second Edition reading showing
the native ones kept, are owed.

### 3.4 Windows 2000: the loader stub

- **The part:** `WKN51.SYS`, a kernel driver of the NT image format that the system loads as the miniport's service, importing only names of 2000 RTM's `NDIS.SYS`, `NTOSKRNL.EXE` and `HAL.DLL`; and `WKN51U.SYS`, the same stub built with a resolver of `usbd.sys` too, so importing every name of 2000 RTM's `USBD.SYS` list besides. A miniport whose image imports `usbd.sys` is adopted under `WKN51U.SYS`, any other under `WKN51.SYS` (question 466), so a miniport that imports no USB service does not make `USBD.SYS` a dependency; for one that does, the system's loader loads `USBD.SYS`, which every 2000 install carries in `System32\Drivers` (its media's `I386\USBD.SY_`), as an export driver of the stub, and a stub whose `USBD.SYS` is not there is not loaded, the system logging it as for any image; that the loader loads it so is assumed, and read in task 6.10-R.
- **The load:** `DriverEntry` reads `WkNdis51Image`, reads the file whole into non-paged pool (`ZwCreateFile`, `ZwQueryInformationFile`, `ZwReadFile`), and gives it to the binder (section 3.5), the resolvers in the order design record 0039 also takes: first an override list, the stub's own names that stand in front of the system's (`NdisMRegisterMiniport`, `NdisMSetAttributesEx`, the shutdown handler pair, `NdisMInitializeTimer`, and `NdisGetVersion` and `NdisGetRoutineAddress`, which 2000 SP3 and SP4 export); then the system's own names: for `ndis.sys` a table the build generates from 2000 RTM's `ndis.exp`, each entry a name and the address the system's loader bound to the stub's own import of it, so that the loader, not the stub, follows the six forwarders 2000's `NDIS.SYS` exports, and for `usbd.sys` `WKN51U.SYS`'s table; for `ntoskrnl.exe` and `hal.dll`, `MmGetSystemRoutineAddress`, the system's routine, which searches those two modules; then the supplement, the layer's 5.1 names of section 3.2; then the stub's kernel table, `_vsnwprintf` (section 3.2.1); and nothing else, so an import of any other module, or a name no resolver answers, fails the load, logged by module and name, `DriverEntry` answering `STATUS_DRIVER_UNABLE_TO_LOAD`. No module's headers are searched for in memory. Then it calls the image's entry with the driver object and registry path it was given and answers what that answers; on failure the image is freed. The unload (question 467), the rule record 0039 takes: after the image's entry returns, the stub keeps the driver object's unload routine (NDIS's, for a miniport) and puts its own in its place; at an unload it calls the kept routine, then frees the image ; NDIS calls a miniport's unload only once its adapters are halted, so no code of the image runs after.
- **Adoption on Windows 2000:** `HOSTCTL ndis51 adopt SERVICE` gives each adopted miniport service its own copy of the chosen stub, as `HOSTCTL wdm120 adopt` does (design record 0039, section 3.2, "Two services", which also gives the lock, the stopped service, the identity and the release rules and is not repeated here). The reason is the same: Windows 2000 loads an image file for one service only, and the stub keeps its registration, adapters, image and version in image globals, so two miniports through one `WKN51*.SYS` could not both run. The copy is named `WN`, the stub's letter (`N` for `WKN51.SYS`, `U` for `WKN51U.SYS`, `K` for `WKN51K.SYS`) and five upper-case hexadecimal digits, then `.SYS`, in `System32\Drivers`: the digits are the low 20 bits of the 32-bit FNV-1a hash of the lower-cased service name plus a probe number from 0 (up to 256 tries); a name is taken when its file exists or when any service records it as `WkW120StubCopy` or `WkNdis51StubCopy`. The service's `ImagePath` names the copy, and its `Parameters` key holds `WkNdis51OriginalImagePath` and `WkNdis51Image` as before, `WkNdis51StubCopy` (REG_SZ, the copy's file name) and `WkNdis51StubCopyId` (REG_SZ, the copy's identity: its size in decimal, then in hexadecimal two 32-bit content hashes, the volume serial number, the file index and the copy's ownership token, which a volume that holds no streams lacks); the explicit override `WkNdis51ReportVersion` follows section 3.2.1: adoption deletes one an earlier kit left, release deletes it, both with the rollback of the other adoption values. The token is written into the copy's stream through a new stream handle, written and flushed, and the copy is the kit's own only when that write succeeded and the identity read back holds the same token; a read back with no token keeps the copy as never deleted automatically, and a token read back after a failed write or flush, or another token, refuses the adoption and removes the copy through the handle that made it. Only the NDIS 5.1 scheme writes the stream and the extended identity: a new WDM 1.20 copy gets no stream and its record holds the content part alone (record 0039), so an earlier HOSTCTL can still release it. HOSTCTL takes the Service Control Manager's database lock and refuses before any change when it cannot, and requires the service stopped for adoption and release; the WDM kit's busy mark is not used for NDIS. `ndis51 adopt` runs on Windows 2000 only; `ndis51 release` runs on 2000 and, on XP and Server 2003, only for an adoption without `WkNdis51StubCopy` (no file touched); on any other NT version both are refused before a service is read ("ndis51 adopt is for Windows 2000 only, release for Windows 2000, XP and Server 2003", exit 2). The 98 SE and Me Net-instance path is unchanged. A release deletes the copy only through the held share-none handle after its identity matches; an absent, malformed or unreadable identity or file restores the service and leaves the copy, naming it; a recorded copy that does not match `ImagePath` is refused. Each scheme refuses a service the other adopted (its stubs, saved and image values, and either copy name pattern, `WK...` or `WN...`); `ndis51 inuse` also counts a service whose `ImagePath` names a `WN` copy, and `wdm120 inuse` only `WK` copies. `ndis51 adopt` and `ndis51 release` therefore stay refused for a running miniport, and Setup and the uninstaller stop it for the user (question 823): see "Setup stops the miniport" below. (maintainers: "Per-service copies".)
- **Setup stops the miniport** (question 823): Windows stops a network adapter itself when it updates the driver, so Setup's `/NDIS51=SERVICE` adoption, the interactive adoption on Windows 2000 and the uninstaller's release do the same for the user and never restart Windows. `HOSTCTL ndis51 devices SERVICE disable` lists the present Net class device instances whose `Service` is SERVICE, writes the ones that are enabled into the service's `Parameters` value `WkNdis51Disabled` (REG_MULTI_SZ) before disabling each with `CM_Disable_DevNode`, and waits up to 15 seconds for the service to stop; an instance the user had disabled is not recorded and is never enabled by Setup. Exit 0 on completion or when there is no work, 1 on failure, 2 for invalid syntax or a system other than Windows 2000, and 3 when the service has not stopped by the disable timeout. Before it enumerates, `disable` enables every instance an earlier run left in `WkNdis51Disabled` and, while one cannot be enabled, exits 1 with the record intact and disables nothing, so a record of an instance Setup disabled is never dropped; an instance found disabled with no record is the user's and is skipped. A disable the system vetoes (`CR_REMOVE_VETOED`) removes that instance's entry again; any other disable error keeps or drops it by the device's state read afterwards. An instance that is not present (a USB adapter unplugged) is located again as a phantom devnode and stays listed, a failure of `enable`, until it is plugged in; a device that will not be plugged in again can be removed in Device Manager (View, Show hidden devices, then Uninstall), after which `enable` drops it; only one that no longer exists at all is dropped. The device identifier buffer holds one byte more than the longest identifier, and an identifier that fills it is refused. When the last entry goes, only the value is deleted: the `Parameters` key stays, also when it is then empty, because HOSTCTL cannot tell a key it made from one the miniport's own setup made. `adopt`, `release`, `version` and `devices` each take the named mutex `Global\WINWDM-NDIS51-Transaction` (on 98 Second Edition and Me the same name without `Global\`) for up to 60 seconds and exit 1 on a timeout, and `devices` then waits up to 60 seconds for its own record mutex; no environment variable or other state of the caller lets a process skip the lock. `HOSTCTL ndis51 devices SERVICE enable` enables each recorded instance with `CM_Enable_DevNode`, removes the value when all are enabled and keeps the failed ones for another run; it works whatever the state of the adoption. Setup and the uninstaller run the whole sequence as one HOSTCTL process: `HOSTCTL ndis51 transact recover`, `transact adopt SERVICE [0|1]` (a level given is written as the adapter's explicit override; Setup gives none, so a Setup adoption inherits the machine-wide level of section 3.2.1), `transact release SERVICE` or `transact version SERVICE 0|1`. Setup adds `level 0|1` to its `recover` and `adopt`: the machine-wide `Ndis51ReportVersion` it selected, which HOSTCTL sets under the transaction lock only once the recovery of any earlier journal has succeeded, since the transaction enables the adapter again at once and the stub reads the level while it loads. Every path that sets the level goes through one write. It first reads the level it finds and, on Windows 2000, the override `WkNdis51ReportVersion` of the service concerned (Setup's migration of section 3.2.1: the recorded owner for `recover`, the named service for `adopt`); each must be absent, 0 or 1, and anything else, or a value that cannot be read, exits 1 with nothing changed. It journals both as the rollback record `Ndis51PendingPrior` (the level found, then the override found, each `-` for none, 0 or 1, the override `.` when no service is migrated; in a `level` journal followed by the migrated service's name) before it writes. It then writes and flushes the new level, deletes and flushes that override, and for an `adopt` of a service already adopted given an adapter level writes and flushes that level as the override. A write or delete that fails (any can take effect before its flush fails) puts the level and the override found back and flushes them, then clears the journal and exits 1, and exits 4 with the journal kept when the put-back or the clear fails, so that recovery puts both back; the deleted override stands only once the write commits or on a durable `skip` (below). `recover` given a level runs this write after the recovery, with a journal of its own (`Ndis51PendingOp` `level`, `Ndis51Pending` `/machine-wide level`, a name outside the service-name syntax so that no service a transaction adopts or releases carries it, `Ndis51PendingPhase` `write`, `Ndis51PendingLevel` the level asked for), and is refused with exit 1, like a change, while the uninstaller holds its removal object, which a plain `recover` is not; an `adopt` of a service already adopted does the same. A `level` journal keeps its whole rollback record until it is done with, and its phase says which way it goes. The commit point is the flushed write of the phase `commit`; the journal is then cleared, `Ndis51Pending` first, values left after the commit are removed by the next `transact`, and the command exits 0. When the commit cannot be written (it can take effect before its flush fails), the phase becomes `revert`, written and flushed, before anything is put back; then both values go back, each flushed, and the journal is cleared (exit 1). A `revert` that cannot be written, or a put-back that fails, keeps the journal and its record (exit 4). Any other `adopt` given a level journals the level found with the rest of its journal and runs the write before the disable. Omitting the suffix requests no new level; the recovery that any `transact` runs first may still put back a level an interrupted adoption journaled. An adoption that does not take place (exit 1: a failed disable, a refusal, a rollback or a finished undo; an undo that fails or is refused exits 4 and keeps the new level with the journal) puts the level and the override it found back before the adapters are enabled, and a failure to do so exits 4 at once, the adapters still disabled and their record and the journal kept; recovery of a journal whose adoption settles as not done (an original binding, a finished undo) does the same before it enables the adapters (writing the same level again after a stop between the put-back and the journal clear changes nothing), and a release journal that holds `Ndis51PendingPrior` is unresolved (exit 4). Recovery of a `level` journal first checks it whole (the service `/machine-wide level`, the phase `write`, `commit` or `revert`, a level asked for of 0 or 1, no copy values, and a valid rollback record), and exits 4 with nothing changed when any of that fails; a journal of any other operation is checked against the ordinary service-name syntax, which that name is outside. A phase read can be live and not yet on disk (its writer's flush failed), so recovery writes and flushes the phase it read before it acts on it, and exits 4 with nothing put back or cleared when that fails. On `commit` recovery then keeps the new values; on `write` (not committed) and `revert` it puts the level and the override found back and flushes them; then it clears the journal. A present but empty `Ndis51Pending` or `Ndis51PendingPrior` is malformed (exit 4 before any cleanup): only an absent value reads as none. That write disabled no adapter. An adoption journal's record is the level and the override found on the adopted service; recovery of an adoption that settles as not done puts both back. Success and exit 3 keep the new level. On exit 3 with a level found the journal's `Ndis51PendingPhase` becomes `skip`, written and flushed before the adapters are enabled; when that write fails (it can take effect before its flush fails), `transact` exits 4 at once with the adapters still disabled. Recovery of a `skip` keeps the new level and, as the value it read may not have reached the disk, writes `skip` again and flushes it before it enables the adapters (exit 4 when that fails); a `skip` outside an adoption journal, in one with no `Ndis51PendingPrior`, or on a binding that is not original, is unresolved. Recovery never takes a missing `Ndis51PendingPrior` for a skip: the clear deletes it last, after `Ndis51Pending`. A recovery outstanding (exit 4) leaves the journal, with the earlier level, for the next recovery. It holds the transaction mutex from before its first step to after its last and keeps it until its own process exits, so no second Setup, uninstaller or HOSTCTL adoption or release can step in; if an installer is terminated while its HOSTCTL child runs, the child still finishes under the lock and nothing else starts until it exits. `transact` first recovers what an earlier run left (below). On Windows 2000 it then writes a journal into the uninstall entry before it disables anything: `Ndis51PendingOp` (`adopt`, `release`, or `undo` once an adoption is being undone; `level` for the level write of `recover` and of an adoption already in place, above), `Ndis51PendingLevel` (the requested version, or empty; the machine-wide level in a `level` journal), `Ndis51PendingPhase` (`disable`, then `apply`, then `enable`, or `skip` in place of `enable` on exit 3 with a level found; `write`, then `commit` or `revert`, in a `level` journal), `Ndis51PendingCopy` and `Ndis51PendingCopyId` (the name and identity of the service's stub copy; only for a copy that will be deleted) and `Ndis51Pending` (the service), whose presence marks a journal, and for an adoption given a machine-wide level `Ndis51PendingPrior` (above). Journals written by unreleased builds of this layer are not supported: no earlier release of the kit wrote one, so none can be on a user's system, and recovery reads only this format. `Ndis51Pending` is written before the disable. An adoption journals the copy name before it creates the copy and the identity after the copy exists, before the first service value is written; a release journals both before it changes the service. The copy is created exclusively (the destination must not exist), through a handle that stays open while its size, content hashes, volume serial number and file index are read and while a random per-copy ownership token is written into a named stream of the copy (`:WKN51OWN`, 16 hexadecimal digits), so the identity is that of the file this process made. HOSTCTL records the copy's size, two content hashes, volume serial number, file index and token. It deletes a copy automatically only when it verifies ownership while it holds the handle used for deletion, the file has exactly one link, and the stream holds the recorded token; a file index can be reused (FAT derives it from the directory entry), so it is never proof alone. Copies with older content-only or index-only records, copies on a volume that cannot hold a stream, and copies that do not show the recorded token are left in place. This policy belongs to the NDIS 5.1 scheme; the WDM 1.20 scheme keeps record 0039's rule, where a content-only identity that matches permits the removal. A stop between the creation and the durable identity leaves one copy that recovery names for the user to delete by hand; values left without `Ndis51Pending` by a stop while the journal was written or cleared are removed by the next `transact`. It then runs disable, the adoption or release, for an adoption the writes that need the adapter stopped (an explicit override `WkNdis51ReportVersion` when a level was given, which the stub reads while it loads, then the uninstall record `Ndis51Service`, which HOSTCTL writes), and one enable, which runs once the binding is resolved: after a success, and after a failed disable, adoption or write whose undo or rollback restored the service. A failed write undoes the adoption by a release while the adapter is still disabled, before that enable; the journal's `Ndis51PendingOp` becomes `undo` before the undo starts, and recovery of an `undo` journal settles it as a release (an original service is done, and an override left by a stop after the undo's `ImagePath` write is deleted before the adapter runs) and retries the undo on a complete one, under the same native-load and stopped-service checks, never completing the adoption. The journal is cleared, `Ndis51Pending` first, only after a successful enable. Recovery runs under the same lock whenever any journal value is set, also when the mutex was abandoned by a process that ended. It first settles the service for the journal's operation. A service that no longer exists counts as original. The service is original (`ImagePath` names the driver's own image, none of `WkNdis51OriginalImagePath`, `WkNdis51Image`, `WkNdis51StubCopy` and `WkNdis51StubCopyId` exists, and no stub copy file is left), complete (`ImagePath` names the recorded copy, the saved path must be a bare driver name or resolve under `System32\Drivers` in a supported path form and is not a loader stub or a private stub copy, `WkNdis51Image` is a REG_SZ driver file name under the loader's rules that equals the saved path's file name, the identity is present, and the copy file has the recorded identity; or the same with no copy value, `ImagePath` naming one of the scheme's own stubs, for an adoption made before per-service copies) or unresolved. On Windows XP and Server 2003 settlement only reads, never removes. An adoption writes `ImagePath` last and a release writes it first, so a stop leaves a complete binding or the driver's `ImagePath` with some of the adoption values and the copy file: recovery removes those leftovers in the order a release removes them, also while the original driver runs (ImagePath then names the driver's own image, so no stub of this binding runs, and a copy that is loaded fails its removal and keeps the journal), and deletes a copy file only when the journal holds the identity of the file the transaction made or verified (`Ndis51PendingCopyId`, written before the first service value changes) and the file's identity, read through the handle held for the removal, equals it and the file has one link; a journal or record that holds no token (an earlier build's), a file with several links, or a file without the recorded token is never deleted automatically. A release that leaves a copy (a replaced one, or one whose identity cannot be read) journals no name, so recovery never deletes it; a stop between an adoption's copy and its identity journal write leaves the copy for the user to delete by hand, and the message names it. An adoption creates the copy exclusively and fails rather than take over an existing file. For an adoption that is complete, the version and uninstall record writes are finished while the adapter is still stopped (on Windows 2000, adapters that run again are disabled first; on Windows XP and Server 2003 the service must first be confirmed stopped, and an unconfirmed stop keeps the journal and exits 4), and the adoption is undone when one of them fails; for an adoption that did not take place nothing is completed, and the uninstall record is never removed. For a release, a complete service means the release never began and an original one means it is done; a release restores `ImagePath` before it deletes the adapter's override `WkNdis51ReportVersion`, so the recovery of a release found original deletes an override still there first, and when that delete fails keeps the journal and exits 4 with the adapter still disabled. Only then are the recorded adapters enabled. A service that is unresolved (a binding that is neither original nor complete, a failed rollback, a failed undo, a journal with no operation, an unknown operation or an invalid level, or a journal or service that cannot be read) is never enabled: `transact` exits 4 with the journal and the device record intact, and no new operation runs until recovery succeeds. A journal of an earlier build that holds only `Ndis51Pending` is unresolved in the same way. A service that is already adopted gets only the version, with no device cycle and no uninstall record. On Windows 2000 an explicit release under `transact` (`transact release` and the release of `transact uninstall`) asks the native-load check of section 3.8 for that service before it creates its journal, disables or changes anything; `transact release` refuses with exit 8 when the saved original lacks an import the system would need and 9 when the check could not be read. The undo of an adoption whose completion write failed runs inside the adoption's existing journal: it first records `undo` as that journal's `Ndis51PendingOp`, then asks the native-load check; an undo that the check refuses leaves the adoption complete and the journal outstanding (exit 4), since the stub keeps loading the driver. `transact uninstall` first runs the check for every adopted miniport the system would load (HOSTCTL `ndis51 native`) under the lock, before it reads the record or releases anything, and exits 8 or 9 the same way. `transact adopt` exits 3 when the chosen stub imports `USBD.SYS` and the file is missing (record 0039), judged before any copy is made: no copy, copy name or service value is journaled or written, the adapters disabled for the step are enabled again and the journal is cleared (with a level found, only once the `skip` above is written; else exit 4 with the adapters still disabled and the journal kept). `transact` exits 0 when done, 1 when the operation was not done and the adapters are back, 2 for invalid syntax or an unsupported system (`adopt` on Windows 2000 only; `recover`, `release`, `version`, `uninstall` and `scan` on 2000, XP and Server 2003; on any other system `uninstall` and `scan` exit 2 when the uninstall entry holds a journal or an owner, and otherwise run the in-use scan under the lock, exiting 7 when a miniport is still adopted through the stubs (an adoption carried forward from Windows 2000, recorded or made by hand) or the services could not be read, and 0 otherwise), 4 when recovery is outstanding (an adapter could not be enabled again, the binding could not be settled, an adoption or its undo could not be completed, a registry rollback failed, or the journal could not be read or cleared), 5 when the kit already records a different service, 6 when the lock was not free within 60 seconds and 7 (`uninstall` and `scan`) when an adopted miniport remains or the services could not be read; for `scan`, 7 also means the transaction lock failed for a reason other than a timeout. `HOSTCTL ndis51 transact scan` recovers any journal and scans under the lock without releasing anything; Setup runs it before it removes the NDIS component in maintenance mode, after creating the removal object, which it holds until it exits. The standalone `adopt`, `release`, `version` and `devices` commands check, once they hold the mutex (also after it was abandoned), for any journal value, and refuse with exit 1 while one is set or cannot be read: run `HOSTCTL ndis51 transact recover` first. HOSTCTL prints each step. The installer appends each `transact` call and its exit code or launch failure to `WINWDM-Setup.log` in the temporary folder, also with `/S`; the log is best effort: a file that cannot be opened or written is skipped and never changes the result. If disable fails or the service does not stop, the adoption or release is skipped and treated as a failure of that step. The result of the adoption, the release or the undo is never replaced by the enable's, except that a failed enable or a failed undo makes it 4. On 4, Setup says that the change could not be finished and names `HOSTCTL ndis51 transact recover`, sets exit code 2 and keeps the kit, `HOSTCTL.EXE` and the uninstall entry (the stubs too); the uninstaller keeps them as well and exits 2; the next run recovers first. On 5 and 6 Setup keeps them in the same way, so that nothing is removed while another transaction holds the lock or another service is recorded. The uninstaller on Windows 2000, XP and Server 2003 runs one `HOSTCTL ndis51 transact uninstall` (Windows 9x, NT 3.x and NT 4.0 never hold NDIS 5.1 state, and nothing runs there; on the others, with no recorded state and no HOSTCTL.EXE in the kit, the call is skipped). Under the lock HOSTCTL reads the journal and the uninstall record itself, recovers, reads the record again (the recovery of a pending-only adoption can create it), releases the recorded service as `transact release` does (a service already released by hand counts as released), and runs the in-use scan whenever either of the kit's marks `Ndis51` and `Ndis51K` is there (a mark that cannot be read, or holds anything but a REG_DWORD 1, counts as there; the scan is skipped only when both are absent), so nothing is decided outside the lock. Its exits are 0 all clear, 1 a step failed, 2 unsupported, 4 recovery outstanding, 6 lock timeout, 7 an adopted miniport remains or the services could not be read, and on Windows 2000 8 and 9 from the native-load check; the uninstaller continues only on 0 and otherwise keeps the kit and exits 2, with a message of its own for 4, 6, 7, 8 and 9. The uninstaller runs this, and on Windows 2000 with stubs this kit placed the `ndis51 native` preflight of section 3.8 before it, at the start of its work: no component (the WPA supplicant, the WDM supplement) and no file is removed before the NDIS 5.1 decision, so every refusal keeps the whole kit. Before it starts, the uninstaller creates the named object `Global\WINWDM-NDIS51-Removal` and holds it until it exits (Windows frees it if the uninstaller is terminated); while it exists, HOSTCTL's `adopt`, `release`, `version` and `devices`, standalone and under `transact`, refuse with exit 1 (a plain `recover`, `uninstall` and `scan` do not; a `recover` given a level does), so no adoption can begin between the scan and the removal of the kit's files. On Windows XP and Server 2003 the release is direct, with no device cycle, after any recovery of a journal left by Windows 2000 before an upgrade; that journal keeps the kit with exit 2 until its recovery succeeds. On Windows XP and Server 2003, the uninstaller can release a stopped service that uses a shared stub after recovery succeeds. If the service uses a private stub copy, the uninstaller keeps the kit and exits 2. Follow the manual release procedure in the NDIS guide, then run the uninstaller again. The network of that adapter is down for a few seconds. The APIs are resolved at run time (`setupapi.dll` and `cfgmgr32.dll`), so the import list is unchanged. A miniport whose device cannot be disabled (the system vetoes the removal) keeps the earlier refusal: stop it by hand. What the system does with a bound adapter when disabled is read on Windows 2000 RTM with two running miniports. (maintainers: "Setup stops it for the user".)
- **Registration** (question 468): the stub's `NdisMRegisterMiniport` takes 5.0 and 5.1 characteristics as record 0030, question 360, does, keeps a 5.1 miniport's three handlers, and registers 5.0 characteristics with the system: for each handler of the 5.0 part the miniport gave, the stub's own in its slot, calling the miniport's (the admission below); each slot the miniport left NULL left NULL, so that the system sees the interfaces the miniport has and no other (a miniport with `SendHandler` and no `SendPacketsHandler` is registered so), and the connection-oriented slots of 5.0 as the miniport gave them, unwrapped: the layer serves connectionless miniports, and one with a connection-oriented handler is refused at its registration with `NDIS_STATUS_BAD_CHARACTERISTICS` and logged. The initialize and halt are the stub's always, as below. Its `NdisMSetAttributesEx` notes the context and attributes in the adapter's entry and passes them on; its shutdown handler pair notes in the entry that the miniport registered one and passes the call on.
  - **The adapters:** a table of the stub's, under a spin lock, one entry per adapter from just before the miniport's initialize is called to its halt: the handle, the context, the functional device object (`NdisMGetDeviceProperty`), the attributes, whether the miniport registered a shutdown handler, a count of the stub's calls in progress into the miniport and of its references, and a state: initializing, live, removing, halting. An entry is found and referenced under the lock, used with the lock released, and freed only when its counts fall to 0.
  - **The initialize:** the stub's makes the entry, initializing, before it calls the miniport's, so that the calls the miniport makes from its initialize (attributes, the shutdown handler) are noted in it; on success it marks the entry live, registers a 5.1 shutdown handler with the system where the miniport registered none, and then, at `PASSIVE_LEVEL` in the initialize's thread, tells the miniport's `PnPEventNotifyHandler` `NdisDevicePnPEventPowerProfileChanged`, AC, as record 0030, section 3.4e, has it; on failure it deregisters whatever shutdown handler was registered during it and frees the entry. Several adapters of one miniport each have their entry.
  - **The admission:** each of the stub's 5.0 handlers takes the entry by its context under the lock and, while the state is live (or initializing, for the calls the initialize allows), counts itself in, calls the miniport's handler, and counts itself out, signalling the event a waiter waits on when the count falls to 0. While the state is removing, a send is failed without calling the miniport, by the form of the handler the system called: for a serialized miniport, its `SendHandler`'s wrapper returns `NDIS_STATUS_FAILURE`, and its `SendPacketsHandler`'s wrapper, which returns nothing, sets each packet's out-of-band status to `NDIS_STATUS_FAILURE`, as a serialized miniport tells the system of a packet it will not take; for a deserialized one, either wrapper completes each packet with `NdisMSendComplete` and `NDIS_STATUS_FAILURE`; the query, set and reset handlers answer `NDIS_STATUS_FAILURE`, and `CheckForHangHandler` answers `FALSE`; the miniport's timer functions, the giving back of its packets (`ReturnPacketHandler`) and `TransferDataHandler` are called as always, as beside the host's event (record 0030, section 3.4e).
  - **The halt:** the stub's marks the entry halting under the lock, waits for its counts to fall to 0, calls the miniport's halt, deregisters what it registered, and frees the entry.
  - **The surprise removal:** after the image's `DriverEntry` returns with the registration made, the stub keeps the `IRP_MJ_PNP` entry NDIS set in the driver object and puts its own in its place, only once and only when NDIS set one. At `IRP_MN_SURPRISE_REMOVAL` it finds the entry of the device, marks a live entry removing under the lock so no new traffic handler enters the miniport, and waits at `PASSIVE_LEVEL` for calls already in the miniport to return. It calls the miniport's `PnPEventNotifyHandler` with `NdisDevicePnPEventSurpriseRemoved` once if the miniport set `NDIS_ATTRIBUTE_SURPRISE_REMOVE_OK`, retires sends, drops its adapter reference, and passes the IRP to NDIS's entry, which is expected to halt the miniport. No spin lock is held across the wait or the event. Every other IRP goes to NDIS's entry unchanged. A call that the system's NDIS makes into a removing adapter is answered by the stub as above, so the miniport sees after its event what record 0030 has the host give it, nothing of its traffic. Task 6.10-R observed the surprise-removal callback on Windows 2000 RTM. When NDIS sets the entry and whether it halts the miniport after the callback remain unread.
  - **A restart:** a stop and start of the device is a halt and an initialize, each freeing or making its entry as above, the power profile told again.
  - `CancelSendPacketsHandler` is called for routed sends as in section 3.2.1.
#### 3.4.1 USB configuration defaults for the Windows 2000 USB stub

**Status:** agreed under the maintainers' blanket decision, with independent review of section 3.4.1 agreeing.

The Windows 2000 SP4 RTL8153 emulator trace recorded eight 49152-byte bulk IN
requests rejected by native USB dispatch with `STATUS_INVALID_PARAMETER` and
32 OUT requests of up to 350 bytes accepted with `STATUS_PENDING`. The Windows
2000 DDK `inc/usbdi.h` defines the default transfer size marker as `PAGE_SIZE`
and describes `MaximumTransferSize` as an input per-request limit. The in-tree
references give no numeric default returned by XP's native constructor. The XP
DDK 5.1.2600.1106 `inc/wxp/usbdi.h` also defines the marker as `PAGE_SIZE`.
Static inspection of the native `USBD.SYS` confirms that both constructors
write 4096 bytes. XP 5.1.2600.0 writes it at RVA `0x59c` (SHA-256
`efca2cfffb8467bac63f5174f125feeffa1f29491285c5bf99b3a2b2a6a25934`).
Windows 2000 5.00.2195.6658 writes it at RVA `0x3ce7` (SHA-256
`45ee7c3d552e31bd21512e7c1d0190512492a8adc9ee67b4a84d4a5d8eeb8927`).
Microsoft's framework source (`fxusbdevice.cpp`,
`FxUsbDevice::GetDefaultMaxTransferSize`) explains that XP ignores the default
limit while the Windows 2000 USB core uses it. WKN51U uses a 65536-byte
compatibility floor to accommodate the 49152-byte receive request.

WKN51U, WKN51K and the 98 SE and Me routed stub wrap
`USBD_CreateConfigurationRequestEx` (both name spellings) and
`USBD_CreateConfigurationRequest`. Each wrapper calls the system's export of
the same name once and returns the same allocation. The routed stub wraps a
name only where the running system exports it. These are `usbd.sys` names,
outside `NdisGetRoutineAddress`'s lookup.

The wrapper validates the complete select-configuration URB by its header
length, each interface length and pipe count, and the associated descriptor
layout before changing any pipe. For Ex it also checks the constructor's
output interface list, documented in the Windows 2000 DDK's
`inc/ddk/wdm/usbdlib.h`. The pipe type and endpoint address in the URB are
outputs of selection. The wrapper instead reads the endpoint descriptors in
order within the configuration's total length, matching the interface number
and alternate setting. A malformed request or descriptor layout, missing
association or null result passes through unchanged.

Each bulk cap below 65536 is raised to 65536. A higher cap and any later
caller override are preserved. Control, interrupt and isochronous pipes keep
their constructor caps. The RTL8153 XP miniport's observed large requests
were bulk IN ([testing record](../testing/ndis-51-buffer-form.md)). A request above 65536 bytes, which XP's stack takes, is still
refused on Windows 2000 unless the caller raises the pipe's cap itself.
The reading is on UHCI; OHCI was not read. A miniport that builds
its own request, selects an interface separately or imports a constructor
by ordinal does not take these wrappers.
The opt-in WKN51U `WK51_TRACE_USB` build logs each pipe's constructor cap
and returned cap, and each pipe's cap at native dispatch.

Host tests exercise the production and diagnostic USB stub resolvers with a fake
native constructor and a lower stack that rejects a request above the selected
cap. The unwrapped helper's default must reproduce the rejection. The wrapper
must let the same 49152-byte bulk IN and small OUT pend, preserve an adequate
default and a caller's explicit limit, and pass through malformed and null
results.

The single Windows 2000 UHCI QEMU reading `rtuxgap-2000-r5` submitted
65536-byte caps for both bulk pipes and the interrupt pipe in the earlier
trace image, logged pending bulk IN dispatches and passed traffic on
the adopted instance with the trace image. The cross-port replug created
a new instance which attempted to load the vendor image directly and
failed with Code 31. That reading showed no interrupt transfer requiring the
larger cap. The bulk-only wrappers remain unread in that test. The
[testing record](../testing/rtux-xp-gaps.md#rtl8153-follow-up-readings)
gives the images, counts, evidence and earlier rejection. It also records
the separate 98 SE and Me limits under native WKN51R adoption.

The MT7612U on WKN6 route B uses KMDF to build its select request,
so the WKN51U constructor wrapper above does not reach it. Its
separate Windows 2000 pipe adjustment runs at native select dispatch
(record 0122, section 5.3).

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

A release on Windows 2000, by `HOSTCTL ndis51 release`, by a `transact`
command (section 3.4, "Setup stops the miniport") or by the kit's
uninstaller, restores the miniport's own `ImagePath`, and from the next
start Windows 2000 loads that image itself. An image that imports a name
the system does not export (a Windows XP miniport importing
`NdisGetVersion` on 2000 before Service Pack 3) then stops Windows at
that start when the system loads it: `STOP: c0000263 {Driver Entry Point
Not Found}` (reading in `docs/testing/ndis-final-round-readings.md`).
Decided under the maintainers' delegated rule, not the maintainers' own
pick: the uninstaller keeps the whole kit, removing nothing and ending
with exit code 2, while any adopted miniport has a saved original image
that would not bind and that the system would load; its message names
the service, the image and the first import the system lacks, and tells
the user to remove that device first. A service counts as adopted only
while its live `ImagePath` names one of the three stubs, or its own
private copy of one (`WN...SYS`, section 3.4), and its
`Parameters` hold a saved `WkNdis51OriginalImagePath` and a
`WkNdis51Image` naming the same file; a stub `ImagePath` whose values
disagree, or are missing, keeps the kit as unreadable, and values left
behind under an `ImagePath` that names no stub (a vendor reinstall, for
example) are not an adoption, and this kit never writes over the vendor's
binding. Kit 1.2's uninstaller, however, restores a saved
`WkNdis51OriginalImagePath` without looking at the live `ImagePath`, so the
check reads that saved image for such a service too, under the same rule for
which services the system would load: it refuses (exit 1, naming the
service, the image and the first import the system lacks) when the image
would not bind, and keeps the kit as unreadable when the saved value is not
a plain `System32\Drivers` file name or its image cannot be read. This kit's
release and uninstaller ask the same check and so refuse for it as well; the
user removes the device (or sets `Start` to 3) as for a live adoption.
`HOSTCTL ndis51 release SERVICE` refuses on the same rule: with exit
code 2 when the saved original lacks an import the system would need,
with exit code 3 when the check could not be read (a stub `ImagePath`
whose saved values disagree included), and with exit code 1, changing
nothing, when the live `ImagePath` names no stub or the saved values do
not match it, so a newer vendor binding is never overwritten; there
is no switch to force it. Both ask one check, `HOSTCTL ndis51 native`
(`src/qa/hostctl_lib.h`, `HcNdis51Native`): it decides what Windows
2000's loader will do with the saved original at the next start of the
service, and exits 2 whenever it cannot establish that. It runs only on
x86 Windows 2000 (version 5.0, and not a 32-bit process on a 64-bit
Windows; anything else exits 2 before any service is read). It reads
every import of the saved original, by name with exact case through the
name-ordinal table and by ordinal (inside the export table, with a
nonzero address), following forwarders up to four deep, as the loader
binds it:

- The loaded list at that point. The check reads the system's
  loaded-module list (`NtQuerySystemInformation` class 11,
  `SystemModuleInformation`, resolved from `NTDLL.DLL` at run time; on
  x86 a 4-byte count, then 0x11C-byte entries with `InitOrderIndex` at
  0x16, `OffsetToFileName` at 0x1A and the path at 0x1C; the buffer
  starts at 16 KiB and doubles while the status is
  `STATUS_INFO_LENGTH_MISMATCH`, up to 1 MiB; the returned length must
  hold the count's entries; every first-list entry's path must end inside
  its 256 bytes with a nonempty file part after its last backslash, and
  its filename offset must fall inside the path, or the check exits 2,
  while the second list is checked only for the boundary, that it begins
  after the kernel and HAL and does not return to the first list's
  `InitOrderIndex`). Only the first of the two lists the query returns is bindable: 2000
  RTM's query appends a second list, whose entries carry a nonzero
  `InitOrderIndex` (`\WINNT\system32\ntdll.dll` in the readings), and
  imports and forwarders search only the first (0xA63D5, 0x8FF7F). Of
  that list only what is certain to be loaded when the service binds at
  the next start counts: the kernel (entry 0, base name `ntoskrnl.exe`
  whatever file a `boot.ini` switch loaded, read from the file the entry
  names), the HAL (entry 1, `hal.dll`, likewise) and every other image
  the boot loader loaded, in the list's order. The readings on 2000 RTM
  and Service Pack 4 show the boot loader's two forms: the kernel, the
  HAL and the modules the boot drivers import as a path from the root of
  the boot partition without a drive (`\WINNT\System32\ntoskrnl.exe`,
  `\WINNT\System32\DRIVERS\PCIIDEX.SYS`), and each boot-start driver by
  its bare file name (`pci.sys`, `NDIS.sys`). The check places a bare
  name in the folder of the `Start` 0 service whose `ImagePath` file
  part, or `<service>.sys` when it has no `ImagePath`, is that name
  (`System32\Drivers` when there is no `ImagePath`), and exits 2 when no
  service, or two that disagree, claim it. The one bare name no `Start` 0
  service claims is the boot file system driver, which the loader brings
  in whatever its service's `Start`: the check identifies it as the loader
  does, from the file system of the boot volume (the volume holding
  `System32`, read with `GetVolumeInformation`; `NTFS` is the service
  `Ntfs`, `FAT` and `FAT32` are `Fastfat`, any other or unreadable file
  system exits 2), resolves that service whatever its `Start`, and
  accepts it only in its stock form: no `ImagePath`, or an `ImagePath` that
  is exactly `System32\Drivers\<service>.sys` (or the same behind
  `\SystemRoot\`), compared as text without case and never through directory
  identity, and that file must be a bare entry of the first list. Any other
  `ImagePath` (a renamed file, another folder or a directory alias), a
  missing list entry, or a folder that disagrees with the claim of a `Start`
  0 service for the same file name makes the check exit 2, as does a list
  with no bare entry at all. Any other bare name that no
  `Start` 0 service claims exits 2, even when a service of the same stem
  exists, including a bare file system name that is not the boot volume's
  (`Fastfat.sys` on an NTFS volume) when no `Start` 0 service claims it; any other path form exits 2.
  Modules the system loaded later (`\SystemRoot\...`, `\??\C:\...`) are
  loaded now but not certain to be loaded before the service at the next
  start, so they never count as loaded, and a forwarder never binds to
  one. Each module the check's own walk binds joins the end of the same
  ordered list once its own imports are resolved (0xA5EB4 resolves,
  0xA601D inserts at the tail). A name is looked up from the head of the
  list without case (`RtlEqualUnicodeString`; two names that differ only
  in bytes of 0x80 and above are not established and exit 2), and a
  forwarder binds to the first entry whose base name starts with the
  forwarder's module part and a dot (0x8FF7F to 0x8FF9E; no load is
  made), taking the text after the dot as an export name in every case,
  `#2` included (0x8FFEA to 0x90028), or exits 2 when there is none; a
  forwarder whose first match is a module the walk bound exits 2 when a
  module the system loaded later has a name that could also match, because
  which one comes first at the next start is not established. A boot-loaded
  module supplies its exports as the system has it loaded, without a fresh
  walk of its own imports.
- A name not in that list is loaded, as the loader loads it, from the
  folder of the module that imports it (`System32\Drivers` for the
  driver's own imports); absent there, the import is missing. When a
  module the system loaded later has that base name, it may be loaded
  before the service at the next start, so: loaded from the importer's
  folder, it is that same file; loaded from the other of `System32` and
  `System32\Drivers` or from any other folder, the check exits 2, even when
  the files are identical, because the loaded copy may have bound its own
  imports in another order. A folder is
  compared first as text (`\SystemRoot\`, `\??\X:\`, `X:\` and the boot
  loader's drive-less form), then, for a path that names a drive or
  `\SystemRoot`, by the directory's identity on its volume (volume serial
  number and file index), so that a path written with 8.3 names is
  placed (a drive-less path is read against the boot volume, the drive of
  `System32`); an identity that cannot be read exits 2.
- Cycles and limits. An import that reaches a module whose own imports
  are still being resolved is a circular import the loader does not
  resolve, and the check exits 2. The walk stops at 64 modules, 16
  levels and four forwarders, and the list at 1,024 entries; a list that returns to a zero `InitOrderIndex`
  after a nonzero one is malformed; past any of these, and for a file it
  cannot read or that is over 64 MiB, the check exits 2, which keeps
  the kit where the loader might have bound the image.

It does so for each adopted
service whose `Start` is below 3, or that a device instance under
`HKEY_LOCAL_MACHINE\System\CurrentControlSet\Enum` names, present or
not, as its `Service` or in its `UpperFilters` or `LowerFilters`, or
that a class key under
`HKEY_LOCAL_MACHINE\System\CurrentControlSet\Control\Class` names in
its `UpperFilters` or `LowerFilters` (any class, whether or not one of
its devices is present); the system's `Root\LEGACY_*` records of
services started without a device are not read. A key, a value or an
image it cannot read keeps the kit as well. The uninstaller asks it
first of all, then releases the recorded miniport (asking again) and
asks `HOSTCTL ndis51 inuse`, all before the WDM 1.20 mark and any other
step, so an NDIS 5.1 refusal comes before anything is removed; it reads
the kit's `Ndis51` and `Ndis51K` marks with checked reads (absent, a
REG_DWORD 1, or a refusal that keeps the kit), and deletes the
installation record only after each stub it placed is gone or queued
for deletion at the next start. A later refusal of another component
(the WDM 1.20 stubs in use, for example) then leaves the kit with the
recorded miniport already released, which Windows loads on its own, as
the check has established; the next removal finds it released.
Recorded approximations, each a case where the check exits 2 although
the loader might bind: the certain loaded set holds only the boot
loader's images, because 2000 RTM's start of the system-start drivers
(0x14DFBA) runs Plug and Play processing (0x14E000, 0x14E012) before it
takes the ordered `Start` 1 list (0x14E01C; group order from
`ServiceGroupOrder\List`, read at 0x1631A3 to 0x1631F8), so it is not
established that a system-start driver of an earlier group is loaded when
a Plug and Play miniport binds, and a forwarder into one exits 2; a
service found adopted with `Start` 0 is bound by the boot loader, not by
the image loader the check follows, and exits 2; the next start is taken
to load the same kernel, HAL and boot drivers as the running one (the
registry and `boot.ini` unchanged). The order of Windows 2000's loader
was read by disassembly of 2000 RTM's `NTOSKRNL.EXE` (5.00.2195.1,
SHA-256
`a89254608f243574e99210afc103d0e3f272d91a1277f8e4599e47343a042769`; file
offsets, which equal the image's relative addresses; no symbols were read,
so the routines are named by their role): the import resolution routine
(`MiResolveImageReferences`, 0x8FEA6) first compares each imported name,
without case, with the base name of every module already loaded and binds
that module (0xA63D5 to 0xA6400); otherwise it appends the name to the
importing image's own folder (0xEFA47 to 0xEFA96), which the image loader
(`MmLoadSystemImage`, 0x8FCDD) takes as the image's path less its last part
(0x8FD84 to 0x8FD97) and passes to it (0xA5EB4), and loads that file
(0xEFAAF); when that load fails, the import fails (0xEFAC0 to 0xEFBB4) and no
other folder is tried, and a module so loaded resolves its own imports from
its own folder the same way;
registry values are read as Windows reads them (a string stored without its
terminator, an empty `REG_MULTI_SZ`, a list without its final NUL or padded
with NULs are accepted; an embedded NUL in a string, another value type or a
failed read keeps the kit, and the message names the device instance or class
key); a
module is read from the file the system would load, not from memory,
so a module replaced on disk since the start is read as the new file;
the release reads the saved value again for its write after the check,
so a change made by another program in between is not guarded against;
a device the user uninstalls in Device Manager and then connects again
is installed afresh by the system, outside the kit; and one registry key
under `Enum` or `Control\Class` an administrator cannot read keeps the
kit until that is put right. On 98 Second Edition and Me the check is not made: the uninstaller
does not release Net class adoptions (the user releases them first, as
above), the shared supplement supplies the missing names while the kit
is installed, and the 98 SE and Me readings started Windows normally
with the released Windows XP fixture bound natively, its device there
and the layer removed (`NdisGetVersion` is not among the names those
systems' `NDIS.VXD` give an NT-format image, section 2).

## 4. What changes, what stays

New: the separate static `WKN51.VXD` reusing record 0039's table loader, `WKN51L.SYS`, `WKN51M.SYS`, `WKN51R.SYS` and 23 detectors (17 original, two gates, four additions) for 98 Second Edition and Me, and their optional desktop NDIS installation path (section 3.3.1); WKN50F.SYS, its additional import detectors and First Edition Setup payload (section 3.3.2); `WKN51.SYS` and `WKN51U.SYS` for 2000, each adopted miniport service served by its own copy of the stub made by `HOSTCTL ndis51 adopt` (section 3.4); import lists for the VxD and libraries; `src/kernel/pebind.c`; the catalogs under `scripts/imports/systems/` and the check's `# systems:` line; `docs/testing/ndis-51-catalogs.md`; the per-image companion generator; the adoption and version settings in `docs/using/ndis.md` for all three systems. Unchanged: every system file, the systems' NDIS, the vendor's images and INFs, `WKNDIS.SYS` and its translators.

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
  2000 RTM, the two-service reading: two in-box miniports, PCnet and
  RTL8139, both adopted through `WKN51.SYS` copies at version 1, both
  start and pass traffic; releasing one leaves the other passing
  traffic; releasing both removes both copies. Read and passed on
  2000 RTM (job `ndis51copy-full2-w2k-rtm`); see
  `docs/testing/ndis-final-round-readings.md`, section "Windows 2000
  RTM: two miniports through their own stub copies".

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
  HOSTCTL chooses the stub from the driver's imports. Each adopted
  service gets its own copy of the stub, so several services may be
  adopted; stop the miniport first (disable its device, or set Start
  to 4 and restart Windows)." HOSTCTL checks the requested service and
  refuses one adopted by the other scheme. (maintainers: "Per-service
  copies".)
- **823: Who stops a running NDIS 5.1 miniport for adoption and release?** (a) The user, by hand, with the kit refusing a running service; (b) Setup and the uninstaller, by disabling the adapter's device instances through HOSTCTL, then adopting or releasing, then enabling them again on every path, logged, with the network dropping for a few seconds. **Selected: (b)** (maintainers: "Setup stops it for the user"). HOSTCTL's own adopt and release keep refusing a running service.
- Questions 475 to 479 are kept for this record.
