#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
"""Host test of installer/kmdf98.py, the own KMDF cold payload of DESKTOP Setup
on Windows 98 SE and Me (design record 0146), with synthetic PELDR images, and
its Windows 95 payload values (design record 0123, section 5)."""

import hashlib
import json
from pathlib import Path
import struct
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(SRC / "installer"))
import kmdf98  # noqa: E402
import build_msvc  # noqa: E402

ALIGN = 0x200


def image(name, entry=0x200, peldr=True):
    """A PE32 x86 native image, one section at file offset = RVA, importing
    ntoskrnl.exe!name."""
    data = bytearray(0x600)
    data[0:2] = b"MZ"
    struct.pack_into("<I", data, 0x3C, 0x40)
    data[0x40:0x44] = b"PE\0\0"
    struct.pack_into("<HHIIIHH", data, 0x44, 0x14C, 1, 0, 0, 0, 0xE0, 0x2102)
    opt = 0x58
    struct.pack_into("<HBBIIIIII", data, opt, 0x10B, 6, 0, 0x400, 0, 0, entry, 0x200, 0x200)
    struct.pack_into("<IIIHHHHHHIIIIHH", data, opt + 28, 0x10000, ALIGN, ALIGN, 4, 0, 0, 0, 3, 10, 0,
                     0x600, 0x200, 0, 1, 0)
    struct.pack_into("<IIIII", data, opt + 72, 0x100000, 0x1000, 0x100000, 0x1000, 0)
    struct.pack_into("<I", data, opt + 92, 16)
    struct.pack_into("<II", data, opt + 96 + 8, 0x300, 40)
    table = opt + 0xE0
    data[table:table + 8] = b".text\0\0\0"
    raw = 0x200 if peldr else 0x400
    struct.pack_into("<IIIIIIHHI", data, table + 8, 0x400, 0x200, 0x400 if peldr else 0x200, raw,
                     0, 0, 0, 0, 0xE0000020)
    if not peldr:
        data.extend(bytes(0x200))
    base = 0x200 if peldr else 0x400

    def at(rva):
        return base + rva - 0x200
    data[at(0x200)] = 0xC3
    struct.pack_into("<IIIII", data, at(0x300), 0x340, 0, 0, 0x380, 0x360)
    struct.pack_into("<II", data, at(0x340), 0x3A0, 0)
    struct.pack_into("<II", data, at(0x360), 0x3A0, 0)
    data[at(0x380):at(0x380) + 13] = b"ntoskrnl.exe\0"
    text = name.encode("ascii") + b"\0"
    data[at(0x3A2):at(0x3A2) + len(text)] = text
    return bytes(data)


def metadata(pair):
    values = {}
    for (leaf, prefix, _), data in zip(kmdf98.IMAGES, pair):
        values.update({prefix + "Size": len(data), prefix + "Sha256": hashlib.sha256(data).hexdigest(),
                       prefix + "EntryRva": 0x200, prefix + "ImageSize": 0x600})
    return values


def tree(root, loader=None, library=None, vxd_edit=None, meta_edit=None):
    loader = loader or image("KeBugCheck")
    library = library or image("ExAllocatePool")
    pair_dir = root / "kmdf" / "peldr-x86"
    pair_dir.mkdir(parents=True)
    (pair_dir / "WDFLDR.SYS").write_bytes(loader)
    (pair_dir / "WDF01000.SYS").write_bytes(library)
    meta = metadata((loader, library))
    if meta_edit:
        meta_edit(meta)
    (pair_dir / "build-metadata.json").write_text(json.dumps(meta), encoding="ascii")
    pair = kmdf98.read_pair(pair_dir) if not meta_edit else None
    ident = kmdf98.build_id(loader, library)
    vxd = b"LE\0" + ident.encode("ascii") + b"\0"
    if pair:
        vxd += b"".join(kmdf98.vxd_row(pair))
    if vxd_edit:
        vxd = vxd_edit(vxd, ident)
    (root / "WKW120.VXD").write_bytes(vxd)
    return ident


