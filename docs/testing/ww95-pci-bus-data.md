# Windows 95 PCI bus data: host and guest readings

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Readings for design record [0065](../design/0065-windows-95-pci-bus-data.md): the four bus-data calls of `WINWDM.386` exact for PCI. All guest readings are emulator readings (QEMU), each a single reading; nothing here was read on a real machine, and no Windows XP guest was read.

## 1. Host

- `make check` in `src` (host GCC under WSL): exit 0, 45 test programs printing PASS and every script self-test OK; it includes `build/vmm_pci_test`, which checks the record's rules against a modelled bus: a bridge with buses 2 to 3, a multi-function device, a single-function device that also answers function 1, reserved slot bits, empty slots and functions, a bus missing below, inside and beyond the subordinate number, a bus that appears when the subordinate number grows, refused writes, and every case the test held before.
- The MSVC 6 build of the VMM images (`build_msvc.py vmm`, `-W3 -WX`) finished with no warning. The rebuilt `WINWDM.386` is 251,526 bytes, SHA-256 `712bae60b0b9317fa4316c938a32214cf6333c74f9be85d4d53c24e48487e9f4`.
- After dev (with the resource reports of record 0064) was merged into the branch, `build_msvc.py vmm` was rerun with no warning and the host suite (`make check`, exit 0) passed again; that `WINWDM.386` is 253,526 bytes, SHA-256 `01ff600163127d5a02da6ffa13ab80d948f0efaa09380e1d4c0045a2380fcee0`. The guest readings in section 2 used the image above, taken before that merge; they were not repeated on the merged image.
- `scripts/check-lists.py` and `scripts/check-text.py` pass.
- One independent review of the change by DeepSeek (flash): no finding. It could not judge the 256-byte stack array of the bus walk against the Windows 95 ring-0 stack. The array is one 256-byte local of the bus walk; no reading here measured the stack.

## 2. Guests

Rig: rdc-usb-windows's `tests/guests/winwdm/run_clswdm.py` (`w95` kind) with the package of its `w95fix` leg: `rdcuxhci.sys`, `rdcuehci.sys`, `rdcumsc.sys` and their INFs, no `WdmApproximate` set, the base `E:/rdc-usb-vm/win95/base/osr2/disk.img` (SHA-256 `61da28e6123dafedb79430a635afa5fd291c366306f51c5e0552beb2aea74d50`) or the box's copy, and the rebuilt `WINWDM.386` above; the HID files are the class rig's staged copies. Each job's log is `E:/rdc-usb-scratch/guestq/logs/<job>.log`.

| Job | System, controller, case | Reading |
|---|---|---|
| `ww95hal-osr2-xhci-kbd-r2` | OSR2, xHCI, `hid-kbd` | exit 0. `WINWDM.386` loaded, the controller (`rdcuxhci.sys`) and the root hub started, no import missing, the HID device started. The case reads the start only; the keys were not read (see below). |
| `ww95hal-osr2-xhci-stick-r2` | OSR2, xHCI, `msc-stick` | the controller loaded, the stick's device started (`START_DEVICE 00000000`), no import missing, drive, directory, read of a known file and write with read-back by the host (65,536 bytes, equal) passed. The case's trace checks (side host, IOS_Register, routes, DCB, unplug letter) failed; see the control. |
| `ww95hal-osr2-ehci-stick-r2` | OSR2, EHCI with its UHCI companions (ICH9 at 1D.7), `msc-stick` | the same as the xHCI case: the controller and the stick started, drive, read and write with read-back passed (65,536 bytes equal); the same trace checks failed. |
| `ww95hal-rtm-xhci-stick-r3` | retail, xHCI, `msc-stick` | the stick's device did not start and no drive appeared (the control behaved the same, see Controls). |

The EHCI case reaches the controller's multi-function PCI device through the new function rule (the EHCI at function 7 only answers when function 0 is a present multi-function device), and the controllers loaded and started under it.

### Controls

The same two cases read with the package's original `WINWDM.386` (SHA-256 `d40067fae52a3408db1605d26972a639ff356e75bc5fb7972ebd4c79537ed7d3`, the package of the `w95fix` leg) in jobs `ww95hal-osr2-xhci-stick-ctl` (OSR2) and `ww95hal-rtm-xhci-stick-ctl` (retail):

- OSR2, xHCI: the stick's device started and no import was missing, as with the rebuilt image, but no drive letter appeared (drive, directory, read and write checks all failed). The rebuilt image reads and writes the stick (section 2). The original image is a different build of the kernel, not only the bus-data change, so this is not a measurement of the change alone; it shows the rebuilt image does no worse.
- Retail, xHCI: the stick's device did not start in the control either, and the failing checks are the same set as with the rebuilt image. Windows 95 retail therefore shows no result on either image in this rig; the retail controllers' loading by default is not read here.
- The trace checks (`v1`, `v2`, `v3`, `v4`, `v8`) fail in both controls and in the rebuilt-image runs alike, with empty lists.

## 3. What the readings do not show

- Keys and pointer movement: the `hid-keys` reading stopped with a Python error in the rig's trace call (`Drive.qmp() got multiple values for argument 'name'`, `run_clswdm.py` line 1808 of the staged copy), before the guest ran; it is a fault of the staged rig and not a guest result. The keyboard's start was read, its input was not.
- The stick's trace checks (`v1`, `v2`, `v3`, `v4`, `v8`) read lines that this rig expects from a diagnostic `WINWDM.386`; with the release image they are empty, which the controls show: they fail the same way.
- No Windows XP guest was read to compare the call results with the native HAL; the rules are the documented contract (record 0065, section 2).
