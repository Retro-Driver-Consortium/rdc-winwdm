#!/usr/bin/env python3
"""Compare two build folders file by file, and say which differences are only
the time a tool wrote into a PE image (docs/testing/build-reproduction.md,
section 13; roadmap task 0.7).

    python3 -I -B scripts/compare-builds.py [--self-test] FOLDER_A FOLDER_B

Every file of both folders is compared byte for byte. A file that differs and
is a 32-bit PE image is compared again after four kinds of field are zeroed in
both copies: the COFF TimeDateStamp, the optional header CheckSum, the
TimeDateStamp of each debug directory entry and the TimeDateStamp of each
IMAGE_RESOURCE_DIRECTORY (the Open Watcom resource compiler writes one). Any
other byte that differs stays a difference. Other files (maps, objects,
libraries, an installer that packs PE images) are reported as differing and
not normalised; the report says so, and the caller reads why.

Exit 0 when every file of both folders is present in both and identical or
identical after the normalisation, 1 otherwise. The report names each file
that stays different, with its type counts.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import collections
import os
import struct
import sys


def normalise(data):
    """Return (bytes with the time fields zeroed, True) for a 32-bit PE image,
    else (the bytes, False)."""
    d = bytearray(data)
    try:
        if d[:2] != b"MZ":
            return bytes(d), False
        e = struct.unpack_from("<I", d, 0x3C)[0]
        if d[e:e + 4] != b"PE\0\0":
            return bytes(d), False
        opt = e + 24
        if struct.unpack_from("<H", d, opt)[0] != 0x10B:
            return bytes(d), False
        d[e + 8:e + 12] = bytes(4)
        d[opt + 64:opt + 68] = bytes(4)
        count = struct.unpack_from("<H", d, e + 6)[0]
        size = struct.unpack_from("<H", d, e + 20)[0]
        sections = [struct.unpack_from("<IIII", d, opt + size + i * 40 + 8)
                    for i in range(count)]

        def offset(rva):
            for vsize, va, rsize, raw in sections:
                if va <= rva < va + max(vsize, rsize):
                    return raw + rva - va
            return None

        rva, length = struct.unpack_from("<II", d, opt + 96 + 6 * 8)
        at = offset(rva) if rva else None
        if at is not None:
            for j in range(length // 28):
                d[at + j * 28 + 4:at + j * 28 + 8] = bytes(4)
        rva = struct.unpack_from("<I", d, opt + 96 + 2 * 8)[0]
        base = offset(rva) if rva else None
        if base is not None:
            def walk(o, depth):
                d[o + 4:o + 8] = bytes(4)
                named, ids = struct.unpack_from("<HH", d, o + 12)
                for i in range(named + ids):
                    to = struct.unpack_from("<I", d, o + 20 + i * 8)[0]
                    if to & 0x80000000 and depth < 4:
                        walk(base + (to & 0x7FFFFFFF), depth + 1)
            walk(base, 0)
        return bytes(d), True
    except (struct.error, IndexError):
        return data, False


def listing(root):
    names = set()
    for folder, _, files in os.walk(root):
        for name in files:
            names.add(os.path.relpath(os.path.join(folder, name), root).replace("\\", "/"))
    return names


def compare(a, b):
    """Return (identical, normalised_only, different, only_a, only_b)."""
    fa, fb = listing(a), listing(b)
    same, timed, different = [], [], []
    for name in sorted(fa & fb):
        with open(os.path.join(a, name), "rb") as stream:
            x = stream.read()
        with open(os.path.join(b, name), "rb") as stream:
            y = stream.read()
        if x == y:
            same.append(name)
            continue
        nx, px = normalise(x)
        ny, py = normalise(y)
        (timed if px and py and nx == ny else different).append(name)
    return same, timed, different, sorted(fa - fb), sorted(fb - fa)


def image(stamp, code, rsrc_stamp):
    """A minimal PE32 image: one section holding a resource directory."""
    d = bytearray(0x400)
    d[0:2] = b"MZ"
    struct.pack_into("<I", d, 0x3C, 0x80)
    d[0x80:0x84] = b"PE\0\0"
    struct.pack_into("<H", d, 0x86, 1)
    struct.pack_into("<I", d, 0x88, stamp)
    struct.pack_into("<H", d, 0x94, 0xE0)
    struct.pack_into("<H", d, 0x98, 0x10B)
    struct.pack_into("<I", d, 0x98 + 64, stamp)
    struct.pack_into("<II", d, 0x98 + 96 + 16, 0x1000, 0x40)
    sec = 0x98 + 0xE0
    struct.pack_into("<IIII", d, sec + 8, 0x100, 0x1000, 0x100, 0x200)
    struct.pack_into("<I", d, 0x200 + 4, rsrc_stamp)
    d[0x300] = code
    return bytes(d)


def self_test():
    import shutil
    import tempfile

    cases = 0
    tmp = tempfile.mkdtemp(prefix="cmpbuilds")
    try:
        for name, data in (("a", image(1, 5, 7)), ("b", image(2, 5, 9)), ("c", image(2, 6, 9))):
            os.mkdir(os.path.join(tmp, name))
            with open(os.path.join(tmp, name, "x.exe"), "wb") as stream:
                stream.write(data)
            with open(os.path.join(tmp, name, "t.map"), "wb") as stream:
                stream.write(name.encode())
        a, b, c = (os.path.join(tmp, n) for n in "abc")
        same, timed, different, only_a, only_b = compare(a, b)
        assert timed == ["x.exe"] and different == ["t.map"], (timed, different)
        cases += 2
        assert "x.exe" in compare(a, c)[2]  # a code byte is not a time field
        cases += 1
        os.remove(os.path.join(c, "t.map"))
        assert compare(a, c)[3] == ["t.map"]
        cases += 1
        assert normalise(b"not a pe")[1] is False and normalise(b"MZ")[1] is False
        cases += 2
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("compare-builds self-test: %d cases, 0 wrong" % cases)


def main(argv):
    if argv == ["--self-test"]:
        self_test()
        return 0
    if len(argv) != 2:
        print(__doc__)
        return 2
    same, timed, different, only_a, only_b = compare(*argv)

    def kinds(names):
        return dict(collections.Counter(n.rsplit(".", 1)[-1].lower() for n in names))

    print("only in A: %d, only in B: %d" % (len(only_a), len(only_b)))
    for n in only_a:
        print("  only A:", n)
    for n in only_b:
        print("  only B:", n)
    print("identical: %d" % len(same))
    print("differ only in PE time fields: %d %s" % (len(timed), kinds(timed)))
    print("differ otherwise: %d %s" % (len(different), kinds(different)))
    for n in different:
        if n.rsplit(".", 1)[-1].lower() not in ("obj", "map", "lib", "exp"):
            print("  differs:", n)
    return 0 if not (different or only_a or only_b) else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