def nt_image(name):
    """An x86 native driver image as the NT pair is built: not a DLL."""
    data = bytearray(image(name))
    struct.pack_into("<H", data, 0x56, 0x0102)
    return bytes(data)


def tree95(root, loader=None, library=None):
    loader = loader or nt_image("KeBugCheck")
    library = library or nt_image("ExAllocatePool")
    (root / "kmdf" / "x86").mkdir(parents=True)
    (root / "WDFLDR.SYS").write_bytes(loader)
    (root / "kmdf" / "x86" / "WDF01000.SYS").write_bytes(library)
    return kmdf98.build_id(loader, library)


def expect_error(label, function, *args):
    try:
        function(*args)
    except kmdf98.PayloadError:
        return 1
    raise AssertionError(label + ": accepted")


def main():
    checks = 0
    with tempfile.TemporaryDirectory(prefix="kmdf98-") as scratch:
        scratch = Path(scratch)

        def fresh(name, **edits):
            root = scratch / name
            ident = tree(root, **edits)
            return root, ident

        root, ident = fresh("good")
        loader = (root / "kmdf/peldr-x86/WDFLDR.SYS").read_bytes()
        library = (root / "kmdf/peldr-x86/WDF01000.SYS").read_bytes()
        assert ident == "K" + hashlib.sha256(loader + library).hexdigest()[:7].upper()
        assert len(ident) == 8 and ident.isalnum()
        assert kmdf98.build_id(library, loader) != ident
        checks += 3
        assert kmdf98.provider_imports(kmdf98.read_pair(root / "kmdf/peldr-x86")) == {
            ("ntoskrnl.exe", "KeBugCheck"), ("ntoskrnl.exe", "ExAllocatePool")}
        checks += 1
        got, members = kmdf98.payload(root)
        assert got == ident and set(members) == {"WDFLDR.SYS", "WDF01000.SYS", "KMDF98.NSH"}
        nsh = members["KMDF98.NSH"].decode("ascii")
        for line in ("!define KMDF98_BUILD " + ident,
                     "!define KMDF98_LDR_SIZE %d" % len(loader),
                     "!define KMDF98_LDR_SHA " + hashlib.sha256(loader).hexdigest().upper(),
                     "!define KMDF98_LIB_ENTRY %d" % 0x200,
                     "!define KMDF98_LIB_IMAGE %d" % 0x600,
                     "!define KMDF98_VXD_SHA " + hashlib.sha256((root / "WKW120.VXD").read_bytes()).hexdigest().upper()):
            assert line + "\r\n" in nsh, line
            checks += 1
        assert kmdf98.setup_pins(nsh) == {
            hashlib.sha256(data).hexdigest().upper().encode("ascii")
            for data in (loader, library, (root / "WKW120.VXD").read_bytes())
        }
        checks += 1
        assert kmdf98.main(["package", "--build", str(root)]) == 0
        assert kmdf98.main(["check", "--build", str(root)]) == 0
        assert kmdf98.check_staged(root) == ident
        (root / "KMDF98" / "WDFLDR.SYS").write_bytes(b"stale")
        checks += expect_error("stale staged pair", kmdf98.check_staged, root)
        try:
            kmdf98.main(["check", "--build", str(root)])
            raise AssertionError("stale payload accepted")
        except SystemExit as stop:
            assert stop.code == 1
        checks += 4

        pair_dir = root / "kmdf/peldr-x86"
        build = build_msvc.Build.__new__(build_msvc.Build)
        build.src, build.out, build.obj = str(kmdf98.SRC), str(root), str(root)
        build.kmdf_cold_builds = [(ident, str(pair_dir))]
        build.kmdf_cold_header()
        header = (root / "wkw120cold-builds.h").read_text(encoding="ascii")
        assert f'{{ "{ident}",' in header
        pair = kmdf98.read_pair(pair_dir)
        for leaf, _, _ in kmdf98.IMAGES:
            data, entry, extent = pair[leaf]
            digest = ", ".join("0x%02x" % byte for byte in hashlib.sha256(data).digest())
            assert f'{{ {len(data)}UL, {{ {digest} }}, {{ {entry}UL, {extent}UL }} }}' in header
        checks += 3
        # build_msvc.py --kmdf-cold-kit derives the same ID.
        assert build_msvc.kmdf98_kit_id(str(root / "kmdf/peldr-x86"), lambda m: (_ for _ in ()).throw(AssertionError(m))) == ident
        checks += 1

        def meta_bad(meta):
            meta["Wdf01000Size"] += 1
        root, _ = fresh("meta", meta_edit=meta_bad)
        checks += expect_error("metadata mismatch", kmdf98.read_pair, root / "kmdf/peldr-x86")
        checks += expect_error("not PELDR", kmdf98.peldr_fields, image("KeBugCheck", peldr=False), "x")
        checks += expect_error("not PE", kmdf98.peldr_fields, b"MZ" + bytes(100), "x")
        root, _ = fresh("noid", vxd_edit=lambda v, i: v.replace(i.encode("ascii") + b"\0", b"K0000000\0"))
        checks += expect_error("VxD without the ID", kmdf98.payload, root)
        root, _ = fresh("stale", vxd_edit=lambda v, i: v[:12] + bytes([v[12] ^ 1]) + v[13:])
        checks += expect_error("VxD with a stale row", kmdf98.payload, root)
        root, _ = fresh("missing")
        (root / "WKW120.VXD").unlink()
        checks += expect_error("no VxD", kmdf98.payload, root)
        # Windows 95 (record 0123, section 5): the x86 pair at its build paths.
        root = scratch / "w95"
        ident = tree95(root)
        loader = (root / "WDFLDR.SYS").read_bytes()
        library = (root / "kmdf/x86/WDF01000.SYS").read_bytes()
        assert ident == "K" + hashlib.sha256(loader + library).hexdigest()[:7].upper()
        got, members = kmdf98.payload95(root)
        assert got == ident and set(members) == {"KMDF95.NSH"}
        nsh = members["KMDF95.NSH"].decode("ascii")
        for line in ("!define KMDF95_BUILD " + ident,
                     "!define KMDF95_LDR_SIZE %d" % len(loader),
                     "!define KMDF95_LDR_SHA " + hashlib.sha256(loader).hexdigest().upper(),
                     "!define KMDF95_LIB_SIZE %d" % len(library),
                     "!define KMDF95_LIB_SHA " + hashlib.sha256(library).hexdigest().upper()):
            assert line + "\r\n" in nsh, line
            checks += 1
        assert "ENTRY" not in nsh and "IMAGE" not in nsh and "VXD" not in nsh
        assert kmdf98.setup_pins(nsh) == {hashlib.sha256(data).hexdigest().upper().encode("ascii")
                                          for data in (loader, library)}
        checks += 3
        assert kmdf98.main(["package", "--family", "95", "--build", str(root)]) == 0
        assert kmdf98.main(["check", "--family", "95", "--build", str(root)]) == 0
        assert kmdf98.check_staged95(root) == ident
        assert not (root / "KMDF95" / "WDFLDR.SYS").exists()
        checks += 4
        (root / "kmdf/x86/WDF01000.SYS").write_bytes(nt_image("ExFreePool"))
        checks += expect_error("stale 95 values", kmdf98.check_staged95, root)
        try:
            kmdf98.main(["check", "--family", "95", "--build", str(root)])
            raise AssertionError("stale 95 payload accepted")
        except SystemExit as stop:
            assert stop.code == 1
        checks += 1
        root = scratch / "w95dll"
        tree95(root, library=image("ExAllocatePool"))
        checks += expect_error("95 library marked a DLL", kmdf98.payload95, root)
        root = scratch / "w95none"
        root.mkdir()
        checks += expect_error("95 pair missing", kmdf98.payload95, root)
    print("kmdf98_payload_test: %d checks passed" % checks)
    return 0


if __name__ == "__main__":
    sys.exit(main())
