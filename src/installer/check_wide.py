"""Check that no Win32 program holds a wide string constant at an odd address.

    python3 installer/check_wide.py IMAGE_OR_FOLDER...
    python3 installer/check_wide.py selftest

NT 4.0's RegQueryValueExW answers 998 (no access) for a value name at an odd
address, and Open Watcom puts a wide constant at an even or an odd one as
what stands before it happens to end. Reads the x86 PE programs and DLLs
(EXE, DLL) it is given, or finds in the folders it is given, and looks for
UTF-16 text of four or more printable ASCII characters with its NUL in the
sections that hold no code. Prints one line per fault and exits 1 on any,
and on an image it cannot read. This is a search for a pattern: it does not
know which text a program hands to Windows, a shorter name or one with
other characters is not seen, and numbers that look like such text would be
reported. A code section is not read: a push of a constant looks like such
text there, and the compilers of these programs put no constants into it.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
import re
import struct
import sys

TEXT = re.compile(rb"(?:[\x20-\x7e]\0){4,}\0\0")
CODE = 0x20


def sections(data):
    """Yield (name, characteristics, RVA, bytes) of a PE image, or raise ValueError."""
    if data[:2] != b"MZ" or len(data) < 64:
        raise ValueError("not an MZ image")
    pe = struct.unpack_from("<I", data, 60)[0]
    if data[pe:pe + 2] in (b"NE", b"LE"):
        return                      # a Win16 program or a VxD
    if data[pe:pe + 4] != b"PE\0\0" or pe + 24 > len(data):
        raise ValueError("not a PE, NE or LE image")
    count, = struct.unpack_from("<H", data, pe + 6)
    table = pe + 24 + struct.unpack_from("<H", data, pe + 20)[0]
    if table + 40 * count > len(data):
        raise ValueError("section table outside the file")
    for i in range(count):
        at = table + 40 * i
        size, rva, raw_size, raw = struct.unpack_from("<4I", data, at + 8)
        flags, = struct.unpack_from("<I", data, at + 36)
        if raw_size and raw + raw_size > len(data):
            raise ValueError("a section ends outside the file")
        yield data[at:at + 8].rstrip(b"\0").decode("latin-1"), flags, rva, data[raw:raw + raw_size]


def odd_texts(data):
    faults = []
    for name, flags, rva, body in sections(data):
        if flags & CODE or name in (".rsrc", ".reloc"):
            continue
        for found in TEXT.finditer(body):
            if (rva + found.start()) & 1:
                faults.append("%s at %X: %s" % (name, rva + found.start(), found.group()[:-2].decode("utf-16le")))
    return faults


def images(paths):
    for path in paths:
        if not os.path.isdir(path):
            yield path
            continue
        for folder, _, names in os.walk(path):
            for name in sorted(names):
                if name.upper().endswith((".EXE", ".DLL")):
                    yield os.path.join(folder, name)


def image(flags, body, rva=0x1000):
    head = bytearray(0x200)
    head[:2] = b"MZ"
    struct.pack_into("<I", head, 60, 0x40)
    head[0x40:0x44] = b"PE\0\0"
    struct.pack_into("<HH", head, 0x44, 0x14C, 1)
    struct.pack_into("<H", head, 0x54, 0xE0)
    at = 0x40 + 24 + 0xE0
    head[at:at + 6] = b"DGROUP"
    struct.pack_into("<4I", head, at + 8, len(body), rva, len(body), 0x200)
    struct.pack_into("<I", head, at + 36, flags)
    return bytes(head) + body


def selftest():
    name = "UninstallString\0".encode("utf-16le")
    cases = [
        ("even", image(0x40, b"ab" + name), 0),
        ("odd", image(0x40, b"abc" + name), 1),
        ("odd by the section's address", image(0x40, b"ab" + name, 0x1001), 1),
        ("two odd", image(0x40, b"abc" + name + "Publisher\0".encode("utf-16le")), 2),
        ("numbers", image(0x40, b"a" + bytes((1, 0, 2, 0, 3, 0, 4, 0, 0, 0))), 0),
        ("code", image(0x20, b"abc" + name), 0),
        ("a Win16 program", b"MZ" + bytes(58) + struct.pack("<I", 64) + b"NE" + bytes(64), 0),
    ]
    bad = 0
    for what, data, want in cases:
        got = len(odd_texts(data))
        if got != want:
            print("check_wide selftest: %s: %d, want %d" % (what, got, want))
            bad += 1
    whole = image(0x40, b"ab" + name)
    broken = [("a file that is no image", b"PK"), ("a header outside the file", b"MZ" + bytes(58) + b"\xff\xff\0\0"),
              ("a cut section", whole[:-4])]
    for what, data in broken:
        try:
            odd_texts(data)
            print("check_wide selftest: accepted: " + what)
            bad += 1
        except (ValueError, struct.error):
            pass
    print("check_wide selftest: %d cases, %d failures" % (len(cases) + len(broken), bad))
    return 1 if bad else 0


def main(argv):
    if argv == ["selftest"]:
        return selftest()
    if not argv:
        sys.exit(__doc__)
    bad = read = 0
    for path in images(argv):
        read += 1
        try:
            with open(path, "rb") as f:
                faults = odd_texts(f.read())
        except (OSError, ValueError, struct.error) as e:
            faults = [str(e)]
        for fault in faults:
            print("check_wide: %s: %s" % (path, fault))
            bad += 1
    print("check_wide: %d images, %d wide strings at an odd address" % (read, bad))
    return 1 if bad or not read else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
