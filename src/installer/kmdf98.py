"""The own KMDF payloads of DESKTOP Setup on Windows 98 FE, SE and Me
and on Windows 95.

Design record 0146. The kit's 98-family pair (build_kmdf.py --peldr-loader,
build/kmdf/peldr-x86) gets a build ID derived from its bytes. The release
WKW120.VXD is built with that pair in its cold table (build_msvc.py
--kmdf-cold-kit). This module derives the ID, checks the pair and the VxD
against each other, and writes build/KMDF98 with the two files Setup installs
and KMDF98.NSH, the values Setup compiles in.

Design record 0123, section 5. Windows 95 takes the kit's x86 pair, the one
NT 4.0 uses (build/WDFLDR.SYS and build/kmdf/x86/WDF01000.SYS), which
WINWDM.386's loader maps from its own copy: no PELDR layout and no VxD row.
--family 95 writes build/KMDF95/KMDF95.NSH alone, the build ID by the same
rule and each image's size and SHA-256; Setup packs the two images from
their build paths.

  python3 -B installer/kmdf98.py id PAIR_FOLDER
  python3 -B installer/kmdf98.py package [--build DIR] [--family 95]
  python3 -B installer/kmdf98.py check [--build DIR] [--family 95]

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import runpy
import struct
import sys

HERE = Path(__file__).resolve().parent
SRC = HERE.parent
sys.path.insert(0, str(HERE))
try:
    import pe_layout
finally:
    sys.path.pop(0)

IMAGES = (("WDFLDR.SYS", "WdfLdr", "LDR"), ("WDF01000.SYS", "Wdf01000", "LIB"))
PAYLOAD = "KMDF98"
NSH = "KMDF98.NSH"
# Windows 95: the x86 own pair at its build paths (record 0123, section 5).
PAYLOAD95 = "KMDF95"
NSH95 = "KMDF95.NSH"
PAIR95 = (("WDFLDR.SYS", "WDFLDR.SYS", "LDR"), ("WDF01000.SYS", "kmdf/x86/WDF01000.SYS", "LIB"))
FILE_LIMIT = 8 * 1024 * 1024


class PayloadError(ValueError):
    pass


def build_id(loader, library):
    """K and seven upper-case hex digits of SHA-256(loader || library)."""
    return "K" + hashlib.sha256(loader + library).hexdigest()[:7].upper()


def peldr_fields(data, name):
    """Entry RVA and image size of a PELDR-ready x86 PE32 native image."""
    if not 64 <= len(data) <= FILE_LIMIT or data[:2] != b"MZ":
        raise PayloadError(name + ": not a bounded PE image")
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    if pe > len(data) - 24 or data[pe:pe + 4] != b"PE\0\0":
        raise PayloadError(name + ": bad PE signature")
    machine, sections = struct.unpack_from("<HH", data, pe + 4)
    optional_size = struct.unpack_from("<H", data, pe + 20)[0]
    optional = pe + 24
    if (machine != 0x14C or not 96 <= optional_size <= len(data) - optional
            or struct.unpack_from("<H", data, optional)[0] != 0x10B):
        raise PayloadError(name + ": not an x86 PE32 image")
    entry = struct.unpack_from("<I", data, optional + 16)[0]
    section_align, file_align = struct.unpack_from("<II", data, optional + 32)
    image_size = struct.unpack_from("<I", data, optional + 56)[0]
    subsystem = struct.unpack_from("<H", data, optional + 68)[0]
    if subsystem != 1 or section_align != file_align or not 0 < entry < image_size:
        raise PayloadError(name + ": not a PELDR native image")
    table = optional + optional_size
    if table + sections * 40 > len(data):
        raise PayloadError(name + ": section table out of range")
    for i in range(sections):
        virtual_size, rva, raw_size, raw_offset = struct.unpack_from("<IIII", data, table + i * 40 + 8)
        if (raw_size and (raw_offset != rva or raw_offset + raw_size > len(data))
                or rva + max(virtual_size, raw_size) > image_size):
            raise PayloadError(name + ": PELDR requires file offsets to match RVAs")
    try:
        found = pe_layout.mismatches(data)
    except pe_layout.LayoutError as error:
        raise PayloadError(name + ": " + str(error)) from error
    if found:
        raise PayloadError(name + ": PELDR requires a fully file-backed virtual layout")
    return entry, image_size


def read_pair(folder):
    """Both images and their checked fields; the metadata must describe them."""
    folder = Path(folder)
    try:
        metadata = json.loads((folder / "build-metadata.json").read_text(encoding="ascii"))
    except (OSError, ValueError) as error:
        raise PayloadError("%s: build-metadata.json: %s" % (folder, error)) from error
    pair = {}
    for leaf, prefix, _ in IMAGES:
        try:
            data = (folder / leaf).read_bytes()
        except OSError as error:
            raise PayloadError("%s: %s" % (folder / leaf, error)) from error
        entry, image_size = peldr_fields(data, leaf)
        values = {"Size": len(data), "Sha256": hashlib.sha256(data).hexdigest(),
                  "EntryRva": entry, "ImageSize": image_size}
        for key, value in values.items():
            if metadata.get(prefix + key) != value:
                raise PayloadError("%s: build-metadata.json %s%s disagrees with the image" % (folder, prefix, key))
        pair[leaf] = (data, entry, image_size)
    return pair


def provider_imports(pair):
    """The qualified imports for this pair on the 98-family PELDR route."""
    read_imports = runpy.run_path(str(SRC.parent / "scripts" / "check-imports.py"))["imports"]
    providers = set()
    for leaf, _, _ in IMAGES:
        for module, name in read_imports(pair[leaf][0]):
            if module == "wdfldr.sys" and leaf == "WDF01000.SYS" and name and not name.startswith("#"):
                continue
            if (module not in ("ntoskrnl.exe", "hal.dll") or not name or
                    not re.fullmatch(r"[A-Za-z0-9_@?$]+", name)):
                raise PayloadError("unqualified cold KMDF provider %s!%s" % (module, name))
            providers.add((module, name))
    return providers


def vxd_row(pair):
    """The bytes of each image's row in WKW120.VXD's compiled cold table."""
    rows = []
    for leaf, _, _ in IMAGES:
        data, entry, image_size = pair[leaf]
        rows.append(struct.pack("<I", len(data)) + hashlib.sha256(data).digest()
                    + struct.pack("<II", entry, image_size))
    return rows


def check_vxd(vxd, ident, pair):
    if ident.encode("ascii") + b"\0" not in vxd:
        raise PayloadError("WKW120.VXD does not carry build %s: build it with "
                           "build_msvc.py --kmdf-cold-kit build/kmdf/peldr-x86" % ident)
    for (leaf, _, _), row in zip(IMAGES, vxd_row(pair)):
        if row not in vxd:
            raise PayloadError("WKW120.VXD's cold row disagrees with " + leaf)


def nsh_text(ident, pair, vxd):
    lines = ["; Generated by installer/kmdf98.py (design record 0146); do not edit.",
             "!define KMDF98_BUILD %s" % ident]
    for leaf, _, short in IMAGES:
        data, entry, image_size = pair[leaf]
        lines += ["!define KMDF98_%s_SIZE %d" % (short, len(data)),
                  "!define KMDF98_%s_SHA %s" % (short, hashlib.sha256(data).hexdigest().upper()),
                  "!define KMDF98_%s_ENTRY %d" % (short, entry),
                  "!define KMDF98_%s_IMAGE %d" % (short, image_size)]
    lines += ["!define KMDF98_VXD_SIZE %d" % len(vxd),
              "!define KMDF98_VXD_SHA %s" % hashlib.sha256(vxd).hexdigest().upper()]
    return "\r\n".join(lines) + "\r\n"


def payload(build):
    """The checked members of build/KMDF98, by name."""
    build = Path(build)
    pair = read_pair(build / "kmdf" / "peldr-x86")
    ident = build_id(pair["WDFLDR.SYS"][0], pair["WDF01000.SYS"][0])
    try:
        vxd = (build / "WKW120.VXD").read_bytes()
    except OSError as error:
        raise PayloadError(str(error)) from error
    provider_imports(pair)
    check_vxd(vxd, ident, pair)
    members = {leaf: pair[leaf][0] for leaf, _, _ in IMAGES}
    members[NSH] = nsh_text(ident, pair, vxd).encode("ascii")
    return ident, members


def parse_nsh(text, prefix="KMDF98_"):
    """The !define values of KMDF98.NSH (or, with KMDF95_, KMDF95.NSH)."""
    values = {}
    for line in text.splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[0] == "!define" and parts[1].startswith(prefix):
            values[parts[1][len(prefix):]] = parts[2]
    return values


def setup_pins(text):
    """The digests Setup embeds from the generated KMDF98.NSH or KMDF95.NSH."""
    if parse_nsh(text, "KMDF95_"):
        values = parse_nsh(text, "KMDF95_")
        return {values[name + "_SHA"].encode("ascii") for name in ("LDR", "LIB")}
    values = parse_nsh(text)
    return {values[name + "_SHA"].encode("ascii") for name in ("LDR", "LIB", "VXD")}


def read_pair95(build):
    """The x86 own pair Windows 95 takes, each a bounded x86 native image."""
    sys.path.insert(0, str(HERE))
    try:
        import package_own_kmdf
    finally:
        sys.path.pop(0)
    pair = {}
    for leaf, path, _ in PAIR95:
        try:
            data = (Path(build) / path).read_bytes()
        except OSError as error:
            raise PayloadError(str(error)) from error
        try:
            package_own_kmdf.image_metadata(data, 0x14C)
        except ValueError as error:
            raise PayloadError("%s: %s" % (path, error)) from error
        if len(data) > FILE_LIMIT:
            raise PayloadError("%s: larger than WINWDM.386's file limit" % path)
        pair[leaf] = data
    return pair


def nsh95_text(ident, pair):
    lines = ["; Generated by installer/kmdf98.py --family 95 (design record 0123); do not edit.",
             "!define KMDF95_BUILD %s" % ident]
    for leaf, _, short in PAIR95:
        data = pair[leaf]
        lines += ["!define KMDF95_%s_SIZE %d" % (short, len(data)),
                  "!define KMDF95_%s_SHA %s" % (short, hashlib.sha256(data).hexdigest().upper())]
    return "\r\n".join(lines) + "\r\n"


def payload95(build):
    """The Windows 95 member of build/KMDF95, by name, and the build ID."""
    pair = read_pair95(build)
    ident = build_id(pair["WDFLDR.SYS"], pair["WDF01000.SYS"])
    return ident, {NSH95: nsh95_text(ident, pair).encode("ascii")}


def check_staged95(build):
    """The release's check of KMDF95.NSH against the images Setup packs."""
    build = Path(build)
    try:
        values = parse_nsh((build / PAYLOAD95 / NSH95).read_text(encoding="ascii"), "KMDF95_")
    except OSError as error:
        raise PayloadError(str(error)) from error
    pair = read_pair95(build)
    try:
        for leaf, _, short in PAIR95:
            data = pair[leaf]
            if (int(values[short + "_SIZE"]) != len(data)
                    or values[short + "_SHA"] != hashlib.sha256(data).hexdigest().upper()):
                raise PayloadError("%s disagrees with %s" % (leaf, NSH95))
        ident = values["BUILD"]
    except (KeyError, ValueError) as error:
        if isinstance(error, PayloadError):
            raise
        raise PayloadError("%s is incomplete: %s" % (build / PAYLOAD95 / NSH95, error)) from error
    if ident != build_id(pair["WDFLDR.SYS"], pair["WDF01000.SYS"]):
        raise PayloadError("build ID %s is not the pair's" % ident)
    return ident


