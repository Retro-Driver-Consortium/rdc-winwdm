"""Check that the XP step 1 tests detect changed contracts.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
from pathlib import Path
import shlex
import signal
import subprocess
import tempfile

SRC = Path(__file__).resolve().parents[1]
CC = shlex.split(os.environ.get("CC", "cc"))
FLAGS = ["-std=c11", "-Wall", "-Wextra", "-Werror", "-O2"]


def check(directory, case, source, old, new, test, flags, diagnostic=None,
          helpers=(), assertion="Assertion"):
    original = (SRC / "kernel" / source).read_text(encoding="ascii")
    if old is not None and original.count(old) != 1:
        raise SystemExit("wdxp_step1_alter: ambiguous alteration for " + case)
    copy = directory / source
    copy.write_text(original if old is None else original.replace(old, new), encoding="ascii")
    image = directory / "probe"
    build = subprocess.run(
        [*CC, *FLAGS, *flags, "-I" + str(SRC / "kernel"), str(SRC / "qa" / test),
         str(copy), *(str(SRC / helper) for helper in helpers), "-o", str(image)], capture_output=True, text=True, timeout=30,
    )
    if diagnostic is not None:
        if not build.returncode or diagnostic not in build.stderr:
            raise SystemExit("wdxp_step1_alter: expected compiler refusal for " + case)
        return
    build.check_returncode()
    run = subprocess.run([str(image)], cwd=directory, capture_output=True, text=True, timeout=35)
    if old is None:
        run.check_returncode()
    elif run.returncode != -signal.SIGABRT or assertion not in run.stderr:
        raise SystemExit("wdxp_step1_alter: expected assertion failure for " + case)


def selftest():
    queue = "vxd_xplock.c", "wdxpqlock_test.c"
    queue_flags = ["-m32", "-pthread", "-DWK_XP_QUEUE_HOST_TEST",
                   "-I" + str(SRC / "qa" / "vmm_sched_host"), "-I" + str(SRC / "include")]
    version = "wdxpversion.c", "wdxpversion_test.c"
    with tempfile.TemporaryDirectory() as temp:
        directory = Path(temp)
        check(directory, "queued-lock control", queue[0], None, None, queue[1], queue_flags, None)
        check(directory, "calling convention", queue[0], "FASTCALL acquire(",
              "acquire(", queue[1], queue_flags, "incompatible-pointer-types")
        check(directory, "missing release", queue[0], 'if (same(name, "KeReleaseInStackQueuedSpinLock"))',
              'if (same(name, "KeReleaseInStackQueuedSpinLockAltered"))', queue[1], queue_flags, None)
        check(directory, "version control", version[0], None, None, version[1], [], None)
        check(directory, "reported build", version[0], "version->Build = facts->Build;",
              "version->Build = facts->Build + 1;", version[1], [], None)
        drain = "vxd_sched.c", "vmm_sched_test.c"
        drain_flags = ["-DWK_HOST_TEST", "-I" + str(SRC / "qa" / "vmm_sched_host"),
                       "-I" + str(SRC / "include")]
        helpers = ("host/hmathc.c",)
        check(directory, "drain control", drain[0], None, None, drain[1], drain_flags,
              helpers=helpers)
        check(directory, "drain completion", drain[0], "    runDpcs();",
              "    /* Artificial early return from the drain. */", drain[1], drain_flags,
              helpers=helpers, assertion="DRAIN COMPLETION")
    print("wdxp_step1_alter: calling convention, missing release, drain completion and reported build rejected")


if __name__ == "__main__":
    selftest()
