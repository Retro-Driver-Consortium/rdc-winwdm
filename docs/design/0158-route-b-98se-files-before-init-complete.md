# 0158 - Route B on Windows 98 Second Edition and Me: the vendor's file maps before Init_Complete

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed by independent review; the first amendment (the map fails at once instead of waiting) is agreed by independent review too; Amendment 2 (deferred start) is proposed and reviewed, its re-entry read on Windows Me and 98 SE; Amendment 3 (the Route B R0 initialization trace) is reviewed, its Intel 8260 guest reading owed. Roadmap: the scope of v1.4, its first gate (Windows 7 network adapters on Windows 98 Second Edition); issue 0021. Replaced by record 0172: rdc-winwdm keeps only WDM and KMDF from v1.4.

## 1. What this record is

On a real computer with the TP-Link Archer T2UB Nano, Windows 98 Second Edition stopped at start-up with "A fatal exception 0E has occurred at 0028:C001A1AA in VxD NDIS(01) + 00002636" after the adapter had been installed through Device Manager and adopted (issue 0021; known limitations). This record names the cause and changes route B on 98 Second Edition and Me so that it no longer happens. Nothing changes on 98 First Edition, 2000, XP or the other routes.

## 2. What was read

Emulator readings, each single, of the real adapter (USB `0BDA:C820`) passed through to QEMU 11.1.0, Windows 98 Second Edition, the release driver images of v1.3 (the T2UB rig of the v1.3 release readings with the kit 11 `WKW120.VXD`, `WKW120.SYS`, own KMDF pair and `WKDPROV.SYS` put in, every other image unchanged from the release), the guest's memory filled with a pattern before start, the adapter left attached while the adopted system starts (as on the real computer):

- Over QEMU's xHCI and rdc-usb-windows' `rdcuxhci.sys` (the real computer has an xHCI controller and no EHCI): the start after adoption stopped with the same message, the same address (`0028:C001A1AA`, `NDIS(01) + 00002636`), in two runs (`n6usb98-t2ubx-98se-1`, `-2`).
- Over QEMU's EHCI and `rdcuehci.sys`, with the same images, pattern and power-on attachment: no fault; the adapter reached function-ready (`n6usb98-t2ub-98se-7`), as the hot-plugged runs of the release readings did.

The difference between the two is when the adapter starts. Over xHCI the configuration manager finds the adapter while the VxDs are still being initialized: `WKN6R.SYS` is loaded and the vendor's `MiniportInitializeEx` returns (`WKN6R: lower initialize=00000000`) before `WKN51.VXD`'s own `Device_Init` line and before `Init_Complete`, through the early publication of record 0080. Over EHCI the adapter appears after `Init_Complete`.

The fault itself, read from QEMU's interrupt log of run `-2`: a write page fault (`CR2=C17B8000`) on `rep movsd` in the copy routine at `NDIS(01) + 2620h`, with `ESI=0000AEE0`, `EDI=C17B8000`, `ECX=148h` and the length `3F00h` still in `EAX`; the code just before it ran in virtual 8086 mode (`EFLAGS` bit 17 set) through VMM's V86 breakpoints.

`NDIS.VXD` 4.10.2222 of 98 Second Edition (SHA-1 `1d7564b2950ae48c1d80963ae7d5918bf39e3df2`), read in its code with the readings' addresses: `NdisMapFile` (object 4 at `A02Fh`) tests a flag that the VxD's control procedure sets at `Init_Complete` (object 1 at `25CDh`, reached from the compare with message 2 at `24E1h`; Windows 98 DDK `VMM.H`). After `Init_Complete` it reads the file with `Exec_VxD_Int` (INT 21h, AH=3Fh) straight into the mapping. Before it, it calls `Get_Cur_VM_Handle`, `_Allocate_Temp_V86_Data_Area`, `Save_Client_State` and `Begin_Nest_Exec`, puts the handle, `0FFF0h` and the temporary area in the client registers, runs INT 21h AH=3Fh with `Exec_Int` in the current thread, and copies the client's `AX` bytes from the temporary area to the mapping, repeating while `AX` is `0FFF0h`; the VMM service numbers are those of the Windows 98 DDK `VMM.INC`. In run `-2` the nested INT 21h did not return a count: the client's `AX` kept the function number `3F00h` the VxD had put there, and the VxD copied `3F00h` bytes into a mapping sized for the file; the copy ran past it and faulted, which is the stop of issue 0021. That the call came on a thread with no V86 context for the nested `Exec_Int` to run in (a ring-0 thread such as those route B creates for the vendor, record 0150) is the inference from that unchanged `AX`; the change's trace (section 3.2) records the thread. `NdisOpenFile`, `NdisUnmapFile` and `NdisCloseFile` do not test the flag: the open always uses VMM's `OpenFile` (`VMM.INC` service `B8h`) and seeks with `Exec_VxD_Int`, and unmap and close use `Exec_VxD_Int`; in run `-2` the open returned a handle and a size (the mapping it sized ends where the copy faulted).

