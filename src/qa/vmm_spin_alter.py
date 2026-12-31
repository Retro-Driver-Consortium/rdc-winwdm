"""Altered copies of the rest of a hosted thread that never waits
(WkSchedSpinRest and takeReadyThread in kernel/vxd_sched.c, design record
0214), each of which qa/vmm_hio_test.c must catch in the check named.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

SRC = Path(__file__).resolve().parents[1]
SCHED = SRC / "kernel/vxd_sched.c"
GATE = "    if (!thread || !thread->DriverMade || WkIrql != PASSIVE_LEVEL || dispatcherWait || WkFpuDepth ||\n        Wk600NormalApcsDisabled() || Wk600GuardedRegion(0) || "
CASES = (
    ("no rest at all", "    if (!win95() || !WkSchedPassHere()) return;\n    thread = current;", "    if (1) return;\n    thread = current;",
     "spinStop && spinSeen >= 49"),
    ("a rest on a system that is not Windows 95", "    if (!win95() || !WkSchedPassHere()) return;\n    thread = current;",
     "    if (!WkSchedPassHere()) return;\n    thread = current;", "not Windows 95"),
    ("a rest of a thread of this image", GATE, GATE.replace("!thread->DriverMade || ", ""), "a thread of this image"),
    ("a rest at any IRQL", GATE, GATE.replace("WkIrql != PASSIVE_LEVEL || ", ""), "APC_LEVEL"),
    ("a rest at APC_LEVEL", GATE, GATE.replace("WkIrql != PASSIVE_LEVEL", "WkIrql > APC_LEVEL"), "APC_LEVEL"),
    ("a rest at DISPATCH_LEVEL", GATE, GATE.replace("WkIrql != PASSIVE_LEVEL", "WkIrql == APC_LEVEL"), "DISPATCH_LEVEL"),
    ("a rest inside an open floating-point pair", GATE, GATE.replace(" || WkFpuDepth", ""), "a pair open"),
    ("a rest with a mutex held", GATE, GATE.replace("Wk600NormalApcsDisabled()", "Wk600CriticalRegion(0)"), "a mutex held"),
    ("a rest in a critical region", GATE, GATE.replace("Wk600NormalApcsDisabled() || ", ""), "a critical region"),
    ("a rest in a guarded region", GATE, GATE.replace("Wk600GuardedRegion(0) || ", ""), "a guarded region"),
    ("a rest after each request", "WkPlatMilliseconds() - sliceClock < WK_SPIN_MILLISECONDS", "0", "spinStop && spinSeen >= 49"),
    ("no turn owed by a rest", "    thread->RestChoice = thread->LastChoice = ++threadChoices;", "    thread->LastChoice = ++threadChoices;",
     "spinStop && spinSeen < 60"),
    ("the turns owed for ever by one rest", "    thread->LastChoice = ++threadChoices;\n    thread->RestChoice = 0;",
     "    thread->LastChoice = ++threadChoices;", "21ry3"),
    ("a turn not counted", "    thread->LastChoice = ++threadChoices;\n    thread->RestChoice = 0;", "    thread->RestChoice = 0;", "!spinTwice"),
    ("the last that ran before the one that ran longest ago", "                since = thread->LastChoice;\n", "", "21ry3"),
    ("a turn owed to a thread made during the rest", "    thread->LastChoice = threadChoices;     /* no turn", "    thread->LastChoice = 0;     /* no turn",
     "spinSeen >= 99 && spinSeen <= 120"),
)
SOURCES = ("qa/vmm_sched_model.c", "kernel/vxd_hio.c", "kernel/vxd_obj.c", "host/hmathc.c")


def selftest():
    original = SCHED.read_text(encoding="ascii")
    cc = shlex.split(os.environ.get("CC", "cc"))
    missed = []
    with tempfile.TemporaryDirectory(prefix="vmm-spin-") as temporary:
        source = Path(temporary) / "vxd_sched.c"
        target = Path(temporary) / "vmm_hio_test"
        for name, before, after, diagnostic in CASES:
            assert original.count(before) == 1 and before != after, name
            source.write_text(original.replace(before, after), encoding="ascii")
            subprocess.run([*cc, "-DWK_HOST_TEST", "-Ikernel", "-Iinclude", "-Iqa/vmm_hio_host", "-std=c11", "-Wall",
                            "-Wextra", "-Werror", "-O2", "qa/vmm_hio_test.c", str(source), *SOURCES, "-o", str(target)],
                           cwd=SRC, check=True, timeout=180)
            try:
                result = subprocess.run([str(target)], capture_output=True, text=True, timeout=30)
            except subprocess.TimeoutExpired:
                continue               # the scheduler stood: caught
            if not result.returncode or diagnostic not in result.stdout:
                missed.append((name, result.returncode, result.stdout[:400]))
    assert not missed, missed
    print("vmm_spin_alter: %d altered copies caught" % len(CASES))


if __name__ == "__main__":
    selftest()
