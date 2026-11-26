#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
"""Compile and run the detector test against altered copies, each caught.

    python3 src/qa/wpadet_alter.py [--cc gcc]
"""
import argparse
from pathlib import Path
import subprocess
import tempfile

SRC = Path(__file__).resolve().parent.parent
COPIES = (
    ("either-oid", "state->found == 3", "state->found != 0"),
    ("add-key", "== 0x1d", "== 0x1c"),
    ("auth-mode", "== 0x18", "== 0x19"),
    ("byte-order", "state->window[3] == 0x0d", "state->window[3] == 0x0e"),
    ("first-window", "state->count == 4 &&", "i >= 4 && state->count == 4 &&"),
    ("last-byte", "i < size;", "i + 1 < size;"),
    ("read-boundary", "size_t i;", "size_t i; state->count = 0;"),
    ("file-boundary", "state->found = 0;", "state->found = 1;"),
)


def run(cc, work, source):
    copy = work / "wpadet.c"
    copy.write_text(source, encoding="ascii")
    exe = work / "wpadet_test.exe"
    result = subprocess.run([cc, "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                             "-I" + str(SRC / "wpa"), str(SRC / "qa/wpadet_test.c"),
                             str(copy), "-o", str(exe)], capture_output=True, text=True)
    if result.returncode:
        raise RuntimeError(result.stdout + result.stderr)
    return subprocess.run([str(exe)], capture_output=True).returncode


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default="gcc")
    args = parser.parse_args()
    source = (SRC / "wpa/wpadet.c").read_text(encoding="ascii")
    caught = 0
    with tempfile.TemporaryDirectory(prefix="wpadet-") as folder:
        work = Path(folder)
        if run(args.cc, work, source):
            raise RuntimeError("unaltered detector failed")
        for name, old, new in COPIES:
            if source.count(old) != 1:
                raise RuntimeError("alteration text is not unique: " + name)
            if run(args.cc, work, source.replace(old, new)):
                print("caught " + name)
                caught += 1
            else:
                print("SURVIVED " + name)
    print("wpadet_alter: %d altered copies, %d caught, %d survived" %
          (len(COPIES), caught, len(COPIES) - caught))
    return int(caught != len(COPIES))


if __name__ == "__main__":
    raise SystemExit(main())
