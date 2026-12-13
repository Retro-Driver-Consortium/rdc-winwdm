# Exercise the Windows 95 backend's handshake with the NDIS host
# (kernel/vxd_loader.c's ndisLookup; record 0030, section 3.4f) with the
# native C compiler, and show altered copies of it fail.
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile


SRC = Path(__file__).resolve().parents[1]
HANDSHAKE = "                ((VOID (NTAPI *)(PVOID))deleted)(NULL);\n"
HOOKS = ("                WkNdisDeviceDeletingHook = (PVOID (NTAPI *)(PDEVICE_OBJECT))deleting;\n"
         "                WkNdisDeviceDeletedHook = (VOID (NTAPI *)(PVOID))deleted;\n")
ALTERATIONS = (
    ("no handshake", HANDSHAKE, "", 'steps, "HN"'),
    ("hooks before the handshake", HANDSHAKE + HOOKS, HOOKS + HANDSHAKE, "!WkNdisDeviceDeletingHook"),
    ("hooks without the question", "if (deleted && deleting && !WkNdisDeviceDeletedHook)",
     "if (deleted && !WkNdisDeviceDeletedHook)", "!WkNdisDeviceDeletingHook && !WkNdisDeviceDeletedHook"),
)


def extract(source):
    return re.search(r"^static PVOID ndisLookup\(const char \*name\)\n\{.*?^\}", source, re.M | re.S)[0]


def main():
    code = extract((SRC / "kernel/vxd_loader.c").read_text(encoding="ascii"))
    cc = shlex.split(os.environ.get("CC", "cc"))
    with tempfile.TemporaryDirectory(dir=os.environ.get("TEMP", SRC / "build")) as path:
        path = Path(path)
        header = path / "vxd_ndis_report_under_test.h"
        exe = path / ("vxd_ndis_report_test.exe" if os.name == "nt" else "vxd_ndis_report_test")

        def run(source):
            header.write_text(source, encoding="ascii")
            subprocess.run(cc + ["-std=c89", "-Wall", "-Wextra", "-Werror", "-O2", "-I", str(path),
                                 str(SRC / "qa/vxd_ndis_report_test.c"), "-o", str(exe)], check=True)
            return subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)

        result = run(code)
        if result.returncode:
            sys.exit(result.stdout or result.stderr)
        print(result.stdout, end="")
        for name, old, new, diagnostic in ALTERATIONS:
            if code.count(old) != 1:
                sys.exit("alteration must match once: " + name)
            result = run(code.replace(old, new, 1))
            if (result.returncode != 1 or not result.stdout.startswith("line ") or
                    diagnostic not in result.stdout):
                sys.exit("altered copy survived: " + name)
        print(f"vxd_ndis_report_test: {len(ALTERATIONS)} altered copies caught")


if __name__ == "__main__":
    main()