The Archer T2UB Nano's driver names data files in its configuration (`PwrByRateFile`, `PwrLimitFile`) and maps files with `NdisOpenFile` and `NdisMapFile`, which route B forwards to `NDIS.VXD` (record 0119, section 4.3, the native-forward list). The fault came after the vendor's `MiniportInitializeEx` had returned, so the map was made later, on a thread other than the one `NDIS.VXD` initialized the adapter on; that it was not the initial thread is inferred from the unchanged `AX`, and the change's trace (section 3.2) records the thread. On NT these calls are allowed at `PASSIVE_LEVEL` from any thread. Windows Me's `NDIS.VXD` 4.90.3000 (SHA-1 `8a9057c3996fed3005cead18e9e24367a16e406f`) has the same test in its `NdisMapFile` (object 4 at `9F27h`, the flag set at message 2) and the same nested V86 path. So Me is exposed in the same way when an adapter starts before `Init_Complete`; the maintainers' reading of the real adapter on Me worked, most likely because the adapter started after `Init_Complete` there.

## 3. The change

### 3.1 WKN51.VXD

A new operation of `WkN51NativeProbe`, `WK51_FILE_STATE` (25), answers bit 0 set; bit 1 when the VxD has handled `Init_Complete` (its control procedure passes every message to `WkN51RegistrationControl`, which records message 2, and it handles the message after `NDIS.VXD` by their initialization order, record 0119, section 4.7); bit 2 when the calling thread is the system virtual machine's initial thread (`Get_Cur_Thread_Handle`, `VMM.INC` service `108h`, compared with `Get_Sys_Thread_Handle`, `10Ah`; Windows 98 DDK `VMM.H`). It does not depend on the Second Edition qualification: the existing `WK51_SE_REGISTRATION` answers 0 where that qualification is not set and keeps its meaning for record 0119, section 4.7. A `WKN51.VXD` from before this change answers 0 to the unknown operation.

### 3.2 WKN6R.SYS

On Windows 98 Second Edition and Me route B binds its own entry for the vendor's `NdisMapFile`, for every routed image, in place of the native forward; `NdisOpenFile`, `NdisUnmapFile` and `NdisCloseFile` stay native (and record 0136's `NdisOpenFile` substitution stays as it is). The entry asks `WK51_FILE_STATE`, then:

- When the answer is 0 (an older VxD), when bit 1 is set (after `Init_Complete`) or when bit 2 is set (the initial thread, where `NDIS.VXD`'s V86 path works), it calls the native routine at once, as now.
- Otherwise (before `Init_Complete`, another thread) and at `PASSIVE_LEVEL`, it waits in steps of 50 ms with NTKERN's `KeDelayExecutionThread` (already among the route's imports, `scripts/imports/wkn6r.sys.allow`) until bit 1 is set, then calls the native routine, so the read takes the `Exec_VxD_Int` path. The wait is bounded at 120 seconds: past that, the map fails with `NDIS_STATUS_FAILURE` and a null address, with no native call, and the handle stays the vendor's to unmap and close.
- Above `PASSIVE_LEVEL` (not allowed for this call on NT, Windows 2000 DDK `ndis.h`) it calls the native routine as now.

The debug port carries "WKN6R: file map held until Init_Complete ms=" with the time held and the answer of `WK51_FILE_STATE`, once per held call, and "WKN6R: file map before Init_Complete timed out" on the bound.

## 4. What stays

The four file calls keep the native handle and the native mapping; no file is read by route B. After `Init_Complete` and on the initial thread nothing differs, on 98 Second Edition and Me; on every other system nothing differs. The early publication of record 0080 stays: the adapter still starts when the system finds it.

