"""The WDM import surface of a driver kit's wdm.lib, and each backend's cover of it.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later

A WDM driver links against its kit's wdm.lib, so the names that library
imports from NTOSKRNL.EXE and HAL.DLL are the names a driver of that kit's
level can import (design record 0005). This reads them from the library
itself (no header is parsed and nothing of the kit is copied) and sets them
beside the names each backend of this tree supplies:

  vmm   WINWDM.386's second stage: every name of a WK_EXPORT table in
        src/kernel/vxd_*.c and of kernelExports in src/kernel/vxd_loader.c
  host  WDMHOST.SYS: every name of a WH_EXPORT table in src/host/*.c, the
        names the host links to its own code before the kernel's

Usage, from src/:
  python3 qa/wdm_level_surface.py surface WDM.LIB [WDM.LIB ...]
  python3 qa/wdm_level_surface.py cover LEVEL-WDM.LIB FLOOR-WDM.LIB OUT.csv
  python3 qa/wdm_level_surface.py names WDM.LIB PREFIX [vmm]
  python3 qa/wdm_level_surface.py selftest

The cover CSV has one row per name of the level's library: its module, whether
the floor's library has it too, and whether each backend supplies it. names
writes PREFIX_names.h, PREFIX_ntoskrnl.def and PREFIX_hal.def, the import
lists of a test driver that imports every name, or with vmm every name the VMM
backend supplies (its loader refuses an image with a missing import).
"""
import csv
import re
import struct
import sys
from pathlib import Path

SRC = Path(__file__).resolve().parents[1]


def ar_members(data):
    """Yield (name, body) of each member of a COFF archive, the linker members skipped."""
    if data[:8] != b"!<arch>\n":
        raise ValueError("not an archive")
    pos = 8
    while pos + 60 <= len(data):
        header = data[pos:pos + 60]
        name = header[:16].decode("ascii", "replace").strip()
        size = int(header[48:58].decode("ascii").strip())
        body = data[pos + 60:pos + 60 + size]
        pos += 60 + size + (size & 1)
        if name in ("/", "//"):
            continue
        yield name, body


def import_of(body):
    """Return (dll, name) of an import member, or None.

    Two forms: the short import object (signature 0, FFFF), whose name and
    DLL follow its 20-byte header; and the long form the older linkers wrote,
    a COFF object whose .idata$6 section holds the hint and the name and
    whose archive member is named for the DLL."""
    if len(body) >= 20:
        sig1, sig2 = struct.unpack_from("<HH", body, 0)
        if sig1 == 0 and sig2 == 0xFFFF:
            size, = struct.unpack_from("<I", body, 12)
            ntype, = struct.unpack_from("<H", body, 18)
            strings = body[20:20 + size].split(b"\0")
            symbol, dll = strings[0].decode("ascii"), strings[1].decode("ascii")
            kind = (ntype >> 2) & 7
            return dll.upper(), undecorate(symbol, kind)
    if len(body) < 20:
        return None
    machine, nsect = struct.unpack_from("<HH", body, 0)
    optsize, = struct.unpack_from("<H", body, 16)
    if machine != 0x14C:
        return None
    found = None
    for i in range(nsect):
        off = 20 + optsize + 40 * i
        sname = body[off:off + 8].rstrip(b"\0")
        rsize, rptr = struct.unpack_from("<II", body, off + 16)
        # The import descriptor (.idata$2) and the null thunk (.idata$3)
        # are members too; their .idata$6 is the DLL's name, not an import.
        if sname in (b".idata$2", b".idata$3"):
            return None
        if sname == b".idata$6" and rsize > 2:
            raw = body[rptr + 2:rptr + rsize]
            found = None, raw.split(b"\0")[0].decode("ascii")
    return found


def undecorate(symbol, kind):
    """The export name of a short import object's symbol, by its name type:
    0 ordinal, 1 the symbol as is, 2 no prefix, 3 no prefix and no @n."""
    if kind == 1:
        return symbol
    if symbol[:1] in "_@?":
        symbol = symbol[1:]
    if kind == 3:
        symbol = symbol.split("@")[0]
    return symbol


def surface(path):
    """The set of (MODULE, name) a wdm.lib imports."""
    data = Path(path).read_bytes()
    result = set()
    for member, body in ar_members(data):
        found = import_of(body)
        if not found:
            continue
        dll, name = found
        if dll is None:
            dll = member.rstrip("/").upper()
        if dll in ("NTOSKRNL.EXE", "HAL.DLL") and name:
            result.add((dll, name))
    return result


TABLE = re.compile(r"(?:static\s+)?(?:const\s+)?(WK_EXPORT|WH_EXPORT|WK_RTL_EXPORT|EXPORT)\s+(\w+)\s*\[\s*\]\s*=\s*\{(.*?)\n\};",
                   re.S)
# An entry is { "Name", ... } or, in the host's tables, E("Name", ...).
ENTRY = re.compile(r"(?:\{|\bE\()\s*\"([A-Za-z_][\w@]*)\"\s*,")


def table_names(paths, kinds, skip=()):
    """Names of every export table of the given kinds in the given files."""
    names = set()
    for path in paths:
        text = Path(path).read_text(encoding="ascii", errors="replace")
        for kind, table, body in TABLE.findall(text):
            if kind in kinds and table not in skip:
                names.update(ENTRY.findall(body))
    return names


