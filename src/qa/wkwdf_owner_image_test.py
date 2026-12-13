"""Audit native PE32+ owner/publisher images and altered copies.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import runpy
import struct
import sys

SRC = Path(__file__).resolve().parents[1]
UNWIND = runpy.run_path(str(SRC / "qa/kmdf_unwind_test.py"))
PE = UNWIND["PE"]
PACKAGE = runpy.run_path(str(SRC / "installer/package_own_kmdf.py"))
LISTS = SRC.parent / "scripts/imports"


def check(data, name, bounds, allowed):
    image = PE["Image"](data)
    if not image.wide:
        raise ValueError("expected an amd64 PE32+ image")
    entry, _ = PACKAGE["image_metadata"](data, 0x8664)
    if struct.unpack_from("<HH", data, image.opt + 48) != (5, 2):
        raise ValueError("wrong native subsystem version")
    if not any(begin <= entry < end for begin, end in image.executable):
        raise ValueError("entry point is outside executable sections")
    for directory, label in ((0, "exports"), (6, "debug directory"), (13, "delay imports")):
        if any(image.directory(directory)):
            raise ValueError("unexpected " + label)

    rva, size = image.directory(5)
    if not rva or size < 10:
        raise ValueError("missing base relocations")
    start = image.offset(rva, size)
    end = start + size
    relocations = 0
    while start < end:
        if end - start < 8:
            raise ValueError("truncated relocation block")
        page, block = struct.unpack_from("<II", data, start)
        if page & 0xfff or not 8 <= block <= end - start or block % 4:
            raise ValueError("invalid relocation block")
        for at in range(start + 8, start + block, 2):
            value = PE["u16"](data, at)
            kind, offset = value >> 12, value & 0xfff
            if kind == 10:
                image.offset(page + offset, 8)
                relocations += 1
            elif kind != 0:
                raise ValueError("non-DIR64 relocation")
        start += block
    if not relocations:
        raise ValueError("missing DIR64 relocations")

    found = PE["imports"](data)
    faults = PE["compare"](found, allowed)
    if faults:
        raise ValueError("; ".join(faults))
    if name == "WKWDFH.SYS":
        marker = PACKAGE["OWNER_MAGIC"]
        at = data.find(marker)
        if at < 0 or at > len(data) - 20 or data.find(marker, at + 1) != -1:
            raise ValueError("missing or ambiguous owner marker")
        machine, lo, hi = struct.unpack_from("<III", data, at + 8)
        if machine != 0x8664 or (lo, hi) != bounds or not 0 < lo <= hi:
            raise ValueError("owner marker machine or serves range disagrees with build")
    return UNWIND["check"](data)


def altered_copies(data, name, bounds, allowed):
    image = PE["Image"](data)
    table = image.opt + image.table
    pdata, _ = image.directory(3)
    _, _, unwind = struct.unpack_from("<III", data, image.offset(pdata, 12))
    imp, _ = image.directory(1)
    lookup, _, _, _, address = struct.unpack_from("<5I", data, image.offset(imp, 20))
    thunk, = struct.unpack_from("<Q", data, image.offset(lookup or address, 8))
    name_offset = image.offset(thunk + 2, 1)
    mutations = [
        ("machine", image.opt - 20, "<H", 0x14c, "optional header"),
        ("subsystem", image.opt + 68, "<H", 2, "native driver"),
        ("subsystem version", image.opt + 50, "<H", 1, "subsystem version"),
        ("debug", table + 6 * 8, "<I", pdata, "debug directory"),
        ("export", table, "<I", pdata, "exports"),
        ("delay imports", table + 13 * 8, "<I", pdata, "delay imports"),
        ("relocations", table + 5 * 8 + 4, "<I", 0, "base relocations"),
        ("import", name_offset, "<B", ord("z"), "which its list does not hold"),
        ("empty unwind table", table + 3 * 8 + 4, "<I", 0, "exception directory"),
        ("empty unwind range", image.offset(pdata + 4, 4), "<I", 0, "not executable"),
        ("unaligned unwind record", image.offset(pdata + 8, 4), "<I", unwind | 1, "unaligned unwind"),
        ("unwind version", image.offset(unwind, 1), "<B", 2, "version 2"),
    ]
    if name == "WKWDFH.SYS":
        marker = data.index(PACKAGE["OWNER_MAGIC"])
        mutations.extend([
            ("owner machine", marker + 8, "<I", 0x14c, "serves range"),
            ("owner range", marker + 12, "<I", 0, "serves range"),
        ])
    for label, offset, fmt, value, expected in mutations:
        changed = bytearray(data)
        struct.pack_into(fmt, changed, offset, value)
        try:
            check(changed, name, bounds, allowed)
        except (ValueError, PE["Fault"]) as error:
            if expected in str(error):
                continue
            raise AssertionError("%s mutation failed for the wrong reason: %s" % (label, error))
        raise AssertionError("accepted altered %s" % label)
    return len(mutations)


def audit(path, bounds):
    name = path.name.upper()
    if name not in ("WKWDFH.SYS", "WKWDFB.SYS"):
        raise ValueError("unknown owner or publisher image")
    data = path.read_bytes()
    listing = (LISTS / (name.lower() + ".amd64.allow")).read_text(encoding="ascii")
    allowed = PE["parse_list"](listing)
    PE["check_systems"](allowed, PE["list_systems"](listing), PE["disk_catalog"](str(LISTS)))
    functions, records, _, _ = check(data, name, bounds, allowed)
    count = altered_copies(data, name, bounds, allowed)
    print("%s: native PE32+, %d imports, %d runtime functions, %d v1 records, %d altered copies rejected"
          % (path, len(allowed), functions, records, count))


def selftest():
    allowed = {("ntoskrnl.exe", "DbgPrint")}
    base = bytearray(PE["make_pe"]({"ntoskrnl.exe": ["DbgPrint"]}, machine=0x8664))
    image = PE["Image"](base)
    opt = image.opt
    table = opt + image.table
    struct.pack_into("<H", base, opt - 2, 2)
    struct.pack_into("<I", base, opt + 16, 0x1040)
    struct.pack_into("<HH", base, opt + 48, 5, 2)
    struct.pack_into("<I", base, opt + 56, 0x2000)
    struct.pack_into("<H", base, opt + 68, 1)
    struct.pack_into("<I", base, table + 128 + 36, 0x60000020)
    struct.pack_into("<II", base, table + 3 * 8, 0x1060, 12)
    struct.pack_into("<II", base, table + 5 * 8, 0x1080, 12)
    struct.pack_into("<III", base, 0x260, 0x1040, 0x1050, 0x1070)
    base[0x270] = 1
    struct.pack_into("<IIHH", base, 0x280, 0x1000, 12, 0xa050, 0)
    publisher = bytes(base)
    struct.pack_into("<8sIII", base, 0x2a0, PACKAGE["OWNER_MAGIC"], 0x8664, 1, 2)
    assert check(publisher, "WKWDFB.SYS", (1, 2), allowed) == (1, 1, 0, 0)
    assert check(base, "WKWDFH.SYS", (1, 2), allowed) == (1, 1, 0, 0)
    count = altered_copies(base, "WKWDFH.SYS", (1, 2), allowed)
    count += altered_copies(publisher, "WKWDFB.SYS", (1, 2), allowed)
    print("KMDF owner/publisher PE fixtures: %d altered copies rejected" % count)


if __name__ == "__main__":
    if sys.argv[1:] == ["selftest"]:
        selftest()
    else:
        audit(Path(sys.argv[1]), tuple(map(int, sys.argv[2:])))
