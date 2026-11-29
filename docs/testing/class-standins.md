# The class stand-ins' names for the RDC USB drivers: test record

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was read for design record 0024, section 3.6 (the driver host's `usbd.sys` table given `USBD_CalculateUsbBandwidth` and `USBD_Debug_LogEntry`), and design record 0025, section 3.6 (the Windows 95 `PORTCLS.SYS`, the host's PortCls as a library for `WINWDM.386`). Built and host-tested on branch `wt/stand`, from `dev` at `e928631`. A single Windows 95 OSR2 QEMU emulator reading covered PortCls library mapping, import linking and driver start (section 5). The plan of design record 0031, section 3.4, changes no code and has no test.

## 1. What it ran on

- The build host: Windows, MSVC 6.0, the Windows 2000 DDK 5.00.2195, the NT 4.0 DDK 4.00.1381 and NASM, as design record 0028, section 2, names them (`docs/references/README.md`).
- The host tests: the build host's GCC under WSL, `make -k check` in `src`.
- The logs of each run are kept in the branch's work folder, not tracked.

## 2. The build

**Run:** `python src/installer/build_msvc.py --msvc <MSVC600> --w2kddk <the 2000 DDK> --nt4ddk <the NT 4.0 DDK> --nasm <nasm.exe> --keep-going nt class host tests selftest`, once from the branch's working tree and once from `dev` at `e928631`, each into a folder of its own.

**Observed:** both ended "build_msvc: nt, class, host, tests, selftest done", with `wkcc_test: 15 checks, 0 failures` and `hmath_test: 593 checks, 0 failures`; no compiler warning (`-WX`); both links of `WDMHOST.SYS` reported LNK4078, multiple ".data" sections with different attributes (C0000080), and no other link a warning. The branch's build wrote one image more, `WIN95/PORTCLS.SYS` (57344 bytes). Every other `.SYS` image of the two builds, the same names in both, compared byte for byte: all the same but `WDMHOST.SYS`, which the branch changes (record 0024, section 3.6). So `PORTCLS.SYS`, `KS.SYS` and `USBD.SYS` are the bytes `dev` builds, though `ks_property.c`'s guard and `usbd_legacy.c` changed. The link maps, import libraries and `.exp` files differ between the two builds, and were not compared further.

**The Windows 95 `PORTCLS.SYS`:** its export table, read with `src/qa/host_resolve.py`'s `pe_exports`, holds thirty names, the names of the host's `WhPortClsExports`; `src/build/PORTCLS.SYS` holds its four as before. `python -I -B scripts/check-imports.py --report` gave 72 imports, 11 of `hal.dll` and 61 of `ntoskrnl.exe`; they are the rows of `scripts/imports/win95-portcls.sys.allow`, drafted from that report. Set against `WINWDM.386`'s export tables (`src/qa/wdm_level_surface.py`, `vmm_names`, 439 names): none missing. Of the 72, `IoFileObjectType` is a data import (`ks_connect.c`), as in `KS.SYS`.

**The import check:** `python -I -B scripts/check-imports.py` over the branch's `WIN95/PORTCLS.SYS`, `PORTCLS.SYS`, `KS.SYS`, `USBD.SYS` and `WDMHOST.SYS`: "Self-test: 53 cases, 0 wrong", each image "ok" against its list (72, 13, 8, 2 and 96 imports), "check-imports: 5 images, 0 failed". `WDMHOST.SYS`'s imports did not change: the two new routines call nothing.

## 3. Host tests

**Run:** `make -k check` in `src` of the branch's working tree.

**Observed:** exit 0; every host test printed its pass line and none a failure. The two this branch adds:

