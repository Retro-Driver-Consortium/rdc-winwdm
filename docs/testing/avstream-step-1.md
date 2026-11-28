# AVStream Step 1 ABI and import checks

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1. Licensed under CC BY 4.0 (SPDX-License-Identifier: CC-BY-4.0); see LICENSE-docs.md.

The original build-host reading for design record 0050, section 6, step 1, read commit `6fc2eaafb35b5768b0740bf93ed57b69b25c247f`. The step 1 follow-up in `ae41b783c55d67195090d90cde30e9f816f0a97e` repeated the ABI and import checks and ran the linker fixture. The camera image is XP Professional SP3 x86 `usbvideo.sys` 5.1.2600.5512. The inventory gives its hash and the original demand and coverage readings. [Design record 0050](../design/0050-avstream.md), [AVStream inventory](avstream-inventory.md)

## Target ABI

From the repository root, run `python -B src/installer/build_msvc.py class host` with the build guide's kit settings. This used MSVC 6.0 (compiler 12.00.8804), Windows 2000 DDK 5.00.2195 and NT 4.0 DDK 4.00.1381. The `class` group compiles `src/qa/avstream_abi.c` with the driver's x86 packing, calling convention and warnings-as-errors. It checks object and descriptor sizes, their member offsets and the types of dispatch, clock, allocator and other callbacks. [Build guide](../build.md)

For the reference compile, use PowerShell and Python 3.14.4 from the repository root. Set `WK_MSVC6` and `WK_W2KDDK` as above and `WK_XPDDK` to the extracted Windows XP DDK 5.1.2600.1106 root containing `inc` and `lib`. The compile uses the normal driver flags with `-DWK_AVS_XP_REFERENCE` and puts the XP kit's `inc/crt` first. The provenance record gives the XP file hashes. [AVStream provenance](../legal-provenance.md#avstream)

```powershell
@'
import os
import sys
from pathlib import Path
from types import SimpleNamespace

sys.path.insert(0, "src/installer")
from build_msvc import Build

build = Build(SimpleNamespace(src="src", out="src/build", msvc=os.environ["WK_MSVC6"],
                             w2kddk=os.environ["WK_W2KDDK"], nt4ddk=None,
                             nasm=None, jwlink=None, watcom=None, keep_going=False))
xp_inc = Path(os.environ["WK_XPDDK"]).resolve() / "inc" / "crt"
build.cc("avstream_abi_xp_reference", "qa/avstream_abi.c",
         ["-I" + str(xp_inc), "-DWK_AVS_XP_REFERENCE"] + build.ddk())
print("AVStream XP reference fixture compiled")
'@ | python -B -
```

The command exited 0 and printed `AVStream XP reference fixture compiled`. The compile log `src/build/msvc-logs/avstream_abi_xp_reference.log` contained only `avstream_abi.c`.

For the decorated-name comparison, run from the repository root on Linux with `WK_XPDDK` exported to the same kit's root. This used Python 3.14.4 and GNU Binutils 2.46. The comparison checks the exact x86 import symbol, including the argument byte count, for each map entry.

```sh
python3 -B - <<'PY'
import os
import sys
from pathlib import Path
from subprocess import check_output

sys.path.insert(0, "src/qa")
from avstream_imports import MAP, MAP_ROW, load_demand, load_surface

_, coverage = load_demand()
load_surface(coverage)
rows = MAP_ROW.findall(MAP.read_text(encoding="ascii"))
expected = {f"__imp__{name}@{size}" for _, name, size in rows}
library = Path(os.environ["WK_XPDDK"]) / "lib" / "wxp" / "i386" / "ks.lib"
listing = check_output(["nm", "--extern-only", "--defined-only", "--format=posix",
                        str(library)], encoding="ascii")
symbols = {line.split()[0] for line in listing.splitlines() if line.startswith("__imp_")}
missing = expected - symbols
print(f"{len(expected) - len(missing)}/{len(expected)} decorated imports match XP ks.lib")
if missing:
    sys.exit("Missing: " + ", ".join(sorted(missing)))
PY
```

