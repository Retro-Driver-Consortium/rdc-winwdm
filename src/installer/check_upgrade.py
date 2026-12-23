# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
"""Check an upgrade build against the public payloads of the kits it upgrades."""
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
# The kits every Setup upgrades in place (design record 0177, section 3).
RELEASES = ("1.5", "1.6")
WIZARD = ("SETUP.EXE", "UNINST.EXE", "INFO.EXE", "HOSTCTL.EXE",
          "INFCONV.EXE", "INFCONVC.EXE", "RDCCNG.SYS",
          "W100.SYS", "W105.SYS", "W110.SYS", "W120.SYS")
# (WKWDFX.EXE runs from Setup's own copy and is not installed.)
MAY_CHANGE = {"WKWDFX.EXE", "INFO.EXE", "HOSTCTL.EXE", "INFCONV.EXE", "INFCONVC.EXE", "UNINST.EXE",
              "KMDF-NOTICE.TXT", "WDF-LICENSE.RTF"}
# Files Setup has code to replace over an earlier kit, by folder (record 0177,
# section 3.1). A changed file that is not here stops the build: give Setup
# the code first, then add the name.
DRIVERS = {
    "nt3-4": {"W100.SYS", "W105.SYS", "W110.SYS", "W120.SYS", "RDCCNG.SYS"},
    "nt3-4/nt4": {"RDCCNG.SYS", "W100.SYS", "W105.SYS", "W110.SYS", "W120.SYS", "NTSVC.EXE", "WDMHOST.SYS", "STREAM.SYS", "WAVETEST.EXE",
                "WDMWAVE.DLL"},
    "nt-x86": {"WKW120.SYS"},
    "95": {"WDMWAV16.DRV", "PORTCLS.SYS", "STREAM.SYS", "KS.SYS", "RDCCNG.SYS"},
    "98-me": {"WDFLDR.SYS", "WDF01000.SYS"},
}
# The 98 family's supplement is compared and replaced as a set (record 0179),
# with files a kit adds or drops. Its own KMDF pair is not of that set: it goes
# by build (record 0146), so each image may change and none may go missing.
SUPPLEMENT = re.compile(r"WK(?:D\w+|W120|W1209)\.(?:SYS|VXD)")
# Files earlier kits did not have, which a section of Setup places by itself:
# the own KMDF pair on Windows 95 (record 0123), and on 95 and the 98 family
# the helper that removes an earlier KMDF.
ADDED = {"95": {"WDFLDR.SYS", "WDF01000.SYS", "WKWDFX.EXE"}, "98-me": {"WKWDFX.EXE"}}


def replaced(folder, name):
    return name in DRIVERS.get(folder, ()) or (folder == "98-me" and SUPPLEMENT.fullmatch(name) is not None)


VXD_VARIANTS = {"W100.386", "W105.386", "W110.386", "W120.386"}
INSTALLER_RESOURCES = {"modern-wizard.bmp", "nsDialogs.dll", "System.dll"}


def release_folder(version):
    return SRC.parent / "releases" / ("rdc-winwdm-" + version)


def table_path(version):
    return HERE / ("upgrade-" + version + ".json")


def recognised(kit_version, install):
    """The kits Explorer Setup (kit_version.nsh) and the wizard (install.c) take as earlier ones."""
    macro = kit_version.partition("!macro KitEarlier ")[2].partition("!macroend")[0]
    stamps = re.search(r"previousStamps\[\]=\{([^}]*)\}", install)
    return (tuple(re.findall(r'StrCmpS "\$\{value\}" "([0-9.]+)\$\{suffix\}" \$\{label\}', macro)),
            tuple(re.findall(r'"([0-9.]+)\\r\\n" KIT_TITLE', stamps[1] if stamps else "")))


def system_file_problems(install):
    """The wizard knows the released WDMHOST.SYS, STREAM.SYS and RDCCNG.SYS by these identities."""
    known = {name + ".SYS": identity for name, identity in
             re.findall(r'#define WK_RELEASED_([A-Z]+) "([0-9]+:[0-9A-F]{64})"', install)}
    problems = []
    for version in RELEASES:
        files = index(json.loads(table_path(version).read_text(encoding="ascii"))["files"])
        for name in ("WDMHOST.SYS", "STREAM.SYS", "RDCCNG.SYS"):
            row = files["nt3-4/nt4", name]
            if known.get(name) != f"{row['size']}:{row['sha256'].upper()}":
                problems.append(f"gui/install.c does not know the {name} of {version}")
    return problems


