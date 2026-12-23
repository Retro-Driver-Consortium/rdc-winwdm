"""Show that the VxDs' KMDF route tests reject a Microsoft route served again.

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
SPDX-License-Identifier: GPL-2.0-or-later

Record 0180, section 5: Route = microsoft is off on each VxD. Each altered
copy serves it as the own route again; its host test must fail on the
check named. The make rule passes the compilers and flags of the two suites.
"""

import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]

# (label, source, its suite, [(old, new)], the failing check)
ALTERED = (
    ("WKW120.VXD serves Route = microsoft", "kernel/wkw120vxd_plat.c", "plat",
     [('rc == WKW120_ERROR_FILE_NOT_FOUND || (!rc && WkLibSameName(route, "microsoft"))',
       "rc == WKW120_ERROR_FILE_NOT_FOUND"),
      ('if (rc || !WkLibSameName(route, "own")) {',
       'if (rc || (!WkLibSameName(route, "own") && !WkLibSameName(route, "microsoft"))) {')],
     "wkKmdfReadRoute(1) == WK_KMDF_ROUTE_OFF"),
    ("WINWDM.386 serves Route = microsoft", "kernel/vxd_libinit.h", "modlib",
     [('error == WK_ERROR_FILE_NOT_FOUND || (error == WK_ERROR_SUCCESS && WkLibSameName(route, "microsoft"))',
       "error == WK_ERROR_FILE_NOT_FOUND"),
      ('if (error != WK_ERROR_SUCCESS || !WkLibSameName(route, "own")) {',
       'if (error != WK_ERROR_SUCCESS || (!WkLibSameName(route, "own") && !WkLibSameName(route, "microsoft"))) {')],
     "WkLibKmdfRoute(&own) == WK_KMDF_ROUTE_OFF"),
)


def command(name):
    value = os.environ.get(name)
    if not value:
        raise SystemExit(f"kmdf_route_alter: {name} is not set; run it through make")
    return shlex.split(value)


def changed(source, edits):
    for old, new in edits:
        assert source.count(old) == 1, old
        source = source.replace(old, new)
    return source


def build(suite, directory, altered):
    binary = directory / f"{suite}_test"
    if suite == "plat":
        args = command("PLAT_CC")
        if altered:
            args.append(f'-DWKW120_PLAT_SOURCE="{altered}"')
        args += command("PLAT_SOURCES") + ["-o", str(binary)]
    else:
        # The altered header comes first on the include path; the suite's
        # own folder holds no copy of it.
        args = command("MODLIB_CC")
        if altered:
            args.insert(1, f"-I{altered.parent}")
        args += ["qa/vmm_modlib_test.c", "rt/rtsha256.c", "-o", str(binary)]
    result = subprocess.run(args, cwd=SRC, text=True, capture_output=True)
    if result.returncode:
        raise AssertionError(f"{shlex.join(args)}\n{result.stdout}{result.stderr}")
    return binary


def run(binary):
    return subprocess.run([str(binary)], cwd=SRC, text=True, capture_output=True, timeout=600)


def selftest():
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        for suite in ("plat", "modlib"):
            result = run(build(suite, root, None))
            if result.returncode:
                raise AssertionError(f"control {suite}: exit {result.returncode}\n{result.stdout}")
        for label, path, suite, edits, failing in ALTERED:
            folder = root / suite
            folder.mkdir(exist_ok=True)
            altered = folder / Path(path).name
            altered.write_text(changed((SRC / path).read_text(encoding="ascii"), edits), encoding="ascii")
            result = run(build(suite, folder, altered))
            lines = [line for line in result.stdout.splitlines() if line.startswith("FAIL ")]
            if result.returncode != 1 or not any(failing in line for line in lines):
                raise AssertionError(f"{label}: expected a failing {failing!r}, got exit "
                                     f"{result.returncode}\n{result.stdout}")
            print(f"kmdf_route_alter: {label}: " + next(line for line in lines if failing in line))
    print(f"kmdf_route_alter: controls passed, {len(ALTERED)} alterations rejected")


if __name__ == "__main__":
    if sys.argv[1:] != ["selftest"]:
        raise SystemExit("usage: kmdf_route_alter.py selftest")
    selftest()
