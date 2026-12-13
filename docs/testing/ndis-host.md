# The NDIS 5 miniport host: host tests and altered copies

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was run for design record 0030 (roadmap tasks 6.2 to 6.5). Host only: no guest was run. The host's image was built with MSVC 6.0 by `build_msvc.py`'s group `ndis`, and earlier once by the cross compiler outside the tree (section 5); no image of a translator is built yet. What a guest is to read is listed at the end; none of it has been read.

## 1. The pure parts and the layouts

`src/ndis/ndispure.c` holds the parts of the host and the translators that call no kernel: the version check of a miniport's characteristics (question 204), the claim of hosted adapters by translator instances, an NT instance's by number or the first free with its adapter given back by address, a Windows 95 node's exact (section 3.8, questions 207, 208 and 212), the serialized send queue and the request queue (section 3.4), the status indications passed per system version (section 3.9, question 210), the check-for-hang period, and the copy of a frame (question 211). `src/ndis/wkndisabi.h` declares the structures an i386 miniport reaches without a call; `src/ndis/ndislayout.c` holds their offsets and sizes as compile-time checks, compiled by the cross compiler of the images (`i686-w64-mingw32-gcc`, `DRIVER_CFLAGS`) as a prerequisite of the host test, so that `make check` stops if a layout moves.

`make check` (`src/Makefile`, on the build host under Linux, GCC for the host tests): every test passed, exit 0; `ndis_pure_test: 101 checks, 0 failures`. Built from clean before it, `make build/ndis_pure_test` ran `i686-w64-mingw32-gcc ... -c ndis/ndislayout.c -o build/ndis/layout.o` and then the test's build, `make exit 0`: the 46 compile-time checks of `ndislayout.c` held, since a failed one stops that compile.

## 2. Altered copies

Each copy changes one rule of `src/ndis/ndispure.c` in a copy outside the tree, and builds and runs `ndis_pure_test` against it; each failed it (101 checks in the unaltered test):

| Copy | Failures |
|---|---|
| characteristics of NDIS 5.1 accepted | 1 |
| an instance whose adapter was withdrawn claims any adapter | 5 |
| an adapter coming back not given back to its instance by address | 3 |
| `AdapterNumber` ignored | 3 |
| two sends in a serialized miniport's handler at once | 8 |
| a send refused for resources put at the tail, not the head | 4 |
| a completion not restarting a stopped queue | 1 (93 checks: the test stops at the missing send) |
| the queue idle with a send still pending | 1 |
| media connect and disconnect passed to an NDIS 3.x system | 2 |
| a frame longer than the room cut short instead of refused | 2 |
| a Windows 95 node's instance given an adapter back by address | 3 |
| a held adapter answered whatever number is asked | 1 |

## 3. The kernel side over a test kernel

`src/qa/wkndis_test.c` builds `src/ndis/wkndis.c` itself for the build host (GCC, `-fshort-wchar`), over the test kernel `src/qa/wkndis_kern.c` and the stand-in declarations `src/qa/wkndis_host/ntddk.h`, with a fake NDIS 5.0 miniport and a fake translator (record 0030, section 5). The test kernel's processors are threads of which one runs at a time; at every kernel call the next to run is chosen from the scenario's seed, with the chance of a switch the scenario sets, so that each seed is one interleaving and runs the same each time. DPCs run on two processors of their own; timers run on a virtual clock that moves only when no processor can run, the fake miniport's own stalls at any IRQL (`kern_stall`) letting it move; a wait past a virtual minute is a hang. IRQL and the spin locks held are tracked per processor; pool, device extensions and MDLs each get pages of their own, made unreadable when freed, so that a use after free faults. Each scenario runs in a process of its own per seed; it fails on a broken check, a fault, a deadlock or a hang.

The scenarios, each with what it checks; "earlier" is the kernel side this record's work replaced (`src/ndis/wkndis.c` as it stood before the work loop), built against the same test with its own headers, outside the tree; "now" is this branch's. A scenario that looks for a race runs as many seeds as asked (`wkndis_test <seeds>`, 24 in `make check`); the others run the seeds the table gives:

