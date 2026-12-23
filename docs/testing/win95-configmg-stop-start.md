# Windows 95 CONFIGMG stop and start reading

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Task 3.2-R uses a disposable Windows 95 retail or OSR2 overlay without
the Win32 CONFIGMG interface. Use QEMU's
`-device qemu-xhci,id=x1,addr=0x5 -device usb-kbd,id=keyusb,bus=x1.0,port=1,display=vga0`
with the WINWDM-hosted xHCI root hub and `-vga none -device VGA,id=vga0`
for USB input. Leave this keyboard attached for the whole reading. It must be the only `0627:0001` child of that hub.
QEMU's `usb-mouse` and `usb-tablet` share the same VID and PID, so leave
them out. The probe expects the controller instance
`PCI\VEN_1B36&DEV_000D\BUS_00&DEV_05&FUNC_00` in the WINWDM PnP log.
A different PCI instance fails the controller lookup.

Build `WKCMSS.VXD` with the `vmm` group of
`src/installer/build_msvc.py` and `CMSS.EXE` with its `w32` group.
Both land in `src/build` as QA fixtures outside the release. Copy both
to `C:\WINDOWS\WINWDM` on the overlay. Under
`HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services\VxD\WKCMSS`,
set the string value `StaticVxD` to `C:\WINDOWS\WINWDM\WKCMSS.VXD`
and boot the overlay with this registry in place. The guest rig stages
these files and this key before the reading.

The [Windows 98 SE DDK reference inventory](../references/README.md#the-windows-98-second-edition-ddk-for-the-vmm-backends-second-stage)
records the headers used for the Windows 95 interfaces.
`INC_WIN98_CONFIGMG.INC` gives the ring-0 ordinals (disable 40h,
enable 41h). `INC_WIN98_CONFIGMG.H` gives the cdecl signatures,
`CM_DISABLE_POLITE`, `DN_STARTED` (08h) and `CM_PROB_DISABLED` (16h).
`INC_WIN98_VMM.H` gives the descriptor and `W32_DEVICEIOCONTROL`
(23h). `INC_WIN98_VWIN32.H` gives `DIOCParams.dioc_IOCtlCode`
(byte offset 12).

1. Confirm the USB keyboard generates input through its hosted class
   driver. From the emulated PS/2 keyboard, use the Run dialog to invoke
   `C:\WINDOWS\WINWDM\CMSS.EXE stop`.
2. Wait up to 180 seconds for `CMSS: stop PASS`, after
   `WINWDM PnP: <instance>: STOP_DEVICE 00000000` and a successful
   disable with `DN_STARTED` clear and `CM_PROB_DISABLED` reported.
3. Invoke `C:\WINDOWS\WINWDM\CMSS.EXE start` the same way. Wait up to
   180 seconds for both `CMSS: start PASS` and a new
   `WINWDM PnP: <instance>: START_DEVICE 00000000` after
   `CMSS: enable begin`. The enable verdict checks that CONFIGMG
   accepted the request, that the immediate status reports problem zero,
   and that the device ID stayed the same. CONFIGMG reports `DN_STARTED`
   only after it starts the devnode, which can happen after the callback returns.
4. After both markers, invoke `C:\WINDOWS\WINWDM\CMSS.EXE status`.
   Wait up to 180 seconds for `CMSS: status PASS`, which requires
   `DN_STARTED` and problem zero. Use a fresh USB keystroke to confirm input
   returned. The full device ID must agree across boot, stop, start and status.
   Run `python src/qa/cmss_log.py <debug-log>` to check the CONFIGMG
   verdicts and WINWDM events. The rig checks USB input separately.

The same phases act on QEMU's HD Audio function itself with `CMSS.EXE hdastop`, `hdastart` and `hdastatus` (record 0178). The fixture then expects the function at `PCI\VEN_8086&DEV_2668\BUS_00&DEV_05&FUNC_00` (`-device intel-hda,addr=0x5`) and needs no USB device.

CMSS.EXE is a windowed client with no output. Exit 0 means CONFIGMG
accepted the callback. Exit 2 is an invalid argument, 3 is an open
failure and 4 is a rejected IOCTL, including `ERROR_BUSY` (170).
Return to an idle desktop after launching each command. In particular,
close any device installation wizard, which can keep CONFIGMG from
reaching appy time (design record 0029, section 3.6). Wait for the
current phase to finish before issuing another request. If appy time
never comes, the request stays pending. Keep the log and final screen,
record the timeout as a failure and reboot the disposable overlay before
trying again.

A `CMSS: stop FAIL`, `CMSS: start FAIL` or `CMSS: status FAIL` line,
veto, reboot request, removal, guest fault or missing required marker
fails the reading.
The guest result is pending.
