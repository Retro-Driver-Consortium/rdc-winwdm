"""Show that the Windows 95 paging-name checks reject altered loaders
(design record 0187).

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
SPDX-License-Identifier: GPL-2.0-or-later

Each altered copy of kernel/vxd_loader.c must build and then fail
vmm_95ke_test.py's selftest, in its run, not its compile; a copy that does not
build, or that passes, fails this script.
"""
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import vmm_95ke_test  # noqa: E402

SRC = Path(__file__).resolve().parents[1]
LOADER = SRC / "kernel/vxd_loader.c"
# Each altered copy with the assertion of the fixture that must stop it.
ALTERED = (
    ("take the end of the range as inclusive",
     "module->Information.ImageBase < module->Information.ImageSize",
     "module->Information.ImageBase <= module->Information.ImageSize",
     "!page((PVOID)(ULONG_PTR)(bases[i] + sizes[i]))"),
    ("compare against an end that wraps at the top of the address space",
     "if ((ULONG_PTR)address - module->Information.ImageBase < module->Information.ImageSize) {",
     "if ((ULONG_PTR)address >= module->Information.ImageBase &&\r\n            (ULONG_PTR)address < (ULONG_PTR)module->Information.ImageBase + (ULONG_PTR)module->Information.ImageSize) {",
     "page(base) == base"),
    ("answer the address instead of the base",
     "base = (PVOID)(ULONG_PTR)module->Information.ImageBase;",
     "base = address;",
     "page((PVOID)(ULONG_PTR)(bases[i] + sizes[i] / 2)) == base"),
    ("take the HAL.DLL refusal out",
     "return !halModule ? (PVOID)win95PageEntireDriver : NULL;",
     "return (PVOID)win95PageEntireDriver;",
     '!WkLoaderLookup("hal.dll", "MmPageEntireDriver")'),
    ("leave a paging name in the refusal list",
     "\"MmAllocateNonCachedMemory\", \"MmFreeNonCachedMemory\",",
     "\"MmAllocateNonCachedMemory\", \"MmFreeNonCachedMemory\", \"MmResetDriverPaging\",",
     "page == (PAGE)win95PageEntireDriver && reset == (RESET)win95ResetDriverPaging"),
    ("leave the interrupt mask set",
     "    WkRestoreInterrupts(old);\r\n    return base;",
     "    (void)old;\r\n    return base;",
     "!pagingMasked"),
    ("walk the list without masking interrupts",
     "    KIRQL old = WkMaskInterrupts();\r\n    for (module = mappedImages;",
     "    KIRQL old = 0;\r\n    for (module = mappedImages;",
     "pagingMaskCalls == i + 1"),
)


def read(path):
    with open(path, encoding="ascii", newline="") as stream:
        return stream.read()


def main():
    text = read(LOADER)
    vmm_95ke_test.selftest(LOADER)
    failures = 0
    with tempfile.TemporaryDirectory() as directory:
        for name, old, new, expected in ALTERED:
            if text.count(old) != 1:
                print("vmm_paging95_alter: %s: the text to alter is not there once" % name)
                failures += 1
                continue
            altered = Path(directory) / "vxd_loader.c"
            with open(altered, "w", encoding="ascii", newline="") as stream:
                stream.write(text.replace(old, new))
            try:
                vmm_95ke_test.selftest(altered, source_checks=False)
            except subprocess.CalledProcessError as error:
                built = "-o" not in error.cmd
                said = (error.stderr or b"").decode("ascii", "replace")
                if built and expected in said:
                    continue
                print("vmm_paging95_alter: %s: %s" % (name, "failed elsewhere: " + said.strip()[-300:]
                                                     if built else "did not build"))
            else:
                print("vmm_paging95_alter: %s: passed the check" % name)
            failures += 1
    if failures:
        sys.exit(1)
    print("vmm_paging95_alter: %d altered loaders, each stopped by its named check" % len(ALTERED))


if __name__ == "__main__":
    main()
