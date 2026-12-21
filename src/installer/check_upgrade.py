# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
"""Check an upgrade build against the public 1.5 payload."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from check_nsis import SIGNATURE, blocks, payload_table
from route0150 import SETUP_LEVELS

SRC = HERE.parent
BUILD = SRC / "build"
RELEASE = SRC.parent / "releases" / "rdc-winwdm-1.5"
TABLE = HERE / "upgrade-1.5.json"
WIZARD = ("SETUP.EXE", "UNINST.EXE", "INFO.EXE", "HOSTCTL.EXE",
          "INFCONV.EXE", "INFCONVC.EXE", "RDCCNG.SYS",
          "W100.SYS", "W105.SYS", "W110.SYS", "W120.SYS")
MAY_CHANGE = {"INFO.EXE", "HOSTCTL.EXE", "INFCONV.EXE", "INFCONVC.EXE", "UNINST.EXE",
              "KMDF-NOTICE.TXT", "WDF-LICENSE.RTF"}
VXD_VARIANTS = {"W100.386", "W105.386", "W110.386", "W120.386"}
INSTALLER_RESOURCES = {"modern-wizard.bmp", "nsDialogs.dll", "System.dll"}


def identity(data):
    return {"size": len(data), "sha256": hashlib.sha256(data).hexdigest()}


def add(files, folder, name, data):
    key = (folder, name)
    row = identity(data)
    if key in files and files[key] != row:
        raise ValueError(f"{folder}/{name}: copies have different bytes")
    files[key] = row


def kit_folder(folder):
    return "nt3-4/nt4" if folder == "nt4" else folder


def uninstaller(setup):
    # The uninstaller shares the Setup stub with its own icon and image.
    data = setup.read_bytes()
    *_, icons, image = blocks(setup, data)
    if image[4:20] != b"\xef\xbe\xad\xde" + SIGNATURE:
        raise ValueError(f"{setup}: missing UNINST.EXE image")
    stub = bytearray(data[:data.index(SIGNATURE) - 8])
    offset = 0
    while offset + 4 <= len(icons):
        size, = struct.unpack_from("<I", icons, offset)
        if size == 0 and offset + 4 == len(icons):
            return stub + image
        if size and offset + 8 + size <= len(icons):
            target, = struct.unpack_from("<I", icons, offset + 4)
            if target + size <= len(stub):
                offset += 8
                stub[target:target + size] = icons[offset:offset + size]
                offset += size
                continue
        break
    raise ValueError(f"{setup}: invalid UNINST.EXE icon patch")


def released_payload(extractor):
    files = {}
    BUILD.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=BUILD) as scratch:
        for folder in SETUP_LEVELS:
            level = kit_folder(folder)
            setup = RELEASE / level / "SETUP.EXE"
            output = Path(scratch) / folder
            result = subprocess.run(
                [extractor, "x", "-aou", "-o" + str(output), str(setup)],
                stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            if result.returncode:
                raise ValueError(f"{setup}: extraction failed\n" +
                                 result.stdout.decode(errors="replace"))
            # Repair and install extract the same inputs to different paths.
            variants = []
            for path in sorted(output.rglob("*")):
                if not path.is_file() or path.name in INSTALLER_RESOURCES:
                    continue
                name = path.name.upper()
                data = path.read_bytes()
                if re.fullmatch(r"WINWDM(?:_\d+)?\.(SYS|386)", name):
                    variants.append((name, identity(data)))
                    continue
                if name == "HOSTCMP.TMP":
                    name = "WDMHOST.SYS"
                elif name == "WDM600-CNG.BIN":
                    name = "RDCCNG.SYS"
                elif re.fullmatch(r"WKW120[ALU]?\.TMP", name):
                    name = path.stem.upper() + ".SYS"
                add(files, level, name, data)
            for name, row in variants:
                extension = name.rsplit(".", 1)[1]
                if not any(files.get((level, f"W{number}.{extension}")) == row
                           for number in (100, 105, 110, 120)):
                    raise ValueError(f"{level}/{name}: no matching level input")
            add(files, level, "UNINST.EXE", uninstaller(setup))
    for name in WIZARD:
        add(files, "nt3-4", name, (RELEASE / "nt3-4" / name).read_bytes())
    return files


def built_payload(no_amd64):
    files, problems = {}, []
    table, _ = payload_table()
    for folder, define in SETUP_LEVELS.items():
        if no_amd64 and folder == "nt-x64":
            continue
        level = kit_folder(folder)
        for source, row in table.items():
            if define not in row["levels"]:
                continue
            relative = Path(source)
            if relative.suffix.upper() in {".ID", ".SHA", ".NSH", ".ICO", ".BMP"}:
                continue
            root, *parts = relative.parts[1:]
            matches = sorted(path for path in (SRC / root).glob("/".join(parts)) if path.is_file())
            if not matches:
                problems.append(f"{level}/{relative.name}: missing build input {source}")
            for path in matches:
                name = path.name.upper()
                if name == "WKWDFXG.EXE":
                    name = "WKWDFX.EXE"
                add(files, level, name, path.read_bytes())
        try:
            add(files, level, "UNINST.EXE", uninstaller(BUILD / "setup" / folder / "SETUP.EXE"))
        except (OSError, ValueError) as error:
            problems.append(f"{level}/UNINST.EXE: {error}")
    for name in WIZARD:
        path = BUILD / name if name == "RDCCNG.SYS" else BUILD / "NT3" / name
        try:
            add(files, "nt3-4", name, path.read_bytes())
        except OSError as error:
            problems.append(f"nt3-4/{name}: {error}")
    return files, problems


def rows(files):
    return [{"folder": folder, "name": name, **row}
            for (folder, name), row in sorted(files.items())]


def index(entries):
    files = {}
    for entry in entries:
        key = (entry["folder"], entry["name"])
        if key in files:
            raise ValueError(f"{'/'.join(key)}: duplicate table entry")
        files[key] = {field: entry[field] for field in ("size", "sha256")}
    return files


def compare(previous, current, deletions=None, allow_changes=False):
    problems, changed = [], []
    for key in sorted(previous.keys() | current.keys()):
        old, new = previous.get(key), current.get(key)
        if old == new:
            continue
        folder, name = key
        path = "/".join(key)
        if old is None:
            problems.append(f"{path}: added")
        elif new is None:
            if deletions is not None and deletions.get(key) == old:
                changed.append(f"{path}: deleted")
            else:
                problems.append(f"{path}: missing")
        elif allow_changes and (name in MAY_CHANGE or
                                (folder == "95" and name in VXD_VARIANTS) or
                                key == ("nt3-4", "SETUP.EXE")):
            changed.append(f"{path}: changed")
        else:
            problems.append(f"{path}: changed")
    return problems, changed


def selftest():
    old, new = identity(b"old"), identity(b"new")
    driver = ("nt3-4", "W100.SYS")
    tool = ("95", "INFO.EXE")
    extra = ("95", "EXTRA.SYS")
    other_tool = ("95", "HOSTCTL.EXE")
    previous = {driver: old, tool: old, other_tool: old}
    current = {driver: new, tool: new, extra: new}
    assert compare(previous, current, allow_changes=True) == (
        ["95/EXTRA.SYS: added", "95/HOSTCTL.EXE: missing", "nt3-4/W100.SYS: changed"],
        ["95/INFO.EXE: changed"])
    assert compare(previous, current, {other_tool: old}, allow_changes=True) == (
        ["95/EXTRA.SYS: added", "nt3-4/W100.SYS: changed"],
        ["95/HOSTCTL.EXE: deleted", "95/INFO.EXE: changed"])
    assert compare(previous, current, {other_tool: new}, allow_changes=True)[0] == (
        ["95/EXTRA.SYS: added", "95/HOSTCTL.EXE: missing", "nt3-4/W100.SYS: changed"])
    assert compare(previous, {**previous, tool: new}) == (["95/INFO.EXE: changed"], [])
    assert compare(previous, previous, allow_changes=True) == ([], [])
    print("PASS: upgrade payload changes, additions, missing files and deletions")


def find_extractor():
    return shutil.which("7z") or shutil.which("7zz")


def load_baseline():
    table = json.loads(TABLE.read_text(encoding="ascii"))
    previous = index(table["files"])
    deletions = index(table["deletions"])
    extractor = find_extractor()
    problems = []
    if extractor:
        problems, _ = compare(previous, released_payload(extractor))
        if not problems:
            print(f"Verified {len(previous)} payload entries against the public 1.5 kit")
    else:
        print("Public 1.5 table verification skipped because the extractor is unavailable")
    return previous, deletions, problems


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--derive", action="store_true", help="write the public 1.5 payload table")
    parser.add_argument("--no-amd64", action="store_true", help="check an x86-only test build")
    parser.add_argument("mode", nargs="?", choices=("selftest",), help=argparse.SUPPRESS)
    args = parser.parse_args(argv)
    if args.mode == "selftest":
        selftest()
        return 0
    try:
        if args.derive:
            extractor = find_extractor()
            if not extractor:
                raise ValueError("cannot derive the public 1.5 payload table without an extractor")
            table = {"copyright": "Copyright (c) 2026 Retro Driver Consortium.",
                     "license": "SPDX-License-Identifier: GPL-2.0-or-later",
                     "files": rows(released_payload(extractor)), "deletions": []}
            TABLE.write_text(json.dumps(table, indent=2) + "\n", encoding="ascii", newline="\r\n")
            print(f"Wrote {len(table['files'])} public 1.5 payload entries")
            return 0
        previous, deletions, problems = load_baseline()
        if args.no_amd64:
            previous = {key: row for key, row in previous.items() if key[0] != "nt-x64"}
        current, missing = built_payload(args.no_amd64)
        drift, changed = compare(previous, current, deletions, allow_changes=True)
        problems.extend(missing + drift)
        print("Upgrade payload changes:")
        for line in changed:
            print(f"  {line}")
        if not changed:
            print("  None")
        for problem in problems:
            print(f"check_upgrade: {problem}", file=sys.stderr)
        return int(bool(problems))
    except (OSError, ValueError, KeyError, TypeError) as error:
        print(f"check_upgrade: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
