"""Writes the generated images of the R1 probes (design record 0113, section 7).

    python pr98gen.py OUTDIR

PRD01.SYS to PRD11.SYS: one detector per kernel name of section 2, in
pr98vxd.c's order, each importing its one name and exporting the bound cell
as WkDetectedImport (installer/mkdetect.py's form). PR98CMP.SYS: a companion
of record 0044's form, no code, one import per name below and one data export
per import cell (Cell0 to Cell5), so that the system's loader binds it and a
probe reads the cells. Test files only.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "installer"))
from mkdetect import image  # noqa: E402

NAMES = (
    ("hal.dll", "HalGetBusDataByOffset"),
    ("ntoskrnl.exe", "ExInterlockedAddLargeInteger"),
    ("ntoskrnl.exe", "ExInterlockedAddUlong"),
    ("ntoskrnl.exe", "ExInterlockedInsertHeadList"),
    ("ntoskrnl.exe", "ExInterlockedInsertTailList"),
    ("ntoskrnl.exe", "ExInterlockedRemoveHeadList"),
    ("ntoskrnl.exe", "KeGetRecommendedSharedDataAlignment"),
    ("ntoskrnl.exe", "KeNumberProcessors"),
    ("ntoskrnl.exe", "MmMapLockedPagesSpecifyCache"),
    ("ntoskrnl.exe", "RtlUpcaseUnicodeString"),
    ("ntoskrnl.exe", "SeSinglePrivilegeCheck"),
)
# The companion's cells, in pr98nam.c's order.
COMPANION = (
    ("ntoskrnl.exe", "IoAllocateMdl"),
    ("ntoskrnl.exe", "ExInterlockedAddUlong"),
    ("ntoskrnl.exe", "KeNumberProcessors"),
    ("ntoskrnl.exe", "ExfInterlockedInsertHeadList"),
    ("hal.dll", "HalGetBusData"),
    ("hal.dll", "HalGetBusDataByOffset"),
)


def companion(rows, dll=b"PR98CMP.SYS"):
    modules = []
    for module, _ in rows:
        if module not in modules:
            modules.append(module)
    sec = bytearray(0x1000)
    rva = 0x1000
    pos = 20 * (len(modules) + 1)
    thunks = {}
    for module in modules:
        count = sum(1 for m, _ in rows if m == module)
        ilt, pos = pos, pos + 4 * (count + 1)
        iat, pos = pos, pos + 4 * (count + 1)
        thunks[module] = (ilt, iat)
    cells = []
    for index, module in enumerate(modules):
        ilt, iat = thunks[module]
        slot = 0
        for m, name in rows:
            if m != module:
                continue
            hint = pos
            raw = struct.pack("<H", 0) + name.encode("ascii") + b"\0"
            sec[pos:pos + len(raw)] = raw
            pos += (len(raw) + 1) & ~1
            struct.pack_into("<I", sec, ilt + 4 * slot, rva + hint)
            struct.pack_into("<I", sec, iat + 4 * slot, rva + hint)
            cells.append((rows.index((m, name)), rva + iat + 4 * slot))
            slot += 1
        mname = pos
        sec[pos:pos + len(module) + 1] = module.encode("ascii") + b"\0"
        pos += (len(module) + 2) & ~1
        struct.pack_into("<5I", sec, 20 * index, rva + ilt, 0, 0, rva + mname, rva + iat)
    cells.sort()
    pos = (pos + 3) & ~3
    export = pos
    n = len(cells)
    functions = export + 40
    names = functions + 4 * n
    ordinals = names + 4 * n
    strings = ordinals + 2 * n
    sec[strings:strings + len(dll) + 1] = dll + b"\0"
    dllrva = rva + strings
    strings += len(dll) + 1
    for i, (_, cell) in enumerate(cells):
        struct.pack_into("<I", sec, functions + 4 * i, cell)
        label = ("Cell%d" % i).encode("ascii") + b"\0"
        sec[strings:strings + len(label)] = label
        struct.pack_into("<I", sec, names + 4 * i, rva + strings)
        struct.pack_into("<H", sec, ordinals + 2 * i, i)
        strings += len(label)
    struct.pack_into("<IIHHIIIIIII", sec, export, 0, 0, 0, 0, dllrva, 1, n, n,
                     rva + functions, rva + names, rva + ordinals)
    size = (strings + 0x1ff) & ~0x1ff
    data = bytearray(0x200 + size)
    data[0:2] = b"MZ"
    struct.pack_into("<I", data, 0x3C, 0x40)
    pe = 0x40
    data[pe:pe + 4] = b"PE\0\0"
    struct.pack_into("<HHIIIHH", data, pe + 4, 0x14C, 1, 0, 0, 0, 0xE0, 0x2102)
    opt = pe + 24
    struct.pack_into("<H", data, opt, 0x10B)
    struct.pack_into("<I", data, opt + 0x08, size)
    struct.pack_into("<I", data, opt + 0x1C, 0x10000)
    struct.pack_into("<II", data, opt + 0x20, 0x1000, 0x200)
    struct.pack_into("<HH", data, opt + 0x28, 3, 10)
    struct.pack_into("<HH", data, opt + 0x30, 3, 10)
    struct.pack_into("<I", data, opt + 0x38, 0x2000)
    struct.pack_into("<I", data, opt + 0x3C, 0x200)
    struct.pack_into("<H", data, opt + 0x44, 1)
    struct.pack_into("<IIII", data, opt + 0x48, 0x100000, 0x1000, 0x100000, 0x1000)
    struct.pack_into("<I", data, opt + 0x5C, 16)
    struct.pack_into("<II", data, opt + 0x60, rva + export, strings - export)
    struct.pack_into("<II", data, opt + 0x68, rva, 20 * (len(modules) + 1))
    sect = opt + 0xE0
    data[sect:sect + 8] = b".idata\0\0"
    struct.pack_into("<IIIIIIHHI", data, sect + 8, 0x1000, 0x1000, size, 0x200, 0, 0, 0, 0, 0xC0000040)
    data[0x200:0x200 + size] = sec[:size]
    return bytes(data)


def main(out):
    os.makedirs(out, exist_ok=True)
    for number, (module, name) in enumerate(NAMES, 1):
        with open(os.path.join(out, "PRD%02d.SYS" % number), "wb") as f:
            f.write(image(module, name, bind_address=True))
    with open(os.path.join(out, "PR98CMP.SYS"), "wb") as f:
        f.write(companion(COMPANION))


if __name__ == "__main__":
    main(sys.argv[1])
