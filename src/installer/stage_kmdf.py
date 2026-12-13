"""stage_kmdf.py - put Microsoft's KMDF 1.9 coinstaller and its licence terms
into build/kmdf for DESKTOP Setup (design record 0100).

    python3 installer/stage_kmdf.py (--wdf DIR | --verify [--quiet]) [--build DIR]

DIR is the redist/wdf folder of the Windows Driver Kit 8.1. Both Microsoft
files must match their pinned SHA-256 before they are staged. With --verify,
check the staged copies against the same digests without writing files.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import hashlib
import sys
from pathlib import Path
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
FILES = (
    ("x86/WdfCoInstaller01009.dll", "WdfCoInstaller01009.dll",
     "7a6bf1f950684381205c717a51af2d9c81b203cb1f3db0006a4602e2df675c77"),
    ("license.rtf", "WDF-LICENSE.RTF",
     "68421cbf5aff522e2660d812220458b475dfee6d2e66363cf66c7144e956529e"),
)


def main(argv):
    parser = argparse.ArgumentParser()
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--wdf", type=Path, help="WDK 8.1 redist/wdf folder")
    mode.add_argument("--verify", action="store_true", help="check the staged files")
    parser.add_argument("--quiet", action="store_true", help="with --verify, say nothing on a missing or changed file (the caller then stages); the final check before NSIS is not quiet")
    parser.add_argument("--build", type=Path, default=HERE.parent / "build")
    args = parser.parse_args(argv)
    out = args.build / "kmdf"
    inputs = []

    try:
        for source, name, want in FILES:
            path = out / name if args.verify else args.wdf / source
            data = path.read_bytes()
            if hashlib.sha256(data).hexdigest() != want:
                if not (args.verify and args.quiet):
                    print("stage_kmdf: %s is not the expected Microsoft file (SHA-256 %s)"
                          % (path, want), file=sys.stderr)
                return 1
            inputs.append((name, data))
        if not args.verify:
            out.mkdir(parents=True, exist_ok=True)
            with TemporaryDirectory(dir=out) as scratch:
                temporary = Path(scratch)
                for name, data in inputs:
                    (temporary / name).write_bytes(data)
                for name, _ in inputs:
                    (temporary / name).replace(out / name)
                    print("stage_kmdf: %s" % name)
    except OSError as e:
        if not (args.verify and args.quiet):
            print("stage_kmdf: %s" % e, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
