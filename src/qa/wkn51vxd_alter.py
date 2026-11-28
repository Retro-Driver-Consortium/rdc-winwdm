"""Check that the fake loader and native library tests detect regressions.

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


LIBRARY_ALTERED = (
    ("omit lock initialization", "KeInitializeSpinLock(&lock);\n    return 0;", "return 0;"),
    ("retain the old publication", "published = names;", "if (!published) published = names;"),
    ("include the first unpublished name", "i < publishedCount;", "i < publishedCount + (published != NULL);"),
    ("fold the published name", "equal(published[i].Name, ascii, 0)", "equal(published[i].Name, ascii, 1)"),
)
MAPPER_ALTERED = (
    ("use the safe mapper on Second Edition", "(void)priority;\n    NdisQueryBuffer(buffer, address, length);",
     "NdisQueryBufferSafe(buffer, address, length, priority);"),
)
SAFE_ALTERED = (
    ("use the legacy mapper on Me", "NdisQueryBufferSafe(buffer, address, length, priority);",
     "(void)priority; NdisQueryBuffer(buffer, address, length);"),
    ("lose the mapping priority", "NdisQueryBufferSafe(buffer, address, length, priority);",
     "NdisQueryBufferSafe(buffer, address, length, 0); (void)priority;"),
    ("discard copied bytes on mapping failure", "if (!dv || !sv) break;", "if (!dv || !sv) { *done = 0; break; }"),
)


def check_altered(original, source, exe, command, altered):
    for label, old, new in (("unaltered", "", ""),) + altered:
        if old and original.count(old) != 1:
            raise RuntimeError(f"{label}: expected one original")
        source.write_text(original.replace(old, new, 1) if old else original, encoding="ascii")
        subprocess.run(command, check=True)
        trial = subprocess.run([str(exe)], capture_output=True)
        if trial.returncode != bool(old):
            print(trial.stdout.decode("ascii", errors="replace"), end="")
            raise RuntimeError(f"{label}: unexpected exit {trial.returncode}")


def main():
    platform = (SRC / "kernel/wkw120vxd_plat.c").read_text(encoding="ascii")
    library = (SRC / "ndis/wkn51.c").read_text(encoding="ascii")
    compiler = shlex.split(os.environ.get("CC", "cc")) + ["-std=c11", "-Wall", "-Wextra", "-Werror"]
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        subprocess.run([sys.executable, "-B", str(SRC / "installer/wkn51list.py"), str(root)], check=True)
        source = root / "altered.c"
        exe = root / ("test.exe" if os.name == "nt" else "test")
        command = compiler + [
            "-DWK_N51_VXD", "-I" + str(root), "-I" + str(SRC / "kernel"), "-I" + str(SRC / "include"),
            str(SRC / "qa/wkn51vxd_test.c"), str(SRC / "kernel/wkw120vxd.c"),
            str(root / "wkn51names.c"), str(source), "-o", str(exe),
        ]
        check_altered(platform, source, exe, command, ALTERED)
        command = compiler + [
            "-DWK51_TEST", "-DWK51_9X", "-I" + str(SRC / "ndis"),
            str(SRC / "qa/wkn51lib_test.c"), str(SRC / "ndis/ndis51.c"), str(source), "-o", str(exe),
        ]
        check_altered(library, source, exe, command, LIBRARY_ALTERED + MAPPER_ALTERED)
        check_altered(library, source, exe, command + ["-DWK51_QUERY_SAFE"], SAFE_ALTERED)
    print(f"wkn51vxd altered copies: {len(ALTERED)} caught")
    print(f"wkn51 library altered copies: {len(LIBRARY_ALTERED + MAPPER_ALTERED + SAFE_ALTERED)} caught")


if __name__ == "__main__":
    main()