def check_staged(build):
    """The release's check of the staged payload (release.py): each file and
    the VxD against KMDF98.NSH, the VxD's compiled rows, and the PELDR
    layout of the staged images."""
    build = Path(build)
    folder = build / PAYLOAD
    try:
        values = parse_nsh((folder / NSH).read_text(encoding="ascii"))
        files = {leaf: (folder / leaf).read_bytes() for leaf, _, _ in IMAGES}
        vxd = (build / "WKW120.VXD").read_bytes()
        ident = values["BUILD"]
        pair = {}
        for leaf, short in (("WDFLDR.SYS", "LDR"), ("WDF01000.SYS", "LIB"), ("WKW120.VXD", "VXD")):
            data = vxd if leaf == "WKW120.VXD" else files[leaf]
            if (int(values[short + "_SIZE"]) != len(data)
                    or values[short + "_SHA"] != hashlib.sha256(data).hexdigest().upper()):
                raise PayloadError("%s disagrees with %s" % (leaf, NSH))
        for leaf, _, short in IMAGES:
            data = files[leaf]
            entry, extent = peldr_fields(data, leaf)
            if (entry, extent) != (int(values[short + "_ENTRY"]), int(values[short + "_IMAGE"])):
                raise PayloadError("%s PE fields disagree with %s" % (leaf, NSH))
            pair[leaf] = (data, entry, extent)
    except (KeyError, ValueError) as error:
        if isinstance(error, PayloadError):
            raise
        raise PayloadError("%s is incomplete: %s" % (folder / NSH, error)) from error
    except OSError as error:
        raise PayloadError(str(error)) from error
    if ident != build_id(files["WDFLDR.SYS"], files["WDF01000.SYS"]):
        raise PayloadError("build ID %s is not the pair's" % ident)
    check_vxd(vxd, ident, pair)
    return ident


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    sub = parser.add_subparsers(dest="command", required=True)
    sub.add_parser("id").add_argument("pair", type=Path)
    for name in ("package", "check"):
        command = sub.add_parser(name)
        command.add_argument("--build", type=Path, default=SRC / "build")
        command.add_argument("--family", choices=("98", "95"), default="98")
    args = parser.parse_args(argv)
    try:
        if args.command == "id":
            pair = read_pair(args.pair)
            print(build_id(pair["WDFLDR.SYS"][0], pair["WDF01000.SYS"][0]))
            return 0
        if args.family == "95":
            ident, members = payload95(args.build)
            folder = args.build / PAYLOAD95
        else:
            ident, members = payload(args.build)
            folder = args.build / PAYLOAD
        if args.command == "package":
            folder.mkdir(parents=True, exist_ok=True)
            for name, data in members.items():
                (folder / name).write_bytes(data)
        else:
            for name, data in members.items():
                if (folder / name).read_bytes() != data:
                    raise PayloadError("%s is stale; run make package" % (folder / name))
        print("kmdf98: %s build %s, payload %s" % ("Windows 95" if args.family == "95" else "98 SE and Me", ident,
                                                  "written" if args.command == "package" else "checked"))
    except (OSError, PayloadError) as error:
        parser.exit(1, "kmdf98: %s\n" % error)
    return 0


if __name__ == "__main__":
    sys.exit(main())
