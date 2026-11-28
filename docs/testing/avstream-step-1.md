# AVStream Step 1 ABI and import checks

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

Single build-host reading for [design record 0050](../design/0050-avstream.md), section 6, step 1. The [AVStream inventory](avstream-inventory.md) identifies the XP SP3 x86 camera binary and the original demand and coverage readings.

## Target ABI

From the repository root, run `python -B src/installer/build_msvc.py class host` under the toolchain settings in [the build guide](../build.md). The `class` group compiles `src/qa/avstream_abi.c` with the driver's x86 packing, calling convention and warnings-as-errors. It checks object and descriptor sizes, their member offsets and the types of dispatch, clock, allocator and other callbacks. The same fixture passed with `-DWK_AVS_XP_REFERENCE` and the recorded XP DDK's `inc/crt` placed first in the include path. The names and argument byte counts of all 63 entries match the decorated names of that kit's `lib/wxp/i386/ks.lib`. See [AVStream provenance](../legal-provenance.md#avstream).

The new `KS.SYS` has 68 named exports, including the five legacy functions at ordinals 1 through 5. The other 63 exports report their name and owning implementation step and take no object or caller state. The hosted loader refuses binding to those names and reports the step for each one. The hosted C test checks exact spellings and refusal steps. The inventory test checks the union and uses missing HAL and USBD names to exercise the import check's non-KS diagnostics.

## Camera imports

From `src`, run the binding check with the kernel and HAL images in the layout used by `qa/host_resolve.py`.

```text
python3 -B qa/avstream_imports.py --exports <NT-image-root> --camera <XP-SP3-usbvideo.sys>
```

The ordinary and delay import reader and the PE32 ordinary import reader agreed with the 90 recorded module/name pairs. The NT inputs were these x86 images, identified by SHA-256.

| System | NTOSKRNL.EXE | HAL.DLL |
|---|---|---|
| NT 3.1 | `3a73765d37b3254ae711a9043cdcd03ba1d22a3ca6b12737775224dbc99a305f` | `301e7d13fb7c120657be7d911996aeeefe2ec4e6b944fbc6db163ecffb12d872c` |
| NT 3.50 | `53fbab64fc65db823540bb6987ffeac0b869b09744739c94eb5cdd1ecf3eea58` | `14204502601c03bbfffa24a7688926b80cf38b21b0bfafaced2614c7a2eb05f5` |
| NT 3.51 | `16a0f9e28f3e8fba93ff5383cb477667a0dc11b5726ca36805c5545836f20fe1` | `29b9283b47a1a451e3143ee9d2aab2409215cdf81aa86b8b87b4c59e7a4e351c` |
| NT 4.0 | `50732823246e25e6165cc309aeb6291b062e3c7f2c5cffeb6ee7c21d3b5869af` | `63de7f6ce3504f26519ca0ebec5de8ffe01a533020aedc6bcff3d4989aa452a5` |

Each read resolved all 50 kernel, two HAL and three USBD names using the system images and the host's built-in tables, with the host's USBD table used for the no-file case. The gate exited 1 on the 35 deferred KS imports and named each, 26 assigned to step 2 and nine to step 3. There were zero unresolved non-KS imports. The normal host loader checks the selected USBD file first when one exists. With `--usbd` and the built `USBD.SYS` selected instead, all three names resolved again.

## Build checks

`make check` passed, including the C binding test, the AVStream inventory self-test, and the import check of 22 built NE and LE images. `make imports` held 39 images to their import lists and `make imports-package` held 21 to theirs. The staged `AUDIO/KS.SYS` matched the built image byte for byte. `scripts/check-text.py`, `scripts/check-lists.py` and `scripts/check-kits.py` passed.

The readings cover linkage and the Step 1 refusal paths. Camera startup, USBD file selection in a guest, WMI tracing behavior, and capture are owed.