# The portable tables, linked by both backends.
SHARED = [SRC / "kernel" / "wdmrtl.c", SRC / "kernel" / "wdmsd.c", SRC / "kernel" / "wdmsvc.c", SRC / "kernel" / "wdmext.c"]


def vmm_names():
    files = sorted((SRC / "kernel").glob("vxd_*.c"))
    return table_names(files + SHARED, ("WK_EXPORT", "WK_RTL_EXPORT", "EXPORT"))


# The host's tables that are not resolution tables for ntoskrnl.exe or
# hal.dll: the class modules' exports, looked up by their own module names.
HOST_OTHER = ("WhPortClsExports", "WhKsExports", "WhUsbdExports")


def host_names():
    files = sorted((SRC / "host").glob("*.c"))
    return table_names(files + SHARED, ("WH_EXPORT", "WK_RTL_EXPORT"), HOST_OTHER)


def cover(level, floor, out):
    top = surface(level)
    base = {name for _, name in surface(floor)}
    vmm, host = vmm_names(), host_names()
    rows = sorted(top, key=lambda r: (r[1].lower(), r[0]))
    with open(out, "w", newline="") as f:
        w = csv.writer(f, lineterminator="\r\n")
        w.writerow(["Module", "Name", "In the floor's wdm.lib", "WINWDM.386 stage 2", "WDMHOST.SYS table"])
        for dll, name in rows:
            w.writerow([dll, name, "yes" if name in base else "",
                        "yes" if name in vmm else "", "yes" if name in host else ""])
    n = len(rows)
    print("names %d, in the floor %d, vmm %d, host table %d" % (
        n, sum(1 for _, x in rows if x in base), sum(1 for _, x in rows if x in vmm),
        sum(1 for _, x in rows if x in host)))


def names(level, prefix, only=None):
    rows = sorted((r for r in surface(level) if only is None or r[1] in only), key=lambda r: (r[1].lower(), r[0]))
    head = "Written by qa/wdm_level_surface.py: the names of a wdm.lib, see wdm110_test.c."
    notice = ["Copyright (c) 2026 Retro Driver Consortium.", "SPDX-License-Identifier: GPL-2.0-or-later"]

    def write(path, lines):
        Path(path).write_text("\n".join(lines) + "\n", encoding="ascii", newline="\r\n")

    write(prefix + "_names.h", ["/* %s" % head] + [" * " + n for n in notice] + [" */"] +
          ["NAME(%s)" % name for _, name in rows])
    for dll, stem in (("NTOSKRNL.EXE", "ntoskrnl"), ("HAL.DLL", "hal")):
        write("%s_%s.def" % (prefix, stem), ["; " + n for n in [head] + notice] +
              ["LIBRARY %s" % dll.lower(), "EXPORTS"] + ["    " + name for d, name in rows if d == dll])


def selftest():
    # A short import object for _KeFoo@8 from NTOSKRNL.EXE, name type 3.
    names = b"_KeFoo@8\0NTOSKRNL.EXE\0"
    short = struct.pack("<HHHHIIHH", 0, 0xFFFF, 0, 0x14C, 0, len(names), 0, 3 << 2) + names
    assert import_of(short) == ("NTOSKRNL.EXE", "KeFoo"), import_of(short)
    fast = b"@KfBar@4\0HAL.DLL\0"
    short = struct.pack("<HHHHIIHH", 0, 0xFFFF, 0, 0x14C, 0, len(fast), 0, 2 << 2) + fast
    assert import_of(short) == ("HAL.DLL", "KfBar@4"), import_of(short)
    # A long-form member: one section .idata$6 holding hint 0 and "IoBaz".
    raw = b"\0\0IoBaz\0"
    head = struct.pack("<HHIIIHH", 0x14C, 1, 0, 0, 0, 0, 0)
    sect = b".idata$6" + struct.pack("<IIIIIIHHI", 0, 0, len(raw), 60, 0, 0, 0, 0, 0)
    assert import_of(head + sect + raw) == (None, "IoBaz")
    member = lambda n, b: ("%-16s%-12s%-6s%-6s%-8s%-10d`\n" % (n, 0, 0, 0, 644, len(b))).encode() + b + b"\n" * (len(b) & 1)
    arch = b"!<arch>\n" + member("/", b"x") + member("NTOSKRNL.EXE/", head + sect + raw)
    assert [n for n, _ in ar_members(arch)] == ["NTOSKRNL.EXE/"]
    text = 'static const WK_EXPORT t[] = {\n    { "KeOne", (PVOID)a },\n    { "KeTwo", (PVOID)b },\n    { NULL, NULL }\n};\n'
    p = Path(__file__).with_suffix(".selftest.tmp")
    try:
        p.write_text(text)
        assert table_names([p], ("WK_EXPORT",)) == {"KeOne", "KeTwo"}
        assert table_names([p], ("WH_EXPORT",)) == set()
    finally:
        p.unlink()
    print("wdm_level_surface selftest passed")


def main(argv):
    if argv[1:2] == ["selftest"]:
        selftest()
    elif argv[1:2] == ["surface"]:
        for path in argv[2:]:
            for dll, name in sorted(surface(path), key=lambda r: (r[0], r[1].lower())):
                print("%s!%s" % (dll, name))
    elif argv[1:2] == ["names"] and (len(argv) == 4 or argv[4:] == ["vmm"]):
        names(argv[2], argv[3], vmm_names() if len(argv) == 5 else None)
    elif argv[1:2] == ["cover"] and len(argv) == 5:
        cover(argv[2], argv[3], argv[4])
    else:
        print(__doc__)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
