#!/usr/bin/env python3
"""Host tests of src/installer/check_nsis.py's scratch folder: a check given a
--scratch folder of the caller's makes a uniquely named child of it and
removes only that child, so files already in the folder survive a passing
check, a failing check and --keep alike; and cleanup() refuses a folder the
check did not make. The two checks run through main() with the compiler
stubbed; the installer the passing stub hands back is a fabricated one whose
log and blocks the reader then holds, as it holds a real compiler's.

    python tests/test-check-nsis.py

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import contextlib
import importlib.util
import io
import os
import shutil
import struct
import sys
import tempfile
import unittest
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, ".."))
spec = importlib.util.spec_from_file_location("check_nsis",
                                              os.path.join(ROOT, "src", "installer", "check_nsis.py"))
cn = importlib.util.module_from_spec(spec)
spec.loader.exec_module(cn)

SENTINEL = "keep-me.txt"
CALLER = b"the caller's file\n"
LOG = ("Using zlib compression.\n"
       'File: "../build/TEST.BIN" [compress] %d/%d bytes\n'
       "Install: 1 page, 1 section, 1 file\n")


def deflate(raw):
    c = zlib.compressobj(9, zlib.DEFLATED, -15)
    return c.compress(raw) + c.flush()


def installer(blocks):
    """A file blocks() reads: the signature, its two dwords, then the blocks."""
    data = b"\xef\xbe\xad\xde" + b"NullsoftInst" + b"\0" * 8
    for raw in blocks:
        z = deflate(raw)
        data += struct.pack("<I", 0x80000000 | len(z)) + z
    return data


class Scratch(unittest.TestCase):
    def setUp(self):
        self.parent = tempfile.mkdtemp(prefix="nsis-parent-")
        self.build = tempfile.mkdtemp(prefix="nsis-build-")
        with open(os.path.join(self.parent, SENTINEL), "wb") as f:
            f.write(CALLER)
        with open(os.path.join(self.build, "TEST.BIN"), "wb") as f:
            f.write(b"ABCD")
        self.real = cn.compile

    def tearDown(self):
        cn.compile = self.real
        shutil.rmtree(self.build, ignore_errors=True)
        shutil.rmtree(self.parent, ignore_errors=True)

    def run_check(self, *extra):
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = cn.main(["check_nsis.py", "--makensis", "fake", "--build", self.build,
                            "--scratch", self.parent] + list(extra))
        return code, out.getvalue()

    def sentinel(self):
        with open(os.path.join(self.parent, SENTINEL), "rb") as f:
            return f.read()

    def children(self):
        return [n for n in os.listdir(self.parent) if n.startswith(cn.PREFIX)]

    def test_a_passing_check_keeps_the_callers_files(self):
        def compile_(makensis, scratch, defines, script):
            data = installer([b"ABCD", b"uninstaller"])
            out = os.path.join(self.build, "DESKTOP", *(["WPA"] if script == "wpasetup.nsi" else []), "SETUP.EXE")
            with open(out, "wb") as f:
                f.write(data)
            return 0, LOG % (len(deflate(b"ABCD")), 4)
        cn.compile = compile_
        code, out = self.run_check()
        self.assertEqual(code, 0, out)
        self.assertIn("check_nsis: passed", out)
        self.assertEqual(self.sentinel(), CALLER)
        self.assertEqual(self.children(), [])

    def test_two_trailing_blocks_are_the_uninstaller(self):
        # NSIS 3.x appends the uninstaller as a deflated block then a stored
        # one; the reader accepts any number of trailing uninstaller blocks.
        def compile_(makensis, scratch, defines, script):
            data = (b"\xef\xbe\xad\xde" + b"NullsoftInst" + b"\0" * 8
                    + struct.pack("<I", 0x80000000 | len(deflate(b"ABCD"))) + deflate(b"ABCD")
                    + struct.pack("<I", 0x80000000 | len(deflate(b"body"))) + deflate(b"body")
                    + struct.pack("<I", len(b"\xef\xbe\xad\xdeNullsoftInst")) + b"\xef\xbe\xad\xdeNullsoftInst")
            out = os.path.join(self.build, "DESKTOP", *(["WPA"] if script == "wpasetup.nsi" else []), "SETUP.EXE")
            with open(out, "wb") as f:
                f.write(data)
            return 0, LOG % (len(deflate(b"ABCD")), 4)
        cn.compile = compile_
        code, out = self.run_check()
        self.assertEqual(code, 0, out)
        self.assertIn("check_nsis: passed", out)

    def test_a_failing_check_keeps_the_callers_files(self):
        cn.compile = lambda makensis, scratch, defines, script: (3, "fake makensis: refused\n")
        code, out = self.run_check()
        self.assertEqual(code, 1, out)
        self.assertIn("4 fault(s)", out)
        self.assertEqual(self.sentinel(), CALLER)
        self.assertEqual(self.children(), [])

    def test_keep_leaves_the_child_beside_the_callers_files(self):
        cn.compile = lambda makensis, scratch, defines, script: (3, "fake makensis: refused\n")
        code, out = self.run_check("--keep")
        self.assertEqual(code, 1, out)
        self.assertEqual(self.sentinel(), CALLER)
        children = self.children()
        self.assertEqual(len(children), 1, children)
        self.assertTrue(os.path.isfile(os.path.join(self.parent, children[0], "plain.log")))
        cn.cleanup(os.path.join(self.parent, children[0]))

    def test_reader_rejects_a_payload_not_in_the_build(self):
        def compile_(makensis, scratch, defines, script):
            out = os.path.join(self.build, "DESKTOP", *(["WPA"] if script == "wpasetup.nsi" else []), "SETUP.EXE")
            with open(out, "wb") as f:
                f.write(installer([b"BAD!", b"uninstaller"]))
            return 0, LOG % (len(deflate(b"BAD!")), 4)
        cn.compile = compile_
        code, out = self.run_check()
        self.assertEqual(code, 1, out)
        self.assertIn("4 fault(s)", out)
        self.assertEqual(self.sentinel(), CALLER)

    def test_variants_include_standalone_and_both_defines(self):
        self.assertEqual(cn.BUILDS[0], ("wpa-setup", (), "wpasetup.nsi"))
        self.assertIn(("wpa", ("-DWITH_NDIS", "-DWITH_WPA"), "desktop.nsi"), cn.BUILDS)

    def test_dummy_inputs_include_all_wpa_programs(self):
        cn.dummy_inputs(self.build)
        for name in ("WKWPA.EXE", "WKWPASVC.EXE", "WPADET.EXE", "WKNWPAP.SYS", "WKNWPA.VXD"):
            with open(os.path.join(self.build, name), "rb") as f:
                self.assertEqual(f.read(), ("dummy input " + name).encode("ascii"))

    def test_cleanup_refuses_a_folder_the_check_did_not_make(self):
        with self.assertRaises(ValueError):
            cn.cleanup(self.parent)
        self.assertEqual(self.sentinel(), CALLER)


if __name__ == "__main__":
    r = unittest.main(exit=False, verbosity=1,
                      testRunner=unittest.TextTestRunner(stream=sys.stdout)).result
    sys.exit(0 if r.wasSuccessful() else 1)