- `usbd_legacy_test` (new, `src/mk/nt.mk`): "PASS: 15 USBD checks of the host's table (design record 0024, section 3.6)": `USBD_CalculateUsbBandwidth` for isochronous endpoints of 1023 and 0 bytes at full speed and 0 at low speed (9632, 84, 672), interrupt endpoints of 64 and 8 bytes at full speed and 8 at low speed (718, 196, 1568), control, bulk and two types past the four (0); `USBD_Debug_LogEntry` with a name and with none, the name unchanged; `USBD_GetUSBDIVersion` as the host builds it (0x300, 0x110) and with no buffer; no pool block left. It compiles `src/kernel/usbd_legacy.c` with `WK_HOST` against stand-in headers (`src/qa/usbd_host`), so the routines' other code compiles under the host's `-Wall -Wextra -Werror` too.
- `standin_names.py selftest` (new, `src/mk/ref.mk`): "standin_names: usbd.sys 9 of 9, portcls.sys 30 exports (8 of rdcuuac1.sys's 8), 72 imports against WINWDM.386's 439 names, 0 failures", then "standin_names selftest passed". It reads the files, not the images: `WhUsbdExports` in `src/host/hksusb.c` against the nine names of rdc-usb-windows' `rdcuusbd.sys` (its `src/wdm/usbd/rdcu_usbd.def`, commit `e774189a`); `src/kernel/portcls95.def` against the eight `portcls.sys` names of rdc-usb-class-drivers' `rdcuuac1.sys` (its `scripts/imports/rdcuuac1.imports` at `50ddbfe`) and against `WhPortClsExports` both ways; `scripts/imports/win95-portcls.sys.allow` against the second stage's tables; and its readers' own cases.

**Against `dev`:** both fail on `dev`'s files, as the altered copies U1, S1 and S2 of section 4 show: `usbd_legacy.c` of `dev` does not link with the test (no `USBD_CalculateUsbBandwidth`), and with `dev`'s `hksusb.c` or `dev`'s `portcls.def` as the Windows 95 exports the check fails.

## 4. Altered copies

Each copy is the branch's `src` and `scripts` with one change, run against the test named; script and log are kept in the branch's work folder, not tracked. Run under WSL with the build host's GCC and Python.

| Copy | Test | Result |
|---|---|---|
| U0 none | `usbd_legacy_test` | passes, 15 checks |
| U1 `usbd_legacy.c` of `dev` | `usbd_legacy_test` | fails: does not link |
| U2 isochronous overhead 13 bytes | `usbd_legacy_test` | fails: 3 of 15 |
| U3 interrupt overhead 9 bytes | `usbd_legacy_test` | fails: 3 of 15 |
| U4 low speed not times 8 | `usbd_legacy_test` | fails: 2 of 15 |
| U5 no bit stuffing (8 bits a byte only) | `usbd_legacy_test` | fails: 6 of 15 |
| U6 control and bulk with 13 bytes, WINUSB 1.4-pre's form | `usbd_legacy_test` | fails: 5 of 15 |
| S0 none | `standin_names.py` | passes |
| S1 `hksusb.c` of `dev` | `standin_names.py` | fails: `WhUsbdExports` lacks `USBD_CalculateUsbBandwidth` |
| S2 `portcls95.def` with `dev`'s `portcls.def`'s four names | `standin_names.py` | fails: lacks `PcAddAdapterDevice` (`rdcuuac1.sys`) |
| S3 `portcls95.def` with a name the host's table lacks | `standin_names.py` | fails: has `PcFoo` |
| S4 `PcNewPort` taken out of `portcls95.def` | `standin_names.py` | fails: lacks `PcNewPort` (`rdcuuac1.sys`) |
| S5 the allow list with `hal.dll!KeAcquireSpinLock` | `standin_names.py` | fails: `WINWDM.386` does not give it |

All eleven altered copies failed their test; the two unaltered ones passed.

## 5. Guest readings

- **NT 4.0, then 3.51:** the guest reading of the host's `usbd.sys`
  table is still owed. With no `usbd.sys` file, a hosted driver is to
  import `USBD_CalculateUsbBandwidth` and `USBD_Debug_LogEntry`, log use
  of the table, resolve both names and get the bandwidth answer (record
  0024, section 5). The reading is outside the release blockers because
  no driver of the first release imports these two names from the table.
- **Windows 95 OSR2:** a single QEMU emulator reading mapped
  `PORTCLS.SYS` from `WINWDM.386`'s folder, linked the eight PortCls
  imports of `rdcuuac1.sys` and started the USB audio interface
  (task 5.1-R, [PortCls library reading](portcls-library-reading.md)).
  Playback, capture and device removal remain unread
  ([later-release coverage list](untested-later-release.md)).
