"""Builds and runs qa/wknpx_logic_test.c over WKNPX.SYS's own text (design
record 0183, section 3.5), then altered copies: each must build and fail its
named check. The driver's use of NT 4.0's own floating point pair is held by
text as well.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

SRC = Path(__file__).resolve().parents[1]
CC = shlex.split(os.environ.get("CC", "cc"))
FLAGS = ["-std=c11", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function", "-O2"]

CASES = (
    ("a partial run taken", "check(!late && dpcRuns == DPC_TICKS && dpcGood == DPC_TICKS,", "check(dpcRuns && dpcGood == dpcRuns,",
     "a run cut short fails"),
    ("a run that never met the idle thread taken", "check(dpcIdle > 0,", "check(dpcIdle >= 0,", "a run without the idle thread fails"),
    ("a run over the idle thread alone taken", "check(dpcIdle < dpcRuns,", "check(dpcIdle <= dpcRuns,",
     "a busy run over the idle thread alone fails"),
    ("a later failure kept", "    else if (!dpcBad.Step) {", "    else {", "the first failing tick kept"),
    ("a failed restore named the save", "step = !NT_SUCCESS(status) ? 2 :", "step = !NT_SUCCESS(status) ? 1 :",
     "a failed restore told apart"),
    ("a wrong value not seen", "2 : v != 42 ? 3 : 0;", "2 : 0;", "a wrong value told apart"),
    ("an earlier run's failure left", "    dpcBad.Step = 0;\n", "", "a run forgets the last one's failure"),
    ("a queued DPC not waited out",
     "        if (!KeCancelTimer(&tickTimer) &&\n            KeWaitForSingleObject(&dpcDone, Executive, KernelMode, FALSE, &due) != STATUS_SUCCESS) {",
     "        if (!KeCancelTimer(&tickTimer) && dpcRuns < 0) {", "a queued DPC waited out, and the run fails"),
    ("the run not stopped", "        dpcStop = TRUE;\n", "", "a queued DPC waited out, and the run fails"),
    ("work after the stop", "    if (dpcStop) {", "    if (dpcStop && dpcRuns > 1) {", "a queued DPC waited out, and the run fails"),
    ("late judged by the clock", "late = (BOOLEAN)(sampleResult == SAMPLE_PENDING);", "late = (BOOLEAN)(now.QuadPart - start.QuadPart >= -SECONDS(1));", "a result there when the wait ends is taken"),
    ("a late sample taken", "    if (late) return STATUS_IO_TIMEOUT;     /*", "    if (late && irql) return STATUS_IO_TIMEOUT;     /*", "a DPC after the second ends the request without a result"),
    ("requests not one at a time",
     "    if (KeWaitForSingleObject(&sampleGate, Executive, KernelMode, FALSE, &wait) != STATUS_SUCCESS) return STATUS_DEVICE_BUSY;\n",
     "    (void)wait;\n", "a second request is refused while one runs"),
    ("the gate opened beside a DPC still queued", "    if (ended) KeSetEvent(&sampleGate", "    if (ended || 1) KeSetEvent(&sampleGate",
     "no later request beside a DPC still queued"),
    ("the gate left shut", "    if (ended) KeSetEvent(&sampleGate, IO_NO_INCREMENT, FALSE);\n", "    (void)ended;\n",
     "a sample in the thread"),
    ("the sample's timer left armed", "late && KeCancelTimer(&sampleTimer)", "late && armed",
     "a timer that never fires ends the request"),
    ("the sample waited for without end", " && now.QuadPart - start.QuadPart < -SECONDS(1));", ");",
     "a wait without end"),
    ("a clock set back not seen", " && now.QuadPart >= start.QuadPart &&", " &&", "a clock set back does not hold the request"),
    ("a sample of NT 4.0's own pair", "    if (!hostServes()) return STATUS_SUCCESS;\n", "", "no sample of NT 4.0's own pair"),
    ("NT 4.0's own pair in a program's thread", "status = hostServes() ? floatOnce() : STATUS_NOT_SUPPORTED;", "status = floatOnce();",
     "NT 4.0's own pair not used in a program's thread"),
    ("requests during the checks", "IRP_MJ_DEVICE_CONTROL && !checksDone)", "IRP_MJ_DEVICE_CONTROL && checksDone > 1)",
     "no request during the thread's checks"),
)


def function(text, start):
    begin = text.index(start)
    return text[begin:text.index("\n}\n", begin)] + "\n}\n"


def span(text, start, end):
    begin = text.index(start)
    return text[begin:text.index(end, begin)]


def logic(text):
    floats = function(text, "static VOID floatingPoint(VOID)")
    served = span(floats, "    if (hostServes()) {\n", "    } else DbgPrint(")
    assert floats.count("dpcRun(") == 2 == served.count("dpcRun("), "the saves in a DPC only of the host's pair"
    assert served.index("ended = dpcRun(FALSE);") < served.index("stopBusy = TRUE;") < served.index("if (ended) dpcRun(TRUE);"), \
        "the run over the idle thread after the busy threads' end"
    assert "checksDone = TRUE;" in function(text, "static VOID NTAPI worker("), "requests admitted after the checks"
    return (span(text, "#define IOCTL_WKNPX_FLOAT", "static ULONG checks") +
            span(text, "static BOOLEAN hostServes(VOID)", "\n") + "\n" +
            span(text, "#define DPC_TICKS", "/* A save inside a save.") +
            span(text, "static PVOID ownerThread", "/* At DISPATCH_LEVEL, so that no switch") +
            span(text, "static VOID NTAPI onSample(", "/* ------------------------------------------------------------ timer resolution */") +
            span(text, "static volatile BOOLEAN checksDone;", "static VOID readVersion(VOID)"))


def run(text, folder):
    (folder / "wknpx-logic.h").write_text(logic(text), encoding="ascii")
    image = folder / "wknpx_logic_test"
    subprocess.run([*CC, *FLAGS, "-I" + str(folder), str(SRC / "qa" / "wknpx_logic_test.c"), "-o", str(image)], check=True)
    return subprocess.run([str(image)], capture_output=True, text=True, timeout=60)


def selftest():
    base = (SRC / "qa" / "wknpx_test.c").read_text(encoding="ascii")
    with tempfile.TemporaryDirectory() as temp:
        folder = Path(temp)
        result = run(base, folder)
        print(result.stdout, end="")
        assert result.returncode == 0
        for name, old, new, expect in CASES:
            assert base.count(old) == 1, name
            result = run(base.replace(old, new), folder)
            assert result.returncode and "FAIL " + expect in result.stdout, (name, result.stdout[:2000])
    print(f"wknpx_logic_test: {len(CASES)} altered copies caught")


if __name__ == "__main__":
    selftest()