Holding a vendor thread before `Init_Complete` could delay the start if the initial thread waited for that thread before `Init_Complete`, for instance a protocol's binding on the initial thread whose requests the vendor completes only after the held map. The bound turns such a wait into a stall of up to 120 seconds and a failed map (for the Archer T2UB Nano, of its optional power table files), logged, not a hang or a fault. The readings record the time held (section 5).

## 5. Tests

- Host tests (`src/qa/wkn6load9x_test.c`, `src/qa/wkn51vxd_test.c`): the operation's answer before and after `Init_Complete`, on the initial thread and another, on a system without the Second Edition qualification; the map entry passing straight through for answer 0, after `Init_Complete` and on the initial thread; holding until `Init_Complete` and then calling the native map once; the bound (a null address, `NDIS_STATUS_FAILURE`, no native call); the other three file calls and record 0136's substitution unchanged.
- Emulator readings: the xHCI reproduction above with the fixed images; it passes when the start after adoption has no fault, the debug port carries "WKN6R: file map held until Init_Complete ms=" for the map that faulted before (which confirms the inferred thread; a run with no fault and no such line leaves the cause unproven), the longest time held is far below the bound, and the T2UB rig's join, DHCP and pings follow. The same xHCI cold start on Me; the EHCI run again; and the product flow (Setup, the converter, Device Manager, **Adopt network adapters**, restart, WPA join, DHCP, ping) on 98 Second Edition. The real adapter on 98 Second Edition through the same flow.

## 6. Limits

The cause was found on the emulator with the real adapter; the real computer's stop has the same address and message, and its reading with the fixed images is the confirmation. A driver that maps a file before `Init_Complete` from another thread and needs the data at once waits for `Init_Complete`.

## Amendment 1 - the map fails at once instead of waiting

### What was read

The fix reading of section 5, `n6usb98-t2ubx-98se-5` (single, QEMU with the real TP-Link Archer T2UB Nano passed through, xHCI, adapter present at power-on, 224 MB of filled RAM), passed every check of the T2UB rig: no fault, two WPA2 joins with DHCP leases, pings and the verified echo, removal and replug. But the start after adoption (boot b5) took 369 seconds from its start to the desktop, against 33 to 43 seconds for boots b1, b3 and b4 of the same run, and its debug port carries "WKN6R: file map before Init_Complete timed out" twice and no "file map held" line. Both maps came after the adapter's initialize had returned success and before `WKN51.VXD`'s `Device_Init` and `Init_Complete`. The timeout path runs only when `WK51_FILE_STATE` answers bit 0 with bits 1 and 2 clear, so the reading also confirms the inference of sections 2 and 3.2 that these maps come from a thread other than the system virtual machine's initial thread before `Init_Complete`; the "refused" line below confirms it the same way in later readings. Which files the two maps were for is not recorded; the driver names `PwrByRateFile` and `PwrLimitFile` in its configuration (section 2). After the two failed maps it went on, joined and passed traffic.

The debug port has no timestamps. That the wait blocked start-up is inferred: an unblocked start-up reaches `Init_Complete` in well under 120 seconds (the other boots), which would have ended the wait with a "held" line, and none was written. Whether the two waits ran one after the other (240 seconds) or overlapped (120 seconds) is not shown, and the rest of the 334 extra seconds is not explained by this reading.

### The change

Section 3.2 is amended: when `WK51_FILE_STATE` answers bit 0 without bit 1 or bit 2 (before `Init_Complete`, another thread) at `PASSIVE_LEVEL`, the entry fails the map at once with `NDIS_STATUS_FAILURE` and a null address, with no native call and no wait; the handle stays the vendor's to close. What `NDIS.VXD`'s own `NdisUnmapFile` does with a handle that was never mapped is not read; in the readings below the vendor's later calls caused no fault. The debug port carries "WKN6R: file map before Init_Complete refused handle=" with the vendor's file handle once per refused call, so a later reading can tie each refusal to the file `NdisOpenFile` opened. The other cases (answer 0, bit 1, bit 2, above `PASSIVE_LEVEL`) are unchanged, and so are section 3.1 and `NdisOpenFile`, `NdisUnmapFile` and `NdisCloseFile`.

Failing at once gives the vendor the result the bound gave it in the reading, with no wait in the route; the native call it replaces is the one that faulted (section 2). What it does to the length of the start is read below.

