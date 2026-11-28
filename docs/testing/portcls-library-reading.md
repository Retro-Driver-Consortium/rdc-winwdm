# Windows 95 PortCls library guest reading

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Roadmap task 5.1-R and [design record 0025](../design/0025-vmm-stage-2-names.md),
section 3.6. Each run below is a single QEMU emulator reading on Windows
95 OSR2. The passing run used the read-only OSR2 base (SHA-256
`61da28e6123dafedb79430a635afa5fd291c366306f51c5e0552beb2aea74d50`),
`qemu-xhci` and its emulated `usb-audio` device. All three runs used
the remote rig. The saved command for the passing run identifies
the remote wrapper's `qemu-system-i386.exe`. Running that executable
on the remote rig with `--version` reports QEMU 11.1.0, commit
`e470268ff4`.

## Passing reading

`ww-portcls95.osr2-portcls-r2` exited 0 with all 11 checks passing in
`result.json`. The rig staged the Windows 95 `PORTCLS.SYS` beside
`WINWDM.386`. Stage 2 started, the xHCI controller and USB composite
device started, and the USB audio interface devnode (46F4:0002) was
created under the root hub. The debug console logged
`WINWDM loader: library portcls.sys loaded, no DllInitialize`.
`rdcuuac1.sys` mapped with `51 imports, 0 missing`, including the eight
PortCls imports listed below, and its `DriverEntry` returned
`00000000`. The audio interface reached `START_DEVICE 00000000` with
no fatal exception logged.

The eight names are `PcInitializeAdapterDriver`, `PcAddAdapterDevice`,
`PcRegisterAdapterPowerManagement`, `PcNewServiceGroup`,
`PcRegisterPhysicalConnection`, `PcRegisterSubdevice`, `PcNewPort`
and `PcRequestNewPowerState`. The earlier missing-import log names
them individually. The passing map resolved all imports of the same
`rdcuuac1.sys` file. This reads the library mapping, linking and
driver start required by 5.1-R. Audio playback, capture and device
removal were outside the checks.

| File | Source | SHA-256 in the passing run |
|---|---|---|
| `WINWDM.386` | rdc-winwdm `566ea05bf13b5ae064741acdfa4201ee6f555a08` | `d40067fae52a3408db1605d26972a639ff356e75bc5fb7972ebd4c79537ed7d3` |
| `PORTCLS.SYS` | rdc-winwdm with resource-list fix `36a4f8e`, merged as `ac4fb1a` | `a8dd34d35645e3a09bddcb0e9f3469cb90d8918c08d5f9acc2e2fee6a30fc23a` |
| `rdcuxhci.sys` | rdc-usb-windows `caf04fac43a2953010e1cfba773673fca578a29c` | `73f0191af20d51806b17b4fe0a01b17c293e65fc8d1f67a29dd727f900665ae4` |
| `rdcuuac1.sys` | Rig's retained rdc-usb-class-drivers build, commit unrecorded in the staging manifest | `7a7a98dbb44aa03c631e7d425636519c771c7a20cae9e0107ee52a420741d09d` |

## Earlier failures

- `final.final.frigs.osr2-portcls` exited 1 with 8 of 11 checks
  passing. The rig staged the release candidate's four-export NT
  `PORTCLS.SYS` (SHA-256
  `23732623de3c271f579dea3acfd6616cc4a418122745d1c2813c60fde42462d2`).
  The library mapped, but the debug console reports all eight PortCls
  imports missing. The driver did not reach its start.
- `final.final.frigs.osr2-portcls-w2` exited 1 with 10 of 11 checks
  passing. With the Windows 95 library from the same candidate
  (SHA-256
  `a5a48d2734b12829add8e5835e6d58691aa8e40903ec6d8459089bdcfce2f1d4`),
  all 51 imports resolved and `DriverEntry` succeeded. The audio
  interface's `START_DEVICE` returned `c000000d`
  (`STATUS_INVALID_PARAMETER`), matching the earlier rig's
  Windows 95 library reading.

The resource-less USB child gets NULL for both allocated resource
lists. Before the fix, PortCls passed those lists to
`PcNewResourceList`, which rejected them before the audio adapter's
start could run. The merged change gives a device with two NULL
resource lists an empty list and still rejects a single missing list
(record 0025, section 3.6). The passing reading used the rebuilt
library with that change.
