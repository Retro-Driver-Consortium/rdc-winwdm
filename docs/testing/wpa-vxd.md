# WKNWPA.VXD, the supplicant's door on Windows 98 and ME: host tests

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was run for `WKNWPA.VXD` (design record 0036, section 3.3, "The VxD transport" and "The protocol's contract"; questions 480 and 492; step 1b, its Windows 98 and ME half), and what was not. Host-only: nothing here was read in a guest. The guest reading is R6 (task 6.9-R).

## What it is

- `src/ndis/wknwpav.c` and `wknwpav.h`: an NDIS 3.1 protocol of the Windows 98 DDK's packet sample's form (`src/net/ndis3/packet`, read for facts only), bound to 802.3 adapters that answer `OID_802_11_BSSID` or `OID_802_11_SSID`, with the controls of `src/include/wknwpaif.h` through `W32_DEVICEIOCONTROL` on `\\.\WKNWPA.VXD`; the session's rules are `src/ndis/wknwpa.c`'s.
- `src/ndis/wknwpavx.asm`: the descriptor block (VMM.INC's `VxD_Desc_Block`, `PROTOCOL_Init_Order` of NETVXD.INC), the control procedure, the callbacks of the global event and the time-outs, and the calls of the VMM and of NDIS.VXD by `int 20h`, NDIS.VXD's numbers being their places in NDIS.INC's service table.
- `src/ndis/wknwpa.inf`: the protocol's INF for the Network Control Panel, of the form of the sample's `VPACKET.INF`, its strings drafts.
- The binding asks, one at a time, its permanent address, `OID_802_11_BSSID` (then `OID_802_11_SSID` whenever the first does not show an 802.11 adapter), its current address and name, then sets its look-ahead and sets its packet filter to directed frames. The VxD queries `OID_GEN_MAXIMUM_LOOKAHEAD` before setting `OID_GEN_CURRENT_LOOKAHEAD`, using a complete nonzero answer below 512 bytes and otherwise requesting 512 bytes. The Windows Me MT7612U emulator reading `wpame-me-trace-r1` (`debugcon-b3.log`, lines 12286-12447) recorded NDIS.VXD refusing the original 512-byte set with `NDIS_STATUS_INVALID_LENGTH`. On Windows 98 and Me the adapter label WKWPA shows comes from the Net key's `DriverDesc` when the vendor image gives no description. An adapter that answers "not supported" to both 802.11 OIDs, or refuses the look-ahead or the filter, is not bound. A frame not whole in the look-ahead is counted lost (`WkWpaLost`). A current address or an 802.11 answer the binding could not get while it bound is asked again after the next List or Open, by the door itself: neither waits for the answer, which the List after it shows. A session given back to a new binding takes that binding's reset admission.
- Every completion, receive, status and unbind handler only updates the records with interrupts off and schedules the door's global event (the bind handler also opens the adapter, with interrupts on); semaphores are signalled (`Signal_Semaphore_No_Switch`), held requests given and records freed by that event or by a control's own thread. NDIS is never called with interrupts off.
- A request held behind the send fence whose caller timed out is never given to NDIS afterwards; one already with NDIS is kept until NDIS completes it. A held request whose turn comes after a reset or a withdrawal is answered "resetting" or "withdrawn", not given.

## Assumptions not read

- `NDIS_PROTOCOL_CHARACTERISTICS` packed to one byte, as the DDK's `ndis.mk` builds the sample (`-Zp`).
- `NDIS_FLAGS_DONT_LOOPBACK` (80h, the Windows 2000 DDK's value) written at the packet's flags word: the Windows 98 DDK's NDIS 3.1 header names no such flag.
- A handle is told apart by `DIOCParams`' `hDevice` and `tagProcess`, the same on its controls and on its `DIOC_CLOSEHANDLE`.
- The program's buffers are read and written as given, as the sample does: VWIN32 does not check them.
- That an NDIS 3.1 protocol on these systems is given an NDIS 5 miniport's 802.11 answers and statuses (R6).

## Host test: `src/qa/wknwpav_test.c`

The door's C and the session's over a model NDIS.VXD and VMM: a model lock that fails a check when it is taken twice or held across a call of NDIS, a semaphore, the heap or a time-out's setting; counting semaphores, each to be signalled once per wait; events and time-outs run only when the test says; requests and sends answered at once, pending or completed inside the call; every record, packet and buffer counted back. 21 scenarios: register, bind-wireless, bind-not-wireless (and a refused look-ahead), open-attach, query-set-at-once-pending-inside, timeout-detached, fence, epoch-purge, wait, reset, close-with-work-out, unbind-with-work-out, deserialized, list-order, abandoned-held-set, unbind-during-bind, abandoned-before-resume, reset-before-give, init-failure, return-in-reset, reprobe.

```
make build/wknwpav_test && ./build/wknwpav_test
wknwpav_test: 11721 checks, 0 failures
```

WSL gcc, `-Wall -Wextra -Werror -pthread`.

## Altered copies: `src/qa/wknwpav_alter.py`

`make wpavxd-alter`: each copy changes one rule of `wknwpav.c` in a copy of `src/ndis` and must fail the test.

```
wknwpav_alter: 28 altered copies, 28 caught
```

## Build and imports

`python src/installer/build_msvc.py wpavxd` with MSVC 6.0, NASM and JWlink (`format windows vxd dynamic`): exit 0. `scripts/check-imports.py` on the image: 26 services, list `scripts/imports/wknwpa.vxd.allow`, 0 failed.

## Dynamic loader image check

These results identify the trial images by hash. The Route B build carries the same link directives and image check.

| Run | WKNWPA.VXD SHA-256 | Result |
| --- | --- | --- |
| Rebuilt with `build_msvc.py wpavxd` and checked by `qa/wknwpav_image_test.py` | `0a60a6ab1b12a8d79d2ccfc363416ddce05b779d0c13428b25e6536f91964ada` | Build and image check exited 0. The ordinal-1 DDB and control procedure are in one locked object (flags 2045h). The imports check accepted all 26 services. |
| Earlier image staged for the Me reading, checked by the same script | `70c82fb54bfbb211e03b2c2b868b50a3618b102c9c1963f433a48621c6724633` | Exit 1. The ordinal-1 DDB object had flags 2245h, which VXDLDR classifies as type 5. |
| Windows Me emulator reading `iwl98-me-o2` | `0a60a6ab1b12a8d79d2ccfc363416ddce05b779d0c13428b25e6536f91964ada` | The loader accepted the trial `stage98o` VxD. `logs/cm-tree.txt` in the job result shows `NETWORK\WKNWPA\0000` with `status=18086A4E` and `problem=0`. The previous image in `iwl98-me-l1` showed `status=08000620` and `problem=2`. Scan and join have yet to be read. |

## Not run

- The binding, the controls, the time limits and the close on Windows 98 first edition, SE and Me are R6.
- `make check` as a whole.
