# The supplicant's door: host tests and altered copies

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was run for design record 0036, section 3.3 and section 7, step 1 (roadmap task 6.9; questions 384 and 386 to 391, 486 to 488 and 491), on the build host only. Not read in a guest: the door's readings are R8 and R4 of that record, task 6.9-R.

## 1. What is tested

- **The pure part** (`src/ndis/wknwpa.c`, shared by the three doors), by `src/qa/wknwpa_test.c`: each OID of section 3.5's two lists passed in its own direction and refused in the other; `OID_802_3_MULTICAST_LIST`, `OID_802_11_TEST`, the packet filter, the look-ahead, the permanent address, a Native 802.11 OID and `OID_802_11_RELOAD_DEFAULTS` refused; the 802.11 answer of an adapter from `OID_802_11_BSSID` and `OID_802_11_SSID` (yes, no, unknown); the EAPOL checks of a frame received and of one sent (its type, its length of 14 to 1514 bytes, its source the adapter's current address); the send fence: a set held behind an earlier send until it settles, a send after the set not holding it, sends settled out of order, a failed send spoiling the epoch's sets but not its queries or frames, requests kept in order behind a held one, the limit of 16 open sends; a new epoch failing what is held, its first request waiting for the old epoch's given requests, old completions counting for nothing, the epoch number never 0; the admission over a reset, a failed reset (closed until a new binding, told by its end's 4-byte failure status as a protocol is), a withdrawal and a return; a withdrawal and a return between two waits both told (the withdrawal's transition latched apart from the withdrawn state); losses before the queue counted; the latched state given before the queue, a reset begun and ended between two waits still told, the state kept over a new epoch and the queue not; the queue of 32 and its overflow: frames evicting the oldest frame, statuses alone, a frame and a status arriving at a queue of statuses alone, a status arriving at a full mixed queue; a status buffer cut at 512 bytes and marked; the ring wrapping; an ended session.
- **The door in `WKNDIS.SYS`** (`src/ndis/wkndwpa.c` and its calls in `src/ndis/wkndis.c`), by ten scenarios added to `src/qa/wkndis_test.c`, the host built over its test kernel (`src/qa/wkndis_kern.c`, which gains file objects, controls, a cancel spin lock and `SeSinglePrivilegeCheck`), the fake miniport answering the 802.11 OIDs:
  - `door-basic`: `\Device\WkNdisWpa` and its link `\DosDevices\WKNWPA`; `List` with no adapter and with one (its number, permanent and current address, description, 802.11 yes, a full list still counting the adapter); `Open` refused with no adapter and on an adapter that has a session; `Attach` with a token that is not one; a query passed and its answer; a key read, the multicast list and the packet filter refused before the miniport (its request count unchanged); a control of another epoch, or on the event handle, refused; a set passed; frames sent with their sequence numbers; a frame not EAPOL, one from another address and one longer than its input refused; a received EAPOL frame given to the session and the translator, another type to the translator alone; the media's connect latched, a media-specific status queued, both given to the translator too; a buffer too short for a control's structure failing the call; the session ended by its handles and the adapter free for a new one; nothing left over.
  - `door-fence`: message 4 pending in the miniport, the key set behind it not given (the miniport's log shows no key) while a later frame goes; the key given after the frame completes (log "FFK"); a frame failing, the key sets behind and after it answered "an earlier frame failed" and never given, a query still passed; a held set answered "epoch ended" by a new epoch; the old epoch's frame failing late leaving the new one unspoiled; a send of an ended epoch refused; a set held when the session ends answered "ended", the frame in the miniport completing into the host's own record.
  - `door-late-set`: a key set pending in the miniport when the session ends, answered "ended" once the miniport completes it; one pending when its epoch ends, answered "epoch ended" with the miniport's status, the new epoch's set answered after it.
  - `door-wait`: a `Wait` with nothing answered "none" after its second of virtual time; one completed by a frame that comes while it waits; a second `Wait` meanwhile answered "none" at once; one cancelled; an output too short for an event and a frame failing the call; one ended by the control handle's cleanup and one by its own handle's.
  - `door-race`: 40 frames indicated by another processor at random intervals while the event handle waits, each told in order or counted lost.
  - `door-privilege`: a user-mode open without `SeTcbPrivilege` refused, a kernel-mode one taken.
  - `door-return`: a frame pending and a key set held behind it when the adapter is removed (orderly or by surprise, by seed), the miniport failing the frame during the removal; the key set refused; the session told of the withdrawal, its controls answered "withdrawn"; a second adapter of another address not given to it; the adapter of the same address given back, told, and a new epoch's query, frame and key set passing on it.
  - `door-reset`: a reset asked by the hang check with a frame pending and a key set behind it: the frame abandoned, the key set refused, the reset's start and end told; the abandoned frame's late completion ignored; a new epoch's key set passing.
  - `door-not-wireless`: an adapter answering `OID_802_11_BSSID` with `NDIS_STATUS_NOT_SUPPORTED` listed as no 802.11 adapter.
  - `door-recover`: the current address not answered at first (resources), an `Open` then failing and the next one asking again and opening; an EAPOL frame indicated when the host has no pool for it, counted lost with the association taken as lost; a status indicated when the host has no pool for it, given to the session all the same (every status goes to the door from the indication itself, in the order indicated); a connect queued for the translator, then a disconnect with no pool, leaving the session disconnected; a key set queued in the host behind another pending in the miniport when the epoch ends, answered "epoch ended" at once, the pending one when the miniport completes it, a set of the new epoch passing after.
- **`SeSinglePrivilegeCheck` of `WINWDM.386`** (`src/kernel/wdmext.c`, for Windows 95, which has no rights; NT 3.1, 3.5, 3.51 and 4.0 export their own, their `NTOSKRNL.EXE` export tables read, SHA-256 `3a73765d37b3254ae711a9043cdcd03ba1d22a3ca6b12737775224dbc99a305f`, `53fbab64fc65db823540bb6987ffeac0b869b09744739c94eb5cdd1ecf3eea58`, `16a0f9e28f3e8fba93ff5383cb477667a0dc11b5726ca36805c5545836f20fe1` and `50732823246e25e6165cc309aeb6291b062e3c7f2c5cffeb6ee7c21d3b5869af`), by `src/qa/wdmext_test.c`: the name exported once, answering yes from user and kernel mode.

## 2. Results

Under WSL 2 (`gcc` 15.2.0), in the branch's `src`, each with `-Wall -Wextra -Werror`:

| Run | Result |
|---|---|
| `qa/wknwpa_test.c` with `ndis/wknwpa.c` | `wknwpa: 383 checks, 0 failures` |
| `qa/wkndis_test.c` with the host, the door and its test kernel, 24 seeds | `PASS: wkndis_test: 983 scenario runs, 0 scenarios failing` (the 48 scenarios before the door's among them, unchanged) |
| `qa/wdmext_test.c` | `wdmext_test: all passed` |
| `qa/wknwpap_test.c` with `WKNWPAP.SYS`'s sources, 24 seeds (section 5) | `PASS: wknwpap_test: 32 scenario runs, 0 scenarios failing` (each scenario at its fixed 4 seeds) |
| `installer/build_msvc.py ndis` (MSVC 6.0, the Windows 2000 and NT 4.0 DDKs) | `build_msvc: ndis done`, exit 0: `WKNDIS.SYS` with the door, its translators unchanged, and `WKNWPAP.SYS`; built again after the review fixes, exit 0 |
| `scripts/check-imports.py` over the NDIS images | `check-imports: 4 images, 0 failed`, `WKNDIS.SYS` 55 imports; `WKNWPAP.SYS` 38 imports after the review fixes (the Wait's due time on the tick count, `KeTickCount` and `KeQueryTimeIncrement`; `IoDeleteSymbolicLink` for a registration that fails), 0 failed |
| `make check` (WSL) | exit 0, `wknwpa: 375 checks`, `wkndis_test: 982 scenario runs, 0 scenarios failing` among its lines before the review fixes; exit 0 again after them, `wknwpa: 383 checks, 0 failures`, `wkndis_test: 983 scenario runs, 0 scenarios failing` |

## 3. The altered copies

`src/qa/wpa_door_alter.py` (`make wpa-door-alter`) changes one rule of `src/ndis/wknwpa.c`, `wkndwpa.c` or `wkndis.c` in a copy of `src/ndis` outside the tree, builds both tests against it and runs `wknwpa_test` and each door scenario with 4 seeds; the unaltered files first, which pass. `wpa_door_alter: 22 altered copies, 22 caught, 0 survived` (the last five, of `WKNWPAP.SYS`, run against `wknwpap_test` too; section 5):

| Altered | Caught by |
|---|---|
| a key set never held behind an earlier send | `wknwpa_test`, `door-fence`, `door-return`, `door-reset` |
| the new epoch's first request not held for the old epoch's | `wknwpa_test` |
| a failed send no longer spoiling its epoch | `wknwpa_test`, `door-fence`, `door-reset` |
| `OID_802_11_ADD_KEY` passed as a query too | `wknwpa_test`, `door-basic` |
| `OID_802_3_MULTICAST_LIST` passed | `wknwpa_test`, `door-basic` |
| a full queue dropping the arriving frame instead of the oldest | `wknwpa_test` |
| a reset's start not latched | `wknwpa_test`, `door-reset` |
| a send of an ended epoch taken | `wknwpa_test`, `door-fence` |
| a withdrawn adapter's controls admitted | `wknwpa_test` |
| an answer of an ended epoch given as current | `door-late-set` (it survived the first run, before that scenario's second half, the epoch ended under a pending key set, was written) |
| the open's privilege check left out | `door-privilege` |
| an adapter of the session's address not given back to it | `door-return` |
| a pending `Wait` without its cancel routine | `door-wait` |
| the host never telling the door that a send ended | `door-basic`, `door-fence`, `door-return` |
| the indication giving the door no status | `door-basic` |
| the host's reset's start not told to the door | `door-reset` |
| the door not told of a withdrawal | `door-return` |

## 4. Not run

A firing of the Wait's timer for an earlier Wait of the same slot, and a cancel racing a Wait whose IRP has the same address as an earlier one, are guarded by the Wait's serial and due time but have no deterministic scenario; nor has a protocol binding's reset begun or failed before the door is told of the binding (a session opened or given back on it takes the binding's admission); every guest reading (R4, R6, R8).

## 5. WKNWPAP.SYS

The protocol door's own host test, `src/qa/wknwpap_test.c`, builds `src/ndis/wknwpap.c` with `src/ndis/wkndwpa.c` and `src/ndis/wknwpa.c` under `-DWKN_DOOR_PROTOCOL`, over the test kernel (`src/qa/wkndis_kern.c`) and a model of the system's NDIS, with the stand-in `src/qa/wknwpap_host/ndis.h`. The model keeps the characteristics `NdisRegisterProtocol` was given, opens and closes a binding to one 802.11 adapter, and answers `NdisRequest` and `NdisSend` at once, pending for the test to complete, or completing inside the call on the same processor as a deserialized miniport may; the packet and buffer pools, `NdisChainBufferAtFront` and `NdisSetPacketFlags` are the DDK's forms. Its scenarios:

- `bind`: `DriverEntry`; `BindAdapterHandler` for an 802.11 adapter opened on 802.3, pending and completed from another processor: the permanent address read, the look-ahead (512) and the packet filter (directed) set, the door's `List` showing the adapter; an adapter answering `OID_802_11_BSSID` and `OID_802_11_SSID` with `NDIS_STATUS_NOT_SUPPORTED` not bound, its open closed; an open that fails not bound.
- `controls`: a session (`Open`, `Attach`); a query passed and its answer; a refused OID never reaching the model; a set; an EAPOL frame sent with `NDIS_FLAGS_DONT_LOOPBACK`; a frame received whole in the look-ahead through `ReceiveHandler` given to the `Wait`; a frame of another type and one not whole in the look-ahead not taken (`NDIS_STATUS_NOT_ACCEPTED`).
- `inside-call`: the model completes a send and a request inside `NdisSend` and `NdisRequest` on the same processor, with no deadlock and each answered once.
- `fence`: a frame pending in the model, a key set (`OID_802_11_ADD_KEY`) held until the frame completes and then given; a frame failing, the key set answered `WKN_WPA_EARLIER_FAILED` and never reaching the model.
- `reset`: `StatusHandler(RESET_START)` then a control answered `WKN_WPA_RESETTING`; `StatusHandler(RESET_END)` with no buffer reopening admission; a `RESET_END` carrying a 4-byte failure keeping it closed (`WKN_WPA_RESETTING`) until an unbinding and a new binding of the same address, told to the session (`Wait` shows `WITHDRAWN`, then `RETURNED`).
- `unbind`: a request and a frame pending in the model when `UnbindAdapterHandler` runs from another processor; the unbinding waits for the model to complete them, then closes; the session told of the withdrawal; nothing left over.
- `late-completion`: a key set pending in the model when the control handle is cleaned up, answered `WKN_WPA_ENDED` once the model completes it.
- `request-order`: two requests queued, given to the miniport one at a time, as the system's NDIS orders one binding's requests.

The protocol door's altered copies are the last five of `src/qa/wpa_door_alter.py`'s list: a send not marked `NDIS_FLAGS_DONT_LOOPBACK`, the unbinding not waiting for its operations, a failed reset's end treated as a good one, the EAPOL type check dropped in the receive handler, and the DPC giving two requests at once.
