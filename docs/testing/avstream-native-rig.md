# Native USB AVStream guest rig

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The rig prepares task 5.5-R readings for the native supplement in
[record 0050, sections 4 and 7](../design/0050-avstream.md). It uses
the original Windows XP SP3 camera image identified by the
[AVStream inventory](avstream-inventory.md), and the NT legs'
deterministic UVC model set to UVC 1.0 at full speed. QEMU presents it
on port 1 of an emulated PIIX3 UHCI controller through usbredir. Each
guest uses its own USB host controller and hub drivers. The rig
uses private qcow2 overlays over read-only bases.

The QA setup is built from the desktop setup source with the WDM
1.20 component selected by default for the silent guest install.
This follows the supplement installation method in the
[XP driver readings](wdm-120-xp-drivers.md). The guest rig generates
a camera INF for the single emulated device ID and stages the
unchanged tester-supplied image on the guest media. The base images,
installer, camera image, and simulator remain local inputs.

| Guest | Job | Configuration to read |
|---|---|---|
| Windows 2000 RTM | `avs-9x-w2k-1` | Register the demand-start AVSUVC service while the camera is disconnected. `HOSTCTL wdm120 adopt AVSUVC` selects `WKW120A.SYS`. The stub tries native KS and retries with the project's complete private KS group when a required native name is absent. The inventory identifies five missing names. |
| Windows 98 Second Edition | `avs-9x-98se-1` | Reboot with the supplement, then attach the camera. Its test INF sets `*NTKERN`, `WKW1209.SYS`, and `Parameters\WkW120Image` for the native devnode. The original image is staged under `SYSTEM`. The expected binding is the complete private KS group through VXDLDR. |
| Windows Millennium Edition | `avs-9x-me-1` | Reboot with the supplement, then attach the camera. The INF selects the original XP image through `*NTKERN`. The expected binding is native KS and the supplement for kernel gaps. |
| Windows 98 First Edition | Prepared for offline preflight | Uses the same test INF and private-group qualification procedure as Second Edition. |

`AVSTEST /native` enumerates the system's capture interfaces through
SetupAPI and selects the simulated camera's USB instance. On Windows
2000 it reuses the NT pin-open path. The Windows 98 family resolves
`KsCreatePin` from the guest's KSUSER.DLL, then issues the same raw KS
property and stream requests through Win32. The pin-open contract and
x86 request layouts are in the XP DDK 5.1.2600.1106 `inc/crt/ks.h`.
The hosted NT and Windows 95 gateway modes keep their existing paths.

The rig saves the device interface and pin selection, video format,
frame byte counts, checksums and any valid timestamps. It compares
eight changing frames to the UVC commit and requires a nonzero
streaming alternate. It then tries cancellation, STOP and restart,
pending close, and interface disappearance following device removal.
The 98 private provider deliberately refuses user-mode stream buffers
as described in [step 6](avstream-step-6.md#qualification-and-limits).
A bind and entry followed by that refusal is evidence for those
stages only.

`avstream_native_read.py selftest` checks the native INF variants and
the frame verdict. The offline preparation path builds the media,
checks their directory entries and hashes, and creates the private
overlay. The live path requires the queue's owner, job ID and port.
Each run keeps `inputs.json`, `result.json`, guest setup and capture
logs, the supplement's debug-port output on the 98 family, and the
USB model's protocol observations. Windows 2000 service adoption
and capture do not independently log the selected KS provider in
this rig. Removal here follows the lifecycle test with the pin
closed. Removal with a pending read, power transitions, clean
missing-group controls, a native KS audio control, and a second
capture driver remain separate readings.
