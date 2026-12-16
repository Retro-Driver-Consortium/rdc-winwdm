#!/usr/bin/env python3
"""Compare two build folders file by file, and say which differences are only
the time a tool wrote into a PE image (docs/testing/build-reproduction.md,
section 13; roadmap task 0.7).

    python3 -I -B scripts/compare-builds.py FOLDER_A FOLDER_B
    python3 -I -B scripts/compare-builds.py --shipped-only STAGE_A STAGE_B
    python3 -I -B scripts/compare-builds.py --self-test

Each differing PE32 or PE32+ image is compared again with the timestamps
cleared and the checksum recomputed by the build's PE normaliser. A difference
in any other byte stays a difference. Other files are compared byte for byte.

Exit 0 when every file of both folders is present in both and identical or
identical after the normalisation, 1 otherwise. The default comparison can
exit 1 on build intermediates even when the release reproduces. Pass two
release.py staging folders to --shipped-only to compare SHA256SUMS and the
files it lists byte for byte. Differences or missing files exit 1.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import collections
from contextlib import redirect_stdout
import io
import os
from pathlib import Path
import re
import struct
import sys


sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "src/installer"))
from pe_normalise import normalise as normalise_image


def normalise(data):
    """Return the normalised bytes and whether the input was a readable PE."""
    try:
        return normalise_image(data), True
    except ValueError:
        return data, False


def listing(root):
    names = set()
    for folder, _, files in os.walk(root):
        for name in files:
            names.add(os.path.relpath(os.path.join(folder, name), root).replace("\\", "/"))
    return names


def compare(a, b, shipped_only=False):
    """Return (identical, normalised_only, different, only_a, only_b)."""
    if shipped_only:
        fa, fb = shipped_files(a), shipped_files(b)
    else:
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
        if shipped_only:
            different.append(name)
        else:
            nx, px = normalise(x)
            ny, py = normalise(y)
            (timed if px and py and nx == ny else different).append(name)
    return same, timed, different, sorted(fa - fb), sorted(fb - fa)


def shipped_files(root):
    """Read a release stage's manifest and require each listed file."""
    names = {"SHA256SUMS"}
    for line in (Path(root) / "SHA256SUMS").read_text(encoding="utf-8").splitlines():
        match = re.fullmatch(r"[0-9a-f]{64}  (.+)", line)
        if not match or match[1] in names:
            raise ValueError(f"{root}: malformed or duplicate SHA256SUMS row: {line}")
        names.add(match[1])
    if len(names) == 1:
        raise ValueError(f"{root}: SHA256SUMS lists no shipped files")
    missing = names - listing(root)
    if missing:
        raise ValueError(f"{root}: missing shipped files: {', '.join(sorted(missing))}")
    return names


def image(stamp, code, rsrc_stamp, wide):
    """A minimal PE image: one section holding a resource directory."""
    d = bytearray(0x400)
    d[0:2] = b"MZ"
    struct.pack_into("<I", d, 0x3C, 0x80)
    d[0x80:0x84] = b"PE\0\0"
    struct.pack_into("<H", d, 0x86, 1)
    struct.pack_into("<I", d, 0x88, stamp)
    opt_size, magic, directory = (0xF0, 0x20B, 112) if wide else (0xE0, 0x10B, 96)
    struct.pack_into("<H", d, 0x94, opt_size)
    struct.pack_into("<H", d, 0x98, magic)
    struct.pack_into("<I", d, 0x98 + 64, stamp)
    struct.pack_into("<I", d, 0x98 + directory - 4, 16)
    struct.pack_into("<II", d, 0x98 + directory + 16, 0x1000, 0x40)
    sec = 0x98 + opt_size
    struct.pack_into("<IIII", d, sec + 8, 0x100, 0x1000, 0x100, 0x200)
    struct.pack_into("<I", d, 0x200 + 4, rsrc_stamp)
    d[0x300] = code
    return bytes(d)


def self_test():
    import hashlib
    import shutil
    import tempfile

    cases = 0
    tmp = tempfile.mkdtemp(prefix="cmpbuilds")
    try:
        for name, stamp, code, rsrc in (("a", 1, 5, 7), ("b", 2, 5, 9), ("c", 2, 6, 9)):
            os.mkdir(os.path.join(tmp, name))
            for leaf, wide in (("x86.exe", False), ("x64.exe", True)):
                with open(os.path.join(tmp, name, leaf), "wb") as stream:
                    stream.write(image(stamp, code, rsrc, wide))
            with open(os.path.join(tmp, name, "t.map"), "wb") as stream:
                stream.write(name.encode())
        a, b, c = (os.path.join(tmp, n) for n in "abc")
        same, timed, different, only_a, only_b = compare(a, b)
        assert timed == ["x64.exe", "x86.exe"] and different == ["t.map"], (timed, different)
        cases += 3
        assert compare(a, c)[2] == ["t.map", "x64.exe", "x86.exe"]
        cases += 2
        os.remove(os.path.join(c, "t.map"))
        assert compare(a, c)[3] == ["t.map"]
        cases += 1
        assert normalise(b"not a pe")[1] is False and normalise(b"MZ")[1] is False
        cases += 2

        # The stages reproduce byte for byte; the build folders still differ.
        stages = [Path(tmp, name) for name in ("stage-a", "stage-b")]
        for index, stage in enumerate(stages):
            stage.mkdir()
            payload = image(0, 5, 0, False)
            (stage / "setup.exe").write_bytes(payload)
            (stage / "SHA256SUMS").write_text(
                hashlib.sha256(payload).hexdigest() + "  setup.exe\n", encoding="ascii")
            (stage / "extra.log").write_text(str(index), encoding="ascii")
        first, second = stages
        with redirect_stdout(io.StringIO()):
            assert main([str(a), str(b)]) == 1
            args = ["--shipped-only", str(first), str(second)]
            assert main(args) == 0
            (second / "setup.exe").write_bytes(image(1, 5, 0, False))
            assert main(args) == 1  # Even a PE timestamp changes the shipped bytes.
            (second / "setup.exe").unlink()
            assert main(args) == 1
            (second / "SHA256SUMS").unlink()
            assert main(args) == 1
        (second / "SHA256SUMS").write_bytes(b"\xff")
        output = io.StringIO()
        with redirect_stdout(output):
            assert main(args) == 1
        assert "utf-8" in output.getvalue() and "0xff" in output.getvalue()
        cases += 6
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("compare-builds self-test: %d cases, 0 wrong" % cases)


def main(argv):
    if argv == ["--self-test"]:
        self_test()
        return 0
    shipped_only = argv[:1] == ["--shipped-only"]
    folders = argv[1:] if shipped_only else argv
    if len(folders) != 2:
        print(__doc__)
        return 2
    try:
        same, timed, different, only_a, only_b = compare(*folders, shipped_only=shipped_only)
    except (OSError, ValueError) as error:
        print(error)
        return 1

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
        if shipped_only or n.rsplit(".", 1)[-1].lower() not in ("obj", "map", "lib", "exp"):
            print("  differs:", n)
    return 0 if not (different or only_a or only_b) else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