Superseded by this amendment:

- Section 3.2, the second bullet (the wait in 50 ms steps and its 120-second bound) and the two trace lines of its last paragraph ("file map held until Init_Complete ms=" and "file map before Init_Complete timed out"), which go.
- Section 4, the second paragraph (holding a vendor thread, a stall of up to 120 seconds).
- Section 5, the host tests for holding and for the bound, and the reading's pass criterion built on the "held" line, including the sentence that a run with no fault and no such line leaves the cause unproven; the tests below replace them.
- Section 6, the second sentence (a driver that waits for `Init_Complete`); the limits below replace it.

### Readings of the change

`n6usb98-t2ubx-98se-7` and `n6usb98-t2ubx-98se-8`, each single, in the rig of section 5: QEMU with the real TP-Link Archer T2UB Nano passed through (xHCI, adapter present at power-on, 224 MB of filled RAM); a reading on a real computer is still owed. Both passed every check of the T2UB rig: no fault, two WPA2 joins with DHCP leases, pings and the verified echo, removal and replug. Each debug port carries "WKN6R: file map before Init_Complete refused handle=" twice, with the handles `c0019280` and `c0019298` in both, and no "timed out" line.

The start after adoption (boot b5) reached "E0 BOOT 9x" 102 seconds (-7) and 108 seconds (-8) after its start, against 20 to 56 seconds for the other boots of the two runs, which start without the adapter. Reading -8 timestamps each debug-port line as the rig receives it (seconds from the boot's start): `WKW120.VXD`'s `Device_Init` at 5.0, `WKN6R.SYS`'s entry at 26.4, the vendor's initialize from 37.8 to 53.7, the two refusals at 56.5 and 57.2, then no line of the route or of `WKN51.VXD` until 91.2, `WKN51.VXD`'s `Device_Init` at 92.5, `Init_Complete` at 93.1 and "E0 BOOT 9x" at 107.8. In boot b4 of the same run, without the adapter, `Device_Init` came at 26.0 and `Init_Complete` at 26.5. So the refusals take no measurable time; of the extra time, about 27 seconds are the vendor's load and initialize and about 34 seconds (57.2 to 91.2) pass after the refusals with no line from the route.

`n6usb98-t2ubx-98se-9` (single, the same rig, with the route's trace build) shows what fills those seconds. Between the second refusal (56.9) and `WKN51.VXD`'s `Device_Init` (90.6), its debug port carries about 9,300 lines of the vendor driver's USB transfers and some 300 more of timers, OID requests, Wi-Fi state and the vendor's own work items (88 of them slower than 200 ms, one item running 1.5 seconds), at 200 to 430 lines in every second of the gap, and no wait, hold or refusal of the route. The gap is 33.7 seconds with the trace build and 34 seconds without it. So the time is the vendor driver's own start-up work after its initialize (its firmware, calibration and first scan) while Windows is still starting, the same pause the known limitations describe for this adapter on Me; the run passed every check, with the start after adoption reaching "E0 BOOT 9x" at 111.1 seconds.

### Limits

- A driver that cannot start without the file's content mapped before `Init_Complete` from a thread of its own fails to start (or starts without the content) where it faulted before.
- A caller that the wait would have served (`Init_Complete` arriving within the bound) now gets a failure; no reading showed such a caller.
- For the T2UB Nano the refused maps are most likely those configuration files, which is not proven; with them refused it still started and joined.
- A read of the file through a path that works before `Init_Complete` is not designed here.
- With the T2UB Nano plugged in from power-on, the start after adoption takes about 100 to 110 seconds against 20 to 56 seconds without it in the readings above: about 27 seconds of the vendor's load and initialize and about 34 seconds of its own start-up work after it, while Windows is still starting.

### Tests

- Host tests (`src/qa/wkn6load9x_test.c`): answers 1 and 9 (bit 0 with an unknown bit 3) fail at once with `NDIS_STATUS_FAILURE` and a null address, no native call, no delay and one refused line per call; answers 0, 3, 5, 7 and 8 and a call above `PASSIVE_LEVEL` call the native routine; every case asks `WK51_FILE_STATE` exactly once and calls no delay; the entry calls neither the native unmap nor close. The table rows that changed the answer during a wait and counted delays go.
- Readings: the xHCI reproduction of section 5 again; it passes when there is no fault, the debug port carries "WKN6R: file map before Init_Complete refused" and no "timed out" line, each refusal comes in the same second as the route's previous debug-port line (no wait in the route), the start after adoption reaches "E0 BOOT 9x" within 120 seconds (102, 108 and 111 seconds were read), and the rig's joins, DHCP and pings follow. Then the Me xHCI cold start and the EHCI rerun of section 5.

## Amendment 2 - defer starts of images that map files

**Status:** proposed; reviewed; re-entry read on Windows Me and 98 SE.

On Windows 98 Second Edition and Me, WKN6R checks the vendor's named
`ndis.sys` imports before binding. If the image imports `NdisMapFile` and
`WK51_FILE_STATE` answers bit 0 set with bit 1 clear, the stub asks
`WK51_DEFER_START` to record the Net driver-key path (`Net\NNNN`). The
initial-thread bit does not affect this decision: the Intel AC 8260 queues
its firmware preload from DriverEntry and maps the file on a worker. The
recorded failed initialize preceded the refused map. The time spent in
the worker and the consumer's wait still needs a reading.

The criterion covers every such WKN6R image (maintainers), with the Archer
T2UB Nano held out until its cold start is read again (maintainers). Its
Windows 7 x86 driver SHA-256 is pinned in `src/qa/wkn6r9x/wifi-imports.txt`.
That catalog names the map import for the 8260 and MT7612U. The RTL8111F
PCI import catalog has no such import. Reading the import tables with
`src/qa/check_nt_imports.py` also finds none in the RTL8157 `RTL815X.SYS`
(SHA-256 `22414a95f4183c413cf10aed625e5c943b2271a449dc227c5fddc2f01eeecba1`)
or the AR9220 `athr.sys` pinned in `docs/testing/athr-import-analysis.md`. First Edition continues through its existing path.

Only an acknowledged registration defers the start. The stub unwinds
`WkN6SysStart`, closes the companion lease, deletes the work device with
the unload-invoked flag held (record 0083, section 3.3), and returns
`STATUS_DEVICE_NOT_READY` before binding or entering the vendor image.
An older VxD answers zero to the unknown operation, so the stub continues.
The first amendment's refusal still covers early maps on other threads.

WKN51 stores up to 16 keys and acknowledges duplicate keys without
consuming another slot. A full list refuses new keys. At its
`Init_Complete` (maintainers), WKN51 closes registration and drains the
list. It finds the recorded nodes through the CONFIGMG child and sibling
walk and the hardware key's `Driver` link. A key without a matching
devnode with problem 2 (`CM_PROB_DEVLOADER_FAILED`) is logged and dropped. Each call
to `CM_Setup_DevNode(CM_SETUP_DEVNODE_READY)` follows a fresh check of the
node's key and problem. The VxD stops on success, a changed or vanished
node, or three calls per node (maintainers). It restores interrupts
before the walk and setup. Registration after `Init_Complete` answers zero.

Record 0113, section 3.2, step 4, read synchronous re-entry for
NTKERN-loaded devnodes. Record 0080, "The retry that was removed" and
its guest readings, found that `CM_Setup_DevNode(CM_SETUP_DEVNODE_READY)`
returned `CR_SUCCESS` on problem-2 Net devnodes on 98 SE and Me, but
NDIS.VXD never re-ran the loader and problem 2 remained. A parent
`CM_Reenumerate_DevNode` also failed to recover them. Those readings
retried at appy time after an import failure. On Windows Me, the Intel 4965 reading `rb4965me-4` (a route B deferral, recorded by the route A 98 lane) shows an NDIS-loaded Net devnode re-entering on the `Init_Complete` retry: "WKN6R: start deferred to Init_Complete", "WKN51: deferred start retry 1 status=00000000", a second "WKN6R: entry", and "image read status=0". On 98 SE the Intel 8260 runs (`98se-t4n-1`, `98se-r0-4`) show the deferred start, the second WKN6R entry, `DriverEntry` returning 0, initialize running and the firmware reporting ALIVE; only `98se-r0-4` has the "WKN51: deferred start retry 1 status=00000000" line, and neither run records R1's problem 0, because both end in a blue screen. If re-entry
fails elsewhere, the fallbacks are a one-time restart request after `Init_Complete`,
option C (preload at a safe point), or the A98 route for these images.

The debug port reports the deferral, why a queued key was skipped, and
the retry number and CONFIGMG result. The `control msg=00000002` and
retry status lines carry hexadecimal millisecond stamps from the VMM
clock. Host tests cover the import, edition, file-state and acknowledgement
gates, the exclusion, cleanup, duplicate and full lists, stale nodes,
problem revalidation, the per-node limit and a simulated unlocked re-entry.

R1 on SE and Me passes only with a second "WKN6R: entry" inside the
retry, "WKN51: deferred start retry 1 status=00000000" and problem 0.
Record the time from the control entry to the retry result and whether
the vendor's NTKERN worker runs during the broadcast. The product flow
must also show successful firmware mapping and both firmware ALIVE
reports, a successful initialize, WPA2 join, DHCP, pings and a clean shutdown.
Compare the boot with and without the adapter, with a 120-second bound
to "E0 BOOT 9x". Before removing the T2UB exclusion, read its xHCI cold
start with the power-table maps, traffic and the same boot bound. Read a
non-mapping adapter's cold start for the absence of a deferral.

## Amendment 3 - Route B R0 initialization trace

**Status:** reviewed; the Intel 8260 guest reading is owed.

For a trace test kit, keep `WKN6R_TRACE=1` set for the whole kit build,
including any package audits. The `wkn6r` group of
`src/installer/build_msvc.py` (`ndis51vxd` also builds the stub) defines
`WKN6_TRACE` and `WK6_INIT_TRACE_9X` and writes `N51T/WKN6R.SYS` and its
route 0150 receipt. `make package` verifies that receipt and passes
`-DWKN6R_TRACE` to NSIS to embed that template in Desktop Setup. Keep the
switch set for `src/installer/release.py` so it verifies the embedded trace
template. Give the archive step a TEST ZIP name such as
`rdc-winwdm-TEST-<id>.zip`. The default trace stage is under `src/build`,
and `--out` can select a stage outside `releases/`. The trace stage and ZIP
both carry `TRACE-TEST-KIT.TXT` at the root, with its hash in `SHA256SUMS`.
Leave `WKN6R_TRACE` unset throughout a release build, which uses
`N51/WKN6R.SYS`.

Read `WKN6T: init9x tick_ms=` lines on debug port E9h. Numbers are
hexadecimal. The existing `WkN6SysTraceTickMs` helper converts
`KeQueryInterruptTime` from 100 ns units to milliseconds. The early map
refusal line also carries `tick_ms`.

- Match `NdisAllocateIoWorkItem`, `NdisQueueIoWorkItem`,
  `sysItemQueue/ExQueueWorkItem`, and `worker enter` and `worker exit`
  by `item`. The queue call records the vendor callback and the worker
  records `thread=initial` or `thread=other` from `WK51_FILE_STATE`
  (`unknown` on an older provider).
- Find `NdisOpenFile name=Netwfw04.dat` and match the successful open's
  `handle` to the map, refusal, unmap and close. Failed opens show handle
  zero because the native output is undefined. Unmap and close return
  void, shown as `status=void`. An open returning `c001001b` followed
  by `NdisMSleep` shows a missing-file retry. Sleep prints whole
  milliseconds and the original microseconds.
- Match `NdisWaitEvent enter` and `return` by event. Compare the
  requested `ms`, Boolean `ready` and measured `elapsed_ms` with the
  worker's timestamps. On Windows 98, the granularity of
  `KeQueryInterruptTime` limits `elapsed_ms`. Read the non-zero elapsed
  values first to learn the timer resolution before interpreting a zero
  elapsed value as an immediate return. A false return after the requested
  interval points to a timeout. A false return with both millisecond fields zero
  supports an immediate return from the native zero-timeout wait.
  Compare these lines with `MiniportInitializeEx enter` and `return`
  to identify a failure outside the traced wait.

On a build that carries Amendment 2, the Intel 8260 can defer its start at
`DriverEntry` (the line "WKN6R: start deferred to Init_Complete" has no
`tick_ms`), so the early map refusal and wait lines of this amendment may
not appear in the first pass. The owed Intel 8260 reading is the retry pass
after `Init_Complete`: read the `init9x` lines that follow the deferred-start
retry, not those before the deferral.

The host tests exercise the forwarding paths, trace output and disabled
hooks. The Intel 8260 guest reading with this build is owed.
