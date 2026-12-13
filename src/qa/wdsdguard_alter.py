"""Run the descriptor validators' VMM guard test against altered copies of wdmrtl.c.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""

import os
from pathlib import Path
import shlex
import subprocess
import tempfile

SRC = Path(__file__).resolve().parents[1]
ALTERED = (
    ("guard when either condition holds", "#define V_HAS_SEH (WkPlat31VmmVersion() == 0x0400 && WkSehNarrowed() && WkSehActive())",
     "#define V_HAS_SEH (WkSehNarrowed() || WkSehActive())"),
    ("guard on the range alone", "#define V_HAS_SEH (WkPlat31VmmVersion() == 0x0400 && WkSehNarrowed() && WkSehActive())",
     "#define V_HAS_SEH WkSehNarrowed()"),
    ("guard on the selector alone", "#define V_HAS_SEH (WkPlat31VmmVersion() == 0x0400 && WkSehNarrowed() && WkSehActive())",
     "#define V_HAS_SEH WkSehActive()"),
    ("guard on any VMM", "#define V_HAS_SEH (WkPlat31VmmVersion() == 0x0400 && WkSehNarrowed() && WkSehActive())",
     "#define V_HAS_SEH (WkSehNarrowed() && WkSehActive())"),
    ("guard from VMM 4.00 up", "#define V_HAS_SEH (WkPlat31VmmVersion() == 0x0400 && WkSehNarrowed() && WkSehActive())",
     "#define V_HAS_SEH (WkPlat31VmmVersion() >= 0x0400 && WkSehNarrowed() && WkSehActive())"),
    ("never guard the absolute validator", "    if (V_HAS_SEH) return guardedSecurityDescriptor(sd);",
     "    (void)guardedSecurityDescriptor;"),
    ("never guard the relative validators", "    if (V_HAS_SEH) return guardedRelative(input, length, required, strict);",
     "    (void)guardedRelative;"),
    ("skip the guard in the kernel's own validator",
     "    return checkedRelative(input, length, V_OWNER_INFORMATION, 1);",
     "    return validRelative(input, length, V_OWNER_INFORMATION, 1);"),
    ("skip the guard in the exported relative validator",
     "    return checkedRelative(input, length, required, 0);",
     "    return validRelative(input, length, required, 0);"),
)


def command(name, default):
    return shlex.split(os.environ.get(name, default))


def changed(source, old, new):
    assert source.count(old) == 1, old
    return source.replace(old, new)


def selftest():
    source = (SRC / "kernel/wdmrtl.c").read_text(encoding="ascii")
    cc = command("CC", "cc")
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        altered = root / "wdmrtl.c"
        binary = root / "guard"
        compile_c = cc + ["-DWK_HOST_TEST", "-DWK_VMM", "-DWK_SD_GUARD_TEST", "-I" + str(SRC / "kernel"),
                          "-I" + str(SRC / "include"), "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2",
                          SRC / "qa/wdmrtl_test.c", altered, SRC / "kernel/wdmsd.c", SRC / "host/hmathc.c",
                          "-o", binary]
        for label, old, new in (("control", None, None),) + ALTERED:
            altered.write_text(changed(source, old, new) if old else source, encoding="ascii")
            build = subprocess.run(compile_c, text=True, capture_output=True)
            if build.returncode:
                raise AssertionError(f"{label}: does not compile " + build.stderr)
            run = subprocess.run([binary], text=True, capture_output=True)
            if bool(run.returncode) != (old is not None):
                raise AssertionError(f"{label}: exit {run.returncode} " + run.stdout + run.stderr)
        compile_c[compile_c.index("-DWK_VMM")] = "-DWK_HOST"
        altered.write_text(source, encoding="ascii")
        subprocess.run(compile_c, check=True)
        subprocess.run([binary], check=True)
    print(f"wdsdguard_alter: NT and VMM controls passed, {len(ALTERED)} alterations of the descriptor guard rejected")


if __name__ == "__main__":
    selftest()
