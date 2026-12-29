# 0049 - WinMM wave and MIDI over hosted KS filters

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"; maintainers: "Yes, covers rdc-winwdm (Recommended)", roadmap question 11), with independent review advising agreement, including the hosted PortCls service notification and hosted NT surprise removal amendments recorded in section 6. Questions 552 and 553 are decided under the maintainers' standing instruction on the drafting agent's advice.

## 1. Scope and sources

This record is roadmap task 5.4. It is the rdc-winwdm half of rdc-usb-function-drivers record 0050, sections 4.5 and 14 step 8, and its questions 1164 and 1175. The maintainers put WinMM access to hosted audio on NT 3.1 through 4.0 and Windows 95 in this repository for release 1. The NT wave driver already uses the hosted KS surface. Windows 95 needs the program-facing path above the PortCls library described in record 0025, section 3.6, and roadmap task 5.1-R.

Sources read are rdc-winwdm at `22b9875` (`src/mmdrv/wdmwave.c`, `src/qa/hostctl.c`, `src/host/pcport.c`, `src/host/hpnp.c`, `src/kernel/vxd.asm`, `src/gui/probe.c`, `src/include/protocol.h`, `src/mk/gui.mk`, `src/mk/bld.mk`, `src/installer/build_msvc.py`, `src/installer/build_w32.py`, `src/installer/desktop.nsi`, `src/installer/release.py`, `src/qa/check_media.py`, `src/qa/evidence/host-midi-wavert.txt`, `src/qa/evidence/win98se-ichaud-native.txt` and `docs/using/wdmhost-keys.md`), and rdc-usb-function-drivers at `03163bd343c5279446a2e562e777d19888dd924e` (records 0050 and 0020 and `src/class/midi/rdcumdwd.cpp`). The Windows 2000 DDK 5.00.2195 headers `mmddk.h`, `mmsystem.h`, `ks.h` and `ksmedia.h` specify the x86 messages and structures. Microsoft's [MIDI stream data format](https://learn.microsoft.com/en-us/windows-hardware/drivers/audio/midi-stream-data-format), [KSMUSICFORMAT](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ksmedia/ns-ksmedia-ksmusicformat) and [MIDI messages](https://learn.microsoft.com/en-us/windows-hardware/drivers/audio/audio-device-messages-for-midi) describe the format and callbacks. The upstream record describes WINUSB 1.4-pre's pattern of a WinMM front end over a table of transport calls. This design uses that pattern with hosted KS as the transport.

