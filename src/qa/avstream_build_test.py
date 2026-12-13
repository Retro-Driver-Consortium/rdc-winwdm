"""Host checks for the separation of AVStream qualification and release builds.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""

import contextlib
import io
import os
import sys
import unittest
from pathlib import Path
from unittest.mock import patch

SRC = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(SRC / "installer"))
from build_msvc import AVSTREAM_FIXTURES, main


class QualificationBuild(unittest.TestCase):
    def build(self, argv, environ):
        # The builder is mocked, so no image exists for the route receipts of the default build.
        with patch.dict(os.environ, environ, clear=True), patch("build_msvc.Build") as build, \
                patch("build_msvc.thread_output", lambda *args: contextlib.nullcontext()):
            with patch("build_msvc.os.path.isfile", return_value=True), contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(main(["--msvc", ".", "--w2kddk", ".", "--nt4ddk", ".", *argv]), 0)
            args = build.call_args.args[0]
            build.return_value.check_peldr_images.assert_called_once_with(set(args.groups))
            return args

    def rejected(self, argv, environ, message):
        output = io.StringIO()
        with contextlib.redirect_stderr(output), self.assertRaises(SystemExit) as failure:
            self.build(argv, environ)
        self.assertEqual(failure.exception.code, 2)
        self.assertIn(message, output.getvalue())

    def test_release_rejects_each_enabled_environment_switch(self):
        self.assertEqual(self.build(["w120"], {}).avstream_flags, [])
        for switch in ("WK_AVS_QEMU_TRACE", *AVSTREAM_FIXTURES):
            with self.subTest(switch=switch):
                self.rejected(["w120"], {switch: "1"}, "require --avstream-qualification")

    def test_qualification_enables_trace_and_the_selected_fixture(self):
        args = self.build(["--avstream-qualification", "--out", str(SRC / "rig-build"), "w120"],
                          {"WK_AVS_QEMU_MAP98": "1"})
        self.assertEqual(args.avstream_flags, ["-DWK_AVS_QUALIFICATION", "-DWK_AVS_QEMU_TRACE",
                                               "-DWK_AVS_QEMU_MAP98"])

    def test_qualification_cannot_overwrite_release_output(self):
        for folder in (SRC, SRC / "build", SRC / "build" / "W120"):
            with self.subTest(folder=folder):
                self.rejected(["--avstream-qualification", "--out", str(folder), "w120"], {},
                              "must be separate")
        self.rejected(["--avstream-qualification", "w120"], {}, "requires --out")


if __name__ == "__main__":
    if sys.argv[1:] == ["selftest"]:
        sys.argv.pop()
    unittest.main()
