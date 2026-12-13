"""Check the own KMDF pair's amd64 exception directories (records 0101 and 0127).

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
SPDX-License-Identifier: GPL-2.0-or-later
"""

from pathlib import Path
import runpy
import struct
import sys

SRC = Path(__file__).resolve().parents[1]
PE = runpy.run_path(str(SRC.parent / "scripts/check-imports.py"))
# Slots occupied by each version 1 operation, including its operands.
SLOTS = {0: 1, 2: 1, 3: 1, 4: 2, 5: 3, 8: 2, 9: 3, 10: 1}


def check(data):
    image = PE["Image"](data)
    if not image.wide:
        raise ValueError("expected an amd64 PE32+ image")
    limit = PE["u32"](data, image.opt + 56)
    # Use actual section sizes, excluding executable sections' raw padding.
    coff = image.opt - 20
    sections = image.opt + struct.unpack_from("<H", data, coff + 16)[0]
    count = struct.unpack_from("<H", data, coff + 2)[0]
    executable = []
    for at in range(sections, sections + count * 40, 40):
        length, rva, raw_size = struct.unpack_from("<III", data, at + 8)
        if PE["u32"](data, at + 36) & 0x20000000:
            executable.append((rva, min(rva + (length or raw_size), limit)))

    def read(rva, size):
        if not 0 < rva < limit or rva + size > limit:
            raise ValueError("RVA %#x (size %d) is outside the image" % (rva, size))
        return image.offset(rva, size)

    def code_range(begin, end):
        if not any(start <= begin < end <= stop for start, stop in executable):
            raise ValueError("function range %#x..%#x is not executable" % (begin, end))

    rva, size = image.directory(3)
    if not size or size % 12:
        raise ValueError("exception directory has an invalid size")
    table = read(rva, size)
    records = set()
    handlers = chains = previous = 0
    for begin, end, unwind in struct.iter_unpack("<III", data[table:table + size]):
        code_range(begin, end)
        if begin < previous:
            raise ValueError("exception directory is unsorted or overlaps at %#x" % begin)
        previous = end
        chain = set()
        while unwind not in records:
            if unwind in chain or unwind & 3:
                raise ValueError("cyclic or unaligned unwind record at %#x" % unwind)
            chain.add(unwind)
            at = read(unwind, 4)
            version_flags, _, count, _ = struct.unpack_from("<4B", data, at)
            version = version_flags & 7
            flags = version_flags >> 3
            if version != 1:
                raise ValueError("unwind record %#x has version %d" % (unwind, version))
            if flags & ~7 or (flags & 4 and flags & 3):
                raise ValueError("invalid unwind flags at %#x" % unwind)
            tail = 4 + 2 * ((count + 1) & ~1)
            read(unwind, tail + (12 if flags & 4 else 4 if flags & 3 else 0))
            slot = 0
            while slot < count:
                op = data[at + 5 + slot * 2]
                kind, info = op & 15, op >> 4
                if kind in (6, 7):
                    raise ValueError("unwind record %#x has UWOP %d" % (unwind, kind))
                slots = (2 + info if info < 2 else 0) if kind == 1 else SLOTS.get(kind, 0)
                if not slots or slot + slots > count:
                    raise ValueError("invalid unwind operation at %#x, slot %d" % (unwind, slot))
                slot += slots
            if flags & 4:
                chains += 1
                start, stop, unwind = struct.unpack_from("<III", data, at + tail)
                code_range(start, stop)
            else:
                if flags & 3:
                    handler = PE["u32"](data, at + tail)
                    code_range(handler, handler + 1)
                    handlers += 1
                break
        records.update(chain)
    return size // 12, len(records), handlers, chains


def selftest():
    data = bytearray(PE["make_pe"](machine=0x8664))
    struct.pack_into("<I", data, 0x58 + 56, 0x2000)
    struct.pack_into("<I", data, 0x58 + 112 + 128 + 36, 0x20000000)
    struct.pack_into("<II", data, 0x58 + 112 + 3 * 8, 0x1040, 24)
    struct.pack_into("<6I", data, 0x240, 0x1000, 0x1010, 0x1060,
                     0x1010, 0x1020, 0x1068)
    # An operand slot containing 0x06 is data, not UWOP_EPILOG.
    data[0x260:0x26c] = bytes((1, 4, 2, 0, 4, 1, 0, 6, 1, 0, 0, 0))
    assert check(data) == (2, 2, 0, 0)
    for offset, fmt, value in (
            (0x260, "<B", 2), (0x265, "<B", 6), (0x265, "<B", 7),
            (0x24c, "<I", 0x100f), (0x250, "<I", 0x1201),
            (0x248, "<I", 0x2000), (0x262, "<B", 1)):
        changed = bytearray(data)
        struct.pack_into(fmt, changed, offset, value)
        try:
            check(changed)
        except (PE["Fault"], ValueError):
            continue
        raise AssertionError("accepted changed unwind fixture at %#x" % offset)
    # A chain can point outside the primary table. Read the terminal unwind
    # record too, including the handler RVA when that record has a handler.
    struct.pack_into("<B", data, 0x268, 1 | (4 << 3))
    struct.pack_into("<III", data, 0x26c, 0x1020, 0x1030, 0x1080)
    struct.pack_into("<II", data, 0x280, 1 | (1 << 3), 0x1000)
    assert check(data) == (2, 3, 1, 1)
    data[0x280] += 1
    try:
        check(data)
    except ValueError as error:
        assert "version 2" in str(error)
    else:
        raise AssertionError("accepted version 2 unwind info through a chain")
    print("kmdf_unwind_test: passing and failing PE32+ fixtures checked")


def main(args):
    paths = [Path(arg) for arg in args]
    if args == ["selftest"]:
        selftest()
        paths = [path for path in (SRC / "build/kmdf/amd64/WDF01000.SYS",
                                   SRC / "build/wdfldr-wdk/amd64/WDFLDR.SYS")
                 if path.is_file()]
    elif not paths:
        print("usage: kmdf_unwind_test.py selftest | IMAGE [IMAGE ...]", file=sys.stderr)
        return 2
    for path in paths:
        try:
            functions, records, handlers, chains = check(path.read_bytes())
        except (OSError, ValueError, PE["Fault"], struct.error) as error:
            print("%s: %s" % (path, error), file=sys.stderr)
            return 1
        print("%s: %d functions, %d version 1 unwind records, %d with handlers, "
              "%d chained, no UWOP 6/7" % (path, functions, records, handlers, chains))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