def recognition_problems():
    install = (SRC / "gui" / "install.c").read_text(encoding="ascii")
    nsis, wizard = recognised((HERE / "kit_version.nsh").read_text(encoding="ascii"), install)
    return system_file_problems(install) + [f"{name} upgrades {', '.join(found) or 'nothing'}, not {', '.join(RELEASES)}"
            for name, found in (("installer/kit_version.nsh", nsis), ("gui/install.c", wizard))
            if found != RELEASES]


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


def payload_name(name):
    """The installed name of a file as the extractor names it: a second copy
    of one name, or a staged copy, is the same file."""
    name = re.sub(r"^(W1[012][05])_\d+(\.386)$", r"\1\2", name.upper())
    if name == "HOSTCMP.TMP":
        return "WDMHOST.SYS"
    if name == "WDM600-CNG.BIN":
        return "RDCCNG.SYS"
    if re.fullmatch(r"WKW120[ALU]?\.TMP|(WDFLDR|WDF01000)\.N16", name):
        return name.rsplit(".", 1)[0] + ".SYS"
    return name


def released_payload(extractor, version):
    files = {}
    release = release_folder(version)
    BUILD.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=BUILD) as scratch:
        for folder in SETUP_LEVELS:
            level = kit_folder(folder)
            setup = release / level / "SETUP.EXE"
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
                name = payload_name(path.name)
                data = path.read_bytes()
                if re.fullmatch(r"WINWDM(?:_\d+)?\.(SYS|386)", name):
                    variants.append((name, identity(data)))
                    continue
                add(files, level, name, data)
            for name, row in variants:
                extension = name.rsplit(".", 1)[1]
                if not any(files.get((level, f"W{number}.{extension}")) == row
                           for number in (100, 105, 110, 120)):
                    raise ValueError(f"{level}/{name}: no matching level input")
            add(files, level, "UNINST.EXE", uninstaller(setup))
    for name in WIZARD:
        add(files, "nt3-4", name, (release / "nt3-4" / name).read_bytes())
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
        supplement = folder == "98-me" and SUPPLEMENT.fullmatch(name) is not None
        if old is None:
            (changed if allow_changes and (supplement or name in ADDED.get(folder, ())) else problems).append(f"{path}: added")
        elif new is None:
            if (deletions is not None and deletions.get(key) == old) or (allow_changes and supplement):
                changed.append(f"{path}: deleted")
            else:
                problems.append(f"{path}: missing")
        elif allow_changes and (name in MAY_CHANGE or
                                replaced(folder, name) or
                                (folder == "95" and name in VXD_VARIANTS) or
                                key == ("nt3-4", "SETUP.EXE")):
            changed.append(f"{path}: changed")
        else:
            problems.append(f"{path}: changed")
    return problems, changed