| Scenario | What it checks | Earlier: seeds failing | Now: seeds failing |
|---|---|---|---|
| basic | start, the address read, a claim, sends, a request, packet receives, a status, removal, nothing left over | 0 of 4 | 0 of 4 |
| registration | 5.2 and 4.0 refused as a bad version; a short 5.0, a 5.1 shorter than 7Ch, one without its halt handler and one without its reset handler (5.0 and 5.1) as bad characteristics; 5.1 of 7Ch taken (since section 9; before it, 5.1 was refused as a bad version) | 0 of 1 | 0 of 1 |
| send-completion-race | sends pending, completed by another processor at any point; each completed once, the removal not held | 0 of 24 | 0 of 300 |
| deserialized-resources | a deserialized miniport's resources refusal final, the next send still given | 0 of 4 | 0 of 4 |
| serialized-handlers | a serialized miniport never in two handlers at once, timers, hang checks and resets included, from three processors; the hang check and the timer both run; a send after the load still goes | 8 of 24: the hang check or the timer never ran | 0 of 300 |
| removal-race | removal while the miniport completes, indicates status and receives and runs its timer from other processors: no fault, one halt after the last send, no callback after `Withdrawn` | 10 of 24: callbacks after `Withdrawn`, a hang, a fault | 0 of 300 |
| transfers | two transfers pending at once completed the other way round; a third finished by the transfer handler at once; a fourth completed inside the handler, which then answers pending; a fifth completed inside it and answered at once as well; each frame whole, its own and given once | 0 of 4 (the first two only) | 0 of 300 |
| indications-deserialized | packet indications from two processors; each frame whole; each packet returned once, never one marked resources, the miniport reusing its buffer the moment it is returned | 0 of 24 | 0 of 300 |
| indications-serialized | the same for a serialized miniport, its packets back by status, its return handler never called | 0 of 24 | 0 of 300 |
| reclaim | an adapter withdrawn and one of the same address started: `Withdrawn`, then `Returned` with a working handle; the old handle refused | 4 of 4: a fault (the old handle read after its device was freed) | 0 of 4 |
| timers | timers initialised again and again leave nothing behind | 0 of 1 | 0 of 1 |
| packets-memory | packets marked allocated by NDIS; contiguous and noncached memory refused | 0 of 1 | 0 of 1 |
| configuration | integer, hexadecimal, string and multistring values kept as their types, binary refused, a 300-character string read and a 350-character one written whole, the network address | 1 of 1: the 300-character string cut short | 0 of 1 |
| anchor | the anchor and `\Device\WkNdis` answering create and close only | 0 of 1 | 0 of 1 |
| stale-handle | sends, requests and resets on a handle racing its adapter's removal, and after it | 24 of 24: a fault | 0 of 300 |
| resources-after-withdrawal | a serialized miniport refusing a send for resources while the withdrawal begins: the removal ends, the send completed once | 7 of 24: the removal hangs | 0 of 300 |
| resources-wakeup | resources reported by another processor while the refusing handler runs: the send given again with no further notification | 24 of 24: the send never given again | 0 of 300 |
| reset-reservation | resets asked from two processors, 300 ms apart across the one-second hang check, and by the hang check on a deserialized miniport whose resets pend: the reset handler never entered twice, each reset asked answered once, the hang check run, its own reset given to the miniport and told to no translator, the removal not held | 24 of 24: resets answered more or less than once, the handler entered during a pending reset | 0 of 300 |
| reset-suspends | a send and a request a reset leaves in the miniport settled once at its completion; no request given while a reset is in the miniport | 4 of 4: the abandoned send never completed | 0 of 4 |
| addressing-reset | after an addressing reset the multicast list and packet filter set again before the reset is reported done | 4 of 4: the filter not set again | 0 of 4 |
| addressing-failures | a multicast list of 33 addresses refused with `NDIS_STATUS_MULTICAST_FULL` before the miniport sees it; an addressing reset whose multicast replay the miniport fails, and one whose first of two replays has no pool, each told done with a failure; then one told done with success; on a second adapter with only the packet filter set, its one replay with no pool, the reset completed later and then answered at once, each told done with a failure | not run | 0 of 4 |
| time-outs | a miniport with no hang check and a hang period of one second: a send it holds, then a request, leads to no reset within 1.9 s and to one within 3.2 s, each settled as aborted; with its attributes ignoring packet and request time-outs, a send and a request held 10 s lead to none | not run | 0 of 4 |
| timer-no-record | a miniport timer initialized when the host has no pool for its record, set every millisecond, with traffic and resets from two processors: no two handlers of the serialized miniport at once | not run | 0 of 300 |
| owner | after an instance is released, its pending send and request completing reach neither the next instance nor its buffer | 4 of 4: the next instance given the released one's completion | 0 of 4 |
| ordering | the new adapter's address read held and answered at a point of the old adapter's withdrawal the seed chooses: `Withdrawn` before `Returned`, nothing of the old handle after | 3 of 400: `Returned` before `Withdrawn` | 0 of 400 |
| lifecycle | a query to remove refused while held and allowed once released; a serialized refusal restarted by resources; the hang check leading to a reset; surprise removal then removal, one halt | 0 of 4 | 0 of 4 |
| send-packets-race, send-packets-deserialized-resources, send-packets-lifecycle | send-completion-race, deserialized-resources and lifecycle again with the miniport's `SendPacketsHandler` instead of its `SendHandler`: sends pending, completed at once, refused for resources (final for a deserialized miniport, restarted for a serialized one) | not run | 0 of 300, 0 of 4, 0 of 4 |
| returned-alone | an adapter given back by address whose miniport indicates a frame while the translator's `Returned` runs: no callback to the instance before or during `Returned`, the frame after it | not run | 0 of 300 |
| returned-then-withdrawn | an adapter that becomes ready during the old adapter's withdrawal, given back at its end, and itself withdrawn while its `Returned` is still queued (its loop held by its timer function, which stalls): the instance gets `Returned`, then `Withdrawn` | not run | 0 of 300 |
| address-read | a miniport holding its permanent-address query: reset by the hang timer, armed before the read, after two hang periods, its start failed, halted once; again with a reset that fails the query and completes itself 50 ms later, the halt only after that completion; one whose attributes waive request time-outs waited for 8 s, past three hang periods, and started; a read with no pool, one the miniport fails and one of four bytes each fail the start; only the adapter that started can be claimed | not run | 0 of 4 |
| claim-again | an instance holding an adapter claims again: the same handle with no number asked, nothing for another number | not run | 0 of 1 |
| stop-restart | `NdisSystemProcessorCount` gives the test kernel's 2 processors; a stop's query refused while an instance holds the adapter and allowed once released; the stop halts the miniport once; the start that follows initializes it again, and the adapter is claimed and sends; the removal halts that initialization once | not run | 0 of 4 |
| rdcutnet-shape | rdc-usb-class-drivers' CDC-ECM test miniport's shape: serialized, its time-outs ignored, every indication and send completion from its own timer set by `NdisSetTimer` at 0 ms | 0 of 24 | 0 of 300 |
| periodic-timer | `NdisMSetPeriodicTimer` firing about every period, again with another period, a one-shot set after it firing once, with a cancel before it and without, a cancel ending it, a period past 7FFFFFFFh held at that, its first deadline too; then by expiries the test makes and DPCs it runs itself: an expiry, a cancel and its DPC giving nothing; an expiry, a newer set and the stale DPC giving nothing, the newer deadline kept; two expiries before the stale DPC giving one firing, a second run of the DPC nothing; a cancel after the loop took a firing (or, for a timer with no record, while its next DPC waits for the loop's mark) letting that firing run and no other; a function setting and cancelling its own timer; all of it again for a timer the host has no record for; nothing after the halt | not run | 0 of 4 |
| periodic-race | periodic and one-shot sets and cancels of one timer from two processors at random against its firings: still periodic after the last periodic set, nothing after the last cancel | not run | 0 of 300 |
| files | a file read whole from `\SystemRoot\System32\Drivers\` in pieces of 1000 bytes, mapped, a second map refused with `NDIS_STATUS_ALREADY_MAPPED`, mapped again after an unmap; an empty file; a missing one `NDIS_STATUS_FILE_NOT_FOUND`; a failing read and a file shorter than its size `NDIS_STATUS_ERROR_READING_FILE`; a copy above the highest address given, and no pool for the path or the copy, `NDIS_STATUS_RESOURCES`; no file left open, nothing left over | not run | 0 of 1 |
| config-subkey | a subkey of the adapter's key opened and read, its value not the key's; a subkey of it opened and read after its parent is closed; an absent one `NDIS_STATUS_FAILURE`, not made | not run | 0 of 1 |
| control-device | a control device registered before the miniport's registration and let go; one after it, its link made, create and device control given to the miniport's routines, close refused for its empty entry, Plug and Play completed as it came and power with success, neither given to its table; the anchor's and an adapter's IRPs still theirs; deregistered, the device and link gone; a device that cannot be made, a link already there (kept as it was) and a name used twice each failing with both outputs NULL; nothing left over | not run | 0 of 1 |
| other-names | `NdisUnchainBufferAtBack` from chains of none, three, two and one; the PCI slot read and written as 0 bytes; the synchronize function called with its context; the physical mapping, the unload handler (never called) and `NdisMRemoveMiniport` refused and logged | not run | 0 of 1 |
| system-time | `NdisGetCurrentSystemTime` not zero and moving on by a sleep; `NdisGetSystemUpTime` 50 to 59 ms over a 50 ms sleep; the interlocked pair giving the new value; the list insert giving the former head (none for an empty list) at `PASSIVE_LEVEL` with no lock left; the shutdown pair accepted; NDIS events timing out, set, reset and set by another processor; a work item run once with its context on a processor of its own; the two strings; `NdisQueryBufferSafe` with and without the address | not run | 0 of 1 |
| ndis51 | `NdisGetVersion` 5.0; a 5.1 miniport with `NDIS_ATTRIBUTE_SURPRISE_REMOVE_OK` told the power profile once after its initialization, before any request, AC in four bytes; eight sends to a send handler that dwells, the surprise removal while they are pending: the event once, at `PASSIVE_LEVEL` with no host lock, never beside another handler of the serialized miniport, before the halt, the sends it fails when told each completed once to the translator, `Withdrawn` given; nothing more at the removal after; the cancel and shutdown handlers never called; nothing left over | not run | 0 of 24 |
| ndis51-no-surprise | a 5.1 miniport without the attribute: the power profile, then at a surprise removal no event, halted once | not run | 0 of 4 |
| ndis51-orderly | a 5.1 miniport stopped and started: the profile told at each initialization, nothing of a removal at the stop or the orderly removal | not run | 0 of 4 |
| ndis50-long-characteristics | a 5.0 miniport registering a structure of 7Ch whose 5.1 handlers are set: none of them called at its start, stop, restart, orderly removal or surprise removal | not run | 0 of 4 |

Where the earlier side passes, it already met that check. The scenario indications-deserialized checks that a deserialized miniport's packet is returned only after the host has finished with it, which the earlier side met; the stricter rule, a return only after the indication has returned, NDIS 5 does not promise (record 0030, section 3.5, question 224) and the redesign does not keep: an earlier form of this scenario, failing a return made while the indication was in progress, failed this branch's kernel side in some seeds and was changed (that run's log was not kept).

The scenarios addressing-failures, time-outs and timer-no-record, and the fourth and fifth frames of transfers, came with questions 248 to 250 and the transfer record's hold (record 0030, sections 3.4 to 3.4b). Against this branch's kernel side before those changes, built the same way outside the tree with the test as it now stands: time-outs failed in 4 of 4 seeds ("a send held three hang periods by a miniport with no hang check led to no reset"), addressing-failures in 4 of 4 ("a multicast list of 33 addresses answered 00000000"), timer-no-record in 8 of 24 ("two handlers of a serialized miniport at once"), transfers in 6 of 100 (a fault, signal 11). The scenarios send-packets-race, send-packets-deserialized-resources, send-packets-lifecycle, returned-alone, returned-then-withdrawn, address-read and claim-again, and the hang check of reset-reservation, came with questions 261 and 262 and the repeated claim's number check. Against the kernel side before them (with the test as it now stands): returned-alone failed in 24 of 24 seeds ("callback 3 to a withdrawn handle": a frame given to the instance before its `Returned`), returned-then-withdrawn in 24 of 24 (`Returned` already delivered by the old adapter's withdrawal, outside the new adapter's loop), address-read in 4 of 4 (the start waited for ever: "deadlock: no processor can run and nothing is due"), claim-again in 1 of 1 ("a held adapter given for another number"); reset-reservation and the three send-packets scenarios passed there, being checks the test lacked rather than changes of the host. The scenario stop-restart came last, with question 265 and `NdisSystemProcessorCount`; against the kernel side before them it failed in 4 of 4 seeds at its first check ("NdisSystemProcessorCount answered 1, not the 2 processors"), and its stop half is shown by the altered copies above. The second address-read case (a reset that fails the query and completes later) and registration's missing reset handler came before it; against the kernel side just before them, address-read failed in 4 of 4 seeds ("halt with a reset still in the miniport") and registration in 1 of 1 (the registration accepted). The loop gives a reset it chose only if, under the adapter's lock again, it is still wanted and the adapter initializing or ready, so that a failed start that dropped it between the choice and the giving halts with no reset to come; no scenario reaches that window, and this check is not covered by an altered copy. The two cases of addressing-failures with one saved setting came after, with the fix that tells the translators the status the replays leave; against the kernel side just before that fix (the reset told the status its handler gave), addressing-failures failed in 4 of 4 seeds ("an addressing reset completed later whose one replay had no pool reported success").

Runs: `make check` exit 0, `PASS: wkndis_test: 818 scenario runs, 0 scenarios failing` (24 seeds) and `ndis_pure_test: 101 checks, 0 failures`; `wkndis_test 300`: `PASS: wkndis_test: 4958 scenario runs, 0 scenarios failing`. The earlier kernel side, against the test of 24 scenarios as it then stood: `FAIL: wkndis_test: 677 scenario runs, 12 scenarios failing`.

## 4. Altered copies of the kernel side

Each copy changes one rule of `src/ndis/wkndis.c` in a copy outside the tree, and builds and runs `wkndis_test 24` against it with the tree's test, test kernel and headers; each failed it. The scenarios that failed:

| Copy | Scenarios failing |
|---|---|
| work queued without waking the loop | basic, send-completion-race, deserialized-resources, serialized-handlers, removal-race, transfers, indications-deserialized, indications-serialized, reclaim, stale-handle, resources-after-withdrawal, resources-wakeup, reset-reservation, reset-suspends, addressing-reset, addressing-failures, time-outs, owner, ordering, lifecycle, send-packets-race, send-packets-deserialized-resources, send-packets-lifecycle, returned-alone, returned-then-withdrawn, address-read, rdcutnet-shape |
| requests given during a reset | reset-suspends |
| nothing abandoned at a reset | reset-suspends, time-outs |
| no replay after an addressing reset | addressing-reset, addressing-failures |
| completions to whoever holds the instance | owner |
| returned before the withdrawal ends | ordering, returned-then-withdrawn |
| halt before the operations settle | removal-race, resources-after-withdrawal, returned-then-withdrawn |
| reset handler entered again | reset-reservation, reset-suspends, addressing-reset, addressing-failures |
| a transfer finished in its handler never settled | transfers |
| a pending transfer completion never settled | transfers |
| a transfer completion queued while its handler runs | transfers |
| the loop never marked running | serialized-handlers, transfers, stale-handle, resources-after-withdrawal, resources-wakeup, reset-reservation, timer-no-record, ordering, send-packets-deserialized-resources, returned-alone, returned-then-withdrawn |
| a handle admitted without its claim generation | reclaim |
| a timer with no record run beside the loop | timer-no-record |
| no time-out reset without a hang check | time-outs |
| time-outs the attributes waive still reset | time-outs |
| a request time-out never seen | time-outs |
| a failed replay not reported | addressing-failures |
| a replay with no pool not reported | addressing-failures |
| a reset completed later told its own status despite a replay with no pool | addressing-failures |
| a reset answered at once told its own status despite a replay with no pool | addressing-failures |
| an instance given back bound before its Returned | reclaim, ordering, returned-alone, returned-then-withdrawn |
| a withdrawal not waiting for a Returned | returned-then-withdrawn |
| a held address read never reset | address-read |
| the hang timer not armed for the address read | address-read |
| an address read of fewer than six bytes accepted | address-read |
| a waived request time-out still reset during the address read | address-read (with the 8 s wait) |
| a repeated claim ignoring the number asked | claim-again |
| a multicast list too long for a replay accepted | addressing-failures |
| a failed start halting before its reset ends | address-read |
| a miniport without a reset handler registered | registration |
| a stop passed down without stopping the adapter | stop-restart |
| a stopped adapter left out of the live adapters | stop-restart |
| the processor count fixed at one | stop-restart |
| a DPC giving a firing with no arm owed | periodic-timer |
| a DPC not checking that its timer expired since its last set | periodic-timer |
| the arm not consumed by a firing | periodic-timer |
| a periodic timer not armed again | periodic-timer |
| a cancel leaving the arm and period | periodic-timer |
| a period past 7FFFFFFFh not limited | periodic-timer |
| a limited period's first deadline not limited | periodic-timer |
| a timer with no record consuming its arm while it waits for the loop's mark | periodic-timer |
| a file's name taken without the driver folder | files |
| a file read by one read only | files |
| the highest acceptable address ignored | files |
| a file mapped twice | files |
| a subkey opened by its name alone, not relative to its key | config-subkey |
| a control device's Plug and Play IRPs given to its table | control-device |
| a control device's empty entry not refused | control-device |
| a link that could not be made deleted at the failure | control-device |
| the buffer before the last left linked to it | other-names |
| `NdisGetVersion` answering 5.1 | ndis51 |
| 5.1 characteristics refused as a bad version (`ndispure.c`) | registration |
| 5.1 characteristics taken at 5.0's length (`ndispure.c`) | registration |
| 5.2 taken as 5.1 (`ndispure.c`) | registration |
| a 5.0 miniport's longer structure read as 5.1's | ndis50-long-characteristics |
| no power profile after the initialization | ndis51 |
| the power profile after the address read | ndis51 |
| the surprise removal told without waiting for the loop to take the withdrawal | ndis51 (15 of 24 seeds) |
| the surprise removal told after the wait for the sends | ndis51 |
| the surprise removal not told | ndis51 |
| the surprise removal told without the attribute | ndis51-no-surprise |
| an orderly removal or stop told as a surprise removal | ndis51-orderly |
| the power profile given in no buffer | ndis51 |
| the power profile given as battery | ndis51 |

All 34 caught, and the 17 after them, for record 0030, section 3.4d, each run against its own scenario with the tree's test after the change it alters (`17 of 17 altered copies caught`; each scenario its own seeds, `wkndis_test 24 <scenario>`). Of these, "a timer with no record consuming its arm while it waits for the loop's mark" was missed by the scenario's first form, which cancelled before the next expiry came; the scenario was changed to cancel while that expiry's DPC waits, and the copy fails it. The last five were run by themselves after the changes they alter (`2 of 2 altered copies caught`, then `3 of 3 altered copies caught`); the other 29 on the source before those changes, which differs from the final one only in the failed start's wait for its reset, the reset handler's check at registration, the loop's check before it gives a reset, the stop and `NdisSystemProcessorCount`. In the run of all 29 (`28 of 29 altered copies caught`), "a waived request time-out still reset during the address read" was missed: address-read answered the waived read after 5 s, inside the two to three hang periods (4 to 6 s) in which the copy's reset comes; with the answer at 8 s that copy fails address-read (`1 of 1 altered copies caught`).

## 5. The image, its imports and the module hooks

`WKNDIS.SYS` is built for the release with the MSVC images (design record 0028), by `src/installer/build_msvc.py`'s group `ndis`; `src/mk/ndis.mk` names it among the images Make takes from that build, and `make imports` holds it to its list. Built on the Windows build host from this branch's tree at commit `cba665c` (the reset status fix of section 3's last paragraph, two lines of `wkndis.c`, came after and is not in that build), `python -I -B src/installer/build_msvc.py --msvc <MSVC600> --w2kddk <the 2000 DDK> --nt4ddk <the NT 4.0 DDK's ddk folder> --nasm <nasm.exe> --out <a folder> ndis`: `build_msvc: ndis done`, no warning under `-W3 -WX`; `scripts/check-imports.py` on it: `ok ...WKNDIS.SYS: 33 imports, list wkndis.sys.allow` (the list has since gained `ntoskrnl.exe!KeNumberProcessors`, which `NdisSystemProcessorCount` reads, as the `W1xx.SYS` lists hold it; no image built since has been checked against it); `dumpbin /exports`: 63 names at ordinals 1 to 63 in the order of their names, `DllInitialize` first and `WkNdisAnchor` last, as `wkndis.def` lists them. Three things differ from the cross compiler's build, each as another image of the tree already has it: `KeInitializeSpinLock` clears the lock inline under MSVC (`src/ndis/wkndis.h`, as `src/kernel/wkddk.h` does for the other images), since the 2000 DDK imports it; the timers' 64-bit due times call `_allmul`, linked from the driver host's `host/hmath.asm` and `host/hmathc.c`, as `WKGATE.SYS` links them; and the image links the 2000 DDK's `ntoskrnl.lib` and `hal.lib`, as the test drivers do, since the NT 4.0 DDK's lacks `IoOpenDeviceRegistryKey`, `PoCallDriver` and `PoStartNextPowerIrp`. In the `.def` that `link` reads, a stdcall routine is written as its decorated symbol and the cdecl `NdisWriteErrorLogEntry` and the data `WkNdisAnchor` as their plain names, to which `link` adds the underscore.

Earlier, before the changes of section 3's last paragraphs, the cross compiler built it once outside the tree, with the image flags of `src/Makefile` (`$(CC32) $(DDK_CFLAGS) $(NT_DRIVER_LDFLAGS) -Wl,--kill-at`, `ndis/wkndis.c ndis/ndispure.c ndis/wkndis.def build/ks_memory.o -lntoskrnl -lhal`): no warning under `-Wall -Wextra -Werror`; `scripts/check-imports.py` held it to `scripts/imports/wkndis.sys.allow` (`ok ...WKNDIS.SYS: 33 imports`); its export table holds 63 names, as `wkndis.def` lists, `WkNdisAnchor` among them; every `NDIS.SYS` name of the two measures of record 0030, section 2, and the 15 `ndis.sys` names rdc-usb-class-drivers' CDC-ECM test miniport imports, are among them.

The `ndis.sys` entries of the module tables: `WhHostModules` (`src/host/hmodules.h`) with `WhNdisLookup` (`src/host/hload.c`), and `loaderModules` with `ndisLookup` (`src/kernel/vxd_loader.c`), which publishes `WkNdisAnchor` in the reference data of `WINWDM.386`'s descriptor once the host is loaded. Neither is built or run here: `WDMHOST.SYS` and `WINWDM.386` are built with the MSVC images.

## 5a. Open: the offset of a mapped buffer

`NdisQueryBuffer` and `NdisQueryBufferSafe` (`src/ndis/wkndis.c`) take the address `MmMapLockedPages` returns as the address of the buffer, as the DDK's `MmGetSystemAddressForMdl` does. The documentation of `MmMapLockedPages` is read to say that before Windows NT 4.0 Service Pack 4 it returns the base of the first page, without the MDL's byte offset. Whether that holds, and whether the host must add `MmGetMdlByteOffset` there, is not decided: the host tests' stub returns the buffer address, so they cannot show it, and no guest reading with a nonzero offset has been taken. A reading on NT 4.0 before that service pack is owed.

## 6. Not run yet

The MSVC build of `WDMHOST.SYS` and `WINWDM.386` with the hooks, and whether the descriptor can be written where `vxd.asm` places it; the translators; every guest reading of record 0030, section 5. Nothing of `WKNDIS.SYS` has run on a system.

## 7. A whole build with the translators

On the Windows build host with the kits of design record 0028, from the tree of `dev` with the host and the three translators merged: `python src/installer/build_msvc.py` (every group, in its order), `build_msvc: nt, class, host, tests, selftest, vmm, ndis, w32 done`, exit 0, `wkcc_test: 15 checks, 0 failures`, `hmath_test: 593 checks, 0 failures`; then `make check` under Linux, exit 0 (`ndis_pure_test: 110 checks, 0 failures`, `PASS: wkndis_test: 822 scenario runs, 0 scenarios failing`, `wkn95_test: 1509 checks, 0 failures`, `wkntr_test: 2120 checks, 0 failures`); `scripts/check-imports.py` on the four NDIS images: `WKNDIS.SYS` 36 imports, `WKNDIS95.SYS` 23, `WKNDIS3.SYS` 28, `WKNDIS31.SYS` 31, each within its list in `scripts/imports`. After questions 285 to 287 the `ndis` group was built again and the four images checked again, the same counts, and `make check` passed again (`docs/testing/ndis-nt-translators.md` and `ndis-win95.md`, section 6). Single reading. The release staging (`src/installer/release.py`) holds none of the four images yet (task 7.4).

## 8. The NDIS 4.0 and 5.0 names of record 0030, section 3.4d

What was run for the 15 names of section 3.4d (questions 340 to 345). Host only, single readings; no guest was run.

- **`make check`** under Linux (WSL 2, GCC), from this branch's tree: exit 0; `PASS: wkndis_test: 855 scenario runs, 0 scenarios failing` (24 seeds; the six scenarios of section 3's table that came with these names among them), `ndis_pure_test: 110 checks, 0 failures`, `wkn95_test: 1795 checks, 0 failures`, `wkntr_test: 2172 checks, 0 failures`. `wkndis_test 300 periodic-race`: `PASS: wkndis_test: 300 scenario runs, 0 scenarios failing`.
- **The test kernel** (`src/qa/wkndis_kern.c`) gained what the scenarios need: the timer's state, set at an expiry and cleared at a set (`KeReadStateTimer`), and an expiry the test makes without queuing the DPC, so that the orders of an expiry, a set, a cancel and a DPC are the test's; subkeys below the driver key, opened by `ZwOpenKey` relative to a key; files in memory opened by path, with the size the system reports, a read that fails and reads cut to a given size, each call checked at `PASSIVE_LEVEL` with no spin lock held; symbolic links, a name already linked refused; a forced failure of `IoCreateDevice`, a device name used twice refused; and `MmGetPhysicalAddress` answering the virtual address. Its virtual clock stands while any processor can run, so the case of a timer with no record whose second DPC waits for the loop's mark is made by expiries and DPC runs of the test's, the first firing holding the mark by a flag.
- **Altered copies:** section 4's last 17 rows, each caught.
- **The build:** on the Windows build host, `python -I -B src/installer/build_msvc.py --msvc <MSVC600> --w2kddk <the 2000 DDK> --nt4ddk <the NT 4.0 DDK's ddk folder> --nasm <nasm.exe> --out <a folder> ndis`: `build_msvc: ndis done`, no warning under `-W3 -WX`. `scripts/check-imports.py` on the four images: `WKNDIS.SYS: 51 imports, list wkndis.sys.allow` (the list gaining `IoCreateSymbolicLink`, `IoDeleteSymbolicLink`, `KeReadStateTimer`, `MmGetPhysicalAddress`, `ZwCreateFile`, `ZwOpenKey`, `ZwQueryInformationFile` and `ZwReadFile`), `WKNDIS3.SYS` 28, `WKNDIS31.SYS` 31, `WKNDIS95.SYS` 23, `check-imports: 4 images, 0 failed`. `WKNDIS.SYS` exports 94 names, as `wkndis.def` lists them. Its 51 imports, read as `src/qa/host_resolve.py` resolves a list on NT 3.1, 3.5, 3.51 and 4.0 (with each system's own `NTOSKRNL.EXE` and `HAL.DLL`) and against `WINWDM.386`'s second-stage tables (`src/qa/wdm_level_surface.py`): none missing on any of the five.
- **The images that now resolve.** The fourth measure of section 3.4d, read again with the 94 exports: of the 82 distinct NDIS miniport images of usb-wdm-free, usb-wdm-nonfree and rdc-usb-class-drivers, every `NDIS.SYS` name of 45 is exported by `WKNDIS.SYS` (33 before); the 5.0 names none of them lacks any more, the 5.1 names `NdisGetVersion` (30 images), `NdisMGetBusData` (4), `NdisMSetBusData` (2) and `NdisMDeregisterScatterGatherDma` (2) and NDIS 6's names still missing from the others. Counting also each image's `ntoskrnl.exe` and `hal.dll` names, by the same two readers, and its `usbd.sys` names against `src/kernel/usbd.def`, with no other module imported: on Windows 95 39 images resolve whole (31 before), on each of NT 3.1, 3.5, 3.51 and 4.0 31 (30 before). The eight new on Windows 95 are usb-wdm-nonfree's `AX88172A.sys`, `rtux86xp.sys`, `arusb_2k.sys`, `arusb_xp.sys`, `athuw.sys`, `rtl8187B.sys` and both `rtl8192su.sys`; `AX88172A.sys` is the one new on NT. Of the 45, what keeps the rest from resolving whole: `IoReuseIrp`, which the NT host does not supply (`rtux86xp.sys`, `arusb_2k.sys`, `arusb_xp.sys`, `athuw.sys`, `rtl8187.sys`, `rtl8187B.sys`, both `rtl8192su.sys` and `AE1200xp.sys`, which also lacks `MmAllocateContiguousMemorySpecifyCache` and `MmFreeContiguousMemorySpecifyCache` there and the second of them on Windows 95); `wdfldr.sys`, the framework's loader (four images); and `_except_handler3` (`mosmac98.sys`). The images were every x86 `.sys` file of the three working trees, built and untracked ones included, at the heads `8f8ad83c33aa0f3f916b4b37bfa3caf1bdbee30b` (usb-wdm-free), `fad7ca543eb8d5f08ac51d28b06dd05c59ce240d` (usb-wdm-nonfree) and `c7a00876e3f2b8d2aa63e71a71b19cfcaec472fe` (rdc-usb-class-drivers), each that imports `NDIS.SYS` counted once by its SHA-256; the reader of their import tables is not tracked, and the untracked images are not named by a hash here, so a fresh clone can repeat the method but not every image. This is a reading of import tables only, and whether any of these images runs under the host is not read.

## 9. The slice of NDIS 5.1 of record 0030, section 3.4e

What was run for section 3.4e (questions 360 to 366). Host only, single readings; no guest was run, and no image of the three below was run under the host.

- **`make check`** under Linux (WSL 2, GCC), from this branch's tree: exit 0; `PASS: wkndis_test: 891 scenario runs, 0 scenarios failing` (24 seeds; the four scenarios of section 3's table that came with this work among them), `ndis_pure_test: 114 checks, 0 failures`, `wkn95_test: 1795 checks, 0 failures`, `wkntr_test: 2172 checks, 0 failures`.
- **The scenarios:** registration, ndis51, ndis51-no-surprise, ndis51-orderly and ndis50-long-characteristics in section 3's table; `wkndis_test 100 ndis51`: `ok   ndis51: 100 seeds`. The fake miniport's PnP event handler goes through the same check of one handler at a time as its other handlers, so an event given beside its send handler fails the run; the scenario's dwelling send handler makes that overlap likely when the host does not order it, and the altered copy that drops the ordering fails 15 of 24 seeds, not every seed. `ndis_pure_test` checks 5.1's length, a shorter one and 5.2.
- **Altered copies:** section 4's last 14 rows, each caught, three of them copies of `src/ndis/ndispure.c` rather than `wkndis.c`.
- **The build:** on the Windows build host, `python -I -B src/installer/build_msvc.py --msvc <MSVC600> --w2kddk <the 2000 DDK> --nt4ddk <the NT 4.0 DDK's ddk folder> --nasm <nasm.exe> --out <a folder> ndis`: `build_msvc: ndis done`, no warning under `-W3 -WX`. `scripts/check-imports.py` on the four images: `WKNDIS.SYS: 52 imports, list wkndis.sys.allow` (the list unchanged by this work), `WKNDIS3.SYS` 28, `WKNDIS31.SYS` 31, `WKNDIS95.SYS` 23, `check-imports: 4 images, 0 failed`. `WKNDIS.SYS` exports 95 names (5Fh in its export table, read by binutils' `objdump -p`), `NdisGetVersion` among them.
- **The images that now resolve.** Section 8's measure read again over the same 82 images, from this branch's tree and, for the count before, from `dev` as this branch left it, so that names other work had supplied since section 8 are counted on both sides: every `NDIS.SYS` name of 48 images is exported by `WKNDIS.SYS` (45 before). With each image's `ntoskrnl.exe` and `hal.dll` names and its `usbd.sys` names counted as section 8 counts them, 42 images resolve whole on Windows 95 (39 before) and 43 on each of NT 3.1, 3.5, 3.51 and 4.0 (40 before). The three new on every one of the five are usb-wdm-nonfree's Windows XP builds of Realtek's USB wireless driver: `non-free/wifi/rtl8192cu/wxp-7/WinXP/rtwlanu.sys` (SHA-256 beginning `62b33b8ddd851e90`), `non-free/wifi/rtwlanu/wxp-7/WinXP/rtwlanu_XP.sys` (`b41e4284c943737f`) and `non-free/wifi/rtwlanu17/wxp-7/WinXP/rtwlanu_XP.sys` (`f04600f73950fa25`), whose one missing name was `NdisGetVersion`; each registers 5.1 characteristics first (read in its disassembly), which section 3.4e now takes. The names still missing from the other images, classed by library as record 0030's section 2 lists them: `NdisMGetBusData` (4 images), `NdisMSetBusData` (2) and `NdisMDeregisterScatterGatherDma` (2), in no XP library, and NDIS 6's names; every image that lacks one imports `NdisMRegisterMiniportDriver`, NDIS 6's registration. The readers are those of section 8, not tracked; this is a reading of import tables only, and whether any of these images runs under the host is not read.

## 10. NDIS 5.1, the level

What was run for design record 0043, section 5, and the binder of record
0044, section 5. Host only, single readings; not run in a guest; task
6.10-R.

The whole-tree `make -C src check` passed in an earlier WSL run. The following results are from a targeted WSL run of `pebind_test`, `ndis51_test`, `wkndis_test` and `ndis51_inventory selftest`.

```text
pebind_test: 70 checks, 0 failures
ndis51_test: 1344 checks, 0 failures
PASS: wkndis_test: 2032 scenario runs, 0 scenarios failing
ndis51_inventory: 24 cases passed
ndis51_inventory: 276 rows, 192 required, 0 faults; level 5.1 complete
```

`wkndis_test`'s 2032 runs are every scenario of the file, each at its own seed count (24 by default, fewer for some older ones), including the following scenarios. The seven helper cases appended to the table each run one seed. The first 18 each run 24 (`ndis51-interlocked` checks the interlocked list and add forms above `DISPATCH_LEVEL` and against an interrupted holder):

| Scenario |
|---|
| ndis51-strings |
| ndis51-lists |
| ndis51-interlocked |
| ndis51-read-write-lock |
| ndis51-block-pools |
| ndis51-packets |
| ndis51-buffers |
| ndis51-general |
| ndis51-completions |
| ndis51-config-log |
| ndis51-hardware |
| ndis51-timer-ordinary |
| ndis51-timer-miniport |
| ndis51-shutdown-adapters |
| ndis51-shutdown-50 |
| ndis51-shutdown-51 |
| ndis51-shutdown-withdrawn |
| ndis51-shutdown-deregistered |
| ndis51-copy-send-complete-info |
| ndis51-arc-receive |
| ndis51-arc-complete |
| ndis51-fddi-receive |
| ndis51-fddi-complete |
| ndis51-tr-receive |
| ndis51-tr-complete |

`ndis51_inventory` holds the host's export table and its runtime table of names (`NdisGetRoutineAddress`'s) to the inventory, and refuses `WKN_NDIS_IMPLEMENTED` 5.1 while a required row is not given.

