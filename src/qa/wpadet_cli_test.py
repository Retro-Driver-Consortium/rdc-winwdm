#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
"""Run the detector's file interface on a Win32 host, without loading drivers.

    python3 src/qa/wpadet_cli_test.py src/build/WPADET.EXE
"""
from pathlib import Path
import subprocess
import sys
import tempfile


def main():
    if len(sys.argv) != 2:
        print(__doc__.strip())
        return 2
    exe = str(Path(sys.argv[1]).resolve())
    with tempfile.TemporaryDirectory(prefix="wpadet-cli-") as folder:
        root = Path(folder)
        add = bytes((0x1d, 1, 1, 0x0d))
        auth = bytes((0x18, 1, 1, 0x0d))
        for name, data in (("both.bin", b"0" * 4094 + add + auth),
                           ("one.bin", add), ("other.bin", auth),
                           ("none.bin", b"none"), ("empty.bin", b"")):
            (root / name).write_bytes(data)
        cases = (([], 2), (["both.bin"], 0), (["one.bin", "other.bin"], 1),
                 (["none.bin", "both.bin"], 0), (["absent.bin"], 1),
                 (["empty.bin"], 1), (["absent.bin", "both.bin"], 0))
        for names, want in cases:
            result = subprocess.run([exe] + [str(root / n) for n in names])
            if result.returncode != want:
                print("wpadet_cli_test: %s returned %d, expected %d" %
                      (names, result.returncode, want))
                return 1
    print("wpadet_cli_test: 7 cases passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
