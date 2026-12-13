#!/usr/bin/env python3
"""Host tests of src/installer/collect_rc.py, on a fabricated build folder: the
files it takes and leaves out, the refusal of a build that lacks a file the
readings need (each one named), the manifest's lines and their hashes, the
folder made again each run, a medium copied in with its hash and refused when
its name is one the build makes, and the refusal of an --out that holds the
build.

    python tests/test-collect-rc.py

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import contextlib
import hashlib
import importlib.util
import io
import os
import shutil
import struct
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, ".."))
spec = importlib.util.spec_from_file_location("collect_rc",
                                              os.path.join(ROOT, "src", "installer", "collect_rc.py"))
cr = importlib.util.module_from_spec(spec)
spec.loader.exec_module(cr)
from route0150 import CLAIM, IMAGES, identity

LEFT_OUT = ["hostctl.obj", "WKNDIS.exp", "WKNDIS.lib", "HOSTCTL.map", "hmath_test.exe", "wkcc_test.exe",
            "msvc-logs/x.log", "NT3/W100.map", "WIN95/PORTCLS.lib", "kitload/WINWDM.map", "fsdiag/WINWDM.map",
            "msvc-obj/A.SYS"]


def write(root, rel, data):
    p = os.path.join(root, *rel.split("/"))
    os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p, "wb") as f:
        f.write(data)


class CollectRc(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="collect-rc-")
        self.src = os.path.join(self.tmp, "src")
        self.build = os.path.join(self.src, "build")
        write(self.src, "ndis/wkndis95.inf", b"the 95 inf")
        for r in cr.REQUIRED:
            write(self.build, r, ("bytes of " + r).encode())
        write(self.build, "WDMWAVE.DLL", b"dll")
        write(self.build, "NT3/WINWDM.SYS", b"nt3 image")
        write(self.build, "WIN95/PORTCLS.SYS", b"w95 portcls")
        write(self.build, "WIN3/SETUP.EXE", b"development installer")
        for r in LEFT_OUT:
            write(self.build, r, b"left out")

    def tearDown(self):
        shutil.rmtree(self.tmp)

    def run_main(self, *args):
        args = ("--src", self.src) + args
        err = io.StringIO()
        out = io.StringIO()
        code = 0
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            try:
                code = cr.main(list(args))
            except SystemExit as e:
                if isinstance(e.code, int):
                    code = e.code
                else:
                    code = 1
                    err.write(str(e.code) + "\n")
        return code, out.getvalue(), err.getvalue()

    def names(self, out):
        found = []
        for d, _, fs in os.walk(out):
            for f in fs:
                found.append(os.path.relpath(os.path.join(d, f), out).replace(os.sep, "/"))
        return sorted(found)

    def test_takes_and_leaves_out(self):
        out = os.path.join(self.tmp, "rc")
        code, so, se = self.run_main("--build", self.build, "--out", out)
        self.assertEqual(code, 0, se)
        got = self.names(out)
        for r in cr.REQUIRED:
            self.assertIn(r, got)
        for r in ("WDMWAVE.DLL", "NT3/WINWDM.SYS", "WIN95/PORTCLS.SYS", "MANIFEST.TXT"):
            self.assertIn(r, got)
        for r in LEFT_OUT:
            self.assertNotIn(r, got)
        self.assertNotIn("WIN3/SETUP.EXE", got)
        self.assertIn("WKNDIS95.INF", got)
        self.assertEqual(len(got), len(cr.REQUIRED) + 3 + 1 + 1)

    def write_route_images(self):
        write(self.build, CLAIM, b"route\n")
        for name in IMAGES:
            data = name.encode("ascii")
            write(self.build, name, data)
            write(self.build, name + ".ROUTE", identity("route", data).encode("ascii"))

    def desktop_setup(self, images=IMAGES):
        blocks = [b"header", *[name.encode("ascii") for name in images]]
        setup = b"\xef\xbe\xad\xdeNullsoftInst" + bytes(8)
        return setup + b"".join(struct.pack("<I", len(data)) + data for data in blocks)

    def test_route_images_are_collected_together(self):
        self.write_route_images()
        out = os.path.join(self.tmp, "rc")
        code, _, error = self.run_main("--out", out)
        self.assertEqual(code, 0, error)
        self.assertTrue(set(IMAGES).issubset(self.names(out)))
        self.assertFalse(any(name.endswith(".ROUTE") for name in self.names(out)))
        write(self.build, "DESKTOP/SETUP.EXE", self.desktop_setup(IMAGES[:-1]))
        code, _, error = self.run_main("--out", out)
        self.assertEqual(code, 1)
        self.assertIn("lacks the current N51/WKN6R.SYS payload", error)
        write(self.build, IMAGES[0], b"stale layer")
        code, _, error = self.run_main("--out", out)
        self.assertEqual(code, 1)
        self.assertIn("lacks a matching route 0150 build receipt", error)

    def test_desktop_requires_claim_and_images(self):
        write(self.build, "DESKTOP/SETUP.EXE", self.desktop_setup())
        out = os.path.join(self.tmp, "rc")
        code, _, error = self.run_main("--out", out)
        self.assertEqual(code, 1)
        self.assertIn("lacks a release route 0150 claim", error)
        self.assertFalse(os.path.exists(out))

        write(self.build, CLAIM, b"route\n")
        code, _, error = self.run_main("--out", out)
        self.assertEqual(code, 1)
        self.assertIn("lacks a matching route 0150 build receipt", error)
        self.assertFalse(os.path.exists(out))

    def test_desktop_present(self):
        self.write_route_images()
        files = {"DESKTOP/SETUP.EXE": self.desktop_setup(),
                 "DESKTOP/INFO.EXE": b"desktop info"}
        for name, data in files.items():
            write(self.build, name, data)
        write(self.build, "DESKTOP/setup.obj", b"left out")
        out = os.path.join(self.tmp, "rc")
        code, so, se = self.run_main("--build", self.build, "--out", out)
        self.assertEqual(code, 0, se)
        self.assertNotIn("DESKTOP was not collected", so)
        self.assertNotIn("DESKTOP/setup.obj", self.names(out))
        with open(os.path.join(out, "MANIFEST.TXT"), "rb") as f:
            rows = f.read().decode("ascii").split("\r\n")[2:-1]
        for name, data in files.items():
            with open(os.path.join(out, *name.split("/")), "rb") as f:
                self.assertEqual(f.read(), data)
            self.assertIn("%s\t%d\t%s" % (name, len(data), hashlib.sha256(data).hexdigest()), rows)
        self.assertEqual(len(rows), len(cr.REQUIRED) + 3 + 1 + len(files) + len(IMAGES))

    def test_desktop_absent(self):
        out = os.path.join(self.tmp, "rc")
        code, so, se = self.run_main("--build", self.build, "--out", out)
        self.assertEqual(code, 0, se)
        self.assertEqual(se, "")
        notices = [line for line in so.splitlines() if "DESKTOP" in line]
        self.assertEqual(notices, ["collect_rc: DESKTOP was not collected; "
                                   "make package makes it (ANSI NSIS, on Linux)"])
        self.assertFalse(os.path.exists(os.path.join(out, "DESKTOP")))
        self.assertIn("MANIFEST.TXT", self.names(out))

    def test_manifest(self):
        out = os.path.join(self.tmp, "rc")
        self.assertEqual(self.run_main("--build", self.build, "--out", out)[0], 0)
        with open(os.path.join(out, "MANIFEST.TXT"), "rb") as f:
            raw = f.read()
        self.assertTrue(raw.endswith(b"\r\n"))
        self.assertNotIn(b"\n", raw.replace(b"\r\n", b""))
        lines = raw.decode("ascii").split("\r\n")[:-1]
        self.assertEqual(lines[0], "rc manifest: name, size, SHA-256")
        rows = lines[2:]
        self.assertEqual(lines[1], "files: %d" % len(rows))
        self.assertEqual([r.split("\t")[0] for r in rows], sorted(r.split("\t")[0] for r in rows))
        for r in rows:
            name, size, h = r.split("\t")
            with open(os.path.join(out, *name.split("/")), "rb") as f:
                data = f.read()
            self.assertEqual(int(size), len(data))
            self.assertEqual(h, hashlib.sha256(data).hexdigest())

    def test_missing_is_named(self):
        for r in ("HOSTCTL.EXE", "NT3/OEMSETUP.INF", "RUN-NOTIFY31.TXT", "WKNDIS95.SYS", "kitload/WINWDM.386",
                  "fsdiag/WINWDM.386"):
            p = os.path.join(self.build, *r.split("/"))
            os.rename(p, p + ".gone")
            out = os.path.join(self.tmp, "rc")
            code, so, se = self.run_main("--build", self.build, "--out", out)
            self.assertEqual(code, 1)
            self.assertIn(r, se)
            self.assertFalse(os.path.exists(out))
            os.rename(p + ".gone", p)

    def test_src_inf_missing_is_named(self):
        os.remove(os.path.join(self.src, "ndis", "wkndis95.inf"))
        code, so, se = self.run_main("--build", self.build, "--out", os.path.join(self.tmp, "rc"))
        self.assertEqual(code, 1)
        self.assertIn("WKNDIS95.INF", se)

    def test_made_again(self):
        out = os.path.join(self.tmp, "rc")
        write(out, "STALE.SYS", b"x")
        self.assertEqual(self.run_main("--build", self.build, "--out", out)[0], 0)
        self.assertNotIn("STALE.SYS", self.names(out))

    def test_default_out_is_under_build(self):
        self.assertEqual(self.run_main("--build", self.build)[0], 0)
        self.assertTrue(os.path.isfile(os.path.join(self.build, "rc", "MANIFEST.TXT")))
        # A second run does not take the first run's folder for build output.
        self.assertEqual(self.run_main("--build", self.build)[0], 0)
        self.assertNotIn("rc/HOSTCTL.EXE", self.names(os.path.join(self.build, "rc")))

    def test_medium(self):
        img = os.path.join(self.tmp, "Boot-1.44M.img")
        with open(img, "wb") as f:
            f.write(b"\xeb" * 1000)
        out = os.path.join(self.tmp, "rc")
        code, so, se = self.run_main("--build", self.build, "--out", out, "--medium", "BOOT98SE.IMG=" + img)
        self.assertEqual(code, 0, se)
        with open(os.path.join(out, "BOOT98SE.IMG"), "rb") as f:
            self.assertEqual(f.read(), b"\xeb" * 1000)
        with open(os.path.join(out, "MANIFEST.TXT"), newline="") as f:
            row = [r for r in f.read().split("\r\n") if r.startswith("BOOT98SE.IMG")]
        self.assertEqual(row, ["BOOT98SE.IMG\t1000\t" + hashlib.sha256(b"\xeb" * 1000).hexdigest()])

    def test_medium_refusals(self):
        img = os.path.join(self.tmp, "m.img")
        with open(img, "wb") as f:
            f.write(b"x")
        out = os.path.join(self.tmp, "rc")
        for arg in ("HOSTCTL.EXE=" + img, "WKBUS.INF=" + img, "BOOT98SE.IMG=" + img + ".none", "NOEQUALS",
                    "a/b.img=" + img, "MANIFEST.TXT=" + img, "manifest.txt=" + img, "C:x.img=" + img,
                    "bad name.img=" + img, "WKNDIS95.INF=" + img, "NT3=" + img, "HOSTCTL.EXE.=" + img,
                    "MANIFEST.TXT.=" + img, "NUL=" + img, "con.img=" + img, "COM1.IMG=" + img, "a.img"+chr(10)+"=" + img):
            code, so, se = self.run_main("--build", self.build, "--out", out, "--medium", arg)
            self.assertEqual(code, 1, arg)
            self.assertFalse(os.path.exists(out), arg)

    def test_two_media_one_name(self):
        img = os.path.join(self.tmp, "m.img")
        with open(img, "wb") as f:
            f.write(b"x")
        out = os.path.join(self.tmp, "rc")
        code, so, se = self.run_main("--build", self.build, "--out", out, "--medium", "A.IMG=" + img,
                                     "--medium", "a.img=" + img)
        self.assertEqual(code, 1)

    def test_out_inside_a_collected_folder(self):
        self.write_route_images()
        write(self.build, "DESKTOP/SETUP.EXE", self.desktop_setup())
        for sub in ("NT3", "kitload", "DESKTOP"):
            before = self.names(self.build)
            code, so, se = self.run_main("--build", self.build, "--out", os.path.join(self.build, sub))
            self.assertEqual(code, 1, sub)
            self.assertEqual(self.names(self.build), before, sub)
        # inside the build but holding nothing collected: allowed
        self.assertEqual(self.run_main("--build", self.build, "--out", os.path.join(self.build, "NT3", "rc"))[0], 0)

    def test_out_holds_a_medium(self):
        folder = os.path.join(self.tmp, "media")
        write(folder, "m.img", b"x")
        code, so, se = self.run_main("--build", self.build, "--out", folder,
                                     "--medium", "M.IMG=" + os.path.join(folder, "m.img"))
        self.assertEqual(code, 1)
        self.assertTrue(os.path.isfile(os.path.join(folder, "m.img")))

    def test_out_is_a_file(self):
        p = os.path.join(self.tmp, "afile")
        with open(p, "wb") as f:
            f.write(b"x")
        self.assertEqual(self.run_main("--build", self.build, "--out", p)[0], 1)
        self.assertTrue(os.path.isfile(p))

    def test_out_other_casing_and_root(self):
        before = self.names(self.build)
        outs = [os.path.join(self.build, ".."), os.path.splitdrive(self.build)[0] + os.sep]
        if os.name == "nt":
            # Only where names are not case-sensitive is another casing the same folder.
            outs += [self.build.upper(), self.build.lower()]
        for out in outs:
            code, so, se = self.run_main("--build", self.build, "--out", out)
            self.assertEqual(code, 1, out)
        self.assertEqual(self.names(self.build), before)

    def test_src_inf_wins_over_a_build_copy(self):
        write(self.build, "WKNDIS95.INF", b"a different inf")
        out = os.path.join(self.tmp, "rc")
        self.assertEqual(self.run_main("--build", self.build, "--out", out)[0], 0)
        with open(os.path.join(out, "WKNDIS95.INF"), "rb") as f:
            self.assertEqual(f.read(), b"the 95 inf")
        with open(os.path.join(out, "MANIFEST.TXT"), newline="") as f:
            rows = [r for r in f.read().split(chr(13) + chr(10)) if r.startswith("WKNDIS95.INF")]
        self.assertEqual(len(rows), 1)

    def link(self, target, name):
        try:
            os.symlink(target, name, target_is_directory=os.path.isdir(target))
            return
        except (OSError, NotImplementedError):
            pass
        # Without the privilege for symbolic links, a folder can still be a junction.
        if os.name == "nt" and os.path.isdir(target):
            r = subprocess.run(["cmd", "/c", "mklink", "/J", name, target], capture_output=True)
            if r.returncode == 0:
                return
        self.skipTest("no links of this kind here")

    def test_out_through_a_link(self):
        alias = os.path.join(self.tmp, "alias")
        self.link(self.build, alias)
        before = self.names(self.build)
        for out in (alias, os.path.join(alias, "NT3")):
            self.assertEqual(self.run_main("--build", self.build, "--out", out)[0], 1, out)
        self.assertEqual(self.names(self.build), before)

    def test_out_holds_a_linked_medium(self):
        folder = os.path.join(self.tmp, "media")
        alias = os.path.join(self.tmp, "mediaalias")
        elsewhere = os.path.join(self.tmp, "elsewhere.img")
        with open(elsewhere, "wb") as f:
            f.write(b"x")
        os.makedirs(folder)
        self.link(elsewhere, os.path.join(folder, "m.img"))
        self.link(folder, alias)
        for source in (os.path.join(folder, "m.img"), os.path.join(alias, "m.img")):
            code, so, se = self.run_main("--build", self.build, "--out", folder, "--medium", "M.IMG=" + source)
            self.assertEqual(code, 1, source)
            self.assertTrue(os.path.islink(os.path.join(folder, "m.img")), source)

    def test_out_holds_a_linked_build_file(self):
        outside = os.path.join(self.tmp, "outside.386")
        with open(outside, "wb") as f:
            f.write(b"x")
        link = os.path.join(self.build, "kitload", "WINWDM.386")
        os.remove(link)
        self.link(outside, link)
        alias = os.path.join(self.tmp, "buildalias")
        self.link(self.build, alias)
        for out in (os.path.join(self.build, "kitload"), os.path.join(alias, "kitload")):
            code, so, se = self.run_main("--build", self.build, "--out", out)
            self.assertEqual(code, 1, out)
            self.assertTrue(os.path.islink(link), out)

    def test_out_holds_build(self):
        code, so, se = self.run_main("--build", self.build, "--out", self.src)
        self.assertEqual(code, 1)
        code, so, se = self.run_main("--build", self.build, "--out", self.build)
        self.assertEqual(code, 1)
        self.assertTrue(os.path.isfile(os.path.join(self.build, "HOSTCTL.EXE")))


if __name__ == "__main__":
    unittest.main(verbosity=1)