Windows 95 sources read for this amendment include the [Programmer's Guide to Microsoft Windows 95](https://www.bitsavers.org/pdf/microsoft/windows_95/Programmers_Guide_to_Microsoft_Windows_95_1995.pdf), article 1, pages 6-7, the DDK's [module-definition file](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S2AE1.HTM), [INF install sections](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S23C6.HTM) and [software device installation](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S2AD0.HTM), and Microsoft KB Q180578. The DDK 4.00 disc archive and SHA-256 are in `docs/legal-provenance.md`, "NDIS". Member hashes are in `docs/references/README.md`, "NDIS". The [Windows 95 reading](../testing/winmm95.md) identifies the Win16 ABI, INF and VMM files and records their hashes. The [Windows 3.0 DDK Virtual Device Adaptation Guide](https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/), sections 19.3 and 19.6.3, documents the selector and page services used to specify the proposed validation.

The NT MIDI part is implemented. Its build and host checks are recorded in [Hosted NT WinMM wave and MIDI checks](../testing/hosted-nt-midi.md). The Windows 95 Win16 driver and PM transport are implemented. The late-arrival binding below is agreed and has been read on Windows 95 RTM and OSR2. Its build and host checks are recorded in the [Windows 95 reading](../testing/winmm95.md). The NT 3.51 and NT 4.0 QEMU xHCI duplex readings are recorded in the NT testing record. The NT 3.1 MIDI slot behavior, NT 3.50, native MIDI hardware coexistence, and on Windows 95 the Win16 client, the OSR2.5 guest and the rest of the native MEDIA lifecycle (stop and restart, removal) remain owed, as listed in the Windows 95 reading.

### What stays

- WDMHOST's KS dispatch, interface publishing and driver hosting, the Windows 95 PortCls library and the hosted miniport binding stay as they are. The Windows 95 addition is a client of those filters through an extension of the existing WDMKIT PM API.
- HOSTCTL's wave command, MIDI diagnostic and other commands retain their existing syntax and behavior. The NT wave path retains its discovery, format negotiation, conversion, streaming and callbacks.
- The existing build entry points, toolchains, kit layout and installer ownership stay in place. The Windows 95 Win16 driver joins the kit through the existing build and packaging paths. NT keeps WDMWAVE.DLL as the single WinMM image.

## 2. NT

### Discovery and names

Add `modMessage` and `midMessage` to WDMWAVE.DLL through `src/mmdrv/wdmwave.lnk`. On the first MIDI enumeration for a client, call the existing `startHost()` before reading enabled interfaces. A MIDI-only client can start a demand-start WDMHOST. MIDI discovery opens every enabled, live hosted interface of an audio category (section "Windows 95" below names them) and queries its pins, walking the sized, aligned KS range list. The streaming pin signature determines eligibility. References such as `Midi00` through `Midi31` and `Midi00Ixx` are names, with no reference-prefix filter. Accept streaming sink or both pins with the MUSIC/MIDI/NONE triple. Data flow IN is a WinMM output and flow OUT is a WinMM input. Omit bridge and MIDI_BUS pins. Deduplicate category aliases by the registry entry's Target and pin ID. The host gives each category its own WDMIF path even when Target is the same. Freeze each direction's device numbering for a WinMM client enumeration. Save each frozen slot's WDMIF path, Target and pin ID. At open, check that the entry is still enabled and names the same Target, then verify the pin direction and signature on the opened filter. `hpnp.c` assigns new WDMIF indices to replacement registrations. Return `MMSYSERR_NOTENABLED` for an in-range stale or replaced slot and `MMSYSERR_BADDEVICEID` past the snapshot. A stale slot stays stale until a new enumeration. Other slots keep their original IDs.

Read FriendlyName from the interface entry's Device Parameters subkey first: the miniport writes it through IoOpenDeviceInterfaceRegistryKey, which the host maps there. Then try the interface's INF FriendlyName. The name carries the port or function-block name specified by rdc-usb-function-drivers record 0020 and record 0050 section 5. Fall back to the subdevice reference, for example `Midi00` or `Midi00I01` for a later MIDIStreaming interface. Fill `MIDIOUTCAPSW` or `MIDIINCAPSW` on NT, using `WCHAR szPname[MAXPNAMELEN]` with at most `MAXPNAMELEN - 1` name characters and a terminating NUL. Copy at most the capability bytes requested by WinMM, as the wave path does for its W structures. A hardware MIDI output reports MOD_MIDIPORT and all 16 channels. Wave probing keeps its existing behavior.

`MODM_GETNUMDEVS` and `MIDM_GETNUMDEVS` return the frozen output and input counts respectively, including zero when the direction has no eligible pins. `MODM_GETDEVCAPS` and `MIDM_GETDEVCAPS` return `MMSYSERR_NOERROR` after filling the size-limited output or input structure for that direction's device ID. They return `MMSYSERR_BADDEVICEID` for an out-of-range ID and `MMSYSERR_INVALPARAM` for a missing capability buffer. The MIDI dispatchers return `MMSYSERR_NOTSUPPORTED` for unhandled messages.

### Pin and WinMM lifetimes

Open the filter and create the requested pin with the standard streaming interface and medium used by the wave path. Supply a bare KSDATAFORMAT with MUSIC/MIDI/NONE, zero sample size and the size of that structure. The stream request is a KSSTREAM_HEADER with Data pointing to one or more KSMUSICFORMAT records. Each record has a millisecond delta, byte count and bytes, then DWORD alignment padding. Validate the returned extent and every event before decoding its bytes. For immediate output, both the presentation-time flags and the event delta are zero. In WDMHOST the incoming deltas accumulate from RUN across requests. Input time is elapsed milliseconds from midiInStart, with DWORD wrap. A capture read may contain several events and can split a MIDI message between records or reads.

A stream owns its pin, filter, worker, events, outstanding I/O and buffer queue. Send MOM_OPEN or MIM_OPEN after successful creation. Advance output through STOP, ACQUIRE, PAUSE and RUN when opening; drive input to RUN on START and stop it on STOP or RESET. Check the state result and unwind incomplete opens. Keep the worker's buffer and OVERLAPPED alive through completion. On stop, reset, successful close or removal, drain pending I/O on its issuing thread using the host's STOP cancellation and a same-thread cancellation fallback where available. Both `MODM_CLOSE` and `MIDM_CLOSE` return `MIDIERR_STILLPLAYING` while any WinMM header is queued or in flight. The stream stays usable so the caller can wait or reset and retry. Once headers are clear, close retires any internal I/O, releases the worker and pin, then sends MOM_CLOSE or MIM_CLOSE. Buffer callbacks run outside the queue lock. On pin failure, retire I/O before returning outstanding headers, once each.

- Output short messages use the low-order packed bytes and the encoded MIDI message length. Long messages queue the prepared MIDIHDR and consume its concatenated bytes in order, using bounded KS writes. Clear INQUEUE, set DONE and issue exactly one MOM_DONE after the last fragment retires or reset returns the header. For `MODM_RESET`, suspend submissions, cancel and retire in-flight writes, and return every queued long header exactly once. Track sounding notes by channel and note from dispatched messages, including notes possibly delivered by a canceled write. On a live pin send a Note Off for each tracked sounding note and damper/sustain off (CC 0x40, value zero) on each of the 16 channels. RESET never inserts EOX. Clear the note and packet state and resume immediate output on a live pin. The hosted port discards the partial-event cursor when a canceled write retires. The reset message contract is described in Microsoft's [MODM_RESET](https://learn.microsoft.com/en-us/windows-hardware/drivers/audio/modm-reset).
- Input decodes channel and system messages, running status and interleaved real-time bytes. Return complete packed messages as MIM_DATA and report malformed messages through MIM_ERROR. Copy SysEx bytes across queued MIDIHDRs and return a full buffer or a completed SysEx through MIM_LONGDATA. An interrupted SysEx returns its partial buffer through MIM_LONGERROR. With no queued buffer, discard the remainder of that SysEx until it ends. STOP returns a partially filled input buffer and retains unused headers. RESET also returns unused headers.
- PREPARE and UNPREPARE follow WinMM's default handling where the driver returns `MMSYSERR_NOTSUPPORTED`. `MODM_OPEN` with `MIDI_IO_COOKED` returns `MMSYSERR_NOTSUPPORTED` before allocation or callback. `MODM_STOP`, `MODM_PAUSE`, `MODM_RESTART`, `MODM_STRMDATA` and `MODM_PROPERTIES` return `MMSYSERR_NOTSUPPORTED` without changing the immediate-output queue or stream state. `MODM_GETPOS` also returns `MMSYSERR_NOTSUPPORTED` and leaves the caller's `MMTIME` untouched because the immediate-output path has no playback cursor. KS write retirement counts transport bytes and does not provide the stream position requested by this message. Microsoft documents the public stream query as [midiStreamPosition](https://learn.microsoft.com/en-us/windows/win32/multimedia/midi-streams). DirectMusic, volume and patch caching are outside the chosen MIDI port interface.

### Hosted NT surprise removal

**Amendment status: agreed under the maintainers' blanket decision, with independent review advising agreement (section 6).**

On NT 4.0 under QEMU, removing a hosted USB audio function with wave and
MIDI handles open left the KS aliases enabled and the WinMM clients waiting
while WDMHOST deferred final removal. The upstream USB audio driver
rdcuaud handles surprise removal itself and defers forwarding it to
PortCls so its open handles can still close.

After sending surprise removal, WDMHOST marks the hosted PortCls adapter
removed, disables the node's hosted interface aliases through the normal
interface-state path and drains the open pins. Pin queue admission and
retirement are synchronized under the pin lock so an in-flight submission
either drains with the queue or completes with STATUS_DEVICE_REMOVED.
New creates and control requests fail with that status. Cleanup and close
continue to release their objects and WDMHOST sends final removal after
the last handle closes. This amendment applies to the NT host.

WDMWAVE signals removal through errors and buffer completions. A failed
MIDI stream request retires pending I/O and returns queued headers once.
MIDI reset can return MMSYSERR_NOTENABLED, and the handle can still close.
Wave reset returns MMSYSERR_NOERROR. When a wave stream sees a failed
request, it retires pending I/O and returns queued headers. An idle
render stream has no request pending and can encounter the failure on a
later submission. Opening an in-range stale wave or MIDI ID returns
MMSYSERR_NOTENABLED.

Exercise queue admission and retirement on both sides of the removal
transition, including a pending capture request and a partial MIDI write.
Repeat the open-handle removal and replug reading on NT 3.51 and NT 4.0.
Check that queued headers return once, that close runs even after MIDI
reset returns MMSYSERR_NOTENABLED, and that an open on the stale ID fails.

### Hosted PortCls service notifications

The one-CPU NT 3.51 QEMU loopback faulted in the MIDI render update
when it accessed the packet after the miniport's Write. The inferred
sequence is that Write notified inline and a nested update retired the
outer call's packet. The outer update held the pin spin lock at
DISPATCH_LEVEL. On the uniprocessor HAL that acquire relies on raising
IRQL for exclusion. A synchronous callback is already running on the same
CPU at that level and can enter the nested update. `src/kernel/nt_legacy.h`
undefines the DDK's alias and declares the stdcall `KeAcquireSpinLock`.
WDMHOST imports `hal.dll!KeAcquireSpinLock` as listed in
`scripts/imports/wdmhost.sys.allow`. The
[HAL reading](../testing/hosted-nt-midi.md#portcls-service-notification-reentry)
confirms that this entry point raises IRQL and saves the previous IRQL
without accessing the pin's lock word. See
Microsoft's [Multiprocessor-Safe](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/multiprocessor-safe)
description of IRQL-based exclusion.

Use the documented [service group DPC](https://learn.microsoft.com/en-us/windows-hardware/drivers/audio/service-sink-and-service-group-objects)
for every immediate request, including requests at or below DISPATCH_LEVEL.
The request path uses interlocked state and the Windows 2000 DDK
`wdm.h` DPC interface so it can also be called from an ISR. Each
group coalesces requests before its first pass and remembers one pending
pass while callbacks are running. After the callbacks return, arm a
private one-shot timer for that follow-up. Use a relative due time of
10 ms plus one clock increment from KeQueryTimeIncrement to allow for
[early expiry of relative timers](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/timer-accuracy).
Requests coalesce while the timer is outstanding. Each callback-driven
follow-up needs a fresh timer expiry, so a miniport that repeatedly
notifies without progress cannot keep the DPC queue draining by
reinserting itself.
Keep a group reference from the initial queue through every follow-up
and its timer, dropping it when the chain goes idle.

The caller-facing delayed-service timer submits through the same
dispatcher. A caller that uses it must retain a group reference until
the timer is canceled and its callback is quiescent or has completed.
Snapshot the group's members under its lock and call them at
DISPATCH_LEVEL outside it. Member Release must be safe at DISPATCH_LEVEL
for a snapshot or a group's final release. Keep the existing pin locks,
packet handling and polling timers.

All group-serviced miniport and stream callbacks use the dispatcher.
The direct pin-timer updates and direct WavePci mapping notifications
retain their existing paths. Topology has no Notify method.
This change applies to the service group shared by WDMHOST and the
Windows 95 PortCls library.

In the PortCls MIDI host test, have a fake Write notify twice while an
update holds a packet, then verify one retirement and one deferred pass.
Cover coalescing before dispatch, timer expiry, repeated notifications
from a Write making no progress, and the final release by a DPC. Rebuild
and check the imports of WDMHOST and the Windows 95 library. Rerun the
NT 3.51 and NT 4.0 QEMU duplex wave and MIDI loopback and removal.

### Installation and build

In `src/installer/desktop.nsi`, run `HOSTCTL midi remove` before any deletion of HOSTCTL.EXE or WDMWAVE.DLL on full NT uninstall. Treat an absent registration as a successful no-op. If restoring `wdmmidi.prev` or removing the owned registration fails, keep the tool, driver and retry state. Clear the backup after successful restoration. Setup stages the DLL and registers the host. Users register MIDI with HOSTCTL after Setup, so Setup rollback leaves Drivers32 registrations alone.

Provide `HOSTCTL midi install|remove` beside the existing wave command. Install WDMWAVE.DLL from beside HOSTCTL.EXE into the system directory and register that DLL under HKLM\Software\Microsoft\Windows NT\CurrentVersion\Drivers32 through the existing Drivers32 profile mapping. The existing `HOSTCTL midi [reference]` diagnostic retains its syntax, with `install` and `remove` selecting registration. Prefer an unused `midi` or `midi1` through `midi9` slot on NT 3.50 onward. The proposed NT 3.1 path uses `midi` and preserves its old value under `wdmmidi.prev` before taking it. Gate this behavior on the NT 3.1 guest reading of primary and numbered slots alongside a native MIDI driver. Until the reading validates the need for and safety of the primary-slot path, refuse to displace an occupied `midi` value. Repeated install keeps the selected slot and prior value. The kit records its chosen slot in `wdmmidi.slot`. Remove only an owned registration and restore a saved primary value when applicable. Wave and MIDI registrations have separate ownership and share the installed DLL. Neither removal deletes the DLL. Keep MIDI slot selection, ownership and restore logic in a testable HOSTCTL unit with injected profile reads and writes. Install must preserve an occupied slot if a backup write fails and undo a newly written backup if taking the slot fails. Remove checks that the slot still points to the kit's registration before restoring the saved value.

When both Drivers32 slots name the DLL, WinMM calls `DriverProc(DRV_LOAD)` for each slot. The mapped module has one process-attach `LibMain` and shared statics. Count successful `DRV_LOAD`/matching `DRV_FREE` pairs for shared initialization and teardown. Keep each registration and open stream's state independently owned. Removing one slot removes only its registration. Its release leaves the other slot's streams, discovery state and module reference live.

Use the repository's `build_msvc.py w32` entry point, which uses Open Watcom 2 and the repository runtime for these user-mode images (records 0023 and 0028). The MSVC 6.0 kernel build and its toolchain map stay as they are. Check exports and the NT import allowlists after the build.

## 3. Windows 95

### Win16 driver and protected-mode transport

An Open Watcom Win16 DLL (installed as `WDMWAV16.DRV`) exports `DriverProc`, `wodMessage`, `widMessage`, `modMessage` and `midMessage` to MMSYSTEM. Win32 clients reach it through the system multimedia layer. Use the Win16 DDK message and capability layouts at that boundary, and keep WinMM handles and headers in the DLL.

MMSYSTEM loads one shared Win16 module for the wave and MIDI classes. `DriverProc(DRV_LOAD)` initializes module-wide state on the first load. `DRV_FREE` tears it down on final release, after both classes have released their references. Keep per-direction class state and per-open streams independent. In the MEDIA devnode path, each export handles its `WODM_INIT`, `WIDM_INIT`, `MODM_INIT` or `MIDM_INIT` and the `DRVM_ENABLE`, `DRVM_DISABLE` and `DRVM_EXIT` notifications for that devnode. Disable closes admission in that direction and drains active work. Exit releases that direction's state after its handles are closed. Verify the devnode and shared-module lifetimes in guests. See the Windows 95 DDK, "Multimedia Subsystem Driver Notification".

The DLL resolves the `WDMKIT` VxD through the Windows 95 DDK Device API procedure (INT 2Fh AX=1684h, BX=`WK_VXD_ID` (7BD1h), as in `src/gui/probe.c` and the WDMKIT descriptor in `src/kernel/vxd.asm`). It far-calls the returned ES:DI protected-mode entry (`pm_api_entry` in `src/kernel/vxd.asm`). Define the AX codes in `src/include/protocol.h`: `WK_VXD_AUDIO_VERSION` (5750h), `WK_VXD_AUDIO_CAPS` (5751h), `WK_VXD_AUDIO_FORMAT` (5752h), `WK_VXD_AUDIO_OPEN` (5753h), `WK_VXD_AUDIO_CLOSE` (5754h), `WK_VXD_AUDIO_STATE` (5755h), `WK_VXD_AUDIO_QUEUE` (5756h), `WK_VXD_AUDIO_POLL` (5757h) and `WK_VXD_AUDIO_CANCEL` (5758h). Dispatch that range in `pm_api` after the existing target and PCI tests and before the default `_WkVxdQuery`/`_WkVxdDeferred` path. Update the address-free contract in `pm_api_entry` and preserve the legacy query behavior. VERSION returns the supported version in AX without a buffer. Other audio calls return status in AX and take a request at client DS:SI with a fixed header containing the version and total size. Scalars and opaque stream IDs have fixed widths. Variable data uses offsets and lengths within the request.

Use VMM `Get_Sys_VM_Handle` to check the caller VM at entry. Reject V86 callers using the saved client flags before interpreting DS as a protected-mode selector. Use `_GetDescriptor` and `_SelectorMapFlat` for the caller VM. Require a present user data segment with the necessary access, reject expand-down segments, and check the header and full request against the effective segment limit and 16-bit offset boundary, with checked linear address arithmetic. Check user page access and write permission on copy-back with `_PageCheckLinRange` and lock pages for each synchronous copy with `_LinPageLock`/`_LinPageUnLock`. Validate a private snapshot of the header before copying the rest, and check every variable extent against the validated size. Return an error on a failed check or mapping, release locks on every path and retain no client pointer. The VxD owns the pin, submitted packet storage and completion records. Render data is copied into VxD-owned buffers at submission and capture data is copied back on polling. VMM work dispatches KS requests outside interrupt context.

### Device enumeration and capabilities

Each export advertises one device per eligible, distinct hosted pin in its direction. The four counts may differ and each is zero if no such pin is live or the PM audio version is unavailable. Wave eligibility requires a standard streaming PCM pin that can negotiate a format the converter supports. MIDI uses section 2's streaming filter and data range rules. In both cases KS data flow IN maps to WinMM output and flow OUT maps to input. Deduplicate aliases by hosted filter identity and pin ID.

The VxD returns the eligible pins and their identities through the capability query. Sort each direction by hosted filter instance identity and pin ID, then map WinMM IDs starting at zero to that snapshot. Freeze the snapshot on the first count, caps or open request for the direction. Keep it for the devnode's enabled lifetime. Rebuild only on a fresh native enumeration after enable. Replace the presentation when its eligible pin inventory changes, as specified below. On caps lookup and open, verify the saved filter instance, its live generation, pin ID, direction and streaming signature. A removed or replaced pin leaves a stale slot, which returns `MMSYSERR_NOTENABLED`. It cannot shift or retarget another ID. Report `MMSYSERR_BADDEVICEID` for an ID beyond the snapshot.

Fill Win16 `WAVEOUTCAPS`, `WAVEINCAPS`, `MIDIOUTCAPS` and `MIDIINCAPS` with the driver's IDs and version and the hosted name, terminated within `MAXPNAMELEN`. Prefer the hosted friendly name and fall back to the subdevice reference. Wave advertises mono and stereo as supported by the conversion path. Set a standard PCM format bit only if that client format passes the same negotiation as a format-only open. Output reports sample-accurate position when provided and claims no volume, pitch or playback-rate control. MIDI output reports `MOD_MIDIPORT` and all 16 channels without synth voices, patch caching, volume or stream support. MIDI input reports no optional capability flags. GETNUMDEVS uses the devnode in `dwParam1`, GETDEVCAPS uses the devnode in `dwParam2` and the `MDEVICECAPSEX` in `dwParam1` with its capability buffer and size, and OPEN takes the devnode from its open descriptor. Confirm these proposed call layouts against Windows 95 DDK `INC16/MMDDK.H` and the MSSNDSYS sample as specified in section 1.

### Wave and MIDI dispatch

- `wodMessage` handles `WODM_GETNUMDEVS`, `WODM_GETDEVCAPS`, `WODM_OPEN`, `WODM_CLOSE`, `WODM_WRITE`, `WODM_PREPARE`, `WODM_UNPREPARE`, `WODM_RESET` and `WODM_GETPOS`. It also handles `WODM_PAUSE` and `WODM_RESTART` to suspend and resume queued output.
- `widMessage` handles `WIDM_GETNUMDEVS`, `WIDM_GETDEVCAPS`, `WIDM_OPEN`, `WIDM_CLOSE`, `WIDM_ADDBUFFER`, `WIDM_PREPARE`, `WIDM_UNPREPARE`, `WIDM_START`, `WIDM_STOP`, `WIDM_RESET` and `WIDM_GETPOS`. STOP ends capture, returns a partially filled buffer and retains unused buffers. START resumes capture with the remaining queue.
- PREPARE and UNPREPARE return `MMSYSERR_NOTSUPPORTED` to delegate preparation to WinMM. WRITE and ADDBUFFER require a prepared, unqueued header. GETPOS reports completed client bytes, samples or milliseconds as requested. RESET retires pending work, returns all queued headers exactly once and zeros position. CLOSE returns `WAVERR_STILLPLAYING` while a header is queued or in flight, leaving the stream usable. Send `WOM_OPEN`, `WOM_DONE` and `WOM_CLOSE` for render and `WIM_OPEN`, `WIM_DATA` and `WIM_CLOSE` for capture. Only a successful real open sends OPEN. Send DONE or DATA once, after updating the header, and send CLOSE after a successful close.
- The Win16 `modMessage` and `midMessage` use section 2's MIDI dispatch and stream rules with the Windows 95 ABI and capability layouts above. Both closes return `MIDIERR_STILLPLAYING` for queued or in-flight headers. Cooked output opens are refused before allocation or callback. Output and input reset follow section 2, including Note Off and damper off without EOX on output. Unhandled wave and MIDI messages return `MMSYSERR_NOTSUPPORTED`.

### Completion pump and client exit

On the first streaming open, the DLL starts a dedicated Win16 multimedia task with MMSYSTEM's `mmTaskCreate`. That task creates a hidden window and runs its own `GetMessage` and `DispatchMessage` loop. Request a 10 ms interval with USER `SetTimer` to deliver `WM_TIMER` there while streams are open, including when the only clients are Win32 processes. Delivery of a ready completion depends on the effective USER timer granularity and scheduling. Measure completion-to-callback delay in RTM and OSR2 guests. A failed task or timer start unwinds the open. On each tick the task polls the PM API, updates headers, and calls `DriverCallback` through MMSYSTEM outside the queue lock and protected-mode call. Interrupt and DPC handlers only record completions. Guard against reentrant polling. Stop the timer on last close and exit the task before final module unload.

The last close does not wait for the task. It posts `WM_CLOSE`; a stream opened before the task takes it keeps the task. Windows 95 closes a Win16 program's stream while it ends the session, and a task that spins there keeps the pump and the restart from going on (read on OSR2, [wdmhda-below-98.md](../testing/wdmhda-below-98.md)). An open that finds the old task ending, or the new one starting, waits at most five seconds and looks again after each yield, since another open may have started the next task; it does not wait on the pump task itself. The timer ends a task that no stream uses, so a `WM_CLOSE` that could not be posted is asked for again. When the module is about to go, the driver waits at most five seconds; a pump that is still there then keeps the module loaded, with the window class: the driver takes one reference to its own module before it starts a pump, and gives it back in the free that finds the pump gone. After a free that did not, the module stays until the next such free or the end of Windows. While an open waits or a stream is still closing, the free is refused.

Win16 tasks and Win32 processes share the System VM. Win32 processes have their own address spaces within it. The PM API accepts that VM and uses a generation-tagged stream ID for each open; VM identity cannot detect a task or process exit. For ordinary close and client exit, use the reset and close dispatch from MMSYSTEM to stop submissions, retire I/O and invalidate the stream ID. The driver uses MMSYSTEM's callback information and never calls a raw application callback address. Verify in guests that MMSYSTEM cleans up queued streams on Win16 task and Win32 process exit, including forced termination, while other clients continue streaming. If exit can bypass cleanup or leave callback storage live in the pump after the client dies, Windows 95 enablement is gated on a documented owner-lifetime mechanism and a repeat of that reading. On the existing VxD `System_Exit` control path, before the host scheduler stops, reject further audio PM calls, invalidate all stream IDs and cancel and retire pending work without callbacks. Device removal likewise cancels and retires pending work before freeing its storage. See the `Programmer's Guide to Microsoft Windows 95`, "Windows 95 Architecture", and the Windows 95 DDK VMM control messages.

### Wave and MIDI transfers

For wave, the DLL validates the client's `WAVEFORMATEX` (8- or 16-bit PCM, mono or stereo, whole frames, consistent block alignment and byte rate). The VxD finds the hosted PCM render or capture pin and sends `KSPROPERTY_PIN_DATAINTERSECTION` with a `KSP_PIN`, `KSMULTIPLE_ITEM` and an aligned `KSDATARANGE_AUDIO` constraining the requested sample rate, channel count and sample size (`src/host/pcport.c`, `dataIntersection`). Validate that the returned PCM format is supported by the conversion code before creating the pin. If the exact request fails, try supported PCM formats from the pin ranges through the same intersection and use the agreed format for pin creation. Format-only opens follow the same negotiation without creating a stream. The DLL converts between client and pin PCM in both directions using the PCM conversion routines from `wdmwave.c` factored into `src/mmdrv/wavepcm.c` and `wavepcm.h` for both front ends. Preserve NT conversion behavior, fractional phase and residual frames across buffers. Use explicit 32-bit types for the shared converter arithmetic, including the interpolation product. Form the existing 16.16 step from a 32-bit quotient and 16 fractional bits derived from its remainder, comparing before doubling to avoid overflow. Keep NT KS position arithmetic in `wdmwave.c`. Win16 counts completed client bytes in two 32-bit words with carry and uses 32-bit limb arithmetic for sample and time conversion before returning the DWORD position. The shared conversion and Win16 position paths require no compiler 64-bit helpers.

The VxD queues bounded frame-aligned wave packets and keeps the KS queue fed independently of the completion timer. It derives packet durations from pin frames and sample rate, with the pin pacing the stream. The DLL accounts completed bytes in the client format for WinMM position and returns each WAVEHDR after its last render fragment retires or its captured data has been copied and converted. For MIDI the VxD uses the streaming pin signature and `KSMUSICFORMAT` records from section 2. At input START the VxD zeros the capture clock accumulator at RUN. On each completed KS read it validates the events and accumulates each event's `TimeDeltaMs` across packets, modulo DWORD. The port times the first event from RUN and subsequent events from the previous one (`src/host/pcport.c`, `src/qa/evidence/host-midi-wavert.txt`). The VxD queues each record with that start-relative time. The DLL uses the time of the first byte of each MIDI message across packet boundaries and the time of the real-time byte itself for a real-time message. It handles MIDI parsing and long headers. The poll timer schedules callback delivery. MIDI uses event deltas and has no PCM negotiation or conversion.

### Windows 95 build and packaging

Extend `build_msvc.py w32` through the Win16 build in `src/installer/build_w32.py` and add the matching target in `src/mk/gui.mk`. Build the NE DLL with Open Watcom 2 and link with `nodefaultlibs`, `wkrt16.lib` and a new Win16 DLL startup in `src/rt/rtstart16dll.asm` following record 0023. Confirm the loader entry, data segment and unload conventions against the Win16 DDK before writing the startup and check its link map for runtime dependencies. Add `src/mmdrv/wdmwav16.def` for the five exports above and carry those names into the Watcom link. Add `scripts/imports/wdmwav16.drv.allow` for the measured NE names and ordinals. Include the image in the runtime, import and package checks in `src/mk/gui.mk` and `src/mk/bld.mk`.

Stage WDMWAV16.DRV in the Windows 95 audio payload in
`src/installer/desktop.nsi` and the release kit in `src/installer/release.py`.
Require the driver in `src/installer/check_release.py` and check its NE
header in `src/qa/check_media.py`. Retire WDMWAV16.INF from the staged
payload and package checks.

### Windows 95 installation and removal

The per-function MEDIA children below are the only new Windows 95
registration. Retire the Add New Hardware model for `ROOT\WDMWINMM` and
the staged INF's software install section. Setup creates no root MEDIA
devnode and writes no SYSTEM.INI driver alias. With no eligible hosted
function, there is no presentation to start at boot.

Up to 1.6, ordinary desktop Setup only staged the driver: the
client-exit reading in section 4 gated ordinary enablement, including the
system copy and installer-owned `Enabled` DWORD under
`HKLM\Software\WdmKit\Winmm95`. Value 1 enables the binding. An absent
value leaves it disabled. `/Winmm95Test` installs that same system copy
and setting for the guest reading. WDMKIT owns the MEDIA
children.

**Amendment for 1.7** (maintainers, through their coordinator: "Ordinary 95
Setup turns the WinMM driver on in 1.7, only if all of these pass on 95 OSR2
and 95 RTM"). The maintainers then decided it for 1.7
("Turn it on in Setup"), with the blue screen in
[wdmhda-below-98.md](../testing/wdmhda-below-98.md) known and, at the time,
without a found cause; it was later found in the emulator. Ordinary, silent and upgrade runs of Setup install and enable the
driver, once the VxD is this kit's (`Winmm95TurnOn` in `winmm95.nsh`). These
rules go with it:

- The switches are whole words of the command line (`Winmm95Switch`); one
  inside another argument's value turns nothing on or off. `/SOUND95=off` turns
  the driver off, on Setup and on `UNINST.EXE`, which then keeps the rest of
  the kit; `/SOUND95=on` on Setup turns it on; off wins over on. Where the text
  `/SOUND95` or `/Winmm95Test` is in the line, wherever it stands, and no whole word gives on or
  off, or a quote is left open or follows a backslash, the line counts as
  unreadable: Setup ends with an error, for an unknown word before it changes
  anything (`ReadLevelSwitches`), and `UNINST.EXE` removes nothing, which is
  safer than a guess. No line with either switch removes the kit, on any
  system: `UNINST.EXE` reads it before anything else and, off Windows 95 or for
  anything but off, changes nothing and ends with exit code 2
  (`un.Winmm95Refuse`). The Program Manager wizard's `UNINST.EXE` does the same
  before it copies itself (`WkRemoveRefused` in `setup_levels.h`). An off that was read stands beside such a word. The
  line is the one NSIS's `GetParameters` gives, which needs a blank after an
  unquoted program name. `/Winmm95Test`, the test switch of earlier kits, still
  means on for Setup and off for `UNINST.EXE`.
- `Enabled` 0 is the user's choice to have it off. `/SOUND95=off` writes it
  before it removes the driver, and later Setups and upgrades leave the driver
  off. `/SOUND95=on` turns it on again. The kit's own removal forgets the
  choice. A kit up to 1.6 had the driver off unless its test switch was used,
  and its `UNINST.EXE /Winmm95Test` left no value: that cannot be told from a
  kit that never had it on, so an upgrade from 1.5 or 1.6 turns the driver on.
- Another product's `WDMWAV16.DRV` in the system's folder stays, on
  installation, upgrade and removal, and Setup reports it. The commit notes
  the time and size of the file it publishes (`Placed`), and a file that is
  neither that one nor the kit's own is another's, whatever `Owned` says; a
  kit up to 1.6 noted nothing, and its `Owned` is trusted. A copy that fails
  or is taken back leaves no `Owned` for the empty place.
- Setup writes no wave or MIDI entry of SYSTEM.INI and no preferred device;
  entries of the user's own stay.
- When the driver cannot be put in place (a system copy that is not the
  kit's, one in use, a deletion still waiting for a restart, a failed copy), Setup puts
  back what was there, an adopted kit's older presentation included, reports
  it and installs the rest of the kit. Under
  `/SOUND95=on` the failure ends Setup. An earlier kit's driver
  that was on is on again, except in an upgrade, which ends with an error and
  leaves it off for the next run, since it does not work with the new
  `WINWDM.386` (record 0181, section 14). A commit that fails (a registry value that
  cannot be written) leaves the driver off and is reported in the same way,
  and the next Setup begins again.
- A place that a cut run or a deletion done by the restart left free may hold
  another installer's file. Setup and removal compare it with the kit's own
  driver, byte for byte (a cut copy counts as the kit's where a run had
  begun one), and leave another file alone. A file that is empty
  or only the start of the kit's driver cannot be told from a cut copy, and
  counts as one while the mark stands: it is no working driver, so nothing
  that works is lost. What cannot be
  compared, because the kit's own copy is gone, is left; Setup takes the
  kit's own driver, byte for byte, back whoever left it. Removal notes the
  time and size of the file it is about to delete (`Removing`), so that a removal cut
  after the deletion does not take a later file for it; two files of one
  time and one size are taken for one file, and so are two of one time where
  another process let nobody read the first. A deletion queued by a kit up to
  1.6 has no such note, and a cut copy is then told by its bytes alone. Only the whole
  driver is published. A repair puts a missing or cut driver back; another file
  in the place of a driver that is on stays, and Setup reports it.
- A legacy MEDIA binding is removed by the kit's own copy of the driver. The
  system's runs only when it is the kit's whole driver or begins with a cut
  kit copy; where the kit's own copy is empty or gone altogether it runs as it did in
  every kit up to 1.6, on a class key that carries this kit's mark.
- As in record 0177, Setup and removal answer a run cut at any point and one
  fault at a time, not two together: a staged driver that a cut run left and
  that another process then lets nobody read is taken for another's, and stays.
  The faults are a cut run, a file in use or that cannot be opened, copied or
  read to its end, and a registry value that cannot be written or deleted; a
  disk read that fails once and works the next time is not one of them, since
  NSIS does not report it.
- A driver that is on and is the installed kit's own copy, byte for byte, is
  replaced on an upgrade by the new kit's; one that cannot be ends the
  upgrade, which the next run of Setup finishes.
- A computer with no hosted sound function has no presentation, so no
  device appears and nothing is loaded at start.

On a computer with a sound card of its own Windows 95 gives the hosted device
wave device number 0 and the card the next one. The card stays the preferred
device, with its mixer and volume; a program that opens device 0 by its number
plays through the hosted device. The DDK does not say how Windows 95 orders
the devices, and the only way seen to change it, a stop and a new start of the
user's card, is not used (maintainers: the hosted device is added all the same,
and the using documents say so). The readings are in
[wdmhda-below-98.md](../testing/wdmhda-below-98.md).

On upgrade, remove a proven kit-owned old root presentation
through native device removal and remove only recorded legacy aliases
that still name the owned driver. If old registration cannot be retired
safely, leave native enablement off and keep the existing installation
available for removal. Before committing Setup, mark the staged copy
with the installer-owned Winmm95 Staged DWORD and use the Backup DWORD
to mark the displaced system copy. If staging fails, restore the
backup while the legacy binding and aliases are still intact. After
the other Setup steps succeed, retire the native root binding and
legacy aliases, then enable publication. Setup maintenance resumes
that commit if retirement or enablement fails.

Uninstall clears enablement and asks WDMKIT to retire its presentations
before removing the owned system copy. Defer file removal if presentation
retirement is pending. If MMSYSTEM still has the file loaded after
native removal, append `NUL=<absolute 8.3 path to the owned driver>` to
WININIT.INI under `[rename]` and retain the pending state until the file
is gone. Reinstall must retire the exact pending deletion before reusing
the destination. Preserve unrelated entries and retry if scheduling
fails. See Microsoft's [Windows 95 in-use file removal procedure](https://www.betaarchive.com/wiki/index.php/Microsoft_KB_Archive/140570).
The hosted function, its driver and WINWDM.386 survive audio uninstall.

Update `docs/using/hosted-winmm.md` with the installer enablement
setting, MEDIA child binding, upgrade cleanup and pending deletion.
Keep its NT Drivers32 `midi` and `midi1` through `midi9` slots,
`wdmmidi.prev` and restoration descriptions. Update
`docs/using/wdmhost-keys.md` to say wave or MIDI enumeration can start
a demand-start host, and list `midi install|remove` and the retained
MIDI diagnostic in `src/installer/DISK.TXT`. Submit user-facing wording
for maintainer approval.

### Late-arriving MEDIA presentations

**Amendment status: agreed under the maintainers' blanket decision, with independent review advising agreement.**

#### Publication and native context

WDMKIT presents one resource-free MEDIA child under each started hosted
function that has at least one eligible KS pin and a live CONFIGMG
devnode. The hosted function is a valid CONFIGMG parent. WINWDM creates
its devnode under its own parent in `WkPnpEnumHandler` and records the
returned handle in `WK_NODE.Devnode` in `src/kernel/vxd_pnp.c`.
Use that function devnode as the parent, including when the function
has no WDM children of its own.

Reconcile after hosted START succeeds and after changes to enabled
audio interfaces. The worker qualifies and deduplicates pins by
direction with the PM capability rules, then publishes the inventory
and its generation. It queues native work through the scheduler,
which wakes through the global event in `src/kernel/vxd_plat.c`.
Submit `CM_Call_At_Appy_Time` (0033:004eh, flags zero) from the native
work submission path outside the scheduler pass. Serialize with
existing native work and the removal gateway as in record 0004.
Perform tree and registry operations from the CONFIGMG appy callback
in the System VM. The global event is a wakeup. PNP_NEW_DEVNODE and
CONFIG_ callbacks can run inside native tree calls, so they update
state and queue follow-up work without calling tree mutation services,
waiting for the worker or issuing KS I/O.

The inventory, and WDMWAVE.DLL's MIDI discovery on NT, open only interfaces of
KSCATEGORY_AUDIO, KSCATEGORY_RENDER, KSCATEGORY_CAPTURE and
KSCATEGORY_SYNTHESIZER, the registrations Windows' own sound support takes
filters from; a filter registered only under a private class is not found. Another class's interface, such as a COM port's, is
no KS filter: opening it opens the device, and its driver need never complete
a KS request, which holds the PnP thread.

At appy delivery, recheck enablement, shutdown, parent handle and
device ID, hosted and CONFIGMG start state, removal state, and the
worker's inventory generation. Keep a reference until the callback
finishes. Coalesce queued changes and retry stale or temporarily
blocked work after the next eligible pass. Use a fresh kit-owned
`WDMKIT\WINMM\<instance>` ID for each presentation. Check for an
existing devnode and hardware key before publishing. Populate and
journal the private MEDIA software key first, then stage the hardware
key and close it before calling
`CM_Create_DevNode(&child, id, parent, CM_CREATE_DEVNODE_NORMAL)`
(0033:000bh). Windows 95 reads ConfigFlags during creation and queues
configuration work before returning the child handle. The normal flag
allows the installed-driver path to run without entering the explicit
wait-for-install path.

A numeric handle still reserved by a retired instance cannot acquire
the new binding. After Create returns, commit the child-to-function
mapping before returning from appy time or calling
`CM_Setup_DevNode(child, CM_SETUP_DEVNODE_READY)` (0033:0034h) if
CONFIGMG has yet to start the child. A loader callback can succeed only
for a committed binding. Check the actual CONFIG_START and devnode
status before treating the presentation as started. Log the Create and
Setup returns and the available devnode status and problem. See
`docs/testing/winmm95.md` for the native ordering.

#### Registry ownership and removal

Allocate an unused, private
`HKLM\System\CurrentControlSet\Services\Class\MEDIA\<nnnn>` software
key for each child and record ownership of that exact key and device
identity. Populate it with `DevLoader=mmdevldr.vxd`,
`Driver=*WDMKIT`, `Drivers\SubClasses=wave,midi`, and the `Driver`
and `Description` values under `Drivers\wave\WDMWAV16.DRV` and
`Drivers\midi\WDMWAV16.DRV`. Under `HKLM\Enum\<id>`, mark the fresh instance key with the same
owner identity and write `HardwareID=WDMKIT\WINMM`,
`DeviceDesc=RDC WinWDM audio`, `Class=MEDIA`, and
`ClassGUID={4D36E96C-E325-11CE-BFC1-08002BE10318}`. Write the
four-byte binary `ConfigFlags=0` for the installed device and set the
`Driver=MEDIA\<nnnn>` link last. Before accepting the loader call, verify the live mapping and
its child, parent, inventory and ownership. Persisted registry entries
alone cannot start a presentation from an earlier boot or failed setup.

A hosted function stop queues withdrawal of its MEDIA child. For
planned withdrawal, call `CM_Query_Remove_SubTree(child,
CM_QUERY_REMOVE_UI_NOT_OK)` (0033:000ch), then on success
`CM_Remove_SubTree(child, CM_REMOVE_UI_NOT_OK)` (0033:000dh), at
appy time. On surprise removal, close admission and retire hosted work
without waiting for clients to close. Let an in-progress CONFIGMG
parent removal remove its subtree. If native child removal is still
owed after hosted teardown, queue it at appy time using the existing
NativeRemoveOwed pattern. Keep the hosted child-removal loop and its
shutdown abort. Mark the retiring function AudioRemoving and retire
its streams after that loop and before REMOVE_DEVICE or interface
withdrawal. A replug starts with a new hosted generation.

WDMKIT deletes only its exact hardware instance and software subtrees. Wait
until CONFIGMG has completed native removal, outside the callback.
For a parent-driven removal, defer cleanup until the original child
is confirmed gone by its CONFIGMG ID. Retain the ownership record
across restart if cleanup is still owed. On the next appy pass after
boot, check for the original devnode by ID and complete retirement
before reclaiming its key. The record is written before the software key's
owner value, so an interrupted publication can leave a recorded key
with no owner value, or another one. Such a key was never proven this
presentation's: keep the key and any devnode, discard only the record
and go on. A registry read failure keeps the record for the next pass,
for the software key's owner value, its Enum reservation and the Enum
leaf's owner value alike; the reservation is read before any removal.
Use the same ordering for rollback if
creation reached CONFIGMG, retaining ownership and retrying if removal
or key deletion fails. Delete the private hardware leaf before releasing
its software key so its Driver link cannot survive software key reuse.
If no child was ever created, the keys allocated by this attempt can be
discarded. The
`Drivers\MIGRATED` and `Drivers\DevNode` values survive through native
removal and disappear with the private software subtree. Leave all
other hardware keys, the shared MEDIA class key, MMDEVLDR's separate
MediaResources bookkeeping, and unrelated registrations to their owners.

#### Driver-role control and configuration callbacks

CONFIGMG loads and invokes MMDEVLDR using the MEDIA software key. The
publisher can create the child before MMDEVLDR is resident. Check the
registration service when MMDEVLDR directs the driver-role call.
MMDEVLDR loads
the ring-0 Driver with DLVXD_LOAD_DRIVER (role 2). `*WDMKIT` selects
the resident static DDB. For its own published presentation, WDMKIT
takes the child from EBX and role from EDX, and calls
`MMDEVLDR_Register_Device_Driver` (044a:0000) with the child in EAX,
callback in EBX and presentation reference in ECX. Return
`CR_SUCCESS` in EAX on successful registration and propagate a
registration error in EAX. Set carry for both results. Carry set
marks EAX as the explicit CONFIGRET in this directed control call.
Carry clear makes CONFIGMG treat the result as zero. Reject stale or
unpublished presentation identities with an explicit failure, and
leave other WDMKIT bindings on their existing control path.

The five-argument CONFIG_ callback validates the target and its
presentation reference, and returns CONFIGRET in EAX. It claims no
I/O, IRQ, DMA or memory and has no enumerator or hardware to program.

| Message | Reply and action |
|---|---|
| CONFIG_START (first or dynamic) | CR_SUCCESS for a current, fully bound child with a started parent and eligible inventory. Mark it started and make its inventory available before returning, since MMDEVLDR can notify Win16 immediately. CR_FAILURE for a stale or retiring binding. |
| CONFIG_TEST (CAN_STOP or CAN_REMOVE) | CR_SUCCESS without changing state. An in-use Win16 record can be disabled and retire later. |
| CONFIG_TEST_FAILED, CONFIG_TEST_SUCCEEDED | CR_SUCCESS without changing state. |
| CONFIG_FILTER | CR_SUCCESS with the requirements untouched. |
| CONFIG_STOP (dynamic or problem) | CR_SUCCESS. Close admission for this child and mark it stopped. Retain its binding and software key for a possible native restart. |
| CONFIG_PREREMOVE, CONFIG_PREREMOVE2 | CR_SUCCESS. Mark retirement and close admission. Defer cleanup. |
| CONFIG_REMOVE (dynamic, shutdown or reboot) | CR_SUCCESS. Mark the instance removed and queue post-removal cleanup. Accept a repeat retirement notification without repeating teardown. |
| CONFIG_PRESHUTDOWN, CONFIG_SHUTDOWN | CR_SUCCESS. Quiesce admission and let the existing shutdown path retire audio without callbacks. |
| CONFIG_ENUMERATE, CONFIG_SETUP, CONFIG_CALLBACK, CONFIG_APM, CONFIG_VERIFY_DEVICE, CONFIG_READY, CONFIG_PROP_CHANGE, CONFIG_PRIVATE, other messages and unknown subfunctions | CR_DEFAULT. |

#### Refresh and Win16 lifetime

Compare each reconciled inventory with the one presented at START,
including pin identity and direction. A change such as MIDI appearing
after wave, or capture after playback, queues replacement of the
enabled child. For an elective change with live streams, defer
replacement until the last close and reconcile again. If no eligible
pins remain, withdraw the presentation and retire affected streams.
Remove the old child through CONFIGMG and create and configure a
fresh one with a fresh private key and a snapshot of all currently
eligible directions. A failed query/removal leaves the old native
identity intact and queues retry. A parent stop or removal takes
precedence over replacement.

Normal CONFIG_REMOVE at MMDEVLDR file offset 24bbh calls action 0
(1b14h-1b23h) before the provider callback and drops the loader record
at 24edh-24feh. CONFIG_START sends action 1 at 1aebh-1af1h after
successful start (25efh-2605h on first start). In MMSYSTEM, action 0 at
03:1b23 retires records for the old devnode and action 1 at 03:1b2c
loads the new binding. The path through 03:3525 and 03:18de-1912
initializes/enables the replacement and calls the per-class count
routine. That routine issues GETNUMDEVS and saves the result at
03:0e46-0e59. Public count calls read cached counts. Keep the old
snapshot frozen until it is disabled and let the new notification
create fresh counts for all directions. [Windows 95 binary and DDK readings](../testing/winmm95.md#native-plug-and-play-binding)

The PM capability lookup accepts a live nonzero presentation devnode
and scopes it to that hosted function and generation. Keep each
direction's Win16 snapshot and each open stream tied to its own
instance. On physical removal an old Win16 handle can survive disable
until close and DRVM_EXIT. Keep a retirement record until its Win16
class instances have exited and its streams have closed. Track
per-class initialization and exit in the PM presentation protocol so
a recycled numeric devnode cannot be rebound while MMSYSTEM can still
address the old instance. A late exit or close releases only that old
state. Other present devices and the shared Win16 module can continue
running. Use the native notification, query and capability layouts
described above.

Add host cases for late eligibility in a second direction or class,
absent or ineligible pins, stale work across a parent restart,
registry ownership and rollback, veto and retry, stop/removal, replug,
recycled devnode handles, and simultaneous per-devnode counts with an
older open handle. Exercise Setup's enablement and upgrade cleanup.
Read RTM, OSR2 and OSR2.5 in QEMU with only the native registration.
Check a cold boot without USB audio, arrival after WinMM initializes,
a later second direction or MIDI on the same parent, duplex open,
active-open unplug, replug and boot-attached audio. Observe the
CONFIGMG parent and child, the disable and new count calls, and key
cleanup separately.
## 4. Verification and order

1. Implement NT discovery, KS packets, WinMM dispatch and HOSTCTL registration. Host tests cover mixed and malformed ranges, aliases and nonstandard references, names, counts, bad device IDs and size-limited W caps, short lengths, split capture, running status, timestamps and real-time bytes inside SysEx. Use a fake transport for long-output fragmentation and exactly-once completion, busy and successful output/input close, reset with queued and in-flight headers, Note Off and damper-off output with no EOX, removal, cooked-open rejection and the return values and lack of side effects for STOP, PAUSE, RESTART and GETPOS. Test Drivers32 logic against a fake profile store for an occupied primary slot, failed writes, repeated install, restoration, and independent wave/MIDI removal. Exercise MIDI-only demand start, a stale or replaced pin followed by a live ID, shared DriverProc lifetime with two slots, and desktop rollback preserving preexisting registrations and uninstall ordering with restoration failures. Build the W32 group and run export, import, host, text and list checks.
2. In QEMU on NT 3.1 test primary and numbered MIDI slots with a native MIDI device, observe which slots WinMM enumerates and verify restoration before enabling a primary-slot takeover. Read NT 3.1, 3.50, 3.51 and 4.0 with hosted filters for slot coexistence, separate removal while the other slot is in use, port names, short in/out, long SysEx both ways, start-relative timestamps, reset with work in flight, and removal/replug. Run wave playback and capture regressions using the same DLL. The [NT testing record](../testing/hosted-nt-midi.md#nt-351-and-nt-40-emulator-readings) covers the NT 3.51 and NT 4.0 QEMU xHCI duplex readings. NT 3.1, NT 3.50, and native MIDI hardware coexistence remain owed.
3. Build and test the Windows 95 Win16 driver, PM API and native presentation binding. Host tests cover the shared KS packet contract, call sizes and version, invalid handles, VM and V86 rejection, selector bounds and copy access, completion and cancellation ownership, NT and Win16 resampling equivalence, Win16 position carry and wrap, and wave format validation, exact and fallback intersection, unsupported formats, render and capture conversion, and frame and timestamp accounting across packets. Exercise native install and removal and the upgrade cleanup of old registration, including occupied aliases, partial failure, rollback and preservation of native entries. Test per-direction counts, frozen IDs and stale pins with aliased filters, the native capability call layout, dispatch and busy-close returns, and locked-file removal including retry and restart. Verify actual registration, one module load and final free for both classes, removal across restart, timer callbacks with only Win32 clients, burst timestamps across packets and poll ticks, completion-to-callback latency, and the Win16 ABI in RTM and OSR2 guests. Test ordinary exit and forced termination with buffers queued for both client types, confirm pins and buffers are retired and callbacks to departed clients cease, and check that a second client's stream continues. That client-exit reading gates Windows 95 enablement, including the system copy and setting in ordinary desktop Setup.
4. Run the Windows 95 RTM, OSR2 and OSR2.5 emulator legs with Win16 and Win32 clients for hosted wave playback and capture and the MIDI cases above, including coexistence and removal. Task 5.1-R read the OSR2 PortCls library load and start (docs/testing/portcls-library-reading.md); playback and capture through it stay owed. The Windows 95 legs of rdc-usb-function-drivers task 7.12-R owe the live hosted wave and MIDI filter and end-to-end readings on the upstream matrix. Verify pin creation against those filters for the applicable guests. Coordinate the filter setup and WinMM readings on that matrix. The Windows 95 legs stay owed for release 1.

## 5. Delegated decisions

- **552. NT image and registration.** (a) Extend WDMWAVE.DLL with independent wave and MIDI registrations; (b) ship a sibling DLL. Recommended and decided under the standing instruction: (a), advised by the drafting agent, because it reuses the build, host discovery and pin open path.
- **553. Windows 95 transport.** (a) Win16 multimedia driver over the protected-mode API; (b) a Win32 helper and thunk through DeviceIoControl. Recommended and decided under the standing instruction: (a), advised by the drafting agent, because the Win16 multimedia side has a direct route to the loaded VxD.

## 6. Review history

- Finding 7 rejected. Microsoft's Windows 95 architecture guide places both Win16 and Win32 applications in the System VM. Separate Win32 address spaces do not imply separate VMs. DOS applications can have separate VMs.
- Finding 9's Windows 98 SE example does not establish a Windows 95 binding for a presentation devnode without an NT miniport. The unsupported top-level Driver value was removed.
- The DDK defines MODM_GETPOS for midiOutGetPosition. The immediate-output path keeps no playback cursor and returns MMSYSERR_NOTSUPPORTED as described in section 2.
- Independent review agreed to the hosted PortCls service notification dispatcher with the crash explanation clarified. The amendment records the one-CPU pin-lock behavior, bounds repeated follow-ups with a timer and states the delayed-service and member-release contracts.
- Independent review agreed to the hosted NT surprise removal amendment. The host withdraws the aliases and drains the pins after marking the adapter removed, and final removal waits for open handles to close.

## Amendment: the threads of WDMWAVE.DLL hold the DLL

A program crashed with an access violation at the first instruction of `startThread`, in a `WDMWAVE.DLL` that was already unloaded (read under a debugger on NT 4.0 and 3.51, `HOSTCTL install` with the host not running). WinMM of NT 3.5 and later loads its drivers within the loader's lock. No new thread begins there, so the thread that starts the host could not run in the five seconds `startHost` waits; WinMM then found no device, freed the DLL, and the thread began in memory that was gone. The code is as old as the imported tree, so every earlier release has the fault. It needs a driver host that is not running, as after an installation and before the restart.

- Every thread of the DLL (the host's start, a stream's worker, the mixer's notifier, a MIDI stream's worker) is made by `ownThread`, with a reference to the DLL that `holdSelf` took before it; without a thread the reference is given back, and an open fails. References are taken and given back outside the DLL's own locks: WinMM calls `DRV_LOAD` and `DRV_FREE`, which take those locks, within the loader's. The thread ends with `FreeLibraryAndExitThread`, looked up by name.
- NT 3.1 has no `FreeLibraryAndExitThread`. There the reference is kept, and the DLL stays in the process until it ends.
- The end of a process waits for no thread.
- Left for a later version: `startHost` still waits its five seconds within the loader's lock, where they cannot help.
- `WDMWAV16.DRV` on Windows 95 starts no thread; its pump is a task that holds the driver itself.
