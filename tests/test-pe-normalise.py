"""Check the PE timestamp fields and checksum on synthetic images.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "src/installer"))
from pe_normalise import STAMP_FIELDS, normalise, normalise_file, stamp_offsets


PE = 0x80
OPT = PE + 24
CHECKSUM = OPT + 64
FIELDS = {
    "coff": (PE + 8,),
    "debug": (0x204, 0x220),
    "resource": (0x304, 0x324),
    "nb10": (0x408,),
}


def image(wide):
    data = bytearray(0x501)
    opt_size, magic, directory = (240, 0x20B, 112) if wide else (224, 0x10B, 96)
    data[:2] = b"MZ"
    struct.pack_into("<I", data, 0x3C, PE)
    struct.pack_into("<4sHH", data, PE, b"PE\0\0", 0x8664 if wide else 0x14C, 1)
    struct.pack_into("<HHH", data, PE + 20, opt_size, 2, magic)
    struct.pack_into("<I", data, OPT + 60, 0x200)
    struct.pack_into("<I", data, OPT + directory - 4, 16)
    struct.pack_into("<II", data, OPT + directory + 2 * 8, 0x1100, 0x40)
    struct.pack_into("<II", data, OPT + directory + 6 * 8, 0x1000, 56)
    struct.pack_into("<IIII", data, OPT + opt_size + 8, 0x300, 0x1000, 0x300, 0x200)
    struct.pack_into("<IIII", data, 0x20C, 2, 24, 0x1200, 0x400)
    struct.pack_into("<IIII", data, 0x228, 2, 32, 0, 0x440)
    struct.pack_into("<HHII", data, 0x30C, 0, 1, 1, 0x80000020)
    struct.pack_into("<4sIII", data, 0x400, b"NB10", 3, 0, 7)
    data[0x410:0x418] = b"old.pdb\0"
    data[0x440:0x460] = b"RSDS" + bytes(range(16)) + b"\1\0\0\0new.pdb\0"
    data[-1] = 0xAB
    return data


def set_directory(data, wide, index, rva, size):
    directory = OPT + (112 if wide else 96)
    struct.pack_into("<II", data, directory + index * 8, rva, size)


def read_checksum(data, offset=CHECKSUM):
    return struct.unpack_from("<I", data, offset)[0]


def expected_checksum(data, offset=CHECKSUM):
    blank = bytearray(data)
    struct.pack_into("<I", blank, offset, 0)
    blank += bytes(len(blank) % 2)
    word_sum = sum(word for word, in struct.iter_unpack("<H", blank))
    while word_sum >> 16:
        word_sum = (word_sum & 0xFFFF) + (word_sum >> 16)
    return len(data) + word_sum


class PENormaliseTest(unittest.TestCase):
    def check_field(self, field):
        for wide in (False, True):
            with self.subTest(wide=wide, field=field):
                original = image(wide)
                for offset in FIELDS[field]:
                    struct.pack_into("<I", original, offset, 0x12345678)
                result = normalise(original)
                expected = image(wide)
                struct.pack_into("<I", expected, CHECKSUM, expected_checksum(expected))
                self.assertEqual(result, expected)

    def test_coff(self):
        self.check_field("coff")

    def test_debug(self):
        self.check_field("debug")

    def test_resource(self):
        self.check_field("resource")

    def test_nb10(self):
        self.check_field("nb10")

    def test_repeat_and_checksum(self):
        self.assertEqual(STAMP_FIELDS.keys(), FIELDS.keys())
        for wide in (False, True):
            with self.subTest(wide=wide):
                results = []
                for stamp in (1, 0xBADCAFE):
                    data = image(wide)
                    for offsets in FIELDS.values():
                        for offset in offsets:
                            struct.pack_into("<I", data, offset, stamp)
                    struct.pack_into("<I", data, CHECKSUM, expected_checksum(data))
                    result = normalise(data)
                    self.assertEqual(read_checksum(result), expected_checksum(result))
                    self.assertEqual(normalise(result), result)
                    results.append(result)
                self.assertEqual(*results)

    def test_checksum_for_odd_and_even_file_lengths(self):
        for wide in (False, True):
            for shift in (0, 1):
                for odd in (False, True):
                    with self.subTest(wide=wide, shift=shift, odd=odd):
                        data = image(wide)
                        if shift:
                            data[PE:PE] = b"\0"
                            struct.pack_into("<I", data, 0x3C, PE + shift)
                            opt_size, = struct.unpack_from("<H", data, PE + shift + 20)
                            struct.pack_into("<I", data, OPT + shift + opt_size + 20, 0x201)
                            for entry, raw in ((0x20C, 0x400), (0x228, 0x440)):
                                struct.pack_into("<I", data, entry + shift + 12, raw + shift)
                        data.extend(b"\xff\xff")
                        if len(data) % 2 != odd:
                            data.append(0xFF)
                        offset = CHECKSUM + shift
                        struct.pack_into("<I", data, offset, 0x12345678)
                        result = normalise(data)
                        self.assertEqual(len(result) % 2, odd)
                        self.assertEqual(read_checksum(result, offset),
                                         expected_checksum(result, offset))

    def test_signed_image(self):
        for wide in (False, True):
            for rva, size in ((0x501, 8), (0x501, 0), (0, 8)):
                with self.subTest(wide=wide, rva=rva, size=size):
                    data = image(wide)
                    set_directory(data, wide, 4, rva, size)
                    with self.assertRaisesRegex(ValueError, "signed image"):
                        normalise(data)

    def test_plain_overlay_is_preserved(self):
        data = image(False)
        data.extend(b"plain overlay")
        struct.pack_into("<I", data, FIELDS["coff"][0], 1)
        self.assertEqual(normalise(data)[0x500:], data[0x500:])

    def test_codeview_short_headers(self):
        for entry, length, message in (
            (0x20C, 0, "CodeView"),
            (0x20C, 3, "CodeView"),
            (0x20C, 15, "NB10"),
            (0x228, 23, "RSDS"),
        ):
            with self.subTest(entry=entry, length=length):
                data = image(False)
                struct.pack_into("<I", data, entry + 4, length)
                with self.assertRaisesRegex(ValueError, message):
                    normalise(data)

    def test_codeview_fixed_headers(self):
        data = image(False)
        struct.pack_into("<I", data, 0x210, 16)
        struct.pack_into("<I", data, 0x22C, 24)
        struct.pack_into("<I", data, FIELDS["nb10"][0], 1)
        result = normalise(data)
        self.assertEqual(result[0x400:0x410], image(False)[0x400:0x410])
        self.assertEqual(result[0x440:0x458], data[0x440:0x458])

    def test_conflicting_codeview_addresses_leave_file_intact(self):
        data = image(False)
        data[0x480:0x498] = data[0x400:0x418]
        struct.pack_into("<I", data, 0x218, 0x480)
        with self.assertRaisesRegex(ValueError, "CodeView RVA and file pointer disagree"):
            normalise(data)
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "image.exe"
            path.write_bytes(data)
            with self.assertRaisesRegex(SystemExit, "CodeView RVA and file pointer disagree"):
                normalise_file(path)
            self.assertEqual(path.read_bytes(), data)
            self.assertEqual(list(path.parent.iterdir()), [path])

    def test_codeview_pointer_only(self):
        data = image(False)
        struct.pack_into("<I", data, 0x408, 123)
        expected = normalise(data)
        struct.pack_into("<I", data, 0x214, 0)
        result = normalise(data)
        self.assertEqual(result[0x400:0x418], expected[0x400:0x418])
        self.assertEqual(result[0x408:0x40C], bytes(4))

    def test_unknown_codeview_signature(self):
        data = image(False)
        data[0x400:0x404] = b"NB09"
        with self.assertRaisesRegex(ValueError, "CodeView signature"):
            normalise(data)

    def test_directory_size_and_rva(self):
        for index, stamp_at in ((2, 0x304), (6, 0x204)):
            with self.subTest(index=index):
                data = image(False)
                set_directory(data, False, index, 0, 16)
                with self.assertRaisesRegex(ValueError, "RVA"):
                    normalise(data)

                set_directory(data, False, index, 0xFFFFFFFF, 0)
                struct.pack_into("<I", data, stamp_at, 1)
                self.assertEqual(normalise(data)[stamp_at:stamp_at + 4], b"\1\0\0\0")

    def test_resource_loops(self):
        for parent in (0, 0x20):
            with self.subTest(parent=parent):
                data = image(False)
                set_directory(data, False, 2, 0x1100, 0x60)
                struct.pack_into("<HHII", data, 0x32C, 0, 1, 1, 0x80000040)
                struct.pack_into("<HHII", data, 0x34C, 0, 1, 1, 0x80000000 | parent)
                with self.assertRaisesRegex(ValueError, "resource directory loop"):
                    normalise(data)

    def test_shared_resource_directory(self):
        data = image(False)
        set_directory(data, False, 2, 0x1100, 0x80)
        struct.pack_into("<HIIII", data, 0x30E, 2, 1, 0x80000030, 2, 0x80000050)
        struct.pack_into("<HHII", data, 0x33C, 0, 1, 1, 0x80000070)
        struct.pack_into("<HHII", data, 0x35C, 0, 1, 1, 0x80000070)
        struct.pack_into("<I", data, 0x374, 1)
        _, stamps = stamp_offsets(data)
        self.assertEqual(stamps.count(0x374), 1)
        self.assertEqual(normalise(data)[0x374:0x378], bytes(4))

    def test_file_is_replaced_from_same_folder(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "image.exe"
            original = image(False)
            path.write_bytes(original)
            expected = normalise(original)
            replace = os.replace

            def check_replace(source, target):
                source = Path(source)
                self.assertEqual(source.parent, path.parent)
                self.assertNotEqual(source, path)
                self.assertEqual(Path(target), path)
                self.assertEqual(source.read_bytes(), expected)
                self.assertEqual(path.read_bytes(), original)
                replace(source, target)

            with patch.object(os, "replace", side_effect=check_replace) as publish:
                normalise_file(path)
                normalise_file(path)
            publish.assert_called_once()
            self.assertEqual(path.read_bytes(), expected)
            self.assertEqual(list(path.parent.iterdir()), [path])

    def test_file_replace_failure_preserves_original(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "image.exe"
            original = image(False)
            path.write_bytes(original)
            with patch.object(os, "replace", side_effect=OSError("replace failed")):
                with self.assertRaisesRegex(SystemExit, "replace failed"):
                    normalise_file(path)
            self.assertEqual(path.read_bytes(), original)
            self.assertEqual(list(path.parent.iterdir()), [path])

    def test_truncated_resource_tree(self):
        data = image(False)
        struct.pack_into("<I", data, 0x314, 0x80000038)
        with self.assertRaisesRegex(ValueError, "resource directory"):
            normalise(data)


if __name__ == "__main__":
    unittest.main()