**Altered copies:** each row is a fresh copy of `src` outside the tree,
one textual change to one rule, the affected test rebuilt with the flags of
`src/mk/ndis.mk` by the Windows host's own compiler (a harness of the test
kernel adapted to that host, in the copies only), then run as shown. The rows and failing check lines are
transcribed from `alter51/RESULTS.txt`; paths in the check lines are
relative to each copy's `src`. All 20 caught on the final runs.

| Number | File | Change | Test run | Result | Failing check line |
|---|---|---|---|---|---|
| 1 | `src/ndis/wkndis.c` | shutdown admission mark not set, allowing a second call | `wkndis_test 24 ndis51-shutdown-adapters` | caught | `FAIL (processor 0 ndis51-shutdown-adapters, time 0 ms): qa/wkndis_test.c:3739: hostAdapter->Shutdown && hostAdapter->ShutdownTaken && !shutdownSendInside51` |
| 2 | `src/ndis/wkndis.c` | loop still gives sends after taking shutdown | `wkndis_test 24 ndis51-shutdown-51` | caught | `FAIL (processor 2 dpc, time 2 ms): qa/wkndis_test.c:3711: !((WKN_ADAPTER *)a->Handle)->ShutdownTaken && !shutdownInside51` |
| 3 | `src/ndis/wkndis.c` | shutdown callback before the loop takes it | `wkndis_test 24 ndis51-shutdown-51` | caught | `FAIL (processor 0 ndis51-shutdown-51, time 0 ms): qa/wkndis_test.c:3728: hostAdapter->Shutdown && hostAdapter->ShutdownTaken && !shutdownSendInside51` |
| 4 | `src/ndis/wkndis.c` | 5.0 registered shutdown handler preferred to 5.1 | `wkndis_test 24 ndis51-shutdown-51` | caught | `FAIL (processor 0 ndis51-shutdown-51, time 1 ms): registered fallback called in place of 5.1 handler` |
| 5 | `src/ndis/wkndis.c` | miniport timer context not written under adapter lock | `wkndis_test 24 ndis51-timer-miniport` | caught | `FAIL (processor 2 dpc, time 60000 ms): hang: nothing but waits past a virtual minute` |
| 6 | `src/ndis/wkndis.c` | ordinary timer DPC context not written | `wkndis_test 24 ndis51-timer-ordinary` | caught | `FAIL (processor 2 dpc, time 60000 ms): hang: nothing but waits past a virtual minute` |
| 7 | `src/ndis/wkndis.c` | block pool serial not compared | `wkndis_test 24 ndis51-block-pools` | caught | `FAIL (processor 0 ndis51-block-pools, time 0 ms): qa/wkndis_test.c:3397: c && c != b` |
| 8 | `src/ndis/wkndis.c` | cancel id written to slot 7 | `wkndis_test 24 ndis51-packets` | caught | `FAIL (processor 0 ndis51-packets, time 0 ms): qa/wkndis_test.c:3418: extension[8] == id && CALL51(PVOID, NdisGetPacketCancelId, (WKN_PACKET *), (p)) == id` |
| 9 | `src/ndis/wkndis.c` | safe first buffer gives zero lengths on failed mapping | `wkndis_test 24 ndis51-buffers` | caught | `FAIL (processor 0 ndis51-buffers, time 0 ms): qa/wkndis_test.c:3462: first == a && !va && len == 4 && total == 12` |
| 10 | `src/ndis/wkndis.c` | safe packet copy continues after failed mapping | `wkndis_test 24 ndis51-buffers` | caught | `FAIL (processor 0 ndis51-buffers, time 0 ms): qa/wkndis_test.c:3478: done == 3 && !memcmp(target + 1, bytes + 1, 3) && target[4] == 0` |
| 11 | `src/ndis/wkndis.c` | hardware scatter-gather stub answers success | `wkndis_test 24 ndis51-hardware` | caught | `FAIL (processor 0 ndis51-hardware, time 0 ms): qa/wkndis_test.c:3597: CALL51(NST, NdisMInitializeScatterGatherDma, (PVOID h, BOOLEAN wide, ULONG max), (NULL, 0, 0)) == WKN_NOT_SUPPORTED` |
| 12 | `src/ndis/wkndis.c` | NdisGetVersion answers 5.0 | `wkndis_test 24 ndis51-general` | caught | `FAIL (processor 0 ndis51-general, time 0 ms): qa/wkndis_test.c:3514: NdisGetVersion() == 0x00050001U` |
| 13 | `src/ndis/wkndis.c` | routine lookup accepts a different case in first letter | `wkndis_test 24 ndis51-general` | caught | `FAIL (processor 0 ndis51-general, time 0 ms): qa/wkndis_test.c:3511: NdisGetRoutineAddress(&missing) == NULL` |
| 14 | `src/ndis/ndis51.c` | partial cancel id allows zero | `ndis51_test` | caught | `FAIL qa/ndis51_test.c:71 Wk51PartialCancelId(n) != 0` |
| 15 | `src/ndis/ndis51.c` | free list returns blocks FIFO instead of LIFO | `ndis51_test` | caught | `FAIL qa/ndis51_test.c:52 t == b[2]` |
| 16 | `src/kernel/pebind.c` | relocation delta not added | `pebind_test` | caught | `FAIL qa/pebind_test.c:110 r32(img + 0x1010) == 0x500000UL + 0x1100` |
| 17 | `src/kernel/pebind.c` | resolvers tried last first | `pebind_test` | caught | `FAIL qa/pebind_test.c:112 r32(img + 0x2064) == 0x2222` |
| 18 | `src/kernel/pebind.c` | unresolved import passed as zero | `pebind_test` | caught | `FAIL qa/pebind_test.c:128 WkPbBind(f, FILE_SIZE, img, IMAGE_SIZE, BASE, &v, 1, &r) == WKPB_UNRESOLVED` |
| 19 | `src/kernel/pebind.c` | relocation type not checked | `pebind_test` | caught | `FAIL qa/pebind_test.c:158 bind(f, img, 0x500000UL, &r) == WKPB_BAD_RELOCATION` |
| 20 | `src/qa/ndis51_inventory.py` | inventory class not compared | `ndis51_inventory selftest` | caught | `ndis51_inventory: case 17 of 24 failed` |

Row 7 was initially missed: the test kernel keeps freed allocations
protected and never reuses their addresses, so the old test reached a dead
pool only. The block-pool scenario now gives the old block the new live
pool's address in its allocation header, retaining its old serial, then
requires a further allocation to differ from that stale block. It also
keeps the dead-pool case. The unchanged driver passed all 24 seeds; the
copy with no serial comparison failed all 24 on `c && c != b`. No alteration
remains missed. The other scenarios and the pure binder tests needed no
new cases to catch these alterations.

