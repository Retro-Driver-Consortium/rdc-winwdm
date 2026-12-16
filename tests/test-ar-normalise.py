"""Check COFF ar and Watcom OMF library timestamp normalisation.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import struct
import sys
import tempfile
import unittest


sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "src/installer"))
from ar_normalise import normalise, normalise_file


def member(name, body, metadata=(b"123456", b"12", b"34", b"100666")):
    header = name.ljust(16) + b"".join(
        field.ljust(width) for field, width in zip(metadata, (12, 6, 6, 8))
    )
    return header + str(len(body)).encode("ascii").ljust(10) + b"`\n" + body + b"\n" * (len(body) % 2)


def archive(stamp, metadata):
    coff = struct.pack("<HHIIIHH", 0x14C, 0, stamp, 0, 0, 0, 0) + b"COFF data"
    short = struct.pack("<HHHHIIHH", 0, 0xFFFF, 0, 0x8664, stamp, 10, 0, 0) + b"short data"
    return (b"!<arch>\n" + member(b"/", b"index!", metadata)
            + member(b"//", b"long-module-name.obj\0", metadata)
            + member(b"/0", coff, metadata)
            + member(b"#1/5", b"x.obj" + short, metadata))


def record(kind, body, checksum=True):
    data = struct.pack("<BH", kind, len(body) + 1) + body
    return data + bytes([(-sum(data)) & 0xFF if checksum else 0])


def watcom(stamp, checksum=False):
    module = (record(0x80, b"\x03a.c")
              + record(0x88, b"\x80\xe9" + stamp + b"\x03a.c")
              + record(0x88, b"\x80\xe9")
              + record(0x88, b"\xc0\xfeT" + stamp)
              + record(0x88, b"\xc0\xfeT" + stamp, checksum=checksum)
              + record(0x8A, b"\0"))
    page = 32
    first = struct.pack("<BHIHB", 0xF0, page - 3, 512, 1, 0).ljust(page, b"\0")
    end = struct.pack("<BH", 0xF1, 512 - page - len(module.ljust(64, b"\0")) - 3)
    return (first + module.ljust(64, b"\0") + end).ljust(512, b"\0") + bytes(512)


class ArchiveTest(unittest.TestCase):
    def test_coff_metadata_and_timestamps(self):
        original = archive(1234, (b"123456", b"", b"34", b"100666"))
        expected = archive(0, (b"0", b"0", b"0", b"100644"))
        self.assertEqual(normalise(original), expected)
        self.assertEqual(normalise(expected), expected)

    def test_omf_metadata_and_checksums(self):
        original = watcom(bytes.fromhex("12345678"))
        expected = watcom(bytes(4), checksum=True)
        self.assertEqual(normalise(original), expected)
        self.assertEqual(normalise(watcom(bytes.fromhex("5e000000"))), expected)
        self.assertEqual(normalise(expected), expected)

    def test_malformed(self):
        data = archive(1234, (b"0",) * 4)
        bad_metadata = data[:24] + b"x" + data[25:]
        bad_size = data[:56] + b"9" * 10 + data[66:]
        bad_padding = b"!<arch>\n" + member(b"/", b"x")[:-1] + b"?"
        bad_coff = b"!<arch>\n" + member(b"x.obj/", b"broken")
        bad_omf = watcom(bytes(4))
        bad_omf = bad_omf[:32] + b"\x80\xff\xff" + bad_omf[35:]
        for sample in (b"invalid", data[:-2], bad_metadata, bad_size, bad_padding,
                       bad_coff, bad_omf, watcom(bytes(4))[:-1]):
            with self.subTest(sample=sample[:16]), self.assertRaises(ValueError):
                normalise(sample)

    def test_file_preserved_when_malformed(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "bad.lib"
            path.write_bytes(b"broken")
            with self.assertRaisesRegex(SystemExit, "ar_normalise: .*bad.lib"):
                normalise_file(path)
            self.assertEqual(path.read_bytes(), b"broken")
            self.assertEqual(list(Path(directory).iterdir()), [path])


if __name__ == "__main__":
    if sys.argv[1:] == ["selftest"]:
        sys.argv.pop()
    unittest.main()

