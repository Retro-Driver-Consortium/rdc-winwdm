"""The own KMDF cold payload of DESKTOP Setup on Windows 98 SE and Me.

Design record 0146. The kit's 98-family pair (build_kmdf.py --peldr-loader,
build/kmdf/peldr-x86) gets a build ID derived from its bytes. The release
WKW120.VXD is built with that pair in its cold table (build_msvc.py
--kmdf-cold-kit), which also writes the provider detector
build/kmdf-providers/<ID>/WKDPROV.SYS. This module derives the ID, checks the
pair, the detector and the VxD against each other, and writes build/KMDF98:
the three files Setup installs and KMDF98.NSH, the values Setup compiles in.

  python3 -B installer/kmdf98.py id PAIR_FOLDER
  python3 -B installer/kmdf98.py package [--build DIR]
  python3 -B installer/kmdf98.py check [--build DIR]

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
PROVIDER = "WKDPROV.SYS"
PAYLOAD = "KMDF98"
NSH = "KMDF98.NSH"
FILE_LIMIT = 8 * 1024 * 1024
PROVIDER_LIMIT = 24576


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
    """The pair's imports the detector carries (build_msvc.py kmdf_cold_header)."""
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


def provider_image(providers):
    if not 0 < len(providers) <= 192:
        raise PayloadError("cold KMDF provider detector exceeds its import budget")
    sys.path.insert(0, str(HERE))
    try:
        from wkn51probe import companion
    finally:
        sys.path.pop(0)
    try:
        data = companion(providers, PROVIDER, peldr=True)
    except ValueError as error:
        raise PayloadError(str(error)) from error
    if len(data) > PROVIDER_LIMIT:
        raise PayloadError("cold KMDF provider detector exceeds its size budget")
    return data


def detector(pair):
    return provider_image(provider_imports(pair))


def vxd_row(pair):
    """The bytes of each image's row in WKW120.VXD's compiled cold table."""
    rows = []
    for leaf, _, _ in IMAGES:
        data, entry, image_size = pair[leaf]
        rows.append(struct.pack("<I", len(data)) + hashlib.sha256(data).digest()
                    + struct.pack("<II", entry, image_size))
    return rows


def check_vxd(vxd, ident, pair, provider):
    if ident.encode("ascii") + b"\0" not in vxd:
        raise PayloadError("WKW120.VXD does not carry build %s: build it with "
                           "build_msvc.py --kmdf-cold-kit build/kmdf/peldr-x86" % ident)
    for (leaf, _, _), row in zip(IMAGES, vxd_row(pair)):
        if row not in vxd:
            raise PayloadError("WKW120.VXD's cold row disagrees with " + leaf)
    if not 0 < len(provider) <= PROVIDER_LIMIT:
        raise PayloadError("cold KMDF provider detector exceeds its size budget")
    if struct.pack("<I", len(provider)) + hashlib.sha256(provider).digest() not in vxd:
        raise PayloadError("WKW120.VXD's detector size or digest disagrees with " + PROVIDER)


def nsh_text(ident, pair, provider, vxd):
    lines = ["; Generated by installer/kmdf98.py (design record 0146); do not edit.",
             "!define KMDF98_BUILD %s" % ident]
    for leaf, _, short in IMAGES:
        data, entry, image_size = pair[leaf]
        lines += ["!define KMDF98_%s_SIZE %d" % (short, len(data)),
                  "!define KMDF98_%s_SHA %s" % (short, hashlib.sha256(data).hexdigest().upper()),
                  "!define KMDF98_%s_ENTRY %d" % (short, entry),
                  "!define KMDF98_%s_IMAGE %d" % (short, image_size)]
    lines += ["!define KMDF98_PROV_SIZE %d" % len(provider),
              "!define KMDF98_PROV_SHA %s" % hashlib.sha256(provider).hexdigest().upper(),
              "!define KMDF98_VXD_SIZE %d" % len(vxd),
              "!define KMDF98_VXD_SHA %s" % hashlib.sha256(vxd).hexdigest().upper()]
    return "\r\n".join(lines) + "\r\n"


def payload(build):
    """The checked members of build/KMDF98, by name."""
    build = Path(build)
    pair = read_pair(build / "kmdf" / "peldr-x86")
    ident = build_id(pair["WDFLDR.SYS"][0], pair["WDF01000.SYS"][0])
    path = build / "kmdf-providers" / ident / PROVIDER
    try:
        provider = path.read_bytes()
        vxd = (build / "WKW120.VXD").read_bytes()
    except OSError as error:
        raise PayloadError(str(error)) from error
    if provider != detector(pair):
        raise PayloadError("%s is not the detector of the pair's imports" % path)
    check_vxd(vxd, ident, pair, provider)
    members = {leaf: pair[leaf][0] for leaf, _, _ in IMAGES}
    members[PROVIDER] = provider
    members[NSH] = nsh_text(ident, pair, provider, vxd).encode("ascii")
    return ident, members


def parse_nsh(text):
    """The !define values of KMDF98.NSH."""
    values = {}
    for line in text.splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[0] == "!define" and parts[1].startswith("KMDF98_"):
            values[parts[1][7:]] = parts[2]
    return values


def check_staged(build):
    """The release's check of the staged payload (release.py): each file and
    the VxD against KMDF98.NSH, and the VxD's compiled row and detector
    digest and the PELDR layout of the staged images."""
    build = Path(build)
    folder = build / PAYLOAD
    try:
        values = parse_nsh((folder / NSH).read_text(encoding="ascii"))
        files = {leaf: (folder / leaf).read_bytes() for leaf in ("WDFLDR.SYS", "WDF01000.SYS", PROVIDER)}
        vxd = (build / "WKW120.VXD").read_bytes()
        ident = values["BUILD"]
        pair = {}
        for leaf, short in (("WDFLDR.SYS", "LDR"), ("WDF01000.SYS", "LIB"), (PROVIDER, "PROV"), ("WKW120.VXD", "VXD")):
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
    try:
        found = pe_layout.mismatches(files[PROVIDER])
    except pe_layout.LayoutError as error:
        raise PayloadError(PROVIDER + ": " + str(error)) from error
    if found:
        raise PayloadError(PROVIDER + ": PELDR layout mismatch: " + "; ".join(found))
    check_vxd(vxd, ident, pair, files[PROVIDER])
    return ident


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    sub = parser.add_subparsers(dest="command", required=True)
    sub.add_parser("id").add_argument("pair", type=Path)
    for name in ("package", "check"):
        sub.add_parser(name).add_argument("--build", type=Path, default=SRC / "build")
    args = parser.parse_args(argv)
    try:
        if args.command == "id":
            pair = read_pair(args.pair)
            print(build_id(pair["WDFLDR.SYS"][0], pair["WDF01000.SYS"][0]))
            return 0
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
        print("kmdf98: build %s, payload %s" % (ident, "written" if args.command == "package" else "checked"))
    except (OSError, PayloadError) as error:
        parser.exit(1, "kmdf98: %s\n" % error)
    return 0


if __name__ == "__main__":
    sys.exit(main())
