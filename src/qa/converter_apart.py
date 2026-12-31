#!/usr/bin/env python3
"""A change of the INF converter alone leaves every Explorer Setup byte for byte
as it was (design record 0219). Each level's Setup is compiled three times from
one source: over one converter, over another, and over another HOSTCTL.EXE,
which has to change it. Stand-ins for the packed files unless --build names a
finished build, of which a copy is used. Needs makensis.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import hashlib
from pathlib import Path
import shutil
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(SRC / "installer"))
import check_nsis  # noqa: E402

CONVERTER = ("INFCONV.EXE", "INFCONVC.EXE")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--makensis", default="makensis")
    parser.add_argument("--build", type=Path)
    parser.add_argument("--levels", nargs="+", default=check_nsis.KIT_LEVELS, choices=check_nsis.KIT_LEVELS)
    args = parser.parse_args()
    faults = 0
    with tempfile.TemporaryDirectory(prefix="converter-apart-") as folder:
        build = Path(folder) / "build"
        if args.build:
            shutil.copytree(args.build, build)
        else:
            build.mkdir()
            check_nsis.dummy_inputs(str(build))
        scratch = check_nsis.make_scratch(folder)
        check_nsis.prepare(scratch, str(build))

        def put(leaf, data):
            (build / leaf).unlink(missing_ok=True)
            (build / leaf).write_bytes(data)

        def setup(level):
            out = Path(folder) / ("SETUP-" + level + ".EXE")
            code, log = check_nsis.compile(args.makensis, scratch, ["-DKMDF_OWN_PAIR", "-DKIT_FOLDER_LEVEL=" + level],
                                           "desktop.nsi", str(out))
            if code:
                sys.exit("converter_apart: makensis exit %d for %s\n%s" % (code, level, log[-1500:]))
            return hashlib.sha256(out.read_bytes()).hexdigest()

        tool = (build / "HOSTCTL.EXE").read_bytes()
        for level in args.levels:
            shas = []
            for version in (b"one converter", b"another converter, of another length"):
                for leaf in CONVERTER:
                    put(leaf, version + b" " + leaf.encode("ascii"))
                shas.append(setup(level))
            put("HOSTCTL.EXE", tool + b"!")
            other = setup(level)
            put("HOSTCTL.EXE", tool)
            same = shas[0] == shas[1]
            print("%-7s %s %s" % (level, shas[0], "the same with another converter" if same else "CHANGED to " + shas[1]))
            if other == shas[0]:
                print("%-7s FAIL: another HOSTCTL.EXE did not change it" % level)
            faults += not same or other == shas[0]
        check_nsis.cleanup(scratch)
    if faults:
        sys.exit("converter_apart: %d of %d Setups fail" % (faults, len(args.levels)))
    print("converter_apart: PASS, %d Setups" % len(args.levels))


if __name__ == "__main__":
    main()
