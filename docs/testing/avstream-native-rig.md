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

The first three QEMU runs all reported `FAIL setup and camera INF`
after about 240 seconds. Their floppies had neither `PREP.RUN` nor
`PREP.OK`. The Windows 2000 screen still showed `Log On to Windows`.
The Second Edition log ended its hardware prompts with
`9x box: ret (setup-w007-box.png)` while Windows installed the USB
Root Hub. The Me log recorded `9x box: ret (setup-w001-box.png)`
while Windows installed the Intel UHCI controller. Both 98-family
screens then showed Explorer, but the old taskbar check sampled the
black Start button border and coloured Quick Launch icons.

The retry jobs (`avs-9x-w2k-2`, `avs-9x-98se-2`, `avs-9x-me-2`)
answer the RTM base's Administrator logon and use the taskbar's
bevel to recognise the desktop before opening Run with Windows+R.
The rig records batch launch attempts, the last setup stage written
by the guest, and the screen at a marker timeout. These changes were
checked against the saved screens. The first runs stopped before
camera attachment.

The second runs ended at three different stages:

| Job | QEMU observation |
|---|---|
| `avs-9x-w2k-2` | The saved screen showed the taskbar and desktop. The log recorded `PREP.RUN: installing supplement` and `PREP.OK: FAIL` after the four-file CD copy. The overlay's NTFS journal contains the base kit file names, including `HOSTCTL.EXE`, and has no `WKW120A` entry. The batch used `C:\AVSKIT` for HOSTCTL, while the installer sets its path to `%windir%\WINWDM`. The marker does not identify which check failed. |
| `avs-9x-98se-2` | After the USB Root Hub progress box, the rig requested PREP and then sent Enter repeatedly to the generic Add New Hardware Wizard. The saved screens show `Please wait while Windows searches for Plug and Play devices...` with Cancel focused, followed by the earlier search page or a device list containing Plug and Play BIOS and Standard PCI Graphics Adapter (VGA). The log ends with `PREP.RUN: absent`. |
| `avs-9x-me-2` | Setup passed and the camera enumerated on UHCI. The saved copy prompt says `The file 'USBVIDEO.SYS' was not found.` and continued to show `C:\WINDOWS\OPTIONS\INSTALL` while the watcher reported typing other directories. SetupAPI selected `oemavs.inf` and SETUPLOG.TXT lists the camera under `[Not configured]`. The capture client reported `no more matching native camera capture interfaces`. |

The third runs use the installer-selected HOSTCTL path, explicit
setup and service stages in PREP.RUN, and a screen on a failed marker.
The QA installer makes the supplement section required and writes its
Windows 2000 placement decisions to SETUP.TXT. The Windows 98 family
batch verifies the destination is free and stages the loader image in
`SYSTEM32\DRIVERS` before publishing the INF. The test INF still selects
the loader and installs the capture interface. The private leg also
stages the original camera image under SYSTEM for its stub.

The rig dismisses the saved 98 SE generic scan wizard by its caption
and position and leaves the hardware installation progress boxes alone.
It confirms the classic Run dialog before typing a batch and checks
the dialog again before submitting the command.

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

`avstream_native_read.py selftest` checks the native INF variants,
batch paths and staging order, frame verdict, desktop recognition and
queue job IDs. The offline
preparation path builds the media, checks their directory entries
and hashes, and creates the private overlay. The live path requires the queue's owner, job ID and port.
Each run keeps `inputs.json`, `result.json`, guest setup and capture
logs, the supplement's debug-port output on the 98 family, and the
USB model's protocol observations. Windows 2000 service adoption
and capture do not independently log the selected KS provider in
this rig. Removal here follows the lifecycle test with the pin
closed. Removal with a pending read, power transitions, clean
missing-group controls, a native KS audio control, and a second
capture driver remain separate readings.
