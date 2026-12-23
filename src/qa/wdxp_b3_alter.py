"""Prove that the Group 6 host fixtures catch broken ownership checks.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import os
import shlex
import shutil
import subprocess
import tempfile


SRC = Path(__file__).resolve().parents[1]
CC = shlex.split(os.environ.get("CC", "cc"))
FLAGS = ["-std=c11", "-Wall", "-Wextra", "-Werror", "-O2"]


def altered(root, relative, old, new):
    path = root / relative
    source = path.read_text(encoding="ascii")
    assert source.count(old) == 1, (relative, old)
    path.write_text(source.replace(old, new), encoding="ascii")


def run(root, name, arguments, expect_failure=False):
    binary = root / (name + '.bin')
    subprocess.run([*CC, *FLAGS, *map(str, arguments), "-o", str(binary)], check=True)
    try:
        result = subprocess.run([str(binary)], cwd=root, capture_output=True, timeout=30)
    except subprocess.TimeoutExpired:
        # An altered scheduler may wait forever after its first failed
        # check; a hang never passes, so it counts as caught.
        if expect_failure:
            return
        raise
    if expect_failure:
        assert result.returncode, (name, result.stdout)
    else:
        result.check_returncode()


def selftest():
    with tempfile.TemporaryDirectory(prefix="wdxp-b3-") as work:
        root = Path(work)
        files = (
            "host/hxpuserframe.h", "host/hsecurityloan.h",
            "kernel/vxd_sched.c", "kernel/vxd_xptimers.h", "kernel/vxd_timerapc.h",
            "kernel/wdxpaccess.h", "kernel/wdxpframe.h", "kernel/vxd_xpframe_capture.h",
            "qa/wdxpaccess_test.c", "qa/wdxpframe_test.c",
            "qa/wdxptimers_test.c", "qa/hpure_test.c", "qa/hpure_io_tests.h",
        )
        for name in files:
            destination = root / name
            destination.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(SRC / name, destination)

        access = [root / "qa/wdxpaccess_test.c"]
        frame = ["-m32", root / "qa/wdxpframe_test.c"]
        timers = ["-DWK_HOST_TEST", "-DWK_XP_PRIVATE_TIMERS",
                  "-I" + str(SRC / "kernel"), "-I" + str(SRC / "include"),
                  "-I" + str(SRC / "qa"), "-I" + str(SRC / "qa/vmm_sched_host"),
                  root / "qa/wdxptimers_test.c", root / "kernel/vxd_sched.c", SRC / "host/hmathc.c",
                  SRC / "qa/vmm_sched_model.c"]
        # The pure host test has explicit relative includes for these directories.
        for folder in ("host", "kernel", "include"):
            for source in (SRC / folder).glob("*.h"):
                dest = root / folder / source.name
                if not dest.exists():
                    dest.parent.mkdir(parents=True, exist_ok=True)
                    shutil.copyfile(source, dest)
        host = ["-pthread", root / "qa/hpure_test.c"]
        cases = (
            ("access", access, "kernel/wdxpaccess.h", "allow |= mask & ~deny", "allow |= mask"),
            ("frame", frame, "host/hxpuserframe.h", "p->Checksum != checksum",
             "!checksum"),
            ("frame-flags", frame, "host/hxpuserframe.h", "return WkXpWalkKernelAllowed(flags, irql);",
             "return layout && WkXpWalkKernelAllowed(flags, irql);"),
            ("timers-mode", timers, "kernel/vxd_xptimers.h",
             "(mode != KernelMode && (access & ~granted))", "(access & ~granted)"),
            ("timers-apc", timers, "kernel/vxd_timerapc.h",
             "wake(issuer, STATUS_KERNEL_APC);", "wake(issuer, 0xc0);"),
            ("timers-exit", timers, "kernel/vxd_timerapc.h",
             "            cancelTimer(&timer->Timer);", "            timer->Timer.Dpc = NULL;"),
            ("timers-pair", timers, "kernel/vxd_timerapc.h",
             "while (!WkFpuDepth && (entry", "while ((entry"),
            ("access-zero", access, "kernel/wdxpaccess.h", "return previous != 0;", "return 1;"),
            ("access-kernel", access, "kernel/wdxpaccess.h",
             "if ((desired & WK_ACCESS_MAXIMUM) && !genericAll) return 0;", "if (!genericAll) return 0;"),
            ("access-ace", access, "kernel/wdxpaccess.h", "} else if (type > 1) continue;",
             "} else if (type > 1) return 0;"),
            ("host", host, "host/hsecurityloan.h", "ops->Dereference(loan->Object);",
             "(void)loan->Object;"),
        )
        for name, arguments, path, old, new in cases:
            run(root, name, arguments)
            altered(root, path, old, new)
            run(root, name, arguments, expect_failure=True)
            shutil.copyfile(SRC / path, root / path)
    print("wdxp_b3_alter: eleven altered implementations caught")


if __name__ == "__main__":
    selftest()