def selftest():
    old, new = identity(b"old"), identity(b"new")
    driver = ("nt3-4/nt4", "NOCODE.DLL")    # no code of Setup replaces it
    tool = ("95", "INFO.EXE")
    extra = ("95", "EXTRA.SYS")
    other_tool = ("95", "HOSTCTL.EXE")
    previous = {driver: old, tool: old, other_tool: old}
    current = {driver: new, tool: new, extra: new}
    assert compare(previous, current, allow_changes=True) == (
        ["95/EXTRA.SYS: added", "95/HOSTCTL.EXE: missing", "nt3-4/nt4/NOCODE.DLL: changed"],
        ["95/INFO.EXE: changed"])
    assert compare(previous, current, {other_tool: old}, allow_changes=True) == (
        ["95/EXTRA.SYS: added", "nt3-4/nt4/NOCODE.DLL: changed"],
        ["95/HOSTCTL.EXE: deleted", "95/INFO.EXE: changed"])
    assert compare(previous, current, {other_tool: new}, allow_changes=True)[0] == (
        ["95/EXTRA.SYS: added", "95/HOSTCTL.EXE: missing", "nt3-4/nt4/NOCODE.DLL: changed"])
    assert compare(previous, {**previous, tool: new}) == (["95/INFO.EXE: changed"], [])
    assert compare(previous, previous, allow_changes=True) == ([], [])
    supplement, stub, pair = ("98-me", "WKD00001.SYS"), ("nt-x86", "WKS600L.SYS"), ("95", "WDFLDR.SYS")
    assert compare({supplement: old, stub: old}, {supplement: new, stub: new, pair: new}, allow_changes=True) == (
        ["nt-x86/WKS600L.SYS: changed"], ["95/WDFLDR.SYS: added", "98-me/WKD00001.SYS: changed"])
    assert compare({supplement: old}, {}, allow_changes=True) == ([], ["98-me/WKD00001.SYS: deleted"])
    assert compare({pair: old}, {pair: new}, allow_changes=True)[0] == ["95/WDFLDR.SYS: changed"]
    for name in ("WDFLDR.SYS", "WDF01000.SYS"):
        own = ("98-me", name)
        assert compare({own: old}, {own: new}, allow_changes=True) == ([], [f"98-me/{name}: changed"])
        assert compare({own: old}, {}, allow_changes=True) == ([f"98-me/{name}: missing"], [])
    assert [payload_name(name) for name in ("W105_1.386", "WDFLDR.N16", "WKW120L.TMP", "HostCmp.tmp", "INFO.EXE")] == [
        "W105.386", "WDFLDR.SYS", "WKW120L.SYS", "WDMHOST.SYS", "INFO.EXE"]
    nsis = (HERE / "kit_version.nsh").read_text(encoding="ascii")
    wizard = (SRC / "gui" / "install.c").read_text(encoding="ascii")
    assert recognition_problems() == []
    assert len(system_file_problems(wizard.replace('"573440:E3', '"573440:E4'))) == len(RELEASES)
    assert recognised(nsis.replace('"1.6${suffix}"', '"1.4${suffix}"'), wizard)[0] == ("1.5", "1.4")
    assert recognised(nsis, wizard.replace(',"1.6\\r\\n" KIT_TITLE', ''))[1] == ("1.5",)
    print("PASS: upgrade payload changes, additions, missing files and deletions")


def find_extractor():
    return shutil.which("7z") or shutil.which("7zz")


def load_baseline(version):
    table = json.loads(table_path(version).read_text(encoding="ascii"))
    previous = index(table["files"])
    deletions = index(table["deletions"])
    extractor = find_extractor()
    problems = []
    if extractor:
        problems, _ = compare(previous, released_payload(extractor, version))
        problems = [f"{version}: {problem}" for problem in problems]
        if not problems:
            print(f"Verified {len(previous)} payload entries against the public {version} kit")
    else:
        print(f"Public {version} table verification skipped because the extractor is unavailable")
    return previous, deletions, problems


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--derive", choices=RELEASES, help="write the payload table of that public kit")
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
                raise ValueError(f"cannot derive the public {args.derive} payload table without an extractor")
            table = {"copyright": "Copyright (c) 2026 Retro Driver Consortium.",
                     "license": "SPDX-License-Identifier: GPL-2.0-or-later",
                     "files": rows(released_payload(extractor, args.derive)), "deletions": []}
            table_path(args.derive).write_text(json.dumps(table, indent=2) + "\n", encoding="ascii", newline="\r\n")
            print(f"Wrote {len(table['files'])} public {args.derive} payload entries")
            return 0
        problems = recognition_problems()
        current, missing = built_payload(args.no_amd64)
        problems.extend(missing)
        for version in RELEASES:
            previous, deletions, wrong = load_baseline(version)
            if args.no_amd64:
                previous = {key: row for key, row in previous.items() if key[0] != "nt-x64"}
            drift, changed = compare(previous, current, deletions, allow_changes=True)
            problems.extend(wrong)
            problems.extend(f"{version}: {problem}" for problem in drift)
            print(f"Payload changes from {version}:")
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
