# The NT translators: host tests, altered copies and the images

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was run for design record 0030's NT translators (roadmap task 6.4; record 0030, sections 3.7 and 3.7a): `WKNDIS3.SYS`, the NDIS 3.0 miniport for NT 3.50 to 4.0 (`src/ndis/wkn3mini.c`), and `WKNDIS31.SYS`, the NDIS 3.0 MAC for NT 3.1 (`src/ndis/wkn31mac.c`), over their shared part (`src/ndis/wkntr.c`) and the NT parts both use (`src/ndis/wkntrnt.c`). Host only: no guest was run, and nothing of either translator has run on a system. What a guest is to read is record 0030, section 5, in task 6.7's round.

## 1. The shared part and the image copy

`src/qa/wkntr_test.c` builds `src/ndis/wkntr.c`, `src/ndis/wknimage.c` and `src/ndis/ndispure.c` for the build host (GCC, `-Wall -Wextra -Werror`) with a fake host, which keeps the promises of the host interface (`src/ndis/wkndisif.h`: a request or send answered pending with its completion to follow, or a final status; `Withdrawn` after every completion, `Returned` only after it), and a fake system, which records what the translator gives the system's NDIS. Every call into the host and every routine of the system but the lock is checked to come with the instance's lock released, and the lock never to be taken twice; the fake host checks that no request is given it with the buffer of a request it still holds, and refuses a call on a handle that is no longer its adapter's with `NDIS_STATUS_ADAPTER_REMOVED`, as the host does. A sleep of the fake system runs the translator's timer routine (`WkTrDrain`), as the system's timer would run meanwhile; the scenarios call it themselves where the system's timer would fire. What the translator gives the system is logged in order (frames, the end of a run of frames, statuses). One process runs every scenario once; one scenario (stop-race) runs two threads, the instance's lock being a real mutex held per thread and the scenario's steps events under a mutex of their own; elsewhere there are no threads, and the orders a scenario needs (a completion inside the host's own call, a `Withdrawn` and a `Returned` inside the claim, a request or a reset overtaken by a withdrawal) are made by the fake host.

| Scenario | What it checks |
|---|---|
| start-wait | no host for three tries, then no adapter for two claims, then a claim: one wait of 250 ms between tries, and one of 10 ms for the fifth query, which the issuer leaves to the timer; the instance, number and exact flag passed to the claim; the five queries of the start asked, their answers given back by the queries |
| start-pending | the start's queries answered later by the host, during the start's wait; a disconnected adapter's media state kept; a current address the adapter does not answer taken from the permanent one |
| start-timeout | no host within the wait: the claim never tried, nothing released; a host but no adapter: the instance released at the host and the host let go; no send reaches the host |
| queries | every OID of the supported list answered with success; for each nonempty answer, a buffer one byte short refused with `NDIS_STATUS_INVALID_LENGTH` and a length needed above 0; an OID not supported refused; the driver version in two bytes; no query reaches the host |
| sets | the packet filter, the look-ahead and a multicast list kept, passed to the host with the bytes given and answered at once; a filter bit not supported, a look-ahead over 1500, a list of 33 addresses, a length not a multiple of six and an OID not settable each refused and not passed |
| slots | twelve of the instance's requests out at the host: a thirteenth set answered and kept but not passed; given, with its value, as soon as one request comes back; a second completion naming a request already completed taken as nothing |
| send-limit | sixteen sends at the host: the seventeenth and eighteenth refused with `NDIS_STATUS_RESOURCES` and not given; one completion: room told once; a frame given whole from two pieces; the counts of frames sent and failed |
| send-final | a send the host refuses (failure, or no pool) answered with failure and never left refused; one it takes at once counted sent; completions inside the host's own call, twenty sends in a row, each answered with success |
| receives | frames received before the system takes indications kept and given after, in order, with one end of the run (the whole order checked on the log); a transfer during an indication copying from offset 2 past the header, none after it; frames shorter than a header or longer than 1514 bytes counted as errors; a full ring dropping three frames, counted; a drain entered again from within an indication giving each frame once |
| status-by-version | on NDIS 3.0 the reset's start passed, the media changes kept for the query but not passed, another status not passed; on NDIS 4.0 the media changes passed, once per change, in the order they came with a frame received between them and the end of its run (the log) |
| withdraw-return | `Withdrawn`: media disconnected told (NDIS 4.0), sends failed, a set kept, a frame received after it not given; `Returned`: the multicast list, look-ahead and the packet filter last set given to the new handle in that order, then the claim's five queries asked again; media connected told; sends on the new handle; a `Returned` with no `Withdrawn` before it ignored; on NDIS 3.0 nothing told and nothing replayed that was never set |
| withdraw-refused | the system refused for room when the adapter is withdrawn: room told, so that the system's next send is answered with failure |
| withdraw-during-claim | a `Withdrawn` delivered inside the claim: no address came, the claim let go and made again, the adapter's address answered and sends taken; a `Withdrawn` and a `Returned` both inside the claim: the returned handle stands, sends go to it, no call on the claim's own handle |
| slot-race | a set whose request is overtaken, between its slot's reservation and its call into the host, by a `Withdrawn` and a `Returned`: the set refused on the old handle, the replay's three requests and the five queries each in a slot of its own, no buffer the host holds given again by the sets that follow |
| replay-race | a packet filter set by the system while the return's replay is giving the adapter the old filter: the filter given twice, the new one last, and kept |
| done-inside | each set's `RequestDone` delivered before the host's `Request` returns: 36 sets in a row all given, each request free again once both are back |
| retry-forgets | the first claim's permanent address not answered and its current one answered, the second claim's the other way round: the claim let go and made again, the second claim's current address its permanent one, nothing of the first kept |
| refresh-pressure | an adapter given back whose host holds every request, its link speed changed, the system setting its multicast list twenty times meanwhile: all twelve requests of the instance's own out; as they come back, the return's five queries each given once, the new link speed kept, the list's last value the adapter's last |
| fresh-round | an adapter given back twice, the second time while the first return's round still has four queries to give, every request answered at once: the second claim's first requests its multicast list, look-ahead, packet filter, then its permanent address |
| stop-race | the halt (`WkTrStop`, on a second thread) while the timer's issuer (`WkTrDrain`, on a first) is held inside the host's `Request`, each step an event under a mutex with a bounded wait: the halt reaches its wait for the issuer with the instance not released and the halt not ended; once the issuer is let go, released once and ended; no call reaches the host after the release. An event that does not come in time (the issuer held only until the test lets it go), or a synchronization error, ends the whole test unsuccessfully at once, and a 30-second watchdog ends it if the scenario does not finish |
| fair-rounds | a multicast list set again inside each of its own requests, the host answering every request at once, an adapter given back: at most four requests given before the timer runs; within the first eight, the packet filter once, each of the five queries once and the list twice, once a round |
| delayed-set | a packet filter set overtaken inside its own request by a withdrawal, a return and a newer set: the filter given to the new adapter once, with the newer value |
| reset-race | a withdrawal while the reset's call into the host is being made, the host then refusing the old handle: the reset answered at once, and no end of it told |
| reset | a reset passed and answered pending; a second while it runs answered at once; its end told once with the host's status, a `ResetDone` not asked ignored; a `ResetDone` inside the host's own call; a reset already in the miniport answered with success; a reset asked when the adapter is withdrawn told done; a reset of a withdrawn instance answered at once |
| stop | the release: the instance released at the host and the host let go; nothing given after it, no send taken |
| image | an image made in memory: its size; its base found from addresses in its first, middle and last pages, an `MZ` not at a page start passed over; its relocations applied to a copy at another address (two `HIGHLOW` sites moved, an `ABSOLUTE` entry skipped, nothing else changed; a distance that wraps); another relocation type, a site past the image, a block longer than the directory and a copy shorter than the image each refused |

Run: `wkntr_test: 2120 checks, 0 failures` (most of them the fake host's check of each request's buffer), and in `make check` (below).

The scenarios slot-race, replay-race and reset-race, the second case of withdraw-during-claim and withdraw-return's refreshed queries came with the fixes of the races they name (record 0030, section 3.7a). The test as it then stood, run against the shared part before those fixes (built the same way outside the tree): `wkntr_test: 640 checks, 11 failures`, in slot-race (a buffer the host held given again, and too few requests), replay-race (the old filter given last), reset-race (the end of a reset answered at once told), withdraw-during-claim (5: the claim with no address kept, the claim's handle over the returned one) and withdraw-return (2: the queries not asked again). The scenarios done-inside, retry-forgets, refresh-pressure and delayed-set, and the second half of replay-race and the slots scenario's kept set given when a request comes back, came with the issuer of the settings and queries (record 0030, section 3.7a): against the shared part just before it, with the test as it then stood, `wkntr_test: 1739 checks, 10 failures`, in refresh-pressure (6: queries of the return dropped), slots (2), retry-forgets (1: the first claim's current address kept) and delayed-set (1: the older filter given last); done-inside passed there. The scenario fair-rounds, and refresh-pressure as it now stands (an earlier form of it delivered `Withdrawn` with requests still held by the host, which the interface does not allow, and was replaced), came with the rounds and the share of the issuer: against the shared part just before them, with the test as it now stands, `wkntr_test: 3436 checks, 9 failures`, in fair-rounds (8: the list given again and again before the filter and the queries) and start-wait (1: the wait for the fifth query, which that issuer gave at once). The scenarios fresh-round and stop-race came with each claim's own round and the issuer stopped before the release: against the shared part just before them, with the test as it now stands, the test failed in fresh-round (the second claim given the first claim's queries before its settings) and ended at stop-race with `FAIL stop-race: the halt never waited for the issuer` (the halt released the instance while the issuer was inside the host's `Request`).

## 2. Altered copies

Each copy changes one rule of `src/ndis/wkntr.c` or `src/ndis/wknimage.c` in a copy outside the tree, builds the tree's `qa/wkntr_test.c` against it with GCC under Linux, and runs it. All 31 caught (`31 of 31 altered copies caught`). A copy that fails stop-race ends the run there, so the scenarios after it are not run against that copy:

| Copy | Scenarios failing |
|---|---|
| the send limit never reached | send-limit, withdraw-refused |
| no notice of room after a refusal | send-limit |
| a host without pool leaves the send refused | send-final |
| the instance left bound at `Withdrawn` | fair-rounds, fresh-round, refresh-pressure, replay-race, slot-race, withdraw-during-claim, withdraw-refused, withdraw-return, and stop-race (the timer's issuer never reached the host), where the run ended |
| no replay of the multicast list at a return | fair-rounds, fresh-round, slot-race, withdraw-return |
| the filter given before the multicast list | fresh-round, withdraw-return |
| two issuers at once | delayed-set, fair-rounds |
| the host asked with the instance's lock held | the run (a hang: the fake system's lock is a mutex, taken again by the fake host's callback) |
| a request's buffer freed by its call while the host holds it | delayed-set, refresh-pressure, replay-race, sets, slot-race, slots, start-pending, withdraw-return |
| what is marked left when a request comes free | refresh-pressure, slots |
| the answers of a claim let go kept | retry-forgets |
| a setting made again holding the round back | fair-rounds |
| no share: one issuer gives everything | fair-rounds, start-wait, and stop-race (the timer's issuer never reached the host), where the run ended |
| the rest of a share never given | the run (a hang: the start's wait for its fifth query never ends) |
| the host let go while an issuer is giving | stop-race (the halt never waited for the issuer), where the run ended |
| the round kept across claims | fresh-round |
| statuses passed whatever the system's version | status-by-version, withdraw-return |
| frames given before the system takes them | receives |
| a drain entered again not held off | the run (a fault, signal 11) |
| a reset owned before the host answers pending | reset, reset-race |
| a reset asked not told done at `Withdrawn` | reset |
| the returned handle overwritten by the claim's | withdraw-during-claim |
| the instance bound only after the claim returns | withdraw-during-claim |
| a claim kept with no address | retry-forgets, withdraw-during-claim |
| a multicast list of more than 32 kept | sets |
| the transfer counted from the frame's start | receives |
| the current address left empty until it answers | retry-forgets, start-pending |
| a `Returned` taken while bound | withdraw-return |
| an `ABSOLUTE` relocation applied | image |
| a relocation past the image applied | image |
| the image found one page too high | image |

Left out: "an answer of an earlier claim kept" (a query's answer kept after a `Withdrawn` moved the claim on) is not run: the host gives every completion of a claim before its `Withdrawn` (`src/ndis/wkndisif.h`), so no scenario that keeps the interface's promises reaches it. "The requests' buffers all freed at `Withdrawn`" is left out too: with one issuer, the only request whose call can be in progress at a `Withdrawn` is the issuer's own, which it frees itself when its call returns, so the copy changes nothing a scenario keeping the interface's promises can see (it was caught by the earlier form of refresh-pressure, which did not keep them). An earlier copy, "a completion of a free slot taken", changed nothing a test could see and was replaced by the copies of the requests' buffers above; "the transfer counted from the frame's start" was missed while every byte of a test frame was the same, and is caught since the test's frames are made of differing bytes.

## 3. The images and their imports

Built on the Windows build host with the kits of design record 0028 (MSVC 6.0, the Windows 2000 DDK's headers, the NT 4.0 DDK's import libraries, NASM for the host's own helpers): `python -I -B src/installer/build_msvc.py --keep-going --out <a folder> ndis`, `build_msvc: ndis done`; every compile with no warning under `-W3 -WX`; the link of `WKNDIS31.SYS` gave one warning, `LNK4078: multiple ".data" sections found with different attributes (C0000080)`, from its `-merge:.bss=.data` (the attributes C0000080 are those of uninitialized data). The group builds `WKNDIS.SYS` as before and then, by `group_ndis_nt`, `WKNDIS3.SYS` (28,672 bytes, `SizeOfImage` 7000h) and `WKNDIS31.SYS` (32,768 bytes, `SizeOfImage` 8000h), each with a base relocation directory (212 and 256 bytes).

`scripts/check-imports.py` on both: `ok ...WKNDIS3.SYS: 28 imports, list wkndis3.sys.allow` and `ok ...WKNDIS31.SYS: 31 imports, list wkndis31.sys.allow`. Every `NDIS.SYS` name of `WKNDIS31.SYS` is in RLTKLAN 1.1's import list of its NT 3.1 MAC (`build/ndisnt31/ndis.def`), and every one of `WKNDIS3.SYS` but `NdisWriteErrorLogEntry` in that of its NT 3.50 to 4.0 miniport (`build/ndis3/ndis.def`); their `ntoskrnl.exe` names are in RLTKLAN's lists of the same builds (`build/ndisnt31/ntos.def`, `build/ndis3/ntos.def`) but `DbgPrint`. Whether the systems export the names the lists do not hold is not read (record 0030, section 7).

The image copy of `WKNDIS31.SYS` (record 0030, section 3.7a) was run on the build host against the built image, by a program outside the tree that loads the file at a page boundary (the image's file offsets equal its addresses, sections and file aligned at 1000h) and calls `src/ndis/wknimage.c`: the base found from addresses at 1234h and at the image's last byte; the relocations applied to a byte copy with the distance 12340000h given (`relocate 1`; the copy's real distance from the image is not that); every one of the image's 114 `HIGHLOW` sites, read independently of `wknimage.c`, moved by 12340000h, and 228 bytes changed, two per site. Single reading.

## 4. `make check`

`make check` (`src/Makefile`, under Linux, GCC for the host tests), exit 0: `wkntr_test: 2120 checks, 0 failures`, with the tree's other tests as they stand (`PASS: wkndis_test: 818 scenario runs, 0 scenarios failing`, `ndis_pure_test: 101 checks, 0 failures`, `rt_test: 67 checks, 0 failures`).

## 5. Not run

Any guest reading: on NT 3.50, 3.51 and 4.0 `WKNDIS3.SYS` loaded by the system's NDIS, claiming an adapter `WKNDIS.SYS` hosts and passing traffic; on NT 3.1 `WKNDIS31.SYS` running from its copy and doing the same (record 0030, section 5; task 6.7). The translators' INFs are not written (task 7.4), so neither can be installed by a system's network setup yet. The translators' fronts (`wkn3mini.c`, `wkn31mac.c`, `wkntrnt.c`) are compiled and linked only; no host test runs them.

## 6. A media change on a full ring, and the start without the timer (questions 286 and 287)

Record 0030, section 3.7a, after its independent review: a media connect or disconnect that finds the ring full is kept late and put into the ring at the first room (`mediaLocked` and `mediaLateLocked` in `src/ndis/wkntr.c`), and `WkTrStart` gives what the issuer left past its share itself while it waits for the claim's answers, instead of waiting for the translator's timer.

Scenarios added to `src/qa/wkntr_test.c`: start-no-timer (the fake system's sleep runs no timer; the start succeeds with the five queries given and no sleep; a minute of sleeps with no timer marks the run stuck and fails it), media-full-ring (sixteen frames, then a withdrawal: the disconnect given after the sixteen and once; the return's connect; the ring filled again with a status last, the disconnect given after it, then a connect). start-wait now reads five sleeps for the claim and none for the fifth query (`5 * 250` ms; before, `5 * 250 + 10`).

Run: `wkntr_test: 2172 checks, 0 failures`.

Altered copies of `src/ndis/wkntr.c`, each outside the tree, built with the tree's test (GCC, `-Wall -Wextra`) and run:

| Copy | Caught by |
|---|---|
| a media change on a full ring not kept late | media-full-ring (7 failures) |
| the late state never put into the ring | media-full-ring (7 failures) |
| the start waiting for the timer for what the issuer left | start-wait, start-no-timer (2 failures) |
| the rest of a share never given (the earlier copy of section 2, read again) | withdraw-return, and stop-race, where the run ended |

Not read: whether the systems' NDIS runs a serialized miniport's timer during its initialization; the start no longer rests on it.

## Registration without interrupt handlers

On NT 4.0 (an emulator reading of a guest, single), the network set-up's start of the network stopped the system with STOP 0xA in `NDIS.SYS` with `WKNDIS3.SYS` on the stack: `NDIS.SYS` runs `KeSynchronizeExecution` on the miniport block's interrupt object, which is NULL for a miniport that never called `NdisMRegisterInterrupt`, for each non-NULL disable and enable handler, because `wkn3mini.c` had registered all four interrupt handlers as no-ops. The four are now left NULL in `wkn3mini.c` and `wkn95.c` (record 0030, section 3.7); `wkn51.c` already wraps a handler only when the hosted miniport supplied it.

`src/qa/wkn3mini_test.c` builds `wkn3mini.c`'s `DriverEntry` for the build host over fakes of the system's NDIS names and fails when the characteristics it registers carry a disable, enable, handle-interrupt or ISR handler while no interrupt has been registered; against the code before the change it failed four checks. `wkn95_test`'s registration check holds the same for the Windows 95 build. That the system then runs on NT 4.0 is not read here.

## WKNDIS3 pended OIDs in QEMU

Build commit `7c907b8b6`. Each row is a single QEMU reading. The fixture
checked pended queries, a short query, a pended set, reset with an OID
outstanding, an induced late completion during reset, a recovery query,
and an idle reset. Query and set completions ran at DISPATCH_LEVEL. On all
three guests native NDIS aborted the outstanding request. WKNDIS3 issued
no late completion and the request buffer kept its canary. The fixture's
device reset returned `NDIS_STATUS_FAILURE`, including in the idle control.
The recovery query passed.

| Job | Guest | Machine | Exit | Verdict | `result.json` SHA-256 | Guest `NDIS.SYS` SHA-256 |
| --- | --- | --- | --- | --- | --- | --- |
| `wwapprox3-oidp-nt35-1` | NT 3.50, build 807 | Box 3 | 0 | PASS, 61/61 fixture checks | `fbc4f62a0ed51e96e9b0f135b827fffd8deb212671ad77bfc9238f14d333cb12` | `fa392210418f6a5977ea8117d49b4d6a0b4cfc7d4fcc436fca2e3defdd6a5543` |
| `wwapprox3-oidp-nt351-3` | NT 3.51, build 1057 | Box 2 | 0 | PASS, 61/61 fixture checks | `fbc4f62a0ed51e96e9b0f135b827fffd8deb212671ad77bfc9238f14d333cb12` | `948d3c6feee3f80b98da5b40a254f7047b044a0bcc9be23739a460d7cfc5ab1b` |
| `wwapprox3-oidp-nt4-4` | NT 4.0, build 1381 | Box 2 | 0 | PASS, 61/61 fixture checks | `fbc4f62a0ed51e96e9b0f135b827fffd8deb212671ad77bfc9238f14d333cb12` | `a3bed6918984d77df962b30ecd3dfc47ade5f1d26f1618381fed3c98b5562497` |

The three rows share one SHA-256 because the queue-level `result.json`
record has identical content for all three jobs, and the guest `NDIS.SYS`
SHA-256 identifies each guest.

**Not read:** real hardware (each reading is QEMU's `usb-net` behind
`qemu-xhci`); a reset that finds the host's answer back and not yet
delivered by the timer; an earlier request's answer arriving while a
later request is outstanding; a halt or a withdrawal with a forwarded
OID outstanding; traffic and a replug on these images; which step of the
fixture's device reset fails. The protocol and the hosted miniport of
the fixture are kept outside the repository.
