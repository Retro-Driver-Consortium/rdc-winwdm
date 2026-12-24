# 0199 - The hosted PortCls WaveCyclic and WaveRT silence: gives way to data that comes in time

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"), an independent review of the record with its code agreeing.

Amends record [0106](0106-hosted-portcls-contracts.md): the port's underrun silence on a cyclic buffer (`src/host/pcport.c`, `cyclicUpdate`, which `WDMHOST.SYS` and the Windows 95 `PORTCLS.SYS` share). WavePci pins are not touched.

## 1. What was wrong

The port writes silence at its write offset whenever it has less than two frames (20 ms) ahead of the device, and counted that silence as part of the stream. It did so before the played requests of the same look were returned, so before their sender could give the next one. A sender with little data queued was therefore given 10 ms of silence that the device played between its requests, although its next request came in time and the device had never run out.

The host's software mixer (record 0181) is such a sender: its transport holds four requests of 10 ms. In recordings of hosted playback on Windows NT 3.51 and 4.0 under QEMU, single 10 ms gaps inside a steady tone were exactly 480 frames of silence inserted, the tone's phase after each gap showing that no sample was lost, and the host's log showed the port's silence with four requests queued.

## 2. The rule

The port writes its silence as before, at the same times, and counts how much of it lies at the tail of the stream and has not been reached by the device. When data is waiting to be copied, that silence gives way to it (`giveWayToData`): the write offset, the bytes ahead and the stream's length go back over it, in whole sample frames. Only on a running WaveCyclic pin whose ring holds eight frames or more. A WaveRT pin may have fetched past its position, a paused pin's position was read before the device stopped, and on a short ring the rule that takes a position slightly behind for no progress needs the silence ahead: those behave as before.

- **The data is never put less than a frame past the position read**, the lead the silence itself gave. With a frame or more of earlier data still ahead, all of the silence gives way and the new data follows the last without a break; with less, what makes up the frame stays.

With no data, nothing differs from before: the device's margin, the silence it plays when a sender is late, the position and the short rings' behaviour.

Three earlier forms of this change were dropped: they wrote less silence, or wrote it without counting it, and each gave up some of the margin against a late look or a part of the position.

## 3. Test

`src/qa/pcmix_test.c`, over `pcport.c` and `pcmix.c` with a model WaveCyclic miniport: `inTime`, a client that gives its next request only when one returns, whose audio must be heard without a break (it fails without the change), and `lateData`, a request given after the device ran into the silence, which must start a frame past the position and be heard whole. `src/qa/pcmix_test.py` holds the alterations.

## 4. What is not read yet

The guest readings are in [hosted sound readings for 1.8](../testing/hosted-sound-1.8.md). Real hardware: not read.
