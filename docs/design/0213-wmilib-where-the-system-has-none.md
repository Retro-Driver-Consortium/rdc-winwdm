# 0213 - WMILIB.SYS where the system has none

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

**Status:** agreed under the maintainers' blanket decision (maintainers: "Existing and future"), an independent review of the record with its code agreeing.

## 1. The fault

The released 1.8 cannot load three third-party serial drivers of [the lists](../testing/wdm-driver-imports): two of FTDI's port drivers and WCH's `CH341SER.SYS` import `WmiSystemControl` and `WmiCompleteRequest` from `WMILIB.SYS`. Windows NT 3.1 to 4.0 and Windows 95 have no such file and nothing supplied the names. Read in a guest on NT 4.0: the host logged `dependency WMILIB.SYS not found` and refused both images; no COM port appeared.

## 2. What changes

`src/kernel/wdmwmilib.c` supplies `WmiSystemControl`, `WmiCompleteRequest` and `WmiFireEvent` in `WDMHOST.SYS` and `WINWDM.386`, written from the Windows 2000 DDK's `wmilib.h` and `wmistr.h` and the documentation of the routines and of the WMI minor codes. Each loader first looks for a `WMILIB.SYS` file, as before, and only where none is found answers the three names itself; a file that is there and cannot be opened or loaded is not passed over (on Windows 3.x, whose open tells no status, a file that cannot be opened reads as absent). No file is added, and none is copied over a system's own: Windows 98, Me and 2000 keep theirs. A copy a driver's package brings is used only where it is placed where the loaders read libraries; `HOSTCTL install` copies no `.sys` file but the driver.

RDC INF Converter's list of what WinWDM provides is generated from the same lookup (`src/installer/mkdrvnames.py`), so for Windows 95 and NT 3.1 to 4.0 its report names these imports as WinWDM's and no longer as missing. `src/qa/infconv_test.c` holds that.

`WmiSystemControl` sets the disposition for each minor code: not WMI for a code it does not know, forward for another device's request, not completed for a registration request and for each request it refuses (an unregistered GUID, an instance out of range or named by text, a change with no routine for it), and processed where it calls the driver. In `WINWDM.386` it completes a request and frees a driver's memory with the routines hosted drivers import, not with those the image's own files link to. `WDMHOST.SYS` on NT 3.x completes it the same way, with the host's routine that keeps a record of the driver's IRPs. A request too short for its own fields, or naming data outside its buffer, is refused (`STATUS_INVALID_PARAMETER`) before any callback; a completion that reports more than the buffer holds is answered as too small; a query of all data for more instances than any buffer's table holds reaches the callback without a buffer, as one that is too short does; a query of all data says it has no fixed instance size. `WmiFireEvent` takes the event's data and discards it, there being no consumer on these systems.

**What could change for a driver.** Only an image that did not load before. One that loads a `WMILIB.SYS` file today goes on with it.

## 3. Tests, and what is not compared

`src/qa/wmilib_test.c` holds each minor code to the documented result, for both images. It sends each request in a buffer of every size up to 200 bytes too, which ends at a page that may not be touched; `src/qa/wmilib_alter.py` has 23 altered copies fail it. `src/qa/avstream_bind_test.c` holds the NT loader to section 2: no file, a file, one that cannot be opened and one that cannot be loaded.

`WKWMIT.SYS` (`src/qa/wkwmit.c`) sends the same requests to whatever `WMILIB.SYS` the system has. One reading each in QEMU: Windows 98 Second Edition with its own file, Windows 95 OSR2 with these routines in `WINWDM.386`. The dispositions, the statuses, the callbacks' arguments and the data returned are the same but for:

- **A query of all data with no room for its fixed part.** Windows 98's fails it (`STATUS_UNSUCCESSFUL`) without a callback; here the callback gets no buffer and the answer names the size needed.
- **A change with no routine for it.** `STATUS_INVALID_DEVICE_REQUEST` there, `STATUS_WMI_READ_ONLY` here, as the documentation has it.
- **A registration that does not fit.** The size needed with a status of success there, `STATUS_BUFFER_TOO_SMALL` here; into fewer than four bytes nothing is written here.
- **A registration's layout.** The two strings and the instance name stand in another order, and each GUID's flags say an instance list there and a base name here.
- **A query of all data.** The callback's lengths go to another place in the node, with the same result; the node's time stamp is filled in there and left as it was here.

None of these systems has a program or driver that sends such requests, so no driver is known to see a difference. An instance named by text rather than by its index is not found here; on Windows 98 a first form of the probe, whose requests did not say that the instance is named by its index, got the same answer. The probe as it is now always says so.
