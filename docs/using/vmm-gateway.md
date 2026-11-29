# Win32 programs and drivers hosted by WINWDM.386 on Windows 95

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

A draft for the maintainers (accepted as drafted, for wording). How a Win32 program on Windows 95 reaches a WDM driver that `WINWDM.386`'s second stage hosts, in place of `CreateFile` on the driver's own link, which Windows 95 does not route to it. The design is design record 0029; the codes, structures and limits are in `src/include/wk_gate.h`, which a program includes as it is (plain C types).

## Finding the gateway

Open `\\.\WDMKIT` with `CreateFile` (any access and sharing, `OPEN_EXISTING`) and send `WK_GATE_VERSION` with an output of `WK_GATE_INFO`. A `WINWDM.386` without the gateway answers `ERROR_NOT_SUPPORTED`. On Windows 98 and Me, where the system opens the drivers' links itself, try the link first and the gateway only when that fails.

## Opening a device

Send `WK_GATE_OPEN` on a `\\.\WDMKIT` handle of its own, with `WK_GATE_OPEN_REQUEST`: the access the program would have passed to `CreateFile` (`GENERIC_READ`, `GENERIC_WRITE`, or 0), then the name it would have passed after `\\.\` on Windows 98, ended by a NUL: a link name such as `HCD0`, or an interface's string from `WK_GATE_INTERFACES`. From then on, every `DeviceIoControl` on that handle with a code that is not of device type 8337h goes to the device, with the program's own code and buffers. One device per handle: a second `WK_GATE_OPEN` on it is refused (`ERROR_ALREADY_ASSIGNED`).

To finish, send `WK_GATE_CLOSE` on the handle, then `CloseHandle`.

## What a control may be

- `METHOD_BUFFERED`, `METHOD_IN_DIRECT` and `METHOD_OUT_DIRECT` controls, each buffer at most 256 KB; `METHOD_NEITHER` is refused (`ERROR_NOT_SUPPORTED`).
- Synchronous only: a control with an `OVERLAPPED` is refused.
- No addresses inside a buffer: only the two buffers themselves reach the driver, as copies.
- An out-direct control's second buffer is copied back whole: no other thread of the program may change it until `DeviceIoControl` returns.
- An output buffer must be one the program has written to (a page Windows 95 still shares copy-on-write is refused, `ERROR_INVALID_PARAMETER`).
- A control asking `FILE_READ_ACCESS` or `FILE_WRITE_ACCESS` needs the open to have asked for that access, as on NT.
- At most 8 opens and controls at once across all programs; more are refused (`ERROR_BUSY`) and may be sent again. At most 64 handles bound at once.
- A control the driver has not completed after 30 seconds is cancelled; if the driver honours the cancel the answer is `ERROR_OPERATION_ABORTED`.
- On Windows 95 (retail and OSR2), when a program ends while one of its controls is still pending, its handles are closed within a quarter of a second, so a driver that ends pending work at `IRP_MJ_CLEANUP` lets the program end without waiting for the 30-second cancel. On Windows 98 and Me such a control still waits for the cancel.

`ReadFile` and `WriteFile` do not reach a hosted driver.

## Interfaces, devices and safe removal

- `WK_GATE_INTERFACES` with `WK_GATE_INTERFACES_REQUEST` (a class GUID, flags `WK_GATE_INCLUDE_NONACTIVE` for the disabled ones too) answers each interface of the class as a string ended by a NUL, the list ended by a second NUL; each string can be passed to `WK_GATE_OPEN` as it is. Too short an output gets `ERROR_MORE_DATA` and the bytes needed in `*lpBytesReturned`.
- `WK_GATE_NODES` answers `WK_GATE_NODES_REPLY` and a `WK_GATE_NODE` for each device `WINWDM.386` hosts: its device id (its key under `HKEY_LOCAL_MACHINE\Enum`), its parent's device id where the parent is hosted too, its state and whether it is removable (`WK_GATE_NODE_REMOVABLE`). Where `Flags` has `WK_GATE_NODE_CAPS`, the device's stack answered its capabilities query, and `WK_GATE_NODE_DEVCAP(Flags)` (bits 8 to 17) is its capability word, the bits `CM_DEVCAP_LOCKSUPPORTED` to `CM_DEVCAP_NONDYNAMIC` of `cfgmgr32.h`, as `CM_DRP_CAPABILITIES` gives them on Windows 2000 (`src/include/wkdevcap.h`); without that bit there is no word. Read the rest, the class included (`Class`), from the registry.
- `WK_GATE_REMOVE` with a device id from `WK_GATE_NODES` asks Windows to remove that device and its children as Device Manager does, the drivers able to refuse; the output, when four bytes are given, gets Windows' answer (`CONFIGRET`). A device `WINWDM.386` does not host cannot be removed this way (`ERROR_FILE_NOT_FOUND`); a refusal is `ERROR_ACCESS_DENIED`.

These three may be sent on any `\\.\WDMKIT` handle.

## The kit's own controls

`WK_IOCTL_LOAD`, the first stage's test path that maps and runs a driver image a program sends, is answered only by the test image `build/kitload/WINWDM.386`, which `src/installer/build_msvc.py` builds; the images of a release answer it as an unknown control (`ERROR_NOT_SUPPORTED`). The other kit controls are answered as before on a handle not bound to a device.
