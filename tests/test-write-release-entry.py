#!/usr/bin/env python3
"""Host tests of the release entry writer, using fabricated release archives.

    python tests/test-write-release-entry.py

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import contextlib
import hashlib
import importlib.util
import io
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock
import zipfile
import uuid

ROOT = Path(__file__).resolve().parent.parent
SCRIPT = ROOT / "scripts" / "write-release-entry.py"
spec = importlib.util.spec_from_file_location("write_release_entry", SCRIPT)
wr = importlib.util.module_from_spec(spec)
spec.loader.exec_module(wr)
COMMIT = "abcdef0123" * 4


class WriteReleaseEntry(unittest.TestCase):
    def setUp(self):
        # Inherit permissions so child processes can read fixtures on Windows.
        self.root = Path(tempfile.gettempdir()) / ("release-entry-" + uuid.uuid4().hex)
        self.root.mkdir()
        self.old_root = wr.ROOT
        wr.ROOT = self.root
        self.archive = self.root / "WINWDM-X86.zip"
        self.out = self.root / "releases" / "1.1.md"
        self.index = self.out.parent / "README.md"
        self.index.parent.mkdir()
        self.index.write_bytes(("# releases\r\n\r\n" + wr.NOTICE + "\r\n\r\n"
                                "- [1.1-pre.md](1.1-pre.md): imported files.\r\n").encode("ascii"))
        self.original_index = self.index.read_bytes()
        self.files = {"bin/Z.SYS": b"last\x00", "bin/NT3/A.EXE": b"first\xff",
                      "README.md": b"source document"}
        self.make_archive()

    def tearDown(self):
        wr.ROOT = self.old_root
        shutil.rmtree(self.root)

    def make_archive(self, corrupt=False, missing=False, sums=True, duplicate=False,
                     extra_line=None, separator="  "):
        with zipfile.ZipFile(self.archive, "w", zipfile.ZIP_DEFLATED) as archive:
            lines = []
            for name, data in self.files.items():
                archive.writestr("WINWDM/" + name, data + (b"bad" if corrupt else b""))
                if not (missing and name == "bin/Z.SYS"):
                    lines.append(hashlib.sha256(data).hexdigest() + separator + name)
            archive.writestr("WINWDM/bin/empty/", b"")
            if sums:
                if duplicate:
                    lines.append(lines[0])
                if extra_line is not None:
                    lines.append(extra_line)
                archive.writestr("WINWDM/SHA256SUMS", "\n".join(lines) + "\n")

    def run_main(self, *args):
        err = io.StringIO()
        with contextlib.redirect_stderr(err):
            code = wr.main(["--version", "1.1", "--archive", str(self.archive),
                            "--commit", COMMIT] + list(args))
        return code, err.getvalue()

    def assert_text(self, raw):
        raw.decode("ascii")
        self.assertTrue(raw.endswith(b"\r\n"))
        rest = raw.replace(b"\r\n", b"")
        self.assertNotIn(b"\n", rest)
        self.assertNotIn(b"\r", rest)

    def test_release_1_refuses_win3(self):
        self.files["bin/WIN3/SETUP.EXE"] = b"old installer"
        self.make_archive()
        code, err = self.run_main()
        self.assertEqual(code, 1)
        self.assertIn("excludes WIN3: bin/WIN3/SETUP.EXE", err)
        self.assertFalse(self.out.exists())

        del self.files["bin/WIN3/SETUP.EXE"]
        self.make_archive()
        manifest = self.root / "MANIFEST.TXT"
        manifest.write_text("rc manifest: name, size, SHA-256\nfiles: 1\n"
                            "WIN3/SETUP.EXE\t1\t" + "0" * 64 + "\n",
                            encoding="ascii")
        code, err = self.run_main("--manifest", str(manifest))
        self.assertEqual(code, 1)
        self.assertIn("excludes WIN3: WIN3/SETUP.EXE", err)
        self.assertFalse(self.out.exists())

    def test_entry_bytes_and_hashes(self):
        self.make_archive(extra_line="0" * 64 + "  LICENSE.txt")
        before = self.archive.read_bytes()
        code, err = self.run_main()
        self.assertEqual(code, 0, err)
        raw = self.out.read_bytes()
        self.assert_text(raw)
        text = raw.decode("ascii")
        self.assertTrue(text.startswith("# WINWDM 1.1\r\n\r\n" + wr.NOTICE))
        self.assertIn("Source commit: `%s`." % COMMIT, text)
        self.assertIn("`WINWDM-X86.zip`, %d bytes, SHA-256 `%s`" %
                      (len(before), hashlib.sha256(before).hexdigest()), text)
        rows = [line for line in text.splitlines() if line.startswith("| `")]
        expected = ["| `%s` | %d | `%s` |" % (name, len(data), hashlib.sha256(data).hexdigest())
                    for name, data in sorted(self.files.items()) if name.startswith("bin/")]
        self.assertEqual(rows, expected)
        self.assertNotIn(str(self.root), text)
        self.assertNotIn("## 2.", text)
        self.assertEqual(self.archive.read_bytes(), before)
        self.assertEqual(self.index.read_bytes(), self.original_index)

    def test_kit_layout(self):
        # The kit zip: files at the root, SHA256SUMS beside them, no source.
        kit = {"SETUP.EXE": b"parent", "DESKTOP/SETUP.EXE": b"explorer", "readme.txt": b"text"}
        with zipfile.ZipFile(self.archive, "w", zipfile.ZIP_DEFLATED) as archive:
            lines = []
            for name, data in sorted(kit.items()):
                archive.writestr(name, data)
                lines.append(hashlib.sha256(data).hexdigest() + "  " + name)
            archive.writestr("SHA256SUMS", "\n".join(lines) + "\n")
        code, err = self.run_main("--title", "rdc-winwdm 1.2", "--date", "2026-12-04",
                                  "--tree", "releases/rdc-winwdm-1.2")
        self.assertEqual(code, 0, err)
        text = self.out.read_bytes().decode("ascii")
        self.assertTrue(text.startswith("# rdc-winwdm 1.2\r\n\r\n" + wr.NOTICE))
        self.assertIn("Release date: 2026-12-04.", text)
        self.assertIn("tracked in `releases/rdc-winwdm-1.2/`", text)
        rows = [line for line in text.splitlines() if line.startswith("| `")]
        expected = ["| `%s` | %d | `%s` |" % (name, len(data), hashlib.sha256(data).hexdigest())
                    for name, data in sorted(kit.items())]
        self.assertEqual(rows, expected)
        self.assertIn("## 1. Files in the archive", text)
        # A member the sums do not cover is refused.
        with zipfile.ZipFile(self.archive, "a") as archive:
            archive.writestr("EXTRA.TXT", b"x")
        self.assertEqual(self.run_main("--force")[0], 1)

    def test_deterministic_force(self):
        self.assertEqual(self.run_main()[0], 0)
        before = self.out.read_bytes()
        self.assertEqual(self.run_main("--force")[0], 0)
        self.assertEqual(self.out.read_bytes(), before)

    def test_corrupted_member(self):
        self.make_archive(corrupt=True)
        code, err = self.run_main("--index")
        self.assertEqual(code, 1)
        self.assertIn("mismatch", err)
        self.assertFalse(self.out.exists())
        self.assertEqual(self.index.read_bytes(), self.original_index)

    def test_missing_checksum_line(self):
        self.make_archive(missing=True)
        code, err = self.run_main()
        self.assertEqual(code, 1)
        self.assertIn("bin/Z.SYS", err)
        self.assertFalse(self.out.exists())

    def test_checksum_without_bin_member(self):
        self.make_archive(extra_line="0" * 64 + "  bin/MISSING.SYS")
        code, err = self.run_main("--index")
        self.assertEqual(code, 1)
        self.assertIn("missing archive member: bin/MISSING.SYS", err)
        self.assertFalse(self.out.exists())
        self.assertEqual(self.index.read_bytes(), self.original_index)

    def test_binary_marker_checksum_line(self):
        self.make_archive(separator=" *")
        code, err = self.run_main()
        self.assertEqual(code, 1)
        self.assertIn("invalid SHA256SUMS line", err)
        self.assertFalse(self.out.exists())

    def test_duplicate_archive_member(self):
        with zipfile.ZipFile(self.archive, "a") as archive:
            with self.assertWarnsRegex(UserWarning, "Duplicate name"):
                archive.writestr("WINWDM/bin/Z.SYS", self.files["bin/Z.SYS"])
        code, err = self.run_main()
        self.assertEqual(code, 1)
        self.assertIn("duplicate archive member", err)
        self.assertFalse(self.out.exists())

    def test_missing_checksum_member(self):
        self.make_archive(sums=False)
        self.assertEqual(self.run_main()[0], 1)
        self.assertFalse(self.out.exists())

    def test_duplicate_checksum_line(self):
        self.make_archive(duplicate=True)
        self.assertEqual(self.run_main()[0], 1)
        self.assertFalse(self.out.exists())

    def test_existing_output(self):
        self.out.write_bytes(b"keep this")
        self.assertEqual(self.run_main("--index")[0], 1)
        self.assertEqual(self.out.read_bytes(), b"keep this")
        self.assertEqual(self.index.read_bytes(), self.original_index)
        self.assertEqual(self.run_main("--force")[0], 0)
        self.assertTrue(self.out.read_bytes().startswith(b"# WINWDM"))

    def test_bad_versions(self):
        for name in ("", "../1.1", "1_1", "1/1", "1 1", "1\n", "a" + chr(233)):
            self.assertEqual(self.run_main("--version", name)[0], 1, repr(name))
            self.assertFalse(self.out.exists())

    def test_valid_version(self):
        self.assertEqual(self.run_main("--version", "Release-1.1")[0], 0)
        self.assertTrue((self.out.parent / "Release-1.1.md").exists())

    def test_bad_commits(self):
        for commit in ("", "a" * 39, "a" * 41, "g" * 40, "a" * 40 + "\n"):
            self.assertEqual(self.run_main("--commit", commit)[0], 1, repr(commit))
            self.assertFalse(self.out.exists())

    def test_uppercase_commit(self):
        self.assertEqual(self.run_main("--commit", COMMIT.upper())[0], 0)
        self.assertIn(COMMIT.encode("ascii"), self.out.read_bytes())

    def test_cli_default_commit_from_repository(self):
        result = subprocess.run([sys.executable, str(SCRIPT), "--version", "1.1",
                                 "--archive", str(self.archive), "--out", str(self.out)],
                                cwd=self.root, capture_output=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        commit = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT).strip()
        self.assertIn(commit, self.out.read_bytes())

    def test_invalid_default_commit(self):
        with mock.patch.object(wr.subprocess, "check_output", return_value=b"short\n"), \
                contextlib.redirect_stderr(io.StringIO()):
            self.assertEqual(wr.main(["--version", "1.1", "--archive", str(self.archive)]), 1)
        self.assertFalse(self.out.exists())

    def test_custom_output(self):
        custom = self.root / "entries" / "custom.md"
        self.assertEqual(self.run_main("--out", str(custom))[0], 0)
        self.assertTrue(custom.exists())
        self.assertFalse(self.out.exists())

    def test_manifest(self):
        manifest = self.root / "MANIFEST.TXT"
        data = {"Z.SYS": b"collected z", "NT3/A.EXE": b"collected a"}
        rows = ["%s\t%d\t%s" % (name, len(value), hashlib.sha256(value).hexdigest())
                for name, value in data.items()]
        manifest.write_bytes(("rc manifest: name, size, SHA-256\r\nfiles: 2\r\n"
                              + "\r\n".join(rows) + "\r\n").encode("ascii"))
        before = manifest.read_bytes()
        code, err = self.run_main("--manifest", str(manifest))
        self.assertEqual(code, 0, err)
        raw = self.out.read_bytes()
        self.assert_text(raw)
        section = raw.decode("ascii").split("## 2. Build's collected files")[1]
        actual = [line for line in section.splitlines() if line.startswith("| `")]
        expected = ["| `%s` | %d | `%s` |" % (name, len(value), hashlib.sha256(value).hexdigest())
                    for name, value in sorted(data.items())]
        self.assertEqual(actual, expected)
        self.assertEqual(manifest.read_bytes(), before)

    def test_bad_manifest(self):
        manifest = self.root / "MANIFEST.TXT"
        for text in ("bad header\n", "rc manifest: files\nA\t1\tbad\n",
                     "rc manifest: files\nfiles: 2\n",
                     "rc manifest: files\n../A\t1\t" + "a" * 64 + "\n"):
            manifest.write_bytes(text.encode("ascii"))
            self.assertEqual(self.run_main("--manifest", str(manifest), "--index")[0], 1)
            self.assertFalse(self.out.exists())
            self.assertEqual(self.index.read_bytes(), self.original_index)

    def test_index_idempotent(self):
        self.assertEqual(self.run_main("--index")[0], 0)
        before = self.index.read_bytes()
        self.assert_text(before)
        self.assertIn(b"- [1.1.md](1.1.md): the WINWDM 1.1 release's `bin/`.", before)
        self.assertEqual(self.run_main("--force", "--index")[0], 0)
        self.assertEqual(self.index.read_bytes(), before)

    def check_index_failure(self, force, staging=False):
        previous = b"original entry\r\n" if force else None
        if previous is not None:
            self.out.write_bytes(previous)
        replace = wr.os.replace
        stage = wr.stage_document

        def fail_replace(source, target):
            if target == self.index:
                raise OSError("injected index write failure")
            return replace(source, target)

        def fail_stage(target, data, temporary):
            if target == self.index:
                raise OSError("injected index write failure")
            return stage(target, data, temporary)

        hook = (mock.patch.object(wr, "stage_document", side_effect=fail_stage)
                if staging else mock.patch.object(wr.os, "replace", side_effect=fail_replace))
        with hook:
            code, err = self.run_main("--index", *(["--force"] if force else []))
        self.assertEqual(code, 1)
        self.assertIn("injected index write failure", err)
        if previous is None:
            self.assertFalse(self.out.exists())
        else:
            self.assertEqual(self.out.read_bytes(), previous)
        self.assertEqual(self.index.read_bytes(), self.original_index)
        self.assertEqual(set(self.index.parent.iterdir()),
                         {self.index, self.out} if force else {self.index})

    def test_index_replace_failure_new_entry(self):
        self.check_index_failure(False)

    def test_index_replace_failure_force(self):
        self.check_index_failure(True)

    def test_index_staging_failure_new_entry(self):
        self.check_index_failure(False, staging=True)

    def test_index_staging_failure_force(self):
        self.check_index_failure(True, staging=True)

    def test_index_existing_link(self):
        before = self.original_index + b"\r\n- [1.1.md](1.1.md): existing wording.\r\n"
        self.index.write_bytes(before)
        self.assertEqual(self.run_main("--index")[0], 0)
        self.assertEqual(self.index.read_bytes(), before)

    def test_force_cannot_overwrite_inputs(self):
        before = self.archive.read_bytes()
        for path in (self.archive, self.index):
            self.assertEqual(self.run_main("--out", str(path), "--force")[0], 1)
        self.assertEqual(self.archive.read_bytes(), before)
        self.assertEqual(self.index.read_bytes(), self.original_index)

    def test_bad_archive(self):
        self.archive.write_bytes(b"not a zip")
        self.assertEqual(self.run_main()[0], 1)
        self.assertFalse(self.out.exists())

    def test_unsafe_member_name(self):
        self.files = {"bin/../A.SYS": b"x"}
        self.make_archive()
        self.assertEqual(self.run_main()[0], 1)
        self.assertFalse(self.out.exists())


if __name__ == "__main__":
    unittest.main(verbosity=1)
