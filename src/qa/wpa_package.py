"""Host check of the NetTrans payloads and the AMD64 R11 miniport INF.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import struct
import sys
import tempfile
import unittest

SRC = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(SRC / "installer"))
from check_wpa import PAIRS, check_pair, check_vxd, read_inf


def header(machine):
    image = bytearray(0x80 + 24)
    image[:2] = b"MZ"
    struct.pack_into("<I", image, 60, 0x80)
    struct.pack_into("<4sH", image, 0x80, b"PE\0\0", machine)
    return image


class PayloadTest(unittest.TestCase):
    def test_trace_vxd_is_rejected(self):
        with tempfile.TemporaryDirectory(prefix="wpa-package-") as work:
            image = Path(work) / "WKNWPA.VXD"
            image.write_bytes(b"MZ")
            check_vxd(image)
            image.write_bytes(b"MZ\0WKNWPA_TRACE\0")
            with self.assertRaisesRegex(ValueError, "WKNWPA_TRACE off"):
                check_vxd(image)

    def test_each_staged_pair(self):
        with tempfile.TemporaryDirectory(prefix="wpa-package-") as work:
            for arch, (inf_name, _, source, machine) in PAIRS.items():
                with self.subTest(arch=arch):
                    other = "x86" if arch == "amd64" else "amd64"
                    other_inf, _, other_source, other_machine = PAIRS[other]
                    folder = Path(work) / arch
                    folder.mkdir()
                    inf = folder / "WKNWPAP.INF"
                    image = folder / source
                    inf.write_bytes((SRC / "ndis" / inf_name).read_bytes())
                    (folder / other_source).write_bytes(header(other_machine))
                    with self.assertRaises(FileNotFoundError):
                        check_pair(arch, inf, image)
                    image.write_bytes(header(other_machine))
                    with self.assertRaisesRegex(ValueError, "PE machine"):
                        check_pair(arch, inf, image)
                    image.write_bytes(header(machine))
                    check_pair(arch, inf, image)
                    inf.write_bytes((SRC / "ndis" / other_inf).read_bytes())
                    with self.assertRaisesRegex(ValueError, "only Models section"):
                        check_pair(arch, inf, image)

    def test_amd64_requires_its_own_copy_source(self):
        with tempfile.TemporaryDirectory(prefix="wpa-package-") as work:
            inf = Path(work) / "WKNWPAP.INF"
            image = Path(work) / "WKNWPA64.SYS"
            template = (SRC / "ndis" / "wknwpa64.inf").read_text(encoding="ascii")
            image.write_bytes(header(PAIRS["amd64"][3]))
            for old, new, section in (
                ("WKNWPA64.SYS = 1", "WKNWPAP.SYS = 1", "sourcedisksfiles"),
                ("WKNWPAP.SYS,WKNWPA64.SYS,,0x2", "WKNWPAP.SYS,,,0x2", "wknwpap.copyfiles"),
                ("WKNWPAP.SYS,WKNWPA64.SYS,,0x2", "WKNWPAP.SYS,WKNWPA64.SYS", "wknwpap.copyfiles"),
            ):
                with self.subTest(section=section, new=new):
                    inf.write_text(template.replace(old, new), encoding="ascii")
                    with self.assertRaisesRegex(ValueError, section):
                        check_pair("amd64", inf, image)

    def test_truncated_and_non_pe_source(self):
        with tempfile.TemporaryDirectory(prefix="wpa-package-") as work:
            image = Path(work) / "WKNWPA64.SYS"
            inf = SRC / "ndis" / "wknwpa64.inf"
            valid = header(PAIRS["amd64"][3])
            for payload in (b"", valid[:63], valid[:-1], bytes(len(valid))):
                image.write_bytes(payload)
                with self.assertRaisesRegex(ValueError, "header"):
                    check_pair("amd64", inf, image)

    def test_r11_miniport_inf(self):
        inf = read_inf(SRC / "qa" / "wkwltest" / "wkwltestnt64.inf")
        self.assertEqual(inf["manufacturer"], ["%rdc%=rdc,ntamd64"])
        self.assertNotIn("rdc", inf)
        self.assertIn(r"%wkwltest.desc%=wkwltest.ndi,usb\vid_0525&pid_a4a2", inf["rdc.ntamd64"])
        self.assertEqual(inf["sourcedisksfiles"], ["wkwltest.sys=1"])
        self.assertIn(r"servicebinary=%12%\wkwltest.sys", inf["wkwltest.service"])


if __name__ == "__main__":
    unittest.main(argv=[sys.argv[0]])
