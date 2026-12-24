#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

"""DESKTOP Setup's SHA-256 through RDCSHA.DLL (installer/setup_sha256.nsh,
rt/rdcsha.c), in a silent NSIS program that shows no window: each digest
against Python's, what gives "", the registers, and that the DLL is not left
behind. The sizes together take the script's own SHA-256 minutes, so the time
limit fails a Setup that does not use the DLL.

  python qa/rdcsha_test.py [--dll build/RDCSHA.DLL]

It needs Windows, makensis and the built DLL; without one it says so and
reads nothing.
"""

import argparse
import hashlib
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

SRC = Path(__file__).resolve().parents[1]
LIMIT_SECONDS = 60
SIZES = (0, 1, 55, 56, 63, 64, 65, 2047, 2048, 2049, 70000, 1048576, 8388608)

HEAD = r"""Unicode false
Name rdcsha
OutFile rdcsha.exe
SilentInstall silent
RequestExecutionLevel user
!include LogicLib.nsh
!define KMDF_SHA_DLL "@DLL@"
!include "@NSH@"
!insertmacro KmdfSha256Function ""
!macro Hash name
  System::Call 'kernel32::CreateFile(t "$EXEDIR\${name}", i 0x80000000, i 1, p 0, i 3, i 0, p 0) p .r7'
  StrCpy $0 "zero"
  StrCpy $1 "one"
  StrCpy $2 "two"
  Push $7
  Call KmdfSha256
  Pop $3
  FileWrite $9 "${name} $3 $0 $1 $2$\r$\n"
  System::Call 'kernel32::CloseHandle(p r7)'
!macroend
Section
  FileOpen $9 "$EXEDIR\result.txt" w
  InitPluginsDir
  FileWrite $9 "plugins $PLUGINSDIR$\r$\n"
"""


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--dll", default=str(SRC / "build" / "RDCSHA.DLL"))
    args = parser.parse_args()
    makensis = shutil.which("makensis")
    if os.name != "nt" or not makensis or not Path(args.dll).is_file():
        print("rdcsha_test: not run (needs Windows, makensis and the built RDCSHA.DLL)")
        return 0
    with tempfile.TemporaryDirectory(prefix="rdcsha-") as temp:
        scratch = Path(temp)
        script = HEAD.replace("@DLL@", str(Path(args.dll).resolve())).replace(
            "@NSH@", str(SRC / "installer" / "setup_sha256.nsh"))
        expected = {}
        for size in SIZES + (8388609,):
            name = "f%d" % size
            data = (bytes(range(251)) * (size // 251 + 1))[:size]
            (scratch / name).write_bytes(data)
            expected[name] = hashlib.sha256(data).hexdigest().upper() if size <= 8388608 else ""
            script += '  !insertmacro Hash "%s"\n' % name
        expected["absent"] = ""          # CreateFile's -1
        script += '  !insertmacro Hash "absent"\n  FileClose $9\nSectionEnd\n'
        (scratch / "rdcsha.nsi").write_text(script, encoding="ascii")
        own = scratch / "temp"
        own.mkdir()
        environment = dict(os.environ, TEMP=str(own), TMP=str(own))
        subprocess.run([makensis, "/V2", "rdcsha.nsi"], cwd=scratch, env=environment, check=True)
        subprocess.run([str(scratch / "rdcsha.exe"), "/S"], cwd=scratch, env=environment,
                       check=True, timeout=LIMIT_SECONDS)
        lines = (scratch / "result.txt").read_text(encoding="ascii").splitlines()
        plugins = Path(lines[0].partition(" ")[2])
        read = {}
        for line in lines[1:]:
            name, digest, *registers = line.split(" ")
            if registers != ["zero", "one", "two"]:
                raise SystemExit("rdcsha_test: %s changed a register: %r" % (name, registers))
            read[name] = digest
        if read != expected:
            raise SystemExit("rdcsha_test: %r" % {n: read.get(n) for n in expected if read.get(n) != expected[n]})
        if plugins.exists():
            raise SystemExit("rdcsha_test: %s is left, so the DLL was not freed" % plugins)
    print("rdcsha_test: %d files passed" % len(expected))
    return 0


if __name__ == "__main__":
    sys.exit(main())
