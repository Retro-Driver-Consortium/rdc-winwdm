# 0058. Stop AVStream pins during close

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (roadmap question
11), with an independent review agreeing to the close ordering and removal
guard.

## 1. Evidence and change

In the single NT 4.0 emulator reading avs-55-nt40-5, CAPTURE and CYCLE pass,
then a new pin fails entering ACQUIRE with Win32 error 1450. The host logs
show that CYCLE's final pending read was cancelled. The simulator shows
alternate 1, alternate 0, alternate 1, alternate 0, then alternate 1 again for
CYCLE's restart. The next pin probes while alternate 1 is still active. The
last iso stream ends at disconnect. An explicit transition from ACQUIRE to
STOP released the streaming alternate earlier in the same boot.
The missing transition leaves the old stream's alternate, pipes and periodic
reservation active. The logs do not give the minidriver's internal reason for
returning error 1450.

The shared file-close path drives a live pin down to STOP once cleanup has
shut admission and its active requests, processing and child files have
drained. It steps through each lower state and calls SetDeviceState at
PASSIVE_LEVEL under filter control before Disconnect and Close. Publish each
successful state before the next callback. Already stopped pins need no
callback. If a callback fails or returns pending, stop the descent, trace the
failure and run the normal disconnect, close and object cleanup. The state
callback contract is documented in
[PFNKSPINSETDEVICESTATE](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ks/nc-ks-pfnkspinsetdevicestate).
The order of KSSTATE is defined in the XP DDK 5.1.2600.1106, inc/crt/ks.h.

Pins on devices already stopping, removing, surprise-removed or quiescing
for power keep their ordinary close callbacks without the state descent.
Admit the descent under device control and count it in control rundown.
Release device control before calling the minidriver under filter control,
as in record 0050, section 3.3. Stop, removal and power quiesce wait for
admitted control work before the device callbacks and lower transition.
Failed creates have never left STOP. AVStream cannot pick a USB interface
or change its alternate on behalf of an arbitrary minidriver.

## 2. Verification

The host fixture will run, close and reopen a synthetic pin, checking the
callback order, pending-read cancellation, instance count and return to the
allocation baseline. A fake USB streaming path will reserve an alternate and a
pipe on ACQUIRE, return both on STOP and reject a second reservation while the
first is live. The reopened pin must capture a frame and close with all pin
and streaming resources back at baseline.

Race a close already in its state callback with PnP removal. Verify that
removal can close admission while the callback holds only filter control,
and waits for the admitted callback before device teardown. Also close a
live pin after removal or surprise removal closes admission, and while the
device is powered down. Those closes must skip the descent.

The NT camera batch will start a fresh AVSTEST capture after CYCLE with the
same camera and guest boot. REOPEN.TXT must show a successful capture on the
same enabled interface with complete changing frames. The simulator trace must
show the streaming alternate return to zero after the CYCLE restart and again
after reopen. The removal leg retains its separate boot.
