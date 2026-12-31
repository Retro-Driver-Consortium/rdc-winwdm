"""Stage a synthetic kit and read the level folders and manifests.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
from contextlib import redirect_stderr
import hashlib
import io
import os
from pathlib import Path
import re
import runpy
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

ROOT = Path(__file__).resolve().parents[1]
FIXTURE = runpy.run_path(str(ROOT / "src/installer/check_release.py"))

SHARED = "HOSTCTL.EXE INFCONV.EXE INFCONVC.EXE"
LAYOUT = {
    "": "SETUP.EXE readme.txt LICENSE SHA256SUMS",
    "licenses": "test.txt",
    "95": "SETUP.EXE WDMWAV16.DRV INFCONV.ID " + SHARED,
    "98-me": "SETUP.EXE INFCONV.ID " + SHARED,
    "98-me/fe": "QEMUAUD.INF",
    "nt3-4": (
        "SETUP.EXE INFO.EXE UNINST.EXE W100.SYS W105.SYS W110.SYS W120.SYS RDCCNG.SYS RDCCNG.ID INFCONV.ID "
        + SHARED
    ),
    "nt3-4/nt4": "SETUP.EXE",
    "nt3-4/host": "WDMHOST.SYS HOSTCTL.EXE WDMWAVE.DLL STREAM.SYS WAVETEST.EXE",
    "nt3-4/audio": "PORTCLS.SYS KS.SYS",
    "nt3-4/usb": "USBD.SYS",
    "nt3-4/kmdf": "WDFLDR.SYS WDF01000.SYS WKWDFH.SYS WKWDFB.SYS OWN.MET WKWDFX.EXE",
    "nt-x86": "SETUP.EXE INFCONV.ID " + SHARED,
    "nt-x64": "SETUP.EXE INFCONV.ID " + SHARED,
    "nt-x64/kmdf": "WDFLDR.SYS WDF01000.SYS WKWDFH.SYS WKWDFB.SYS OWN.MET WKS600L.SYS WKS600U.SYS",
    "tools": "KITCHK.EXE " + SHARED,
    "sdk": "winwdm.lib winwdm-vmm.lib",
}


def build_amd64(build):
    image = bytearray((build / "WDFLDR.SYS").read_bytes())
    struct.pack_into("<H", image, 0x80 + 4, 0x8664)
    struct.pack_into("<H", image, 0x80 + 24, 0x20B)
    image = bytes(image)
    loader = build / "wdfldr-wdk/amd64/WDFLDR.SYS"
    library = build / "kmdf/amd64/WDF01000.SYS"
    for path in (loader, library):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(image + path.name.encode("ascii"))
    library.with_name("WKWDFH.SYS").write_bytes(image + struct.pack("<8sIII", b"WKWFOWN1", 0x8664, 1, 2))
    library.with_name("WKWDFB.SYS").write_bytes(image + b"boot publisher")
    stubs = build / "W600SX64"
    stubs.mkdir(exist_ok=True)
    for name in ("WKS600L.SYS", "WKS600U.SYS"):
        (stubs / name).write_bytes(image + b"WKS600: load refused module=" + name.encode("ascii"))
    library.with_name("OWN.MET").write_bytes(FIXTURE["package"](build, "amd64", 1)["OWN.MET"])
    FIXTURE["fixture_setup"](build, "nt-x64")


class ReleaseLayout(unittest.TestCase):
    def stage(self, src, archive, stage, options):
        code, log = FIXTURE["run"](str(src / "installer/release.py"), archive, "--out", stage, *options)
        self.assertEqual(code, 0, log)
        with zipfile.ZipFile(archive) as kit:
            self.assertEqual(kit.namelist(), sorted(set(kit.namelist())))
            self.assertTrue(all(info.date_time == (1980, 1, 1, 0, 0, 0) for info in kit.infolist()))
            return {name: kit.read(name) for name in kit.namelist()}

    def test_exact_layout_reproducible_archives_and_manifests(self):
        with tempfile.TemporaryDirectory() as scratch:
            root = Path(scratch)
            src = Path(FIXTURE["build_tree"](root))
            build_amd64(src / "build")
            stage = root / "stage"
            for options in ((), ("--no-amd64",)):
                with self.subTest(options=options):
                    first = root / "first.zip"
                    second = root / "second.zip"
                    files = self.stage(src, first, stage, options)
                    second_stage = root / "second-stage"
                    for path in src.rglob("*"):
                        if path.is_file():
                            stamp = path.stat().st_mtime + 120
                            os.utime(path, (stamp, stamp))
                    self.stage(src, second, second_stage, options)
                    self.assertEqual(first.read_bytes(), second.read_bytes())
                    compare = ROOT / "scripts/compare-builds.py"
                    code, log = FIXTURE["run"](str(compare), "--shipped-only", stage, second_stage)
                    self.assertEqual(code, 0, log)
                    paths = {
                        (Path(folder) / leaf).as_posix()
                        for folder, leaves in LAYOUT.items() if not options or not folder.startswith("nt-x64")
                        for leaf in leaves.split()
                    }
                    self.assertEqual(set(files), paths)
                    self.assertEqual({p.relative_to(stage).as_posix() for p in stage.rglob("*") if p.is_file()}, paths)
                    for path, data in files.items():
                        self.assertEqual((stage / path).read_bytes(), data, path)
                    expected = {
                        path: hashlib.sha256(data).hexdigest()
                        for path, data in files.items() if path != "SHA256SUMS"
                    }
                    rows = [line.split("  ", 1) for line in files["SHA256SUMS"].decode("ascii").splitlines()]
                    self.assertEqual(rows, [[expected[path], path] for path in sorted(expected)])
                    for leaf in (*SHARED.split(), "STREAM.SYS", "RDCCNG.SYS", "RDCCNG.ID"):
                        built = (src / "build" / leaf).read_bytes()
                        for path in sorted(path for path in paths if Path(path).name == leaf):
                            self.assertEqual(files[path], built, path)


    def test_a_setup_that_holds_the_converter_is_refused(self):
        with tempfile.TemporaryDirectory() as scratch:
            root = Path(scratch)
            src = Path(FIXTURE["build_tree"](root))
            build_amd64(src / "build")
            # A Setup of the release before: it packs an older converter.
            stale = (ROOT / "releases/rdc-winwdm-1.9/95/SETUP.EXE").read_bytes()
            (src / "build/setup/95/SETUP.EXE").write_bytes(stale)
            code, log = FIXTURE["run"](str(src / "installer/release.py"), "--out", root / "stage")
            self.assertNotEqual(code, 0)
            self.assertIn("95/SETUP.EXE holds the INF converter", log)

    def test_nt3_floppy_capacity_uses_allocated_clusters(self):
        guest = runpy.run_path(str(ROOT / "src/qa/qemu_guest.py"))
        with tempfile.TemporaryDirectory() as scratch:
            build = Path(scratch)
            folder = build / "NT3"
            folder.mkdir()
            image = build / "kit.img"
            parser = argparse.ArgumentParser()
            make_media = guest["make_test_media"]
            (folder / "KIT.BIN").write_bytes(bytes(2845 * 512))
            nested = folder / "HOST"
            nested.mkdir()
            for index in range(13):
                (nested / f"FILE{index}.TXT").touch()

            # Two directory clusters and the large file exactly fill the floppy.
            with patch("subprocess.check_call") as call:
                self.assertEqual(make_media(build, "NT3", image, parser), image)
                self.assertEqual(call.call_count, 2)

            for name, data in (("EXTRA.BIN", b"x"), ("Long File Name.txt", b"")):
                with self.subTest(name=name):
                    extra = nested / name
                    extra.write_bytes(data)
                    image.write_bytes(b"existing image")
                    error = io.StringIO()
                    with patch("subprocess.check_call") as call, redirect_stderr(error):
                        with self.assertRaises(SystemExit) as exit_status:
                            make_media(build, "NT3", image, parser)
                        self.assertEqual(exit_status.exception.code, 2)
                        self.assertIn("2848 clusters", error.getvalue())
                        self.assertIn("--media", error.getvalue())
                        call.assert_not_called()
                    self.assertEqual(image.read_bytes(), b"existing image")
                    extra.unlink()



    def test_hostctl_commands_find_their_sibling_files(self):
        qa = ROOT / "src/qa"
        source = (qa / "hostctl.c").read_text(encoding="ascii")
        library = (qa / "hostctl_lib.h").read_text(encoding="ascii")

        def body(text, function):
            match = re.search(rf"^static\s+[^;{{}}]*?\b{function}\s*\([^{{}};]*\)\s*\{{(.*?)^\}}",
                              text, re.M | re.S)
            self.assertIsNotNone(match, function)
            return match[1]

        commands = {"install and register": set(), "stream library copy": set(),
                    "wave install": set(), "midi install": set()}
        for caller, callee in (("installLocked", "HcHostInstall"), ("hostRegister", "HcHostRegister")):
            self.assertIn("GetModuleFileName(NULL, sourceDir", body(source, caller))
            self.assertIn(f"{callee}(&hostOps, drivers, sourceDir)", body(source, caller))
            self.assertIn('hcJoin(from, sourceDir, HC_HOST_NAME)', body(library, callee))
            self.assertIn('#define HC_HOST_NAME HC_HOST_SERVICE ".SYS"', library)
            match = re.search(r'^#define HC_HOST_SERVICE "([^"]+)"$', library, re.M)
            self.assertIsNotNone(match)
            commands["install and register"].add(match[1] + ".SYS")
        self.assertIn("placeStreamLibrary(full)", body(source, "installLocked"))
        stream = body(source, "placeStreamLibrary")
        self.assertIn("GetModuleFileName(NULL, here", stream)
        self.assertIn("HcPlaceLibrary(&disk, drivers, here, HC_STREAM_NAME", stream)
        match = re.search(r'^#define HC_STREAM_NAME "([^"]+)"$', library, re.M)
        self.assertIsNotNone(match)
        commands["stream library copy"].add(match[1])
        for command, function, buffer, ptr in (
            ("wave install", "waveEntries", "from", r"strrchr\(from, '\\\\'\) \+ 1"),
            ("midi install", "midiPlace", "from", r"base \+ 1"),
        ):
            code = body(source, function)
            self.assertIn(f"GetModuleFileName(NULL, {buffer}", code)
            match = re.search(r'(?:strcpy|lstrcpy)\s*\(\s*' + ptr + r'\s*,\s*"([^"]+)"\s*\)', code)
            self.assertIsNotNone(match, command)
            commands[command].add(match[1])

        with tempfile.TemporaryDirectory() as scratch:
            root = Path(scratch)
            src = Path(FIXTURE["build_tree"](root))
            files = self.stage(src, root / "kit.zip", root / "stage", ("--no-amd64",))
            self.assertIn("nt3-4/host/HOSTCTL.EXE", files)
            for command, members in commands.items():
                with self.subTest(command=command):
                    for name in members:
                        self.assertIn("nt3-4/host/" + name, files)


if __name__ == "__main__":
    if sys.argv[1:] == ["selftest"]:
        sys.argv.pop()
    unittest.main()
