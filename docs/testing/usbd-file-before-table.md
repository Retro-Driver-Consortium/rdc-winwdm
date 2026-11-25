# usbd.sys from a file before the host's own table: test record

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

What was read for design record 0024: on NT `usbd.sys` from a file in `System32\Drivers` or beside the importing image before the driver host's own table, a dependency not found logged with its names; on Windows 95 `usbd.sys` from `SYSTEM32\DRIVERS`, `SYSTEM`, then WINWDM's own folder, and `ntpnp.sys` answered by the kernel's names. Host only: nothing here was run in a guest.

## 1. Host tests

**Run:** `make -k check` in a copy of `src` of branch `wt/wwgap25` at the commit this record is committed with (the build host's GCC under WSL, the i686 MinGW-w64 cross compiler, NASM and JWlink), and in the same copy `make kernel build/WDMHOST.SYS`, then `scripts/check-imports.py` over the twenty images the Makefile's `imports` target names.

**Observed:** `make` ended with status 0; every host test printed its pass line and none a failure. The two this record changes:

- `hpure_test`: "PASS: 68 checks of the driver host's pure pieces" (24 on `dev` at `33c28af`, run the same way): which module is file-first, the three absent statuses passing to the next folder and, in both, to the table, seven other failures not passed over for `usbd.sys` and refused, other libraries as before, the importing image's folder over the whole path and at the 250-character limit.
- `vmm_modlib_test`: "PASS: 173 library checks" (121 on `dev` at `33c28af`): the system's folders, the folder list for `usbd.sys` and for other names, `usbd.sys` found in each of its three folders in turn, absent in all three and kept refused, read and refused in the first with no second read, opened and not read whole with no later folder read, a folder too long, no folder listed.

The images linked; `check-imports.py`: "20 images, 0 failed". `WINWDM.386` SHA-256 `5c22ab191db8faecae85b7224068a42756ea166c8b602e3f6a112fd24522e930`, `WDMHOST.SYS` `e94bb009c891cc833341c2f6e61570682c30e934b47ee6361d106698a0514cad` (as built; the build is not yet reproducible, task 0.7). `scripts/check-text.py`: OK.

Not run on the build host: `link`, `loadDependency` and the forwarder rule of `WhModuleExport` (a chain through a `usbd.sys` file not followed past it) in `hload.c`, and the loader's folder list and read in `vxd_loader.c`, which call the system; only the pure routines they call are tested.

## 2. Altered copies

Each altered copy changes one line of a header in a copy of the sources, builds its test with the build host's compiler and runs it. All ten failed their test:

| Copy | Test | Failed checks |
|---|---|---|
| `usbd.sys`'s folders with WINWDM's first | `vmm_modlib_test` | 15 of 172 |
| every library given the system's folders | `vmm_modlib_test` | 5 of 175 |
| one folder only looked in | `vmm_modlib_test` | 5 of 165 |
| a file opened and not read whole passed over | `vmm_modlib_test` | 6 of 177 |
| a file read and refused passed over for the next folder | `vmm_modlib_test` | 3 of 175 |
| NT: the next folder after any failure | `hpure_test` | 7 of 68 |
| NT: the table after any failure | `hpure_test` | 7 of 68 |
| NT: `STATUS_OBJECT_PATH_NOT_FOUND` not taken as absent | `hpure_test` | 3 of 68 |
| NT: `portcls.sys` taken as file-first | `hpure_test` | 1 of 68 |
| NT: the importing image's folder read from its first 200 characters only | `hpure_test` | 3 of 68 |

## 3. Not read

The guest readings of record 0024, section 5: on NT 4.0 and 3.51 a hosted driver importing `usbd.sys` with rdc-usb-windows' file in `System32\Drivers` and with none; on Windows 95 OSR2 the same with the file in `SYSTEM32\DRIVERS` and with none; on Windows 95 OSR2 with the USB supplement its own `USBD.SYS` with the `ntpnp.sys` names. None is taken; each waits for the combined guest round.
