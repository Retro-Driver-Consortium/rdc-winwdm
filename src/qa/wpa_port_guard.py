"""The release-program guard (mk/wpa.mk): build/WKWPASVC.EXE and
build/WKWPA.EXE are the port-linked programs the package and the release
carry, not built until the supplicant's port (wpa/port) is merged (design
record 0036, step 4). The guard that stops a target needing them is phony,
so it stops even when a build folder still holds a stub-linked program under
a release name, from before the .CHK split; such a stale program must never
reach the package, since its WkWpaStart always answers WKWPA_ERR_INIT.

    python3 qa/wpa_port_guard.py selftest

Run from src/, as make check runs it: each release name is tried once with a
stale copy in build/ and once with the name absent, and the build must stop
with the guard's message both times, so a stale copy cannot slip through as
nothing to be done. The files it makes are taken back before it returns.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
import subprocess
import sys

SRC = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RELEASE = ("build/WKWPASVC.EXE", "build/WKWPA.EXE")

failures = []


def check(ok, what):
    if not ok:
        failures.append(what)
        print("FAIL: " + what)


def make(target):
    r = subprocess.run(["make", target], cwd=SRC, capture_output=True, text=True)
    return r.returncode, r.stdout + r.stderr


def guard_fires(target, state):
    code, out = make(target)
    check(code != 0, "%s %s is refused (exit %d): %s" % (target, state, code, out.strip()))
    check("not merged yet" in out, "%s %s: the guard names the unmerged port: %s" % (target, state, out.strip()))


def selftest():
    build = os.path.join(SRC, "build")
    os.makedirs(build, exist_ok=True)
    for target in RELEASE:
        path = os.path.join(SRC, target)
        saved = None
        if os.path.isfile(path):
            with open(path, "rb") as f:
                saved = f.read()
        try:
            with open(path, "wb") as f:
                f.write(b"stale\n")
            guard_fires(target, "with a stale copy")
            os.remove(path)
            guard_fires(target, "when absent")
        finally:
            if os.path.exists(path):
                os.remove(path)
            if saved is not None:
                with open(path, "wb") as f:
                    f.write(saved)
    if failures:
        print("FAIL: %d of the checks failed" % len(failures))
        return 1
    print("PASS: the release-program guard stops the package for a stale copy and for a missing one.")
    return 0


if __name__ == "__main__":
    if sys.argv[1:] != ["selftest"]:
        raise SystemExit(__doc__)
    sys.exit(selftest())
