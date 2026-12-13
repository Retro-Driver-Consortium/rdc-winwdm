"""Check the two KMDF pairs' static imports against the 98-family supply.

The names are the pinned list src/qa/kmdf9x/kmdf19-imports.txt (the user's
wdfldr.sys and wdf01000.sys, hashes in its header and in record 0084). With
--pair FOLDER holding the two files, the list is first checked against them.
Every name must resolve on 98 FE, 98 SE and Me by the system's own export,
the supplement's rows (held and level rows excluded, a row whose required
name the system exports excluded) or the KMDF table. The own pair's import
lists are checked on 98 FE, 98 SE and Me with the 6.00 option, and --own-pair
checks those lists against the linked images.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""

import argparse
from pathlib import Path
import runpy
import sys
from tempfile import TemporaryDirectory

SRC = Path(__file__).resolve().parents[1]
LISTS = SRC.parent / "scripts/imports"
PINNED = SRC / "qa/kmdf9x/kmdf19-imports.txt"
MODULES = {"ntoskrnl.exe": "ntoskrnl.exp", "hal.dll": "hal.exp"}
PAIR = ("wdfldr.sys", "wdf01000.sys")
sys.path[:0] = [str(SRC / "installer"), str(SRC / "qa")]
sys.dont_write_bytecode = True
import wkw120list


def pinned():
    pairs = set()
    for line in PINNED.read_text(encoding="ascii").splitlines():
        line = line.strip()
        if line and not line.startswith("#"):
            module, name = line.split("!", 1)
            pairs.add((module, name))
    return pairs


def check_pair(folder, names):
    from check_nt_imports import imports
    real = set()
    for image in PAIR:
        for module, found in imports(Path(folder) / image, kit_image=False).items():
            if module in MODULES:
                real |= {(module, name) for name in found}
    if real != names:
        print("pinned list differs from the pair: missing %s, extra %s"
              % (sorted(real - names), sorted(names - real)))
        return False
    print("pinned list matches the pair (%d names)" % len(real))
    return True


def own_imports(parser, folder):
    imports = set()
    for image in PAIR:
        allowed = parser["parse_list"]((LISTS / (image + ".allow")).read_text(encoding="ascii"))
        if folder:
            found = parser["imports"]((folder / image.upper()).read_bytes())
            if found != allowed:
                raise ValueError("%s imports differ from its allowlist: missing %s, extra %s"
                                 % (image, sorted(allowed - found), sorted(found - allowed)))
        imports |= allowed
    return imports


def check_cold_generator():
    from build_msvc import Build

    # Bypass toolchain discovery. This method only reads the two PE files
    # and metadata and must reject malformed inputs before generating output.
    with TemporaryDirectory() as directory:
        root = Path(directory)
        build = Build.__new__(Build)
        build.src = str(SRC)
        build.obj = build.out = directory
        build.kmdf_cold_builds = [("HOSTTEST", directory)]
        (root / "build-metadata.json").write_text("{}", encoding="ascii")
        truncated = bytearray(0x60)
        truncated[:2] = b"MZ"
        truncated[0x3c:0x40] = (0x1000).to_bytes(4, "little")
        for raw in (b"MZ", truncated):
            (root / "WDFLDR.SYS").write_bytes(raw)
            try:
                build.kmdf_cold_header()
            except SystemExit as error:
                if str(error) != "build_msvc: expected an x86 PE32 image for WDFLDR.SYS":
                    raise
            else:
                raise AssertionError("accepted a truncated cold PE")
        if (root / "wkw120cold-builds.h").exists():
            raise AssertionError("published metadata for a truncated PE")
    print("cold KMDF metadata rejects truncated DOS/PE headers")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("mode", nargs="?", choices=["selftest"],
                        help="the check's run (make check passes selftest)")
    parser.add_argument("--pair", help="folder holding wdfldr.sys and wdf01000.sys")
    parser.add_argument("--own-pair", type=Path, help="folder holding the linked own KMDF pair")
    args = parser.parse_args()
    if args.mode == "selftest":
        check_cold_generator()
    imports = pinned()
    if args.pair and not check_pair(args.pair, imports):
        return 1
    pe = runpy.run_path(str(LISTS.parent / "check-imports.py"))
    catalog = pe["disk_catalog"](LISTS)
    try:
        own = own_imports(pe, args.own_pair)
    except ValueError as error:
        print(error)
        return 1
    loader = {(PAIR[0], line.split("=", 1)[0].strip()) for line in
              (SRC / "kmdf/ldr/wdfldr.def").read_text(encoding="ascii").splitlines() if "=" in line}
    rows = wkw120list.names()
    kmdf = {(row["module"], row["name"]) for row in wkw120list.kmdf_names(rows)}
    failed = False
    for system in ("w98fe", "w98se", "me"):
        native = {(module, name) for module, filename in MODULES.items()
                  for name in catalog(system, filename)}
        supplement = {
            (row["module"], row["name"]) for row in rows
            if not row["flags"] & (wkw120list.W120_HELD | wkw120list.W120_LEVEL)
            and (row["module"], row["requires"]) not in native
        }
        missing = sorted(imports - native - supplement - kmdf)
        print("%s: unresolved %s" % (system, ", ".join("%s!%s" % pair for pair in missing) or "none"))
        failed |= bool(missing)
        missing = sorted(own - native - supplement - kmdf - loader)
        print("%s: own KMDF with 6.00 unresolved %s"
              % (system, ", ".join("%s!%s" % pair for pair in missing) or "none"))
        failed |= bool(missing)
    return int(failed)


if __name__ == "__main__":
    sys.exit(main())