**The MSVC build:** `src/installer/build_msvc.py ndis` with MSVC 6.0, the Windows 2000 DDK and the NT 4.0 DDK, exit 0, no warning, made `WKNDIS.SYS`, `WKNDIS3.SYS`, `WKNDIS31.SYS` and `WKNDIS95.SYS`; `scripts/check-imports.py` over the four: self-test 55 cases, `WKNDIS.SYS` 65 imports, `WKNDIS3.SYS` 28, `WKNDIS31.SYS` 31, `WKNDIS95.SYS` 23, each within its list, 0 failed. `src/qa/host_resolve.py` resolves the 65 imports of `WKNDIS.SYS` on NT 3.1, 3.5, 3.51 and 4.0 with none missing (23, 12, 12 and 11 from the driver host's tables), and `src/qa/wdm_level_surface.py`'s tables of `WINWDM.386` hold all 65. Single readings, host only.
## 11. NDIS 5.1 on Windows 2000: the loader stub

What was run for the Windows 2000 loader stub of design record 0044,
section 5. The host checks below are single readings. See the
[Windows 2000 RTM guest reading](ndis-final-round-readings.md#windows-2000-rtm-loader-stub)
for task 6.10-R.

The lane's `make check` on the build host's Linux subsystem (`make -C src
check`, GCC) exited 0, every test passing, including:

```text
wkn51_test: 350 checks, 0 failures
```

The same test built and run on the Windows host with MinGW-w64 GCC 16.1.0,
`-std=c11 -Wall -Wextra -Werror -O2 -pthread -DWK51_TEST`, gave
`wkn51_test: 350 checks, 0 failures`, exit 0. The USB variant, with
`-DWK51_USBD` too, gave `wkn51_test: 351 checks, 0 failures`, exit 0.
The two source files compiled were `src/qa/wkn51_test.c` and
`src/ndis/ndis51.c`; the test includes the stub's own source.
The fake system registers 5.0 characteristics, supplies devices and timer
DPC routines, and checks callbacks with no driver lock held. Gates place
a surprise removal beside a running send and a halt beside the event;
elapsed time does not place those calls.

**The MSVC build:** the lane ran `src/installer/build_msvc.py ndis` with
MSVC 6.0, the Windows 2000 DDK and the NT 4.0 DDK, exit 0,
`build_msvc: ndis done`. Its saved images were read again by
`scripts/check-imports.py`: self-test 73 cases, 0 wrong; `WKN51.SYS`
328 imports, `WKN51U.SYS` 361, each within its list in `scripts/imports`,
`check-imports: 2 images, 0 failed`. Each list's `# systems:` line also
holds every allowed import to all four Windows 2000 lists: `w2k-rtm`,
`w2k-sp1`, `w2k-sp3` and `w2k-sp4`. This reads the built images and the
tracked export catalogs, not a running system.

**Altered copies:** the script and captured results are under
`src/build/alter51b/` (untracked). Each row is a fresh copy of `src`, with
one textual change, `wkn51_test` rebuilt with the Windows host's
MinGW-w64 GCC 16.1.0 and the flags above, then run. Row 14 also copies
`scripts/check-imports.py`, changes its systems check to skip every system,
and runs its self-test after the rebuilt stub test passes. The failing
checks below are from the captured output. All 14 caught; none missed.

| Number | File | Change | Test run | Result | Failing check |
|---|---|---|---|---|---|
| 1 | `src/ndis/wkn51.c` | connection-oriented registration not refused | `wkn51_test` | caught | `Wk51Register(NULL, &c, sizeof(c)) == WK51_BAD_CHARS` |
| 2 | `src/ndis/wkn51.c` | NULL handler slots filled with wrappers | `wkn51_test` | caught | `registered.SendHandler && !registered.SendPacketsHandler` |
| 3 | `src/ndis/wkn51.c` | removing state calls the miniport's send | `wkn51_test` | caught | `registered.SendHandler(&contexts[0], packets[0], 0) == WK51_FAILURE` |
| 4 | `src/ndis/wkn51.c` | serialized SendPacketsHandler failure omits each packet's status | `wkn51_test` | caught | `(ULONG)packet.Oob.Status == WK51_FAILURE` |
| 5 | `src/ndis/wkn51.c` | surprise event told twice | `wkn51_test` | caught | `surprises == before + 1` |
| 6 | `src/ndis/wkn51.c` | surprise event told before calls in the miniport came out | `wkn51_test` | caught | `!holdSend || releaseSend` |
| 7 | `src/ndis/wkn51.c` | unchanged PnP slot wrapped | `wkn51_test` | caught | `object.MajorFunction[IRP_MJ_PNP] == systemDispatch && !systemPnp && !object.DriverUnload` |
| 8 | `src/ndis/wkn51.c` | NULL unload wrapped | `wkn51_test` | caught | `!object.MajorFunction[IRP_MJ_PNP] && !systemPnp && !object.DriverUnload` |
| 9 | `src/ndis/wkn51.c` | shutdown wrapper takes a lock | `wkn51_test` | caught | assertion `!locked && !highIrql` in `KeAcquireSpinLock` |
| 10 | `src/ndis/wkn51.c` | power profile told after a failed initialize | `wkn51_test` | caught | `!adapters && profiles == before` |
| 11 | `src/ndis/wkn51.c` | NdisGetVersion answers 5.1 | `wkn51_test` | caught | `partialId() && version() == 0x50000 && alignment() == 64` |
| 12 | `src/ndis/wkn51.c` | supplement resolver moved before system table, all resolvers retained | `wkn51_test` | caught | `r[1].Table == Wk51SystemNdis && r[1].Count == Wk51SystemNdisCount` |
| 13 | `src/ndis/wkn51.c` | timer classification ignores DPC routine | `wkn51_test` | caught | `n.Dpc.DeferredContext == &m && n.Dpc.DeferredRoutine == (PVOID)0x1111` |
| 14 | `scripts/check-imports.py` | systems check skipped | `check-imports.py --self-test` | caught | `systems row missing from one catalog: got None, expected 'fault'` |

Rows 3 and 6 printed failed checks before waiting at gates their altered
ordering could no longer release; the harness stopped each after ten
seconds. Row 9 printed the assertion before the same timeout. These rows
are caught by those explicit failures, not by elapsed time alone. The
other altered tests exited 1. No alteration was missed, and no test was
added for these readings.

The Windows 2000 RTM guest checks passed for a shared miniport timer DPC,
a successful call to a Windows `USBD.SYS` export through `WKN51U.SYS`,
and delivery of the surprise-removal callback. The guest reading leaves
open when NDIS sets `IRP_MJ_PNP` and whether it calls the miniport's halt
handler after surprise removal.

## 12. Windows 98 Second Edition and Me: export table gate

The [cabinet reading](ndis-51-catalogs.md#5-windows-98-second-edition-and-me-registration-arrays)
decoded the name arrays. The startup probes below used separate QEMU
emulator boots with copied system disks and no emulated network adapter.
They exercised the loader with test images. The original
`pldrprobe/WINWDM.386` had SHA-256
`70f66267ac66b81b936693993370a033c2b7319a984ecb22e633efa754899df0`;
`WKPRBIMP.SYS` had SHA-256
`63e3529517ab9eb104ea4e5a9d2e7dc7cec02fa5bdf98a625070d28567c2a42a`.

On Windows 98 Second Edition, the existing record 0039 probe at order
`80000000h` ran once. `_PELDR_AddExportTable` returned 0 for the
`ndis.sys` table, and `WKPRBIMP.SYS` bound and called
`WkProbeNdisName`, returning `57500003h`. After removing the table, the
same image failed to bind with `PELDR_ERR_IMAGE_UNDEFINEDIMPORT` (-9).
The probe also bound the system's `ntoskrnl.exe!IofCallDriver`.

For the timing readings, the probe VxD's descriptor in each test copy
set either the shared supplement's order, `16210000h`, or
`54002001h`. Both media files' `NDIS.VXD` descriptors give
`54002000h` as their order (the Windows 98 DDK's `VMM.H` defines
`DDB_Init_Order` at offset 20). A detector generated by
`src/installer/mkdetect.py` took the place of `WKPRBSYS.SYS` and
imported only `ndis.sys!NdisMRegisterDevice`. The probe loaded it before
adding and again after removing its temporary tables.

| System and order | Native NDIS detector at Device_Init | Temporary NDIS export at Device_Init |
|---|---|---|
| Windows 98 Second Edition, `16210000h` | Before and after: `PELDR_ERR_IMAGE_UNDEFINEDDLL` (-12) | Add returned 0 and the test import returned `57500003h` |
| Windows 98 Second Edition, `54002001h` | Before and after: bound, return 0 | Add returned 0 and the test import returned `57500003h` |
| Windows Me, `16210000h` | Before and after: `PELDR_ERR_IMAGE_UNDEFINEDDLL` (-12) | Add returned 0 and the test import returned `57500003h` |
| Windows Me, `54002001h` | Before and after: bound, return 0 | Add returned 0 and the test import returned `57500003h` |

At `54002001h` on both systems, `WKPRBIMP.SYS` also bound the
system's `IofCallDriver`. At `Init_Complete` the native NDIS detector
bound in all four timing boots. Each table was removed and the test
import failed again with -9. Return codes follow the Windows 98 DDK's
`VXDLDR.H`.

The shared VxD's early order cannot load a library with native NDIS
imports. The later order follows CONFIGMG's initialization order
(`16400000h`).

A further single QEMU reading on each system attached an AMD PCnet PCI
adapter at power-on with its boot ROM disabled. The probe's debug output
and the emulator's PCnet I/O trace shared one ordered stream. The
`54002001h` Device_Init ran, the `NdisMRegisterDevice` detector bound,
and adding the test table returned 0. The test import again returned
`57500003h`. The first `pcnet_init` on both systems followed the
probe's Device_Init and Init_Complete. This shows the table available
before the inbox driver issued the adapter's hardware initialization.
The probe does not instrument the driver's entry point. The harness
waited for another probe end marker after the restart, did not receive
it on either system, and exited 3 in both runs. The first-boot events
are recorded here. The production layer uses the separate late
descriptor of design record 0044, section 3.3.1.

The 5.0 and 5.1 WKWLTEST fixtures built with MSVC 6.0 and passed
`scripts/check-imports.py` (27 and 25 imports). The existing binder,
NDIS 5.1 helpers, Windows 2000 stub, and shared VxD core and platform
adapter passed their host tests (47, 1344, 350, 69 and 38 checks).

## 13. Native NDIS supplement build and host checks

The `ndis51vxd` build produced `WKN51.VXD`, `WKN51L.SYS`, and
`WKN51M.SYS` with MSVC 6.0, NASM and JWlink. The native image check
found 11 imports in each library. The common library was held to the
Windows 98 Second Edition and Me catalogs, and the safe-buffer
library to Me. The VxD was held to its 15-service allowlist. One
generated list supplied the 17 candidate names and 19 detectors
(two detectors select the native path and buffer mapper).

The fake-loader test passed 526 checks. It covered the native gate
being absent or indeterminate, the common and safe-buffer library
choices, sorted registration, exclusion of a present name, and the
names passed to `WkW120SetRegistered`. It also covered unknown
detectors, release and load failures, a missing export or publication
callback, and failed registration. All six altered copies were caught.
The NDIS package test caught all 84 altered copies, including ten
for the native payload, edition gate, ownership, per-copy errors,
rollback and removal. The Windows 2000 stub still passed its
350-check host test.

The native library was also compiled over host NDIS fakes with each
buffer mapper. The Second Edition build passed 16 checks and the Me
build passed 18. Both checked lock initialization, case-sensitive
lookup bounded by the published table, and replacement and clearing
of the publication. The packet tests checked the selected mapper,
the Me priority argument, and a partial copy when a later safe
mapping failed. Eight altered library copies were caught. The generated
export definition matched 19 expected aliases, including the private
initializer and publication callback. Two altered definitions with a
wrong argument width or swapped symbols were caught.

The plain and NDIS-only desktop installers both compiled. The
payload check matched all 153 and 184 file entries respectively.
The NDIS-only installer includes the VxD, both libraries and the
detectors. On the native path the installer registers the VxD
after it writes the ownership mark. The Windows 2000 service
adoption is still exercised by the package's HOSTCTL tests.

## 14. Native NDIS supplement in QEMU

On Windows 98 Second Edition and Me, a single boot of each system used
`WKN51.VXD` as a static VxD with both libraries and all detectors beside
it. A separate diagnostic VxD ran at `54002002h` and asked the PE loader
to load an image importing `ndis.sys!NdisGetVersion`. On both systems
`WKN51.VXD` logged its successful table registration before the
diagnostic, whose native import load returned 0. The diagnostic did
not install or initialize a network adapter. The VxD's SHA-256 was
`b941e8be65d84b034745b9163ca1ca6590e84daa60b3fc32c5540fb87abd4360`.

In separate adapter runs the NDIS-only desktop setup ran silently
with `/NDIS` before attaching the Ethernet fixture. The VxD was
present after setup and logged successful registration on the next
boot of each system.

For the traffic reading, one QEMU run on each system used `usb-net`
on the PIIX3 UHCI controller, with the fixture configured to join
the configured open network. The earlier attempts had either restarted during adapter
setup or stopped at a source-file prompt before the miniport ran.
The working fixture INF used the XP DDK's `net557ex.inf` Win9x
binding layout: the NDIS version metadata under `NDIS`, an `ndis3`
upper binding and an `Ndi\Install` entry for that binding's copy
section. These parameters tell the network installer how to bind
the adapter. The miniport's own characteristics are the ones it
passes at registration. The committed fixture INF check catches
four altered copies of the binding metadata.

Both systems bound the 5.1 fixture's `NdisGetVersion` import and
returned `00050000h`. Each system returned `C0010005h`
(`NDIS_STATUS_BAD_CHARACTERISTICS`) for the 5.1 registration and
0 for the fixture's 5.0 fallback. Both selected the CDC Ethernet
configuration, opened two pipes and reported a successful USB
start. The 5.1 fixture's SHA-256 was
`3bf789989d61b4d4d53ef7b709e1d93588597c2e35ee205c471668ba045b6662`.

Both captures contained the guest's DHCP Discover and Request, the
peer's Offer and ACK, and subsequent frames from the guest using
the assigned address `10.0.2.15`. Second Edition sent an ICMP router
solicitation and Me sent NetBIOS name-service packets. This reads
traffic in both directions through the miniport. The harness exited
3 on both runs because its separate gateway echo check received no
echo reply.

## 15. Windows 98 First Edition major-5 registration

The initial QEMU PCnet boot stopped with a protection error while
initializing NDIS. A slower emulated clock let the guest reach user
mode. The PCI binding attempt did not find the PCI enumeration key,
and the root network devnode stayed unknown after restart. The ISA
NE2000 run selected the test adapter in the Network control panel's
Have Disk flow and reached the desktop. Its debug log was empty and
the harness exited 3 without a registration status.

A separate static VxD attempted to load a probe through the Windows
98 DDK's `_NtKernWin9XLoadDriver` service. The probe imports only
`NdisInitializeWrapper`, `NdisMRegisterMiniport` and
`NdisTerminateWrapper`. Neither the normal-clock boot nor the
slower boot reached the VxD's first debug marker. The normal-clock
boot displayed the NDIS protection error and the slower boot ended
on a blank screen. Neither recorded a registration return. A
desktop launch reached user mode at the slower clock and reported
error 2 while opening the probe VxD. A retry with a dynamically
loadable VxD reported error 2 on both the relative and full device
paths. Neither desktop launch reached the probe, so the live
registration return remains unread.

In a separate adapter run, the Network control panel reached Have Disk
and reported completion of adapter selection. After restart with
QEMU's USB Ethernet device attached, the guest reached the desktop.
Both boots had empty debug logs, and the second boot had an empty
serial log. The harness exited 3.

Two further single QEMU readings used the slower emulated clock
and a minimal miniport that calls `NdisMRegisterMiniport` with
major 5 and minor 0. In the desktop reading, the probe VxD's
descriptor included the Win9x version and extended fields. Both
relative and absolute device opens returned Win32 error 2, and the
debug log was empty. In the static reading, the probe VxD was listed
in `SYSTEM.INI`, logged early initialization if reached, and was
set to call the native loader after Kernel32 initialization. The
last screen was black with a cursor, and the debug log contained
neither an initialization marker nor a registration result. Both
harness runs exited 3.

An offline inspection used the First Edition `NDIS.VXD` identified
by its SHA-256 in [the catalog record](ndis-51-catalogs.md). Its
`NDIS.SYS` table passes 261 name pointers to the PE loader. Using
one-based LE object numbers and zero-based offsets, object 6 holds
the ordinal, name and address arrays at `1278h`, `1484h` and
`18A0h`. The zero-based name index and ordinal-array entry for
`NdisMRegisterMiniport` are both 72. The relocated address points
to object 4 at `6970h`. There, with a non-NULL wrapper, major 5
and minor 0 select a minimum characteristics length of `60h`,
and the call continues into registration at that length or above.
An unrecognized version or too-short characteristics block returns
`C0010005h` (`NDIS_STATUS_BAD_CHARACTERISTICS`).

A later single QEMU reading for task 6.10-R ran the native
`NdisMRegisterMiniport` probe on Windows 98 First Edition. The call with
major 5, minor 0 and a `60h`-byte characteristics block returned
`00000000` (`NDIS_STATUS_SUCCESS`). The probe used native NDIS.
First Edition still lacks `NdisMRegisterDevice`, which the existing WKN51
VxD requires before publishing its supplemental exports. Starting a
First Edition provider and reading miniport binding through it remain open.

## 16. WKN51 native DMA alignment and fixture imports

This records the DMA-alignment build before routed cancellation. MSVC 6.0 built both Windows 2000 stubs, the Windows 98 Second Edition
and Me libraries, the WKN51 VxD and the NDIS 5.1 WKWLTEST fixture.
All six images passed their import lists. The WKN51 host tests passed:
351 stub checks, 18 Second Edition library checks, 20 Me library checks,
and 691 VxD checks, over fake native NDIS and PE loader services.
Section 18 gives the counts for the later routed build.
The stub's routine lookup returned the DMA alignment supplement, and the
VxD omitted it when the corresponding native detector succeeded.
The export aliases passed against the XP inventory. The fixture's
imports were resolved against the supplement tables and six system
catalogs. Removing the version entry failed each simulated bind.
Altered copies also caught a wrong DMA requirement and an incorrect
detector cache index.

The Windows-host attempt at the full suite stopped during compilation:
the native compiler lacks POSIX headers needed by several harnesses.
The NDIS package self-test passed. Two desktop installer assertions
also failed in a baseline check, in the approximate 98-family block
and the Windows 2000 uninstall record test. The per-driver version
setting and the remaining work of question 474 have no guest reading.

## 17. Routed 98 SE and Me stub and native packet size

The routed test build compiles the same characteristics translation and
adapter wrappers as the Windows 2000 stub. The two host builds of
`wkn51_test.c` check the native 5.0 registration block, the initial AC
event, surprise removal before native dispatch, rundown, timer contexts
and the version returned through routine lookup. The 9x build also
checks the Net class path and delegates native names to a fake PE
loader. The routed version is 5.1 for DWORD 1 and 5.0 by default.

The fake allocator returns a shuffled order from a preallocated block.
The size tests check the measured stride, unequal spacing, unequal
out-of-band offsets, a reserve outside the offset's range, allocation
failure and release of every live descriptor. The library tests exercise
the same query with the 98 SE and Me variants. The altered copies check
the reserve layout, resolver forwarding, registration translation,
registry decoding, report gating, timer context and event delivery.

The MSVC 6.0 build produces both 2000 stubs, the 98 SE and Me libraries,
the 9x VxD and routed stub, and both WKWLTEST fixtures. The import
allowlists pass for these eight images. The native imports of the 9x
stub pass both system catalogs. Its private resolver import matches the
VxD's generated table and detector. The 5.1 fixture checks the timer
and packet-size entries by routine lookup and logs its results at
debug port E9h. No guest was run. Native 9x driver entry and teardown
ordering and the packet-pool result on each host remain guest readings.

## 18. Routed version, protocol send cancellation and transport callbacks

`make check` runs both forms of `wkn51_test.c` over fake native NDIS.
The Windows 2000 and Windows 98 SE/Me forms checked the boot-time default,
the value decoder with fake type, length and data, and the version import
and routine address. The 9x form checked relative and machine-prefixed Net
paths with and without their leading separator. The fake PE loader checked
the bound companion by module, name and ordinal without a native module
handle. The host suites bypass the real Zw registry and file calls in
DriverEntry. Their failure statuses and actual path resolution still need
guest readings. The shared
9x library retained its 5.0 answer. `hostctl_test` checked both registry
paths used by the setter and rejected invalid instance and service names.

The two bindings used the same cancel ID. Two A:X sends aborted, while
A:Y and B:X completed successfully. A native send still awaiting
dispatch returned an abort without entering the miniport. The tests
also exercised cancellation during a serialized send, a native resource
retry for both single and batch sends, release while native NDIS owns
a pending send, duplicate dispatch, completion on the wrong adapter,
a repeated completion, and the XP cancel slot on both shadows.
Fake AC and battery notifications reached two live adapters; the routed
9x test checked both an orderly remove and the surprise-before-halt
fallback. The native descriptor and its slot
retained their own values. `wkn51vxd_alter.py` caught changes to the
binding check, ID check, token, cancellation transitions, completion
mapping and rundown, version and the 9x resolver. Its catalog checks
also rejected an altered catalog that claimed native TDI deregistration.

MSVC 6.0 built both WKWLTEST variants and all WKN51 images. Open Watcom 2
built the fixture's `WKWLCANC.EXE` and HOSTCTL. Their import lists passed.
GCC and Clang each passed 574 NT stub checks, 705 routed 9x stub
checks, 835 VxD checks, 84 Second Edition and 86 Me library checks,
and 86,975 HOSTCTL checks. The full Clang run retained the USB bridge
and VMM hosted I/O failures also reproduced on the merged dev revision. No guests ran. Native entry, both setting values,
traffic, surprise removal and the two-binding `WKWLCANC` run on each
target still need guest readings.

## 19. Routed send retirement and Net adoption

The fake native NDIS runs leave sends pending across surprise removal
and a direct halt. Their completions are left with native NDIS.
Tests confirm that an old miniport completion cannot complete a native
packet after surprise retirement, that another adapter's pending send
survives, and that the same native descriptor can be prepared again.
After halt a caller can still release its shadow without retaining
the native descriptor or adapter. Unload frees an unsubmitted shadow
and a native-queued send that never reached any miniport. The resource
retry case also checks that cancellation cannot mark a send between
resource refusal and resubmission.

The fixture cleanup test exercises five-second open, send and close
timeouts, late completion and a failed close. NDIS-owned state survives
a timeout. A pending close prevents deregistration and the binding
handle is used for close only once. HOSTCTL's fake Net registry tests
include both present and absent DeviceVxDs, refusal of a multi-driver
value or missing companion, and rollback after every adopt and release
write. Altered copies exercise retirement, ignored late completion,
the cancellation guard, the 9x pool-query refusal, fixture waits, and
Net adoption and release.

MSVC 6.0, NASM and JWlink rebuilt the driver images and both WKWLTEST
fixtures. Open Watcom 2 built HOSTCTL, WKWLCANC and the NT3 package with
NDIS and WPA enabled. The package import check passed, including 104
imports each for Setup and Uninstall. All four NSIS payload checks
passed. The Windows 98 SE and Me media in [the catalog record](ndis-51-catalogs.md)
were read offline by extracting ADVAPI32.DLL and KERNEL32.DLL with
7-Zip starting from WIN98/WIN98_21.CAB and WIN9X/WIN_10.CAB respectively.
Comparing the HOSTCTL imports against `src/qa/check_nt_imports.py`'s
PE export reader found all 17 ADVAPI32 and all 39 KERNEL32 names on both.
The SE DLL hashes in that order are
`1a6494bab31de2fb76833a3b604ebff95a5d9cd1f16cb1574712b66c8165f09c` and
`9c8d574f84bfbbb6521dac54d0bfaf7a4c8fee07e468525cdb9da7db418e6c7e`.
The Me DLL hashes are
`8ceb4cbb0fa61810b22ce683d9cb6bbc948ff63c0e4b6d4f4c505cdb36c1df69` and
`8fa6c29b7977af9f1b6c350de0fcd40be6da8e8a5ddefe6ea61dde76eb9888ff`.

GCC 15.2 passed `make check`. GCC and Clang 21.1 each passed 637 NT
stub checks, 774 routed 9x stub checks, 835 VxD checks, 84 Second
Edition and 86 Me library checks, 26 fixture cleanup checks, and
87,047 HOSTCTL checks. The Clang USB bridge and VMM hosted I/O suite
failures also occurred on the dev baseline at `c635de9d`.
No guests were run. Native adoption, unplug and orderly-stop
discrimination, live power changes, and cancellation remain guest
readings. The fixture reports DMA alignment for comparison with
the expected x86 value of 1.

## 20. Routed batch allocation and import resolution

The host tests deny allocation of a routed send batch's translation
array. A serialized miniport's native packet receives
`NDIS_STATUS_RESOURCES` in its out-of-band status. The deserialized
case completes the original packet with that status, then resubmits
the same shadow. Altered copies restore the old completion status or
retain the shadow's native ownership and the tests catch both.

The fake 9x companion offers the pool query by name and ordinal. The
stub refuses both while an ordinal from USBD still resolves. The
companion generator independently refuses NDIS ordinals. The Windows
2000 fixture reads the pool field through the stub's supplemental
export. Altered copies cover the 9x resolver, companion generator,
and both the Windows 2000 export and its return value.

MSVC 6.0 rebuilt the Windows 2000 and 9x stub images and both WKWLTEST
variants. Open Watcom 2 rebuilt the GUI and HOSTCTL and WKWLCANC, and
the four NSIS payload checks passed. The two Windows 2000 stubs and
the routed 9x stub contain changed code. The shared 9x VxD and
libraries, both WKWLTEST variants and the companion produced identical
bytes. HOSTCTL and WKWLCANC differ only in PE build metadata.

GCC passed `make check`. Both compilers passed 674 Windows 2000 stub
checks, 809 routed 9x stub checks, 835 VxD checks, and 84 and 86
shared-library checks. The Clang USB bridge and VMM hosted I/O
failures reproduced on the same branch base at `7d7ad85a`.
The live packet size on 98 SE and Me and two services using the same
Windows 2000 stub filename remain guest readings (record 0044,
section 5).

## 21. Windows 98 First Edition supplement reading

Build `ndis51vxd wkwltestfe w32` with
`src/installer/build_msvc.py`. The fixture is
`ndisfe/WKWLTEST.SYS`, with `src/qa/wkwltest/wkwltest.inf` and
`WKWLCANC.EXE`. Use an overlay of the stock Windows 98 retail
`w98fe-base.img` and save the debug console and network capture.
No guest reading has been made for the supplement yet. Use a single
adapter. The fixture uses one fixed control-device and link name, so
a second adapter's registration would collide. Control registration
is the last step that can make fixture initialization return failure.

1. Confirm the shipping Setup rejects `/S /NDIS /NDISLEVEL=5.0`
   on First Edition. For the reading build alone, set `NDIS98FE`
   to `offered` in a scratch copy of `levels.json`, regenerate
   the Setup policy and build the NDIS Desktop installer. First run
   `/S /NDIS` alone on a clean overlay and require the native default
   with no FE supplement installed. Then install with
   `/S /NDIS /NDISLEVEL=5.0` and verify the owned static VxD
   registration points to `SYSTEM\WKN51\WKN51.VXD`, and the folder holds
   `WKN50F.SYS` and the detectors.
2. Reboot and check the debug console for selection of `WKN50F.SYS`
   and successful publication of `ndis.sys`. Attach QEMU's USB
   Ethernet fixture (0525:A4A2) to PIIX3 UHCI. Install the test INF
   and the First Edition SYS through Have Disk. Set AutoJoin to 5
   (the configured open network). Restart if Windows requests it.
3. Require `FE supplement version 00050000`, `registered 00000000`,
   `FE control registration 00000000` and successful USB start and
   adapter initialization. The fixture imports the supplement and
   uses native NDIS for its major-5, minor-0 registration. Run
   `WKWLCANC /fe` and require exit 0 and the fixture's CREATE and
   CLOSE markers (00h and 02h). Leave all controls closed for removal.
4. Renew DHCP on the fixture adapter and capture traffic on that
   interface. Require the DHCP exchange and an exchange of data
   packets in both directions, for example request and response
   to a reachable peer. Unplug the USB device during traffic.
   Require traffic to stop, the fixture to halt and log successful
   control deregistration, and `WKWLCANC /fe` to fail opening the old
   link. Reattach and require successful initialization, control open
   and close, and traffic again.
5. Test unload separately on a disposable overlay. Build a scratch
   copy of the fixture that omits its halt-time control deregistration.
   With a debugger, pause `WKWLCANC /fe` before its CloseHandle call,
   unplug, and require halt while the control handle is still open.
   Resume the probe and require cleanup and close. Then remove the
   fixture and observe provider unload cleanup after any native unload
   callback. Require the link and device to disappear and the driver's dispatch
   and unload slots to be restored before unload returns. Reinstall and
   verify the control name can be registered again.
6. Check one refused import. In a scratch copy of the FE fixture, make
   DriverEntry log the address of `NdisMRemoveMiniport` and return
   `STATUS_UNSUCCESSFUL` before calling NDIS. Add
   `NdisMRemoveMiniport@4` to the FE import library if the DDK library
   does not supply it. Verify the PE imports `ndis.sys!NdisMRemoveMiniport`
   and attempt to load the fixture on its own overlay. Require failed
   binding before DriverEntry, with no address log, adapter or control
   device. The ordinary fixture must load on the same system.
7. Remove the fixture from Network settings, uninstall the test kit
   and restart. Require the owned VxD registration and FE files to be
   gone and the native networking configuration to be intact.

Record the fixture, provider and Setup hashes and the relevant log
lines for task 6.10-R before changing the shipping Setup gate.


## 22. DOS companion loading on Windows 98 SE and Me

The QEMU jobs `wkn51-98se-off-t5`, `wkn51-98se-on-t5`,
`wkn51-me-off-t5` and `wkn51-me-on-t5` used the routed stub and
HOSTCTL from `0bc0f6da`. Each was a single reading on a fresh overlay.
In the routed debug console, the Net class path matched and the
original image opened under `\SystemRoot\System`. The alias query
succeeded and WKN51.VXD opened `WKWLTE~1.SYS` under Windows SYSTEM.
The companion bind and the fixture entry call returned success.
The fixture reported 5.0 for DWORD 0 and 5.1 for DWORD 1 through
both version queries. On all four legs the fixture registered 5.1
through the stub and reported packet sizes 80h and 90h for reserves
0 and 13. The DOS fallback for opening the original driver was
exercised by the host tests.

The live readings were incomplete. The 98 SE legs did not complete
DHCP or ping. Me with DWORD 0 completed four pings and held the
address seen in its DHCP ACK. The rig's DHCP check rejected this
because the guest output had no default gateway. Me with DWORD 1
did not start its live batch. The three legs that ran the
cancellation probe reached control CREATE and logged C0000001
before the packet completion markers.

The follow-up QEMU jobs `wkn51-98se-off-u2`, `wkn51-98se-on-u2`,
`wkn51-me-off-u2` and `wkn51-me-on-u2` used the companion changes from
`c1ba3a5d` and the trace fixture from `df4dcc75`. Each was a single
fresh-overlay reading. The fixture attached after Startup. The live
batch allowed the adapter to settle after hotplug, renewed DHCP and
read the resulting address. Each guest held 10.0.2.15, matching a
DHCP ACK to the fixture's MAC, and received four ping replies from
10.0.2.2. The routed driver logged successful native send returns,
and the fixture logged Ethernet receive indications and completions.
Each guest logged one surprise removal before Halt. The device
reattached through QMP and the native binding and private files were
restored or cleaned up after restart.

All four CREATE calls reached the probe. The native NDIS layer
rejected its 3.0 protocol characteristics with C0010004h before the
first native protocol open. The fixture's 5.0 retry in `99e06ac3`
passed the host cases for the selected version, block size and
failure propagation under GCC and Clang.

The follow-up 5.0 fixture registered its native protocol on 98 SE and
Me. The wide adapter name reached `NdisOpenAdapter`, which returned
C0010006h. To read the two native exports, use the Windows media
hashes and LE registration arrays in `ndis-51-catalogs.md`, sections
1 and 5. Match the name to its ordinal index and decode the address
table's function. With x86 disassembly of LE object 4, the SE entry
E930h forwards the adapter string pointer unchanged to E180h, which
passes its buffer to 71B0h. That lookup calls 0400h, which scans one
byte at a time up to NUL. Me's corresponding offsets are DF30h,
D790h, 7120h and 03F0h. Each is a single static reading. The native
open path therefore needs a byte buffer even though the miniport's
name in the fixture is wide.

The u4 jobs also refused the complete byte path. In single
read-only guest memory captures during the routed phase of
`wkn51-98se-on-u4` and `wkn51-me-off-u4`, locate the native name
lookup by matching its object bytes with the relocated operand
masked. The absolute operand at offset 0Eh of the lookup names
the head pointer. Follow the next pointer at offset 04h of each
entry. The string record at offset 10h is the one passed to the
lookup's comparison. Both lists contained the ASCII Net instance
names 0001 and 0000. The adoption record identified 0001 as the
test adapter. The fixture now accepts a wide `\Device\NNNN`
name and retries with the four-digit byte name `NNNN`. Host
cases check the prefix, digits, bound, terminator and refusal
status.


The QEMU jobs `wkn51-98se-off-u5`, `wkn51-98se-on-u5`,
`wkn51-me-off-u5` and `wkn51-me-on-u5` each passed all 21
checks on one fresh overlay. The fixture of `a3fb7c8a`
registered 5.0 protocols and completed two opens using the byte
instance. All four sends returned pending. The native send
completion trace and the protocol callbacks gave C001000Ch once
each for A:X[1] and A:X[2], and success once each for A:Y and B:X.
The user-mode cancellation client opened and closed its control
device successfully. Both version queries, native registration,
DMA alignment, packet sizing, timer, initial AC profile, DHCP,
four ping replies, and surprise removal before Halt passed.
QMP accepted the reattach and the native binding was restored
and the private files cleaned up on restart.

GCC passed the full host suite. Both GCC and Clang passed the
routed stub, HOSTCTL and the cancellation fixture tests, including
the altered copies. Clang reproduced the baseline failures in
`usb_bridge_test` and `vmm_hio_test`. The affected and package
image import checks and the NSIS payload checks passed. The
broader image audit reported an optional QAINFO import mismatch.
The Windows 2000 stub images in the kit matched the earlier
passing Windows 2000 payloads byte for byte.

The QEMU jobs `wkn51-98se-off-v1`, `wkn51-98se-on-v1`, `wkn51-me-off-v1`,
`wkn51-me-on-v1`, `wkn51-2k-off-v1` and `wkn51-2k-on-v1` each
ran on the pre-rebase tree with the same `wkn51.c` as the branch's
"Limit prepared native send tracing on Windows 9x" commit. Each job
passed all 21 checks on one fresh overlay. The four 9x routed logs
each retain 21 PASS lines and the overall PASS result. The host test
exercised 26 prepared sends and saw 24 trace lines, with altered
copies checking the cutoff and reported status.

**Routed guest readings owed:** exercise the DOS fallback for opening
the original driver on Windows 98 SE and Me. The recorded guest
opens used the primary path.

## 23. Translator send cancellation

Task 6.13 adds cancellation to the Windows 95 and NT 3.1 to 4.0
translator paths in record 0030. The host puts a distinct cancel ID
in slot 8 of each translator copy given to a 5.1 miniport with a
cancel handler. The Windows 95 and NT 3.50 to 4.0 halt paths release
the claim. The NT 3.1 MAC passes an open tag on each send and
cancels that open on either successful or deferred close. A failed
close leaves the open's sends alone. An adapter reset cancels
submitted translator sends across its opens before calling the
reset handler. Sends still queued for dispatch wait behind the
reset. The export NdisCancelSendPackets selects a live host claim's
sends by assigned ID. A NULL ID does nothing. Close uses an internal
wildcard. The native protocol bindings remain with the system's NDIS,
as specified by record 0043, section 3.1.

The adapter loop calls the cancel handler at DISPATCH_LEVEL with no
host spin lock held. Host copies already owned by the miniport use
its completion, or the existing reset rundown. Cancelled copies
still in the host queue are removed on close or release and settle as
request aborted, including with a 5.0 miniport, an absent handler or
shutdown in effect. A send refused for resources during cancellation
settles as request aborted. Only a serialized miniport stops the queue
in that case. At PASSIVE_LEVEL, Release checks that any still-pending
copy for the releasing claim had its cancel notification before Windows
95 retires unresolved originals with request-aborted status. If orderly
shutdown fenced a required notification, Release returns failure. An
elevated reentrant halt queues cancellation and uses failure for those
originals. The NT translators still answer sends when the host takes the
copy. Withdrawal issues cancellation before publishing withdrawal, so a
surprise-removal notice or halt cannot overtake the cancellation.

The host test ran 1584 scenarios with zero failures. The cancellation
scenarios used 24 interleavings each and checked binding and ID
isolation, repeat cancellation, stale claims, inline and late
completions, reset ordering, the serialized resource stop, queue head
and tail removal, and the 5.0 and absent-handler cases. They also
checked canceled and uncanceled resource refusals on a deserialized
miniport, close during a resource refusal without a cancel handler,
release followed by a new claim, and release before and after the
orderly shutdown fence. Translator tests covered
accepted, deferred and failed NT 3.1 close, the older host table,
and Windows 95 halt with both a pending original and an already
queued completion. They passed 359 NT 3.1 MAC checks, 2193 common NT
translator checks, 9 NT miniport translator checks and 3281 Windows 95
translator checks. The 5.1 helper and pure NDIS tests passed 1344 and
126 checks. The routed 9x stub and legacy-mapper library tests passed
999 and 84 checks. Verification was limited to host tests.

All 30 altered copies were caught. The changes omitted the slot 8
ID, passed the wrong ID, ignored the open or ID filter, dropped the
cancel export or called the miniport twice, skipped the Release wait
or waited at elevated IRQL, skipped withdrawal or reset cancellation,
called the miniport under the spin lock or after shutdown, retained
queued sends, left a stale queue tail, reopened the resource-stopped
queue, returned the wrong refused-send status, accepted an absent
handler or used a padded 5.0 handler, lost the NT 3.1 send or close
tag, lost the Windows 95 abort status, refused the older host table,
or bypassed the common translator's bound send or cancel entry. The
added copies lost the canceled deserialized refusal status, gated
queue removal on the presence of a handler or on shutdown state,
allowed a refused send to requeue after close, kept queued packets
on release, or reported notification when shutdown had fenced it.

For Windows 98 Second Edition and Me, question 474 supersedes the
timer refusal in question 471 for the routed stub. The stub supplies
NdisSetTimerEx in [wkn51.c](../../src/ndis/wkn51.c) through
Wk51SetTimerEx and its supplemental export table. It distinguishes
miniport timers by the DPC routine recorded by the wrapper for
NdisMInitializeTimer. The shared supplement still leaves native
timer classification to the system. Both supplements refuse
NdisGetPoolFromPacket under question 463 because the native
Private.Pool field has not been read on these systems. The routed
resolver refuses the name and NDIS ordinal lookup. The Windows 2000
stub supplies the pool query. The existing tests passed 999 routed
9x stub checks, 694 Windows 2000 stub checks and 84 and 86 shared
library checks. See record 0044, sections 3.2 and 3.2.1.

## 24. Loaded NDIS.VXD export decoder

Task 6.12 implements the host-testable decoder of record 0070,
section 3.2. It reads mapped LE object ranges, scans the code objects
for the registration service, and decodes the nine immediate pushes
backwards. Object bounds disambiguate instruction widths where the
loaded image no longer supplies the offline reader's fixup information.
Two distinct in-bounds readings refuse the whole scan. The decoder
checks the pointers for every hit, then reads the arrays for
`ndis.sys`, matched without case. It returns the names in ascending
byte order with their public ordinals and addresses, and gives the
layer the largest base plus function count across the system's
accepted `ndis.sys` tables, including unnamed slots. Refusal
publishes no entries or ordinal base.

The host test passed 206 checks, including four generated vectors
whose code bytes were read by both decoders. It checked multiple
registrations and code objects, another module, mixed-case module
names, the last possible call position, both immediate widths, signed
extension, and a push whose operand resembles another instruction.
It checked unnamed slots above the last named ordinal, a table
with only unnamed slots, the largest representable layer base,
and refusal when advancing past a named or unnamed slot would
wrap. It also checked refusal for malformed and ambiguous calls,
bad or unreadable pointers, duplicate names, truncated arrays, too
many names, invalid ordinal ranges, and an empty image or a scan
with no NDIS exports. With the vectors absent, it printed its skip
message and passed the remaining 171 checks.

All 40 altered copies were caught by assertions. They weakened the
signature or code scan, accepted incomplete or ambiguous arguments,
used the wrong immediate width or extension, skipped pointer or
object validation, relaxed module matching, truncated mappings or
accepted truncated arrays and unterminated names, skipped address or
ordinal checks, accepted duplicate names, changed sort order or
address indexing, chose the wrong highest ordinal, used the highest
named ordinal plus one or the last table's end for the layer base,
used an off-by-one layer base, ignored the output capacity, or
published an empty or partial result.

The existing NDIS host and translator tests passed 1584 host
scenarios, 3281 Windows 95 translator checks, 2193 common translator
checks, 359 NT 3.1 MAC checks and 9 NT miniport translator checks.
The 5.1 helper, pure NDIS, routed stub and legacy-mapper library
tests passed 1344, 126, 999 and 84 checks respectively.

The generated vectors are made-up images. Comparisons with real
Windows 98 First Edition, Second Edition and Me images are still owed.

The decoder reports the number of registration signatures seen before it
stops and the number of calls it read successfully, including calls for
other modules. A refusal retains those counters and clears the export
summary. A successful reading includes a 32-bit FNV-1a hash. In ascending
byte order by name, the input is each name including its NUL, then its
public ordinal as four little-endian bytes. The `ndis-summary` command in
`src/qa/vxd_export_tables.py` prints the file's SHA-256 and the offline
count, highest named ordinal, layer base and hash for a standalone
`NDIS.VXD`. The host test passed 215 checks, including hash agreement
with the offline reader on the generated vectors. Four altered copies
of the counters and hash were caught.

### WKN51 boot probe

For a guest reading, set the DWORD `FullLookupProbe` in
`HKLM\System\CurrentControlSet\Services\VxD\WKN51` to 1 and restart.
Setup writes 0 on a new registration. The supplement's registration
still uses the same detectors and tables.

The earlier Windows 98 Second Edition and Me emulator boots failed to
load WKN51.VXD before control dispatch. The probe's assembly state created
a second resident LE object with flags `0x2243`, which lacks the executable
bit. The two state words now share the existing resident code object.
The focused relink produced one LE object with flags `0x2245`. The build
requires that exact layout and rejected the earlier two-object image.
Cold-boot confirmation with the corrected image is still owed on both
guests.

The probe emits one gate line at each of `Sys_Critical_Init` (0) and
`Device_Init` (1). The read field lists open, query and close
statuses in that order. A call skipped after an unsuccessful open
is shown as `skip`. A successful DWORD query displays its value even
if close fails. Other queries display `none`. With a zero, absent or
unreadable setting throughout boot, the gate and control lines are the
only full lookup probe output.

A successful DWORD 1 read at `Sys_Critical_Init` installs a live hook on
`_PELDR_AddExportTable`. A missing or unreadable value, a failed registry
call, or a value other than DWORD 1 leaves the hook uninstalled and the
call frames and tables untouched. A successful DWORD 1 read at
`Device_Init` enables the scan at that phase. The hook always chains
with the original stack, registers and flags. The service takes nine
stack arguments and the caller cleans them up (`VXDLDR.H`). The hook
passes its entry after the `BeginProc HOOK_PROC` header to VMM.
VMM fills the previous-handler slot referenced by the header.
It takes the phase from
`VMM_GetSystemInitState` using the `SYSSTATE_*` ranges. At WKN51's
`Device_Init` it stops observing and tries to remove the hook. If
removal fails, the hook continues to chain. NDIS.VXD's order
`54002000h` precedes WKN51's `54002001h` on the Second Edition and
Me images read in section 12. A registration in NDIS.VXD's
`Device_Init` is within the window if the hook installed. One in
NDIS.VXD's earlier `Sys_Critical_Init` is outside it. The previous
guest reading found the table already available at WKN51's
`Device_Init`. The phase of the registration is still owed.

When enabled at `Device_Init` the probe walks up to 256 DDBs, from device
0028h, and logs a run of present pages around each NDIS anchor (up
to 8 MiB on either side). It checks the present bit in
`_CopyPageTable` results, then takes a checked snapshot of each
distinct run. The DDB reads and page copies mask interrupts between
checking and reading. The hook checks the caller's frame and the
pages for its arguments' data while masked. A snapshot that cannot
be allocated or copied is reported as unavailable. The scan counts
all literal service signatures in a snapshot and logs the first 64
per run, decoding each against that run as a single code object.
A page run can include unrelated devices and data, and serves as a
guest diagnostic for finding the image bounds.

The Windows 98 Second Edition DDK in
[the reference inventory](../references/README.md#the-windows-98-second-edition-ddk-for-the-vmm-backends-second-stage)
supplies the VMM service ordinals, PTE and DDB layout, and
`BeginProc HOOK_PROC` header in `VMM.INC`, the boot states in
`VMM.H`, and the registration ABI in `VXDLDR.H`. See the
`HELP_OTHER.CHM` topics for the individual services. The DDB's
reserved `Next` field is needed to observe neighboring devices in
the chain because `Get_DDB` returns one descriptor. The registry
documentation describes HKLM availability during initialization.
Registry access at WKN51's critical-init entry and service
dispatch through the hook on each guest are pending readings.

On each load, the control entry writes its first 64 messages to port
E9h before testing the message number, reading the registry, or
installing the hook. This trace is independent of `FullLookupProbe`.
It prints the original EAX as eight lowercase hex digits followed by
CRLF. For example, `WKN51-PROBE control msg=00000000` identifies
`Sys_Critical_Init`. A control line shows that VMM reached the entry.
A control line for 0 or 1 without its gate line narrows the missing
output to the path before the gate report.

The debug-console formats follow. Angle brackets indicate fields,
and numbers are eight lowercase hex digits. Run ends are inclusive.
The module is printed as `?` if unreadable or undecoded. DDB names
occupy eight characters. The logger prints dots for nonprintable
characters and embedded double quotes. Phase values are
`Sys_Critical_Init`, `Device_Init`, `Init_Complete`, and
`after-Init_Complete`. A `pushes` status means the nine pushes
were missing or ambiguous. Other statuses used for refusals
include `bounds`, `pointer`, `unreadable`, `table`, `ordinal`,
`duplicate`, and `capacity`.

```text
WKN51-PROBE control msg=<eax>
WKN51-PROBE gate msg=<0|1> read=<open>/<query|skip>/<close|skip> value=<dword|none>
WKN51-PROBE hook install=<ok|failed>
WKN51-PROBE hook phase=<phase> state=<state> frame=<ptr> status=unreadable
WKN51-PROBE hook phase=<phase> state=<state> caller=<return> status=<status> module="<name>" handle=<ptr> functions=<n> names=<n> base=<n>
WKN51-PROBE hook caller=<return> module-address=<ptr> name-array=<ptr> ordinal-array=<ptr> address-array=<ptr> list=<ptr>
WKN51-PROBE hook remove=<ok|pass-through>
WKN51-PROBE Get_DDB id=00000028 ddb=<ptr> order=<order> next=<ptr> control=<ptr> services=<ptr>
WKN51-PROBE Get_DDB id=00000028 ddb=<ptr> unavailable
WKN51-PROBE chain id=<id> name="<name>" ddb=<ptr> order=<order> control=<ptr>
WKN51-PROBE chain stopped ddb=<ptr> reason=<unreadable|limit>
WKN51-PROBE run <ddb|control> start=<address> end=<address>
WKN51-PROBE run <ddb|control> unavailable anchor=<address>
WKN51-PROBE scan <ddb|control> hit=<address> status=<status> module="<name>" functions=<n> names=<n> base=<n>
WKN51-PROBE scan <ddb|control> hits=<n> logged=<n>
WKN51-PROBE scan <ddb|control> unavailable reason=allocation
WKN51-PROBE scan <ddb|control> unavailable reason=page address=<address>
WKN51-PROBE <scan|hook> ndis.sys site=<address> count=<n> highest=<n> base=<n> hash=<fnv>
WKN51-PROBE hook saw ndis.sys: <yes|no>
WKN51-PROBE summary scan=<yes|no> hook=<yes|no> hashes=<agree|disagree|unavailable>
```

The hit and hook lines show the supplied ordinal base. The hash
line uses the offline report's `count`, `highest`, `base`, and
`hash` fields for each decoded table, with `base` set to the next
ordinal after its function slots. At `Init_Complete`, the probe
compares the per-table counts and hashes without regard to
registration order. Overlapping scan runs contribute each
decoded call site once. The comparison is unavailable when either
side has no hash, an identified NDIS table or hook frame is refused,
a snapshot fails, or a reporting cap truncates the reading. Each
source retains up to 64 table hashes. Table decoding allows 512
names, 4096 function slots, and 128 bytes per string including its
terminator. The seen markers say whether the probe identified the
module name.

The fake VMM tests passed 14252 checks with either form of the Windows
directory. They check the control trace with the probe off,
including general message values, all 64 lines, and suppression
beginning with call 65. They check for zero hook installs and memory
inspections with an absent value or other off setting. Early open, query
and close failures allow a later successful `Device_Init` read to enable
the scan alone. The tests also cover the DDB chain and its limits, page
runs, unreadable pages and frames, a failed hook, pass-through after
failed removal, and matching and differing hashes. The tests caught all
50 altered probe copies and all 11 altered control entry, dispatch and
hook copies. The latter checks resolve the call relocations and catch
redirections of both the control trace and the observer. The guest
readings of record 0070, section 5, are still owed.

### WKN51 loader trace and early publication

The loader trace and early publication are built in the GCC host
harness and their x86 entry thunks are assembled with NASM. The
`ndis51vxd` product build links them and the guest readings are in
section 27. Build
the `ndis51vxd` group for
`build/N51/WKN51.VXD`. See [record 0080](../design/0080-wkn51-cold-start-load-order.md#optional-pe-loader-trace)
for the service ABI.

Set the `LoaderTrace` DWORD to 1 in the same WKN51 service key before
boot. The installer-less rig uses `--loader-trace` to request this
setting. This gate is independent of `FullLookupProbe`. The trace
reports which hooks installed and keeps them active across publication
and later insertion. If the first successful gate
read is at Device_Init, earlier loads are outside the trace window.

```text
WKN51-PROBE loader <service> hook install=<ok|failed>
WKN51-PROBE loader <LoadModule|LoadModuleEx|LoadModule2> status=<hex> image="<path>"
WKN51-PROBE loader LoadModule2 missing-import="<name>"
WKN51-PROBE loader LoadModule2 missing-dll="<name>"
WKN51-PROBE loader GetProcAddress status=00000000 handle=<hex> lookup=<hex> name="<name>"
WKN51-PROBE Register_DevLoader ddb=<name>
WKN51: registered ndis.sys via <Register_DevLoader|Device_Init>
```

Statuses `fffffff7` and `fffffff4` mean undefined import and undefined
DLL, respectively. A missing-name line follows the load line when
the corresponding LoadModule2 output buffer supplies a readable
name. The older load services report the status alone for unresolved
names. The public GetProcAddress hook observes failed service calls;
internal import lookups have no documented hook. The CONFIGMG observer
installs at Sys_Critical_Init and logs the name from the DDB in each
registration while tracing is active.

Publication before chaining NDIS's devloader registration is enabled by
default. An `EarlyPublish` DWORD of 0 disables it for guest comparisons.
A missing value or any nonzero DWORD leaves it enabled. The rig flag
`--loader-trace` sets both `LoaderTrace` and `FullLookupProbe`.
If no early table is available, `Device_Init` still attempts
publication. There is no retry after a late publication (record 0080,
"The retry that was removed").

For the guest reading, compare the first fixture load on cold boots
with `EarlyPublish` set to 0 and absent. In the run with DWORD 0 compare
loader output after insertion as well.

## 25. The first guest readings of the NDIS.VXD lookup probe (task 6.12-R)

Two single emulator readings in QEMU, on the guest queue's second machine: Windows 98 Second Edition (`w98se-nonusb` base) and Windows Me (`winme-stock-base`), each from a fresh overlay, `WKN51.VXD` (SHA-256 c05a81f4235348252fba36f612a79f853f8053ea84abb72195ec913a25030b01, `wt/wwlan3-vxd` 63b3e5f8, the build's one-object LE image) copied to `C:\WINDOWS\SYSTEM\WKN51` with its libraries and detectors, `HKLM\System\CurrentControlSet\Services\VxD\WKN51` with `StaticVxD` (as `desktop.nsi` writes it) plus `Start` 0 and `FullLookupProbe` 1, one restart, the debug console kept.

Three earlier attempts showed nothing on the debug console and a RAM scan of the guest found no loaded descriptor block: the image was not loaded by VMM at all, with the registry key, with `Start` added and with `device=` in `SYSTEM.INI` (the earlier build's NASM `.data` section had made a second LE object with flags 2243h; an independent read-only review named it, the fix keeps one object with flags 2245h and the build check asserts the layout). With the corrected image both systems loaded it and printed the probe.

| | Windows 98 SE | Windows Me |
|---|---|---|
| Gate lines | Sys_Critical_Init and Device_Init: registry reads 0/0/0 (all succeeded), value 1 | the same |
| Hook | installed at Sys_Critical_Init; saw the registration of `NDIS.SYS` during Device_Init, caller c0375c9b | the same, caller c037814c |
| The table seen | 277 names (115h functions and names), highest ordinal 115h, layer base 116h, hash 672271e1 | 272 names (110h), highest 110h, base 111h, hash e3e70230 |
| Other calls seen | the tables of `ntoskrnl.exe`, `hal.dll`, `ntpnp.sys`, `ks.sys`, `PCI.DLL`, `PCIMP.PCI`, `WMIDRV.SYS`, `TCPIP.SYS` | 18 calls in all: those of `ntoskrnl.exe`, `hal.dll`, `ntpnp.sys`, `rt.sys`, `ks.sys`, `PCI.DLL`, `BATTC.SYS`, `PCIMP.PCI`, `WMIDRV.SYS`, `NDIS.SYS`, `tcpip.dll` and `TDI.SYS` |
| NDIS descriptor block | c0018a14, order 54002000h; the present run of pages around it c0001000 to c007cfff | c0018ea8, order 54002000h; run c0001000 to c0078fff |
| Scan of that run for the call sequence | 3 hits, all inside `WKN51.VXD` itself (the probe's own constants), none a table of `NDIS.SYS` | the same, 3 hits, none |
| Summary line | `scan=no hook=yes hashes=unavailable` | the same |

What it shows. The registration of the `NDIS.SYS` table is made during Device_Init (the loader's hook sees it, with the registering code's address in the system area above the low static VxDs), by code that is not in the pages around NDIS's descriptor block: a scan of the loaded image, record 0070's option (a), cannot find it, and the offline reader finds no named NDIS exports in the standalone `NDIS.VXD` of the 98 SE CD (`ndis-summary`: "no named NDIS exports"; `ntkern.vxd` of that CD carries the tables of `ntoskrnl.exe`, `ntpnp.sys` and `hal.dll`, with the counts the hook saw, 359, 16, 34). The hook finds the whole table, count, highest ordinal and layer base exactly, with no scan and no file, installed at the VxD's Sys_Critical_Init, which every VxD receives before any Device_Init; the names themselves are behind the name array the hook reports. The hook was removed at the layer's own Device_Init with `hook remove=ok`, the layer's table registered (`WKN51: registered ndis.sys`) and the system went on to the desktop. Not read: the hook's `ndis.sys` names compared with a second source (the hash of the names in the guest against an independent list), Windows 98 First Edition, the comparison of the two systems' hashes with the CDs' files (this reading used the guests' own files).

## 27. Cold start with an installed USB miniport

The single Windows 98 Second Edition (`res-98se6`) and First Edition
(`res-fe3`) QEMU cold starts both recorded Problem 02
(`CM_PROB_DEVLOADER_FAILED`) for `USB\VID_0525&PID_A4A2` in the
CONFIGMG snapshot. `WKN51` logged its `ndis.sys` registration, but the
cold-start logs contain no `WKWLTEST` miniport initialization. The
98 Second Edition hot-plug run reached `NdisGetVersion` and initialized
USB. The First Edition initial plug also initialized USB. These readings
leave publication after the first load attempt as a possible cause.

Design record 0080 first kept the publication order and added one
appy-time retry. The retry did not recover the devnode: both stages of
it logged "Problem 02 still present: yes" on 98 SE (`wkn51l-n51nat-98se-r8`
and `-r9`) and Me failed the same way (`wkn51l-n51nat-me-r9`), so it was
removed. The WKN51 layer now publishes its table early, from a hook on
_CONFIGMG_Register_DevLoader at Sys_Critical_Init that runs before NDIS
registers its devloader, with the `Device_Init` publication as the
fallback.

The A/B reading on one build (`ee9b118d`, `--loader-trace`; early
publication on against `EarlyPublish` 0), single QEMU readings:

| Job | System | Early publish | Result |
|---|---|---|---|
| `wkn51l-e2-se-on` | 98 SE | on | PASS, cold start: USB started, DHCP 10.0.2.15, 4 pings |
| `wkn51l-e2-se-off` | 98 SE | 0 | FAIL `cold_dhcp`, `cold_ping` |
| `wkn51l-e2-me-on` | Me | on | PASS, cold start passed |
| `wkn51l-e2-me-off` | Me | 0 | FAIL `cold_usb_started`, `cold_dhcp`, `cold_ping` |
| `wkn51l-e2-fe-on`, `-fe-off` | 98 FE | on, 0 | both FAIL, exit 1 after about 5.4 h (19,555 s and 19,670 s), and do not discriminate: in the first start the fixture never started in either leg (`fe_version`, `registered`, `usb_started` fail); the debug console shows `registered ndis.sys via Register_DevLoader` with early publication and `via Device_Init` with `EarlyPublish` 0, and no miniport initialization in either. These two legs differ from the final-build leg below by `--loader-trace` (which also sets `FullLookupProbe`) on First Edition; the cause was not found and the legs are not read further |

The final build (retry removed, `WKN51.VXD` SHA-256
`0db7aec2814c71eb872bd8714d2a4c4d7ac97f2d8eb0e1ad5f358c738a8da68f`),
default settings: `wkn51l-fin-se` (98 SE, box 2, 1440 s) and `wkn51l-fin-me-b2` (Me, box 2, 1298 s) both PASS overall: layer_registered, library_selected, version_import, usb_started, dhcp (10.0.2.15), ping (4 replies), shutdown_handler, cold_usb_started, cold_dhcp, cold_ping and clean_power_off pass. The check `info_replug` carries no verdict (the rig, `wkn51n_rig.py`, records None for it and its printer prints None as FAIL, so the log shows FAIL and the run is still PASS overall); its figures show the replug worked on both: 4 ping replies and the fixture's USB start counted 2 times in the cold start, against 0 replies and 0 starts before the fix (`wkn51l-n51nat-98se-r9`, `wkn51l-n51nat-me-r9`, `wkn51l-e2-me-off`). First Edition final-build leg `wkn51l-fin-fe` (box 3, 4001 s): FAIL overall, but the cold start loads the miniport: `provider_selected`, `ndis_published`, `fe_version`, `registered`, `control_registered`, `usb_started`, `cold_usb_started` and `cold_probe` PASS. Every traffic gate fails (`dhcp` 0 frames, `traffic_both_ways`, `cold_traffic` 0 replies) and the guest holds 169.254.18.118; this is the First Edition rig problem below, not the cold-start load. The fixture read `AutoJoin 00000000` in the first start (the rig sets the class-key AutoJoin to 5 after the install) and `AutoJoin 00000005` in the cold start, and the cold start still passed no frames, so AutoJoin is not the whole cause and the First Edition traffic problem stays open as a rig or fixture issue

With `FullLookupProbe` 1 and `FullLookupApply` 1 (a valid opt-in) early publication is off: the apply step needs the Device_Init reading of the captured NDIS.SYS table (`wkw120vxd_probe.c`, `earlyEnabled = early && !captureApply`), so the cold-start fix does not apply in that mode and the cold start there behaves as the `EarlyPublish` 0 legs did.

Host checks of the final tree: `wkn51vxd_test` 26,408 checks, 0 failures,
and `wkn51vxd_alter.py` caught every altered copy.

## 26. Applying the hooked NDIS.SYS table

Task 6.12 adds the opt-in apply step of record 0070, section 9. With
both settings enabled, the hook stages a resident copy of the names and
keeps it once the chained registration succeeds. The layer keeps only
names that are absent from the hooked tables and from any corresponding
detector. Its ordinal base is the
largest system base plus function count, including unnamed slots. A
missing or refused hook reading returns to detector-only registration,
skipping names without detectors.
If the chosen base fits but the supplement's own ordinal range does
not, the layer logs the range failure and uses the legacy base for
detector-backed names, still leaving confirmed native names to the system.

From `src`, `make build/wkn51vxd_test` built the fake VMM and loader
test. `build/wkn51vxd_test` passed 20957 checks with each form of the
Windows directory, with and without the trailing backslash. The tests
covered the registry gates, both directions of detector disagreement,
multiple tables, reuse of the memory behind a hooked name, rejected
registrations, native companion and power setup, and fallback after
missing or refused hook readings or ordinal overflow. The export decoder
passed 217 checks with four oracle vectors, and the shared WDM VxD core
passed 134 checks.

From `src`, `python3 -B qa/wkn51vxd_alter.py` caught altered copies for
the registry query status at both init phases, the hook's argument and
result handling, and the selection and registration rules. Its additional
fixture removes two detector IDs from a copy of the generated export
table. The fixture checks that a hooked name
is excluded, an absent name is added, and an unavailable full lookup
registers the remaining detector-backed names.

The NSIS option self-test and the 14 installer checker self-tests passed.

Before these host fixes, the focused `ndis51vxd` build group linked
`WKN51.VXD` with one resident LE object, and `scripts/check-imports.py`
accepted its 22 imports. The apply step still needs guest readings on
Windows 98 Second Edition and Me.

## 28. NDIS 5.1 names on Windows 98 First Edition (WKN50F.SYS)

`WKN50F.SYS` carries the 18 5.1 names of the common `WKN51L.SYS` build beside the control pair, `NdisBufferLength` and `NdisGetVersion` (5.0), linked from the same `wkn51.c` with `-DWK51_9X` and the legacy mapper; the VxD's First Edition table keeps ordinal base 1000h and its gates (design record 0044, section 3.3.2). Host checks of the commit `4fe1acff`: `wkn50fe_test` 214 checks, 0 failures; `wkn51vxd_test` 26,804 checks, 0 failures; `wkn51vxd_alter.py` 39 altered copies caught, the First Edition control altered copies 14 and the library altered copies 14 caught, the `wkn50f` export definition 4 caught; `check-imports` on `WKN50F.SYS` against the `w98fe` catalogs passes; `build_msvc.py ndis51vxd` builds. Single host runs.

The Windows 98 First Edition readings, single QEMU runs (`-machine pc,acpi=off -cpu pentium3 -icount shift=1`, PIIX3 UHCI, QEMU's usb-net 0525:A4A2, host capture of the netdev). Base `w98fe-pci.img` (SHA-256 `8d4bef774220c5789c28903bd84758995ac13652283e6a8fe589c152c851f9e5`), `WKN51.VXD` `b395b9fd6a4a96dce6ad61c37aa7248b213d11c4ac49e4ab86e25ff05c8094e7`, `WKN50F.SYS` `cbe508d5a9a9286b5eab8fb028e579a1d45448681e94f0fbfa9941296d5371d5` (commit `4fe1acff`), the NDIS 5.1 fixture `WKWLTEST.SYS` (`build/ndis51`) `38f4fe3dacc5e7fda3cee8690947892d32f9e215086fecb3a2e652cde8dfe174`. Job `ndis98fe-fe51-b3-2` (box 3, 3,796 s) passed overall: the layer chose `WKN50F.SYS` and published `ndis.sys`; the fixture bound `NdisGetVersion` (00050000) and the `NdisGetRoutineAddress` lookups (`NdisPacketSize` ran, sizes 68h and 78h); its 5.1 registration was refused (`C0010005`) and its native 5.0 registration returned 0; USB started; DHCP 6 frames out and 6 in; ping 4 replies with 24 echo requests and 24 replies in the capture; the halt on unplug, a new initialization after the replug and 4 replies after it; a cold restart with the adapter present from power-on gave 10.0.2.15 and 4 replies. The same flow on box 2 (`ndis98fe-fe51-b2-3`, read live) gave DHCP 6 and 6 and 25 echoes each way. The earlier First Edition failures were the test setup: the First Edition fixture's `NdisBufferLength` check failed every send and the rig applied AutoJoin only after the install and relied on a replug; the rig now restarts after the join and starts with the adapter present. Second Edition and Me with the same `WKN51.VXD` (jobs `ndis98fe-se-1`, `ndis98fe-me-1`, box 2): every check passed (layer registered, 5.1 refused, 5.0 fallback, DHCP 10.0.2.15, 4 pings, shutdown handler, cold start DHCP and ping).

The final First Edition reading, on the kit with the shared packet routines using only the system's buffer calls (commit `e6e34043`): job `ndis98fe-fe51-b2-6` (box 2, 3,092 s) passed overall with 19 checks. In addition to the checks above, the fixture called `NdisGetFirstBufferFromPacketSafe` and `NdisCopyFromPacketToPacketSafe` through `NdisGetRoutineAddress` on its first real sends (first buffer 0Eh or 2Ah bytes of a 156h or 2Ah byte packet, the copy equal to the packet), with DHCP 6 frames out and 6 in, 4 ping replies with 25 echo requests and 25 replies in the capture, the halt on unplug, the new initialization and 4 replies after the replug, and the cold restart with 10.0.2.15 and 4 replies. `WKN50F.SYS` `4ca797dd15537968134d3185b3d4c557c1a852b3345d4d06abf9c31b61502d5a`, fixture `8204d042628febb7ca2cd3efb367bd546c6e328bf29e1ef8d283976e27b953f1`. The same kit passed 98 Second Edition (`ndis98fe-se-6`, box 2, `WKN51L.SYS` `59bb61bc9364ccd7af851dc3152548f0aee4e431e0404bf1773a188fc5766aca`) and Me (`ndis98fe-me-6`, box 3, `WKN51M.SYS` `1d63eb409273c2a4a8dd700c2a3414ed03c1b5110c1f888fcf69245286eaa33c`) overall, with their usual no-verdict replug line. The First Edition fixture (control device, `NdisBufferLength` through `NdisQueryBuffer`) read earlier on box 2 and this machine (jobs `ndis98fe-fe-b2-4`, `ndis98fe-fe-l-4`): control probe CREATE and CLOSE, DHCP 7 out and 7 in, 4 ping replies and 24 echo requests and replies, the replug with the probe and 4 replies, and a cold start with 10.0.2.15 and 4 replies; two of its verdict lines (the halt trace line and the background ping's failure after the unplug) are test timing and not NDIS.

The Windows 98 First Edition guest of these readings does not survive a warm restart: after Start, Shut Down, Restart the guest stops at the Windows 98 splash screen and does not reach the desktop in 13 minutes, with the NDIS layer and the WPA component installed and equally on a clean overlay with nothing installed and only a boot log enabled (the boot log's last lines are a termination after the USER module loaded). Powering the machine off and starting it cold reaches the desktop in about two minutes of guest time, with the WPA component installed (the "Wireless networks" shortcut present). So the stop is the guest's warm restart under QEMU (`-machine pc,acpi=off`, `-icount`, TCG), not the kit. The First Edition rig therefore power-cycles QEMU between its boots (the rig's starts a, b, c and d) and does not rely on a restart inside a start. A Safe Mode removal of the WPA component was not needed and was not tried.

## Second Edition names in the First Edition table

`WKN50F.SYS` publishes the reader-writer lock trio and `NdisMSetMiniportSecondary`, each with a detector (`WKD00029.SYS` to `WKD00032.SYS`). Binding and calls in a First Edition guest are owed (task 6.10-R).

`NdisMInitializeScatterGatherDma` and `NdisMRemoveMiniport` are written and host-tested in `wkn50fe_test`. Publishing either name would let NT-form images that import it load and fault because the First Edition table has no MDL translation. Question 1051, option (b), keeps both imports refused (design record 0044, section 3.3.2).

One WSL host run of `wkn50fe_test` passed 492 checks, including removal deferral,
allocation failure, PnP forwarding and restart.

The checks cover the scatter-gather status and absence of allocations, the lock
layout and IRQL, the secondary refusal, and the removal request, dispatch
forwarding and cleanup. `wkn51vxd_test` passed 32,195 checks, including the four
published rows, their detectors and the absence of the two refused names.

A static rebind against the updated catalogs left 25 of 79 vendor images and
84 of 132 XP inbox images able to resolve on First Edition. With the optional
WDM supplement the counts were 34 and 88. Both sets of counts match the v1.3
baseline. All four Rtenic images examined fail to resolve
`NdisMInitializeScatterGatherDma`, and `rtux86xp.sys` fails to resolve
`NdisMRemoveMiniport` even with the WDM supplement. This check reads import
tables only.

## Interlocked return values on legacy hosts

The source audit used `git grep -in -E 'interlocked(increment|decrement|exchangeadd)' -- src ':!src/wpa/upstream' ':!src/wpa/port/ddk' ':!src/qa/evidence'`. It includes the NDIS names, lower-case implementations, and the separate x86 `Exfi386InterlockedDecrementLong` sign-result API. OK means a discarded result or a zero or sign test. VALUE USE means the caller needs the numeric result. Rows marked No call account for definitions, bindings and other textual matches.

| Source and site | Classification | Result and binding |
|---|---|---|
| `kernel/stream.c`, `devRef` and the `IrqWork` updates (three calls) | OK | Discarded. |
| `kernel/stream.c`, decrements of `d->Refs`, `r->Refs` and `r->IrpRefs` in the last-reference checks | OK | Zero versus nonzero. |
| `kernel/stream.c`, three `Active` updates and three `PowerActive` updates | OK | Discarded. |
| `kernel/stream.c`, two `OpenFilters` updates, two `DmaActive` updates and the other two `IrpRefs` decrements | OK | Discarded. |
| `qa/strlock_w32.c`, `checks`, `failures` and `started` | OK | All three Win32 increments discard the result. |
| `wpa/prog/wkwpasvc.c`, listener readiness | Former VALUE USE | The earlier fix replaced `readyCount` with per-listener `ready` flags checked under the service's critical section. The name remains in a comment. `qa/wpaprog_alter.py` restores the old use in a temporary copy and `qa/wpaprog_service_test.c` supplies a sign-only fake. |
| `ndis/wkn51.c`, `routeSendComplete` and `send` | Former VALUE USE (two sites) | `WKN51R.SYS` was linked against the Windows 2000 DDK's `ndis.lib` by `group_ndis51vxd` in `installer/build_msvc.py`. On 9x those imports came from native NDIS. Each trace now reserves one of its own 24 slots under `lock` and emits the message after releasing it. |
| `ndis/wkn51.c`, `partialId` | Former VALUE USE | The same native import supplied the counter for the 9x library and route, and for the Windows 2000 stub. The initialized image lock now protects the sequence. The old count feeds `Wk51PartialCancelId`, keeping the byte sequence 1 through 255. This replaces the increment mechanism described in design record 0044. The call is permitted through DISPATCH_LEVEL. [Microsoft NdisGeneratePartialCancelId reference](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ndis/nf-ndis-ndisgeneratepartialcancelid). |
| `qa/wkwltest/wkwlcancel.h`, `probeSendDone` | Former VALUE USE | The native 5.1 fixture includes this callback. `group_wkwltest` disables it in the WKNDIS-hosted build with `WKWLTEST_NOPROBE`. `recordProbeCompletion` in `wkwlprobeio.h` now checks and updates each packet's count under `probe.Lock`. It saves the first status and signals once after releasing the lock. |
| `qa/stream_mini.c`, `enter` | VALUE USE, exact provider | The synchronized WKSTRM, WKSTRML and WKSTRMD allowlists name `ntoskrnl.exe!InterlockedIncrement`. On NT 3.x, `host/hload.c` treats `ntoskrnl.exe` as virtual when linking these hosted WDM images. `WhResolveImport` in `host/hexport.c` selects `WhExactInterlocked` before looking up the real kernel. `host/hkernel.c` binds it to `WK_ADD_FETCH`, which returns the new count (`kernel/wkcc.h`). On Windows 95, `kernel/vxd_loader.c` treats `ntoskrnl.exe` as supplied. `WkLoaderLookup` returns `kernelExports`' `interlockedIncrement`, which calls `interlockedAdd` with `returnOld` false. The `!= 1` test detects overlapping callbacks on either host. The unsynchronized build bypasses it. |
| `qa/stream_mini.c`, `leave` | OK | The decrement result is discarded. |
| `qa/wwxpdsp.c`, `DriverEntry` | OK (two calls), VALUE USE (one call) | The two `Exfi386InterlockedDecrementLong` calls test `ResultZero` and `ResultNegative`. The ExchangeAdd check tests the old value and the updated addend. The NT 3.x host resolves the ExchangeAdd import through `WhKernelFallback` to `WK_FETCH_ADD` (`host/hexport.c`, `host/hkernel.c`). The Windows 95 loader supplies `interlockedExchangeAdd`, which passes `returnOld` true (`kernel/vxd_loader.c`). The WDM 1.20 supplement's `W120_InterlockedExchangeAdd` also returns the old value from its compare-exchange loop (`kernel/wkw120.c`). |
| `qa/vmm_sched_test.c`, `decrement` | OK | The indirect calls test the separate x86 sign and zero encodings supplied by `WkVxdXpDpcLookup` and `WkCcDecrementResult`. |
| `qa/wkw120_test.c`, `dispatcherStep6` | VALUE USE, host test | Two calls through `add` test exact old values and wrapping on the local WDM 1.20 implementation. |
| `qa/wkndis_test.c`, `v` | VALUE USE, host test | One increment and three decrements check exact new values returned by `ndis/wkndis.c`'s own `atomicAdd`. This does not call a native NDIS provider. |
| `host/hexport.c`, `host/hkernel.c`, `host/hkernel2.c`, `kernel/vxd_loader.c`, `kernel/vxd_sched.c`, `kernel/wkw120.c` | No call | Provider implementations, lookup, export entries and the NT 3.x return-value comment. The `Exfi386` implementations produce the x86 sign-result encoding. |
| `ndis/wkndis.c`, `ndis/wkndis.def`, `ndis/wkn51sys.c` | No call | Exact WKNDIS implementations and exports, and generated native NDIS import declarations and addresses for the Windows 2000 stub's import forwarding. |
| `qa/stream_kern.c`, `qa/wkndis_kern.c`, the associated host `ntddk.h` files, `qa/wkn51_test.c`, `qa/wkn51lib_test.c`, `qa/wkwltest/wkwlprobeio_test.c`, `qa/wpaprog_service_test.c` | No call | Host fake definitions and declarations. The last four test sources provide sign-only increments for the altered copies. |
| `qa/stream_kern_alter.py`, `qa/wkn51vxd_alter.py`, `qa/wpaprog_alter.py` | No call in shipped code | Source strings for temporary altered copies. The WKN51 and WPA strings deliberately reintroduce numeric return-value uses. |
| `installer/wkw120list.py`, `kernel/wkw120.common`, `qa/native_kinds.csv`, `qa/wdm110*_names.h`, `qa/wdm110*_ntoskrnl.def`, `qa/wdxp_step6_manifest.py` | No call | API inventories, import declarations or manifest checks. |

On a Linux host, `wkn51_test` passed 694 checks and `wkn51route_test`
passed 1103. The route test exercised each trace independently beyond
24 calls. `wkn51lib_test` and `wkn51lib_safe_test` passed 342 and 344
checks, including the partial ID wrap from 255 to 1. `wkwlprobeio_test`
passed 54 checks, including duplicate completion preserving the first
status and a single signal. `python3 -B qa/wkn51vxd_alter.py` rejected
all its altered copies, including the four that restored numeric uses of
the sign-only result. `python3 -B qa/wpaprog_alter.py` also rejected the
restored listener count.

Focused MSVC 6.0 builds used the Windows 2000 DDK. `check-imports.py`
passed for WKN51L, WKN51M, WKN51R, WKN51, WKN51U, WKN51.VXD, WKN50F
and the native 5.1 WKWLTEST fixture. The three 9x NDIS SYS images and
the fixture dropped their `NdisInterlockedIncrement` imports. The
Windows 2000 stubs still take the native addresses for their forwarding
tables. No guest readings were run for this audit.

## First Edition packet-buffer access

The legacy and Me library host tests use native query and chain answers
that differ from the fake MDL fields. They check first-buffer and packet
lengths, offsets at and beyond the source and destination lengths, a
maximum unsigned count, zero-length buffers, and destination canaries.
The safe-mapper test also checks partial completion on mapping failure.
The legacy build passed 351 checks and the safe build passed 353, each
with zero failures. The First Edition control and 9x loader suites
passed 215 and 26,804 checks. The Windows 2000 stub, 9x route, WDF stub,
NDIS 5.1 pure helper and WKWLTEST host suites also passed.
`wkn51vxd_alter.py` rejected all 19 library altered copies, including
restored MDL length and link reads, MDL-based offset checks and total
length wraparound. Its other altered copies and catalog checks passed.

MSVC 6.0 built `ndis51vxd`, `wkwltest51`, `wkwltestfe`,
`wkwltest51host` and `ndis`. Import checks passed for the 9x NDIS
layer, the three Windows 2000 stubs and the three fixture images.
Both native fixture images passed against First Edition's combined
native NDIS and WKN50F export catalogs. The Windows 2000 DDK's
`ndis.h` supplies `NdisGetNextBuffer` as a macro. Chain traversal
therefore adds no import, and First Edition already supplies
`NdisQueryBuffer`.

With WKN50F loaded, the 5.1 fixture looks up both safe packet routines
on each of the first four sends per adapter. It logs the packet total
from `NdisQueryPacket` and the first-buffer length and total from the
supplement. It checks the copied count and bytes against the source
chain and logs `copy ok` or `copy BAD`. The destination uses a native
one-packet pool and a 2048-byte buffer. The guest reading is pending.


## 29. Unload-handler registration on the Windows 98 NDIS path

The single QEMU reading and retail import and unload-path evidence are
in `ndis-51-catalogs.md`, section 7. The generated First and Second
Edition tables include `NdisMRegisterUnloadHandler` with eight stdcall
argument bytes. `WKD00027.SYS` imports only that name. The 26 prior
detectors retain their numbers. Me's native export takes precedence.

On a Windows host, MinGW-w64 GCC built the affected C tests using the
source lists and warning flags in `src/mk/ndis.mk`. The `wkn51`,
`wkn51route`, `wkn51wdf`, `wkn50fe`, `wkn51lib`, `wkn51lib_safe`, and
`wkn51vxd` tests passed with 696, 1105, 702, 215, 361, 363, and 27219
checks respectively. The native library tests cover per-wrapper
retention, replacement, allocation failure, and explicit clearing.
The VxD test checks publication on First and Second Edition and
omission when native Me supplies the name. The native
`wkn51vxd_alter.py` run caught all altered copies, including two
unload-registration changes and an incorrect stdcall width. The
import reader found
all 26 NDIS imports of `AX88179.SYS` covered by the native plus
generated names on each system. A guest reading with the updated
provider is owed.

## WKN51 timer routing in QEMU

Build commit `7c907b8b6`. Each job ran the adopted timer probe once in
deserialized mode (D) and once in serialized mode (S). The checks covered
one-shot and periodic delivery, cancellation, the ordinary timer path,
and callback context, including the context passed to `NdisSetTimerEx`.

| Job | Guest | Machine | Exit | Verdict | `checks.txt` SHA-256 |
| --- | --- | --- | --- | --- | --- |
| `wwapprox3-wkn51t-2000-3` | Windows 2000 SP4 | Box 3 | 0 | PASS, D and S, `failures=0` | `aca59608bf0c912dc8dd6821d4489ca0f03d6edc53c224f5e6212884a0d436a7` |
| `wwapprox3-wkn51t-me-3` | Windows Me | Box 3 | 0 | PASS, D and S, `failures=0` | `23cb4bc7e14a0745d9bb2bfc0b8900ce17b656f990ff2dfdadabd4e03db3fe49` |
| `wwapprox3-wkn51t-98se-6` | Windows 98 SE | Box 3 | 0 | PASS, D and S, `failures=0` | `abde508057df6f8df4c369a203bb1232c71a479553e902d67956a275c61b64c0` |

**Not read:** a multiprocessor guest, so the serialized mode's order
against the miniport's other handlers rests on the system's own timer
and is not shown here; Windows 98 first edition; a vendor's miniport;
the path taken when a timer's record cannot be allocated. The probe is
kept outside the repository.

## First and Second Edition binding supplement

Record 0044 sections 3.2.1 and 3.3.2. The static reading compared the PE
name and ordinal arrays registered by `NDIS.VXD` with the shipped-name
catalogs. The First Edition array lacks all nine supplement names. The
Second Edition array lacks the four common names and has all five of
the First Edition-only names. Me has all nine. The x86 entry points
show a base-16 counted conversion on Me, a single status write for the
filter and single return instructions for association and
re-enumeration on Second Edition. The legacy full-MAC services occupy
VxD slots 33h through 36h and have no corresponding PE names.

| `NDIS.VXD` image read | SHA-256 |
| --- | --- |
| Windows 98 First Edition | `01167350e00b94834137b9f3ca9782603516aa8b912b6f637f5dc9d23a5f9bd6` |
| Windows 98 Second Edition | `71c52bc6aedd76aed7b6e3d87b413689c3c711a1d896da9fa36435ba1363ff94` |
| Windows Me | `9e0f9ada90bdc93985858d14a451ab706584ffc4e6f49ba69f48c00c7a332db2` |

`make -C src check-wkn51-bindings` passed on Ubuntu under WSL. The
First Edition library, both shared library builds, the VxD publication
model, the Windows 2000 stub and the routed stub ran as host tests.
The checks exercised the counted conversion, refusal and no-op
results, output canaries, native priority, detector failure, ordinal
assignment and routed lookup. The receive check covered native-form
resolution and NT-form MDL refusal. The generator and companion tests
checked detector slots 70 through 78, preserved the Windows 2000
native table and reproduced the INF Converter catalog. The installer
stand-in list matched the generated detector files.
The focused VxD mutation check caught a fallback overriding a name
found by native lookup. The detector-free regression also passed.

The First and Second Edition cancellation shim returns
`NDIS_STATUS_SUCCESS` (0), as native Me does, with the arguments
untouched and no allocation. The 9x configuration path normally does
not deliver a late `MiniportInitialize`. If one arrives for that
instance, the driver may see an initialization it believed cancelled.

WKX5H covers import binding and call-site ABI and status. Guest readings
are still owed for the x86 call sites, paired First and Second Edition IM
bind and teardown including cancellation before initialization, legacy
receive beyond lookahead, and callers' failure cleanup.

## 30. The FDDI filter library on Me

Design record 0044, section 3.3.4. Host readings only; nothing ran in a
guest. Targeted WSL builds of the make targets, then the whole
`make check` (NSIS tests skipped):

```
ndisfddi_test: 96 checks, 0 failures
ndisfddi_test: 110 checks, 0 failures        (build/ndisfddi32_test, -m32)
wkn51lib_test: wkn51 library (legacy mapper): 360 checks, 0 failures
wkn51lib_safe_test: wkn51 library (safe mapper): 368 checks, 0 failures
wkn51route_test: wkn51_test: 7491 checks, 0 failures
wkn51route_diag_test: 110 checks, 0 failures
wkn51vxd_test: wkn51vxd: 41272 checks, 0 failures
infconv_test: INF converter: 1188 checks, 0 failures
```

`ndisfddi_test` reads the library over a counting allocator: creation and
its allocation failure; opens noted, refused and deleted; the combined
filter and the filter change action (`ALL_LOCAL` alone calls nothing, a
refusal restores, pending is kept); address lists sorted, duplicates
dropped, the union, the maximum, an unchanged union calling nothing, the
address change action's counts and lists, a refusal and an allocation
failure; the queries' byte sizes; loopback by class; indications by class
(directed to the adapter and not, broadcast, a listed and an unlisted
group, SMT, a runt header and an empty packet, the runt to `PROMISCUOUS`
and `ALL_LOCAL` bindings), receive-complete once per binding that
received, and a binding closed during its own indication: the delete
answers `NDIS_STATUS_CLOSING_INDICATING` and the binding is closed at
the indication's end with the close action; every block given back. The
32-bit build also checks the offsets `ffilter.h`'s macros read and the
open block's byte offsets 24h, 4Ch and 50h.

`wkn51vxd_test` checks the 18 rows: detectors 80 to 97 in name order,
none in the First Edition table, `WKN51_DETECTOR_COUNT` 97.
`wkn51vxd_alter.py` holds the export definition to the Windows 2000
DDK's widths (the two Dpr names also to the XP library's) and catches a
changed width and a dropped row.

**Owed:** a Me guest reading of an image that imports the names through
`WKN51M.SYS` and through `WKN51R.SYS`; a Second Edition reading showing
the native names kept.
