# The WDM 1.0 surface: the names read

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was read for design record 0022 (roadmap tasks 1.1 and 1.2). Everything here is a reading of files on the build host. No guest was run: a guest cannot show a list of names. Host-only; not visible in a guest.

## 1. The script's self-test

`python3 -I -B qa/vxd_export_tables.py selftest`, from `src`, with Python 3.14.4: "vxd_export_tables selftest passed". The test builds an LE module of one page that holds a call of `_PELDR_AddExportTable`, its nine pushes, a module name, two names and their fixups. It reads back `ntoskrnl.exe` with the two names. With one push replaced by `push eax`, it reads the call as not readable. A push imm8 of FFh is read as -1, sign-extended. A pointer whose operand holds 68h before a push imm8, which read backwards first looks like a push of its own, is read right, the pushes with and without fixups deciding.

## 2. The files and the tables they register

`python3 -I -B qa/vxd_export_tables.py tables` on each file. The files are taken out of the CAB set in `win98\` of each CD with 7-Zip; nothing is run.

**Windows 98 first edition,** `win98fe-retail.iso` (SHA-256 `d8cc13d94cc749bb2ea55df9e612c4fa989cc132b9873293f498760c8ddbc69b`):

| File | SHA-256 | Registers |
|---|---|---|
| `ntkern.vxd` (4.10.0.1998, 194494 bytes) | `2feadb0da9cca62dceb0d326e32e59c685d424f3b3488ace05f5314ea5f98f60` | `ntoskrnl.exe` 346, `ntpnp.sys` 15, `ntoskrnl.exe` 15, `hal.dll` 33 |
| `vmm32.vxd` (W3, module `VMM`) | `c243a63ab3e4b4c2ac20a93a3f80715e1f0cdacc24b392d0707dfd39866f7eec` | `ntoskrnl.exe` 9, `hal.dll` 4 |
| `vtd.vxd` | `2f832d8d34ca111994e0389520f3080fbf0f3dd2624a52ba60a38f791ba1b80c` | `ntoskrnl.exe` 4, `hal.dll` 1 |
| `vwin32.vxd` | `8adac86c820ef449e00316a1601aafdb90f72e06ba83e214b277f62e0c550bfd` | `ntoskrnl.exe` 6 |
| `vxdldr.vxd` | `3a474ecd8dff7342301a845b3c653f57123b46913a43b3b5c84203badb3cc484` | `ntoskrnl.exe` 4 |
| `vmcpd.vxd` | `1da14f9ea7e56c36280d6a25ac90ab47d5f3b10c84754e61066e9986d8429553` | `ntoskrnl.exe` 2 |

**The installed first-edition guest,** opened read only with 7-Zip; nothing written:

- `WINDOWS\SYSTEM\VMM32.VXD` is 931584 bytes, SHA-256 `b2242d220e8824046b4f864f2e056a5eae01541108deb4daacb2dc14431128ba`. Its header at 10000h is neither LE nor W3 (the script stops on it), so it is the compressed container Setup builds. It is not unpacked here, and the guest has no loose `NTKERN.VXD`.
- `WINDOWS\SYSTEM\VMM32\IOS.VXD` (`d2a65960a11917d88a708303c4739870800d4e9b4d8870b71ea523ad0f2d4e0f`) and `IFSMGR.VXD` (`29823c7eb17ddc9640c3ca5f62feef493f5ed9703a7f3a0e4a299a009d54e60e`) have the same SHA-256 as `ios.vxd` and `ifsmgr.vxd` in the CD's CAB set. This ties the CD to the guest's build. It does not show that the packed `NTKERN.VXD` is the CD's.

**Windows 98 Second Edition,** `win98se-4.10.2222.iso`, read as a check of the script: `ntkern.vxd` (SHA-256 `fc635ee394f3bde5823c6b900e5ca4739a3f326b8fa611beb9122a0fc54e672e`) registers `ntoskrnl.exe` 359, `ntpnp.sys` 16, `ntoskrnl.exe` 16, `hal.dll` 34. `VMM` 9 and 4, `vtd.vxd` 4 and 1, `vwin32.vxd` 6, `vxdldr.vxd` 4 and `vmcpd.vxd` 2.

**The cross-check.** rdc-usb-windows read the same files by another method, written there (its `docs/gap-analysis/README.md`, "How the Windows 9x export tables are read"). It gives the same counts for both editions: 346 + 15 + 15 + 33 and 359 + 16 + 16 + 34 for `NTKERN.VXD`, and 386 and 38 names under `ntoskrnl.exe` and `hal.dll` for the first edition. Nothing of that repository is used here.

## 3. The floor

`python3 -I -B qa/vxd_export_tables.py floor WDM.LIB WDM.H OUT.csv` with the first edition's six files above. `WDM.LIB` is the kit's `LIB_I386_FREE_WDM.LIB` and `WDM.H` its `INC_WIN98_WDM.H`, both named in `docs/references/README.md`. The script printed:

`rows 440: kit 336, registered 424, both 320, kit only 16, registered only 104`

The CSV is `wdm-10-surface/surface.csv`. Counted in it:

- the 320 names of the floor: 299 under `NTOSKRNL.EXE` and 21 under `HAL.DLL`; 251 of them are spelled in the kit's `wdm.h`, 69 are not;
- the 104 names registered only: 87 under `NTOSKRNL.EXE` and 17 under `HAL.DLL`.

Run the same way with the Second Edition's files: `rows 448: kit 336, registered 439, both 327, kit only 9, registered only 112`. The nine are the first edition's 16 less `_purecall`, `IoRequestDeviceEject`, `PoRegisterSystemState`, `PoUnregisterSystemState` and the three `Rtl...ByteSwap` names. That CSV is not tracked.

## 4. The imported inventory, read first

Counted with Python 3.14.4's `csv` module, from the two evidence files `src/qa/evidence/wdm-surface.csv` and `wdm-classification.csv` and this record's CSV: 1046 rows in each evidence file. The classification's statuses: not-applicable 495, native 187, implemented-host 138, planned 84, header 81, implemented-sdk 61. Of the 320 floor names, 226 are identifiers of rows there, classified native 137, implemented-host 57, implemented-sdk 20, not-applicable 8, planned 3 and header 1. The other 94 have no row.

## 5. The coverage by name

`python3 -I -B qa/vxd_export_tables.py cover ../docs/testing/wdm-10-surface/surface.csv EXPORTS ../docs/testing/wdm-10-surface/coverage.csv`, from `src`, with the source of this branch. `EXPORTS` holds the `NTOSKRNL.EXE` and `HAL.DLL` of NT 3.1, 3.5, 3.51 and 4.0 that `docs/testing/wdmhost-bus-drivers.md`, section 3, names. The script printed:

`floor 320: WINWDM.386 stage 2 315; WDMHOST.SYS nt31 320 (host 148), nt35 320 (host 93), nt351 320 (host 86), nt40 320 (host 42)`

In that first run the five names the second stage did not supply were `ExRaiseStatus`, `ProbeForRead`, `ProbeForWrite`, `RtlRaiseException` and `RtlUnwind` (that CSV's empty cells; the CSV tracked now is the later run's, below). `python3 -I -B qa/host_resolve.py --exports EXPORTS` with the same 320 names as a list gave the same four counts and "missing: none" on each release, before and after its resolution was made a function. The CSV is `wdm-10-surface/coverage.csv`. Behaviour is not read here: design record 0022, section 4.3, takes it from the records it names.

Measured again the same way with the source of the 1.7 branch, which printed `floor 320: WINWDM.386 stage 2 320; WDMHOST.SYS nt31 320 (host 182), nt35 320 (host 131), nt351 320 (host 127), nt40 320 (host 76)`. The five structured-exception names are supplied now (design record 0007's later steps), and the host gives more of the names from its own tables. `wdm-10-surface/coverage.csv` is that run's output.
