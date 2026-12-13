# 0106 - Hosted PortCls dispatch, DMA and stream contracts

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed after independent design review under the maintainers'
blanket decision; implemented under their instruction to make every name
exact wherever possible.

## Scope and inputs

`build_msvc.py` builds `pcadapter`, `pcmisc`, `pcport`, `pcevent`, `pcmidi`
and `pcwavert` into WDMHOST.SYS (`host`) and WIN95/PORTCLS.SYS (`class`,
`WK_PCLIB`). The separate native PORTCLS.SYS uses `kernel/portcls.c`.
Keep the native image and the existing loader's diagnostics. The input
audit CSV contained no `file_line` for these five reported sources. This
record uses the supplied list of symbols and examines the current bodies.

The XP DDK is 5.1.2600.1106, `inc/ddk/wxp/portcls.h` and `src/wdm/audio`
(`msvad`, `ac97`, `sb16`, `dmusuart`). The XP SP3 x86 binary SHA-256s are
`e142a0809525b34a376b3063b07b8822930056bb886b7cf1d7585bcec371a0` for
PORTCLS.SYS and `0518a1fc540c036e6864da8c01cade043d4f897d7fcf8c61352865131deb7414`
for DRMK.SYS. The export RVAs below are relative to the respective image.
For NT 3.1, 3.5, 3.51 and 4.0, use the actual PE export directories of the
four kernel images below. `scripts/imports/systems` has no catalogs for
these releases. None of the four kernel images exports any audited
PortCls/DRM entry point or supplies the PortCls COM objects. Each row
identifies the relevant lower level facilities.

| Kernel | SHA-256 |
|---|---|
| NT 3.1 | `fa93543f775ef08be70e8d07b5b4ee6317d66a46074e7984e1c6324796833ef0` |
| NT 3.5 | `53fbab64fc65db823540bb6987ffeac0b869b09744739c94eb5cdd1ecf3eea58` |
| NT 3.51 | `16a0f9e28f3e8fba93ff5383cb477667a0dc11b5726ca36805c5545836f20fe1` |
| NT 4.0 | `50732823246e25e6165cc309aeb6291b062e3c7f2c5cffeb6ee7c21d3b5869af` |

ReactOS 0.4.16 `drivers/wdm/audio/backpln/portcls` is
interface evidence only. All four accompanying HAL images export
`HalGetAdapter`, `HalAllocateCommonBuffer`, `HalFreeCommonBuffer`,
`IoMapTransfer`, `IoFlushAdapterBuffers`, `IoFreeAdapterChannel` and
`HalReadDmaCounter`. `IoAllocateAdapterChannel` is exported by all four
kernels. NT 3.5 through 4.0 add the x86 fastcall spin-lock HAL names and
`ExAllocatePoolWithTag` relative to the inspected NT 3.1 images. Use the
existing host wrappers and allow lists on all four.

## Decision