The command exited 0 and printed `63/63 decorated imports match XP ks.lib`.

## Hosted KS binding

At step 1, `KS.SYS` had 68 named exports, including the five legacy functions at ordinals 1 through 5. The other 63 exports reported their name and owning implementation step and took no object or caller state. On NT 3.1 through 4.0, WDMHOST is the sole KS provider for hosted drivers under design record 0050, section 3, and design record 0024, question 141. Its built-in table owns those imports even when a loaded module named `ks.sys` exports one of the deferred names.

The step 1 `avstream_bind_test` checked exact spellings and refusal steps, then called the hosted loader's `link()` with a fake PE import table and a mock loaded `ks.sys` that could export `KsInitializeDriver`. With one missing import, the link returned `STATUS_PROCEDURE_NOT_FOUND`. It logged `unavailable KS.SYS!KsInitializeDriver (AVStream step 2)`, left that import's address slot untouched and bound the following legacy import through the host table. No lookup reached the mock module. A legacy-only table linked without a diagnostic. The inventory test checked the union and used missing HAL and USBD names to exercise the import check's non-KS diagnostics.

The linker fixture failed on two temporary copies of the loader, one with the deferred import's missing-count increment removed and one with its diagnostic changed.

Step 2 implements the routines assigned to it. The current fixture uses `KsStreamPointerClone` for the step 3 refusal and checks that `KsInitializeDriver` now binds through WDMHOST. [Step 2 record](avstream-step-2.md#target-images-and-import-checks)

## Camera imports

From `src`, run the binding check with the kernel and HAL images in the layout used by `qa/host_resolve.py`.

```text
python3 -B qa/avstream_imports.py --exports <NT-image-root> --camera <XP-SP3-usbvideo.sys>
```

The ordinary and delay import reader and the PE32 ordinary import reader agreed with the 90 recorded module/name pairs. The NT inputs were these x86 images, identified by SHA-256.

| System | NTOSKRNL.EXE | HAL.DLL |
|---|---|---|
| NT 3.10.511.1 | `3a73765d37b3254ae711a9043cdcd03ba1d22a3ca6b12737775224dbc99a305f` | `301e7d13fb7c120657be7d911996aeeefe2ec4e6b944fbc6db163ecffb12d872c` |
| NT 3.50.807 | `53fbab64fc65db823540bb6987ffeac0b869b09744739c94eb5cdd1ecf3eea58` | `14204502601c03bbfffa24a7688926b80cf38b21b0bfafaced2614c7a2eb05f5` |
| NT 3.51.1057.1 | `16a0f9e28f3e8fba93ff5383cb477667a0dc11b5726ca36805c5545836f20fe1` | `29b9283b47a1a451e3143ee9d2aab2409215cdf81aa86b8b87b4c59e7a4e351c` |
| NT 4.00.1381 SP1 | `50732823246e25e6165cc309aeb6291b062e3c7f2c5cffeb6ee7c21d3b5869af` | `63de7f6ce3504f26519ca0ebec5de8ffe01a533020aedc6bcff3d4989aa452a5` |

Each read resolved all 50 kernel, two HAL and three USBD names using the system images and the host's built-in tables, with the host's USBD table used for the no-file case. The gate exited 1 on the 35 deferred KS imports and named each, 26 assigned to step 2 and nine to step 3. There were zero unresolved non-KS imports. The normal host loader checks the selected USBD file first when one exists. With `--usbd` and the built `USBD.SYS` selected instead, all three names resolved again.

## Build checks

`make check` passed on x86-64 Linux with GCC 15.2.0, GNU Make 4.4.1 and Python 3.14.4. It ran the C binding test and the AVStream inventory self-test and checked imports for 24 images, including the two WPA test miniports. `make imports` held 39 images to their import lists and `make imports-package` held 21 to theirs. The staged `AUDIO/KS.SYS` matched the built image byte for byte. `scripts/check-text.py`, `scripts/check-lists.py` and `scripts/check-kits.py` passed.

The readings cover linkage and the Step 1 refusal paths. Camera startup, USBD file selection in a guest, WMI tracing behavior, and capture are owed.
