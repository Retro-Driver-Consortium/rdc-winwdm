"""Check the WKN6R.SYS tool commands for standard, trace and thread route builds.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""

from pathlib import Path
import posixpath
import subprocess
import sys
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, mock_open, patch

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "installer"))
import build_msvc

# The shared Route B stub now includes the Native 802.11 face in this fixture.
RELEASE_COMMANDS = Path(__file__).with_name("wkn6r9x") / "ethernet-commands.txt"


def commands(trace=None, thread_route=False):
    env = {"SystemRoot": "/windows"}
    if trace is not None:
        env["WKN6R_TRACE"] = trace
    # Use fixed paths and capture the actual argv passed to the tool runner.
    host = SimpleNamespace(path=posixpath, sep="/", pathsep=":", environ=env,
                           makedirs=Mock())
    args = SimpleNamespace(src="/src", out="/out", msvc="/msvc", w2kddk="/w2k",
                           nt4ddk=None, nasm="/nasm", jwlink=None, watcom=None,
                           keep_going=False, stream_lock_trace=False, avstream_flags=[],
                           avstream_trace=False, thread_route_0150=thread_route)
    with patch.object(build_msvc, "os", host), patch.object(build_msvc, "finish_image"), \
            patch.object(build_msvc, "lay_for_peldr") as lay_for_peldr, \
            patch.object(build_msvc, "open", mock_open(read_data=b""), create=True):
        build = build_msvc.Build(args)
        build.run = Mock()
        build.group_wkn6r()
    lay_for_peldr.assert_called_once_with("/out/N51T/WKN6R.SYS" if trace == "1" else "/out/N51/WKN6R.SYS")
    return [call.args[1] for call in build.run.call_args_list]


def command_bytes(argvs):
    return "".join(subprocess.list2cmdline(argv) + "\n" for argv in argvs).encode("ascii")


class Wkn6rBuildTests(unittest.TestCase):
    def test_release_commands(self):
        expected = RELEASE_COMMANDS.read_bytes().replace(b"\r\n", b"\n")
        self.assertEqual(command_bytes(commands()), expected)
        self.assertEqual(command_bytes(commands("0")), expected)

    def test_trace_commands(self):
        argvs = commands("1")
        routed = {"ndis/" + name + ".c"
                  for name in ("wkn6wifi", "wkn6wglue", "wkn6sys", "wkn6load9x")}
        self.assertEqual({argv[-1] for argv in argvs if "-DWKN6_TRACE" in argv}, routed)
        release = [[arg.replace("/N51T/", "/N51/") for arg in argv if arg != "-DWKN6_TRACE"]
                   for argv in argvs]
        self.assertEqual(release, commands())

    def test_thread_route_commands(self):
        argvs = commands(thread_route=True)
        define = "WK_W120_THREAD_ROUTE_0150"
        self.assertEqual({argv[-1] for argv in argvs if "-D" + define in argv},
                         {"ndis/" + name + ".c"
                          for name in ("wkn6wifi", "wkn6wglue", "wkn6sys", "wkn6load9x")})
        self.assertEqual([argv[-1] for argv in argvs if "-d" + define in argv], ["ndis/wkn6rvmm.asm"])
        self.assertEqual([[arg for arg in argv if arg not in ("-D" + define, "-d" + define)]
                          for argv in argvs], commands())

    def test_face_and_cng_are_linked_in_both_builds(self):
        for trace in (None, "1"):
            with self.subTest(trace=trace):
                argvs = commands(trace)
                compiles = {argv[-1]: argv for argv in argvs if "-c" in argv}
                link = argvs[-1]
                for name in ("wkn6wifi", "wkn6wglue", "wkn6sys", "wkn6load9x"):
                    self.assertIn("-DWKN6_NATIVE_WIFI", compiles["ndis/" + name + ".c"])
                    self.assertIn("/out/msvc-obj/n6r/" + name + ".obj", link)
                for name in ("wkcng", "wkcngalg", "wkcngtab"):
                    self.assertIn("kernel/" + name + ".c", compiles)
                    self.assertIn("/out/msvc-obj/n6r/" + name + ".obj", link)
                self.assertIn("rt/rtsha256.c", compiles)
                self.assertIn("/out/msvc-obj/n6r/rtsha256.obj", link)
                self.assertIn(["/nasm", "-f", "win32", "-o",
                               "/out/msvc-obj/n6r/wkn6rvmm.obj", "ndis/wkn6rvmm.asm"], argvs)
                self.assertIn("/out/msvc-obj/n6r/wkn6rvmm.obj", link)


if __name__ == "__main__":
    if sys.argv[1:] == ["selftest"]:
        sys.argv.pop()
    unittest.main()
