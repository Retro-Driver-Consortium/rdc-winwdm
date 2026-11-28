"""Check that the fake loader detects startup regressions.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
import shlex
import subprocess
import sys
import tempfile
from pathlib import Path

SRC = Path(__file__).resolve().parents[1]
ALTERED = (
    ("skip native gate", "if (wkReadDetection(WKN51_NATIVE_NDIS) != 1)", "if (wkReadDetection(WKN51_NATIVE_NDIS) > 1)"),
    ("choose common buffer mapper on Me", 'safe ? "WKN51M.SYS" : common', "safe ? common : common"),
    ("allow an unknown detector", "if (answer < 0) return (const char *)0;", "if (answer < 0) answer = 0;"),
    ("keep a native name", "return wkN51Detection[number - 1];", "return 0;"),
    ("ignore detector release failure", "if (!module || WkW120PeldrFreeModule(module, 0) != 0) return -1;",
     "if (!module) return -1;"),
)


def main():
    platform = (SRC / "kernel/wkw120vxd_plat.c").read_text(encoding="ascii")
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        subprocess.run([sys.executable, "-B", str(SRC / "installer/wkn51list.py"), str(root)], check=True)
        source = root / "platform.c"
        exe = root / ("test.exe" if os.name == "nt" else "test")
        command = shlex.split(os.environ.get("CC", "cc")) + [
            "-std=c11", "-Wall", "-Wextra", "-Werror", "-DWK_N51_VXD", "-I" + str(root),
            "-I" + str(SRC / "kernel"), "-I" + str(SRC / "include"), str(SRC / "qa/wkn51vxd_test.c"),
            str(SRC / "kernel/wkw120vxd.c"), str(root / "wkn51names.c"), str(source), "-o", str(exe),
        ]
        for label, old, new in (("unaltered", "", ""),) + ALTERED:
            if old and platform.count(old) != 1:
                raise RuntimeError(f"{label}: expected one original")
            source.write_text(platform.replace(old, new, 1) if old else platform, encoding="ascii")
            subprocess.run(command, check=True)
            trial = subprocess.run([str(exe)], capture_output=True)
            if trial.returncode != bool(old):
                print(trial.stdout.decode("ascii", errors="replace"), end="")
                raise RuntimeError(f"{label}: unexpected exit {trial.returncode}")
    print(f"wkn51vxd altered copies: {len(ALTERED)} caught")


if __name__ == "__main__":
    main()