The maintainers' standing rule decides every row: every name exact on
every supported system wherever possible, the machinery built where it
is missing, and a refusal only where nothing exact is possible and no
documented close behaviour is safe for every known caller (maintainers:
"We should try to be made exact as far as possible for all the
functions for all the supported OS"). The DRM names are not refused:
XP audio drivers import them, and a refusal would stop those drivers
loading. Independent review of this record agrees it.

## Implemented rows

Each tracked test below fails its own assertion (or faults) against
the sources before this change and passes after it, in both the
WDMHOST build and the Windows 95 PORTCLS.SYS build (`WK_PCLIB`).
`portcls_contract_test` covers `pcadapter.c`, `pcmisc.c`,
`pcservice.h` and `pcwavert.c`; the `portcls_lifetime` review cases
cover `pcport.c`.

| Row | XP SP3 reading and change | Tracked test |
|---|---|---|
| `PcDispatchIrp` | XP RVA `10840` returns `STATUS_INVALID_PARAMETER` for a NULL IRP. `pcadapter.c:PcDispatchIrp` now tests the IRP before reading its stack location; a NULL device with a real IRP completes it once with that status, Information kept. | `dispatch-null-arguments` (the old code faults on the NULL IRP). |
| `PcRegisterIoTimeout` | XP RVA `40e5`: a nonpaged record per registration, inserted at the tail under a spin lock; a duplicate routine/context pair answers `STATUS_UNSUCCESSFUL`, NULL inputs `STATUS_INVALID_PARAMETER`, allocation failure `STATUS_INSUFFICIENT_RESOURCES`. A valid device and routine can register after removal. The fixed four-entry array is replaced by that list (`PC_TIMEOUT`, `TimerLock`); the one-second timer runs only while the device is started (`setTimeoutActive` on start, stop, surprise removal and removal). Final removal drains remaining records after the lower remove dispatch and detach. | `timeout-register`: duplicate, fifth registration, allocation failure, order, stopped device. `timeout-after-removal`: an earlier `STATUS_DEVICE_REMOVED` fails the success assertion. The new record stays idle and final teardown frees it. |
| `PcUnregisterIoTimeout` | XP RVA `41b0` validates device and routine, unlinks the exact pair under the same lock, answers `STATUS_NOT_FOUND` for a missing pair and frees the record. The callbacks run under `TimerLock`, so unregister cannot return while its callback runs and the caller may free the context on return. | `timeout-unregister`: NULL routine, missing pair, distinct contexts, overlap with the callback. |
| `IServiceGroup::Release` | The XP destructor (RVA `ed3`) removes the service DPC and drains the members. Here each delayed request owns a `PC_DELAY` arm holding a group reference; a cancelled or replaced arm whose timer `KeCancelTimer` took out of the timer table, or else the timer DPC when it ends, drops it, so the group and its members outlive a DPC queued or already running. An expired arm's DPC is never taken back: on the NT 5 kernels `KeRemoveQueueDpc` answers TRUE also for a DPC another processor has just taken off the queue and is about to run. | `group-release-delayed`, `group-replace-delayed`, `group-replace-racing`. |
| `IDmaChannel::Release` | XP's final release (RVA `36fc`) frees the buffer and returns the adapter at DISPATCH_LEVEL, with no Stop. `dmaRelease` now raises to DISPATCH_LEVEL around `PutDmaAdapter`. | `dma-release-stopped`: buffer and MDL freed, adapter returned at DISPATCH_LEVEL. |
| `IDmaChannel::AllocateBuffer` | XP RVA `17c4d` rejects zero, oversized requests and invalid boundary masks with `STATUS_INVALID_PARAMETER`, checks both ends of the full extent against the mask, keeps rejected allocations while it searches, frees them, and reports exhaustion as `STATUS_INSUFFICIENT_RESOURCES`; the MDL is built lazily at Start (RVA `33ec`). `dmaAllocateBuffer` and `dmaStart` now do the same (up to 40 held rejects). | `dma-allocate-contract`: zero size, exact size, boundary crossing, MDL failure at Start with nothing leaked. |
| `IDmaChannelSlave::Stop` | XP RVA `34dc` consumes the active mark atomically, flushes with the saved direction and the allocated byte count, frees the channel at DISPATCH_LEVEL and returns success; the grant (RVA `338e`) fails the start when MapTransfer shortens the transfer. `dmaStart` records the direction and fails a shortened grant; `dmaStop` flushes as XP. | `dma-stop-mapped-transfer`: direction, byte count, shortened grant, duplicate Stop. |
| `IPortEvents::GenerateEventList` | XP RVA `857c`: above DISPATCH_LEVEL the arguments go to one per-port DPC (`PcGenerateEventDeferredRoutine`, RVA `37ff`) unless one is already pending, in which case the call is dropped; the pending mark is cleared after the events are generated. `eventsGenerate` and `PcPortEventDpc` do the same; the port is held by a reference while the DPC is queued, and the set GUID is copied (XP keeps the caller's pointer). | `events-generate-deferred`: DPC boundary, dropped second call, reference. |
| `IServiceSink::RequestService` (WavePci) | The XP WavePci service DPC calls the miniport stream's Service and fires the ready position events. `pinSinkService` now does both while the pin runs; the WavePci pin no longer starts the periodic pin timer, so nothing is signalled twice. The stream lifetime hold (`pinBeginCall`/`pinEndCall`) is kept. | `wavepci-service-events`. |
| `IPortWaveRTStream::GetPhysicalPageAddress` | XP has no WaveRT; the Vista method returns the page's physical address by value. MSVC 6 passes a hidden result pointer after `this` for this union and reads the result through EAX. `rtPageAddress` now takes and returns that pointer, as the adjacent DMA method already did. | `wavert-page-address-abi`. |
| `IPortWaveRTStream::FreePagesFromMdl` | Refuted: `rtFree` frees both the MDL and the backing allocation of a paired allocation. No change. | Existing lifetime controls. |
| `IMiniportMidi::GetDescription` | Refuted for a valid output argument (persistent descriptor as XP DDK `dmusuart`). No change. | Existing MIDI fixture. |
| WavePci `portInit` | XP `CPortWavePci::Init` (RVA `153f7`) passes its own field as the group output, keeps whatever the miniport wrote there, and adds the port's sink only after GetDescription and the subdevice descriptor succeed; on failure it releases the miniport. `portInit` now adopts the returned group even when Init fails, adds the sink after `describe`, and on any failure releases the group and the miniport and returns the failing status (GetDescription's own status instead of `STATUS_UNSUCCESSFUL`). XP releases the kept group with the port; here it is released at once, which a caller cannot observe because a port whose Init failed is only released. | `wavepci-init-group-unwind`. |
| `Device->Pins` | Refuted on the present entry paths (`FilesLock` held across CREATE/CLOSE/CLEANUP and removal). No change. | Existing controls. |
| `cancelIrpPackets` and `RevokeMappings` | `revokePackets` closes mapping admission (`Revoking`, and `Stopping` for a stop) before it snapshots the mappings, calls the miniport without the pin lock (the miniport's own mapping lock comes first, as XP DDK AC97), takes the selected tags (those of the cancelled request, or all for a stop) and revokes them one at a time, so each count names one tag: a tag the miniport reports revoked is retired if it is still recorded, and one it kept (a release it has committed to may arrive after the call) stays owned until that release. A packet of a failed or cancelled request retires when its last mapping is released. Stop and removal use the same path. | `wavepci-revoke-admission`, `wavepci-revoke-concurrent-release`, `wavepci-revoke-late-release`. |
| User stream buffers | XP PortCls captures stream headers through `KsProbeStreamIrp`. `streamIo` now probes and maps headers and payloads through `mapStreamBuffer` (the hosted SEH-guarded probe on WDMHOST, `MmMapLockedPagesSpecifyCache` without bugcheck; `MmProbeAndLockPages` and `MmMapLockedPages` on Windows 95), rejects a header size or DataUsed beyond FrameExtent with `STATUS_INVALID_BUFFER_SIZE` and a payload outside user space with `STATUS_INVALID_USER_BUFFER`, unwinds only what it acquired, and writes headers back only for capture. | `stream-probe-failure`, `stream-map-failure`. |
| KS state bounds | XP SP3 does not range-check: `PinPropertyDeviceState` (RVA `1d88a`) hands the value to `DistributeDeviceState` (RVA `1d263`), which steps one state at a time toward it with no bound and passes states beyond RUN to every component. Exact behaviour would hand undefined states to the miniport (and, for a value below STOP, walk up to four billion steps). Documented close behaviour, safe for every known caller (no caller sends such a value): `pinProperty` answers `STATUS_INVALID_PARAMETER` before any miniport call. | `pin-state-range`. |
| Format and position timer | `pinProperty` now copies and validates the new format before the miniport's SetFormat, serializes format changes on `FormatGate`, publishes the new format under the pin lock and frees the old one afterwards; `PcPinByteRate` and the data-format GET read under the same lock. | `pin-format-timer`. |

## DRM names

XP SP3 PORTCLS.SYS forwards seven names to DRMK.SYS. DRMK keeps two
lists: IDs handed out by a DRM content source (the KRM stream path)
below 0x80000000, and mixed IDs from 0x80000001 up (counter set at RVA
`48e1`). NT 3.1 to 4.0 and Windows 95 have no DRM content source, so a
driver on them can only see ID 0, IDs it never got from a source, and
mixed IDs made by `PcCreateContentMixed`. WDMHOST and the Windows 95
PORTCLS.SYS keep DRMK's mixed list (class B: built) and answer each of
those IDs as DRMK answers it (`pcadapter.c`, read from the DRMK RVAs
named):

| Name | Answer |
|---|---|
| `PcGetContentRights` (`3204`, `495e`, `466c`) | Rights cleared first. ID 0 and any ID below 0x80000000 not registered by a source: `STATUS_SUCCESS`, unrestricted. Unknown mixed ID: `0x800000cd`, CopyProtect and DigitalOutputDisable set. Known mixed ID: its parts resolved now, first failure returned. |
| `PcCreateContentMixed` (`3140`, `4dea`) | NULL output, or NULL array with a zero count: `STATUS_INVALID_PARAMETER`. The inputs are not looked up; zero IDs are dropped, the rest kept in order under the next mixed ID; allocation failure `STATUS_INSUFFICIENT_RESOURCES`. |
| `PcDestroyContent` (`31c0`, `4f84`) | ID 0: success. Unknown ID: `0x800000cd`. Mixed ID: removed. |
| `PcAddContentHandlers` (`3244`, `49b0`) | ID 0: success. Each non-NULL handler in turn until one fails: a known mixed ID accepts it (its parts have no source entry to take it), any other ID answers `0x80000073`. |
| `PcForwardContentToDeviceObject` (`3678`) | A non-NULL second argument is the device (the Windows 2000 form) and the third its context; otherwise DRMFORWARD with zero Flags (else `STATUS_INVALID_PARAMETER`) and a device (else `STATUS_INVALID_PARAMETER`). The rights are resolved first and a failure returned with no request; then `KSPROPERTY_DRMAUDIOSTREAM_CONTENTID` is set on the device with the ID, rights, context and the seven callbacks. ID 0 is forwarded. The target's failure (for a target without DRM, the status it gives an unknown property, for example `STATUS_NOT_IMPLEMENTED`) is returned as it is; success as `STATUS_SUCCESS`. |
| `PcForwardContentToFileObject` (`3556`) | NULL file: `STATUS_INVALID_PARAMETER`. Otherwise as above on the file's related device, with the file object as both stack file and context. |
| `PcForwardContentToInterface` (`33fa`) | NULL interface: `STATUS_INVALID_PARAMETER`. The `IDrmAudioStream` query's failure is returned. For a nonzero ID the first `methods` entries of the caller's vtable are added as handlers (a NULL entry: `STATUS_INVALID_PARAMETER`) and the rights resolved; ID 0 is passed unrestricted. The stream's SetContentId failure is returned as it is. |

For a nonzero ID DRMK first registers the target driver's entry points
as handlers (RVA `32b8`) and ignores the result. With no source ID
there is no entry to take them, so that step has no effect here.

Class C, with its reason: content from a DRM source. None of the four
NT kernels or Windows 95 has DRMK, its protected content origin (the
KRM stream path) or a trust chain to authenticate downstream drivers;
a hosted copy could not establish a trusted origin, and advertising one
would let callers treat its output as an authorization. No such ID can
reach a driver on these systems, so no caller sees a different answer.

Close behaviour where DRMK itself faults (documented, safe for every
known caller): a NULL handler array with a nonzero count, a NULL
DRMFORWARD, a NULL rights output and a NULL ID array with a nonzero
count answer `STATUS_INVALID_PARAMETER` where DRMK reads the pointer
unchecked; a mixed ID whose parts form a cycle (possible only by naming
an ID before it is created) answers as unknown after 32 levels where
DRMK recurses without bound. The file-object path sends the request as
an IRP: KsSynchronousIoControlDevice's fast path goes through a KS.SYS
object header, which hosted targets do not have, and gives the same
answer where present. The registry uses a spin lock where DRMK uses a
mutex; the names keep DRMK's PASSIVE_LEVEL contract.

Tracked tests: `drm-rights`, `drm-mixed`, `drm-forward-device`,
`drm-forward-file` and `drm-forward-interface` in
`portcls_contract_test`; each fails against the earlier code, which
answered every DRM call with success.

## Qualification

`make check` runs `portcls-contract-check` (all cases, both builds)
and the extended `portcls_lifetime` targets. Build `host` and `class`
with MSVC 6 and check the rebuilt images against the import lists;
`scripts/imports/win95-portcls.sys.allow` gains `IoAllocateIrp`,
`IoFreeIrp` and `IoGetRelatedDeviceObject` for the DRM requests.

Guest readings: NT 4.0 hosted audio pin open, play and close through the
WDMWAVE path, and Windows 95 PORTCLS.SYS playback with a WaveCyclic
miniport, have been read. Still owed, recorded in the results table when
read: stop/restart and removal on both. A row is exact only after its guest reading.
