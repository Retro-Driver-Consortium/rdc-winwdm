"""Require wkhang_test to reject altered copies of the writer of record 0198.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
CC = shlex.split(os.environ.get("CC", "cc"))
FLAGS = ["-std=c99", "-O1", "-w"]
FILES = {"wkhang.c": "kernel", "wk_hang.h": "include", "wklog.c": "kernel"}

CASES = (
    ("the size not checked", "wkhang.c",
     "if (call.Eax != WK_HANG_FILE_BYTES) goto foreign;", ""),
    ("the first sector not checked", "wkhang.c",
     "if (!wkHangSame(hangBuffer, hangExpected)) goto foreign;", ""),
    ("the identity of a sector not checked", "wkhang.c",
     "if (sector[WK_HANG_ID_AT + i] != (unsigned char)hangId[i]) return 0;", ""),
    ("the check value of a sector not checked", "wkhang.c",
     "check != wkHangCheck(sector, WK_HANG_CHECK_AT)) return 0;", "0) return 0;"),
    ("the newest run taken", "wkhang.c",
     "number < bestNumber", "number > bestNumber"),
    ("a run with other content taken", "wkhang.c",
     "if (whole && (!have", "if ((!have"),
    ("a damaged run's number forgotten", "wkhang.c",
     "if (number > highest) highest = number;", "if (whole && number > highest) highest = number;"),
    ("the run not checked before a later write", "wkhang.c",
     "if (whole) return WRITE_DONE;", "return WRITE_DONE;"),
    ("a point run where no write is allowed", "wkhang.c",
     "|| !hangEnv.MayWrite()) return 0;", ") return 0;"),
    ("a write before Init_Complete", "wkhang.c",
     "if (!hangReady || ", "if ("),
    ("a write beyond the run", "wkhang.c",
     "first % WK_HANG_RUN_SECTORS, made)", "first, made)"),
    ("a transfer across the run's end", "wkhang.c",
     " || *next % WK_HANG_RUN_SECTORS == 0)) {", ")) {"),
    ("the position moved on a failed write", "wkhang.c",
     "    if (result == WRITE_DONE) {\n        token", "    {\n        token"),
    ("a sector number used again", "wkhang.c",
     "sector >= *next)", "sector >= *next && 0)"),
    ("a failed close taken for success", "wkhang.c",
     "if (hangEnv.FileCall(&call) && result == WRITE_DONE) result = WRITE_REFUSED;",
     "hangEnv.FileCall(&call);"),
    ("a short count taken for success", "wkhang.c",
     "return !hangEnv.FileCall(&call) && call.Eax == count * WK_HANG_SECTOR;",
     "return !hangEnv.FileCall(&call);"),
    ("no end to the refusals", "wkhang.c",
     "++hangRefusals >= REFUSALS", "0"),
    ("a second writer let in", "wkhang.c",
     "if (hangStopped || hangWriting ||", "if (hangStopped ||"),
    ("a write after the stop", "wkhang.c",
     "if (hangStopped || hangWriting ||", "if (hangWriting ||"),
    ("the writer runs masked", "wkhang.c",
     "    hangWriting = writer;\n    hangEnv.Restore(token);", "    hangWriting = writer;"),
    ("a file made where there is none", "wkhang.c",
     "#define ACTION_OPENEXISTING  0x01", "#define ACTION_OPENEXISTING  0x11"),
    ("writes not committed", "wkhang.c",
     " | OPEN_FLAGS_COMMIT;", ";"),
    ("writes left in the system's cache", "wkhang.c",
     "ACTION_OPENEXISTING | R0_NO_CACHE;", "ACTION_OPENEXISTING;"),
    ("lost text not told", "wkhang.c",
     "if (lost) {\n                count", "if (0) {\n                count"),
    ("a clear turns the positions back", "wklog.c",
     "    WkLogNext = 0;\n    WkLogRetained = 0;", "    WkLogNext = 0;\n    WkLogEnd = 0;\n    WkLogRetained = 0;"),
    ("cleared text read as if it were there", "wklog.c",
     "if (behind > WkLogRetained) {", "if (behind > WK_LOG_RING_BYTES) {"),
    ("a refused write tried again for the same asking", "wkhang.c", " || (asks && asks == hangRefusedAsk)", ""),
    ("the closed thread takes a claim", "wkhang.c", "(writer == WK_HANG_BY_THREAD && hangThreadClosed) || ", ""),
    ("the closed thread's write waited for", "wkhang.c",
     " ||\n            (hangThreadClosed && hangWriting == WK_HANG_BY_THREAD)", ""),
    ("a caller's write not waited for", "wkhang.c",
     "(hangThreadClosed && hangWriting == WK_HANG_BY_THREAD)", "(hangThreadClosed && hangWriting)"),
    ("the closed thread's claim taken from it", "wkhang.c", "    hangThreadClosed = 1;\n", "    hangThreadClosed = 1;\n    hangWriting = 0;\n"),
    ("a file of another size", "wk_hang.h",
     "#define WK_HANG_RUN_SECTORS  64UL", "#define WK_HANG_RUN_SECTORS  32UL"),
    ("no flush after a write", "wkhang.c",
     "    if (result == WRITE_DONE && hangEnv.Flush && !hangEnv.Flush(hangPath)) result = WRITE_REFUSED;\n", ""),
    ("a refused flush taken for a success", "wkhang.c",
     "!hangEnv.Flush(hangPath)) result = WRITE_REFUSED;", "!hangEnv.Flush(hangPath)) result = WRITE_DONE;"),
    ("the claim given up before the flush", "wkhang.c",
     "    if (result == WRITE_DONE && hangEnv.Flush && !", "    hangWriting = 0;\n    if (result == WRITE_DONE && hangEnv.Flush && !"),
    ("a refused write flushed", "wkhang.c", "result == WRITE_DONE && hangEnv.Flush && !", "hangEnv.Flush && !"),
    ("a write nobody asked for", "wkhang.c", "return behind && claim(writer);", "return claim(writer);"),
    ("a lost line told as saved", "wkhang.c", "if (wait->Lost) wait->Result = WK_HANG_LOST;\n        else if", "if"),
    ("another's line told as lost", "wkhang.c",
     "if (!reached(wait->First, end) && !reached(first, wait->End)) wait->Lost = 1;", "wait->Lost = 1;"),
    ("a line asked for later told as saved", "wkhang.c", "reached(hangDisk, wait->End)) wait->Result", "1) wait->Result"),
)

# WINWDM.386's side, over the real scheduler (vmm_hang_test).
VXD_FILES = {"vxd_hang.c": "kernel", "wkhang.c": "kernel", "vxd_sched.c": "kernel", "vxd_host.h": "kernel"}
VXD_CASES = (
    ("no wait before the driver", "vxd_hang.c", "while (waits && (", "while (0 && ("),
    ("a wait under any pumping caller", "vxd_hang.c", "(!byThread || (", "(1 || ("),
    ("a wait with no thread to write", "vxd_hang.c", " && threadMade && !WkHangThreadClosed())));", ")));"),
    ("the thread woken after Kernel32_Shutdown", "vxd_hang.c", "if (threadMade && !WkHangThreadClosed()) WkPlat", "if (threadMade) WkPlat"),
    ("a waiting call not released at Kernel32_Shutdown", "vxd_hang.c", " || (byThread && WkHangThreadClosed()))) break;", ")) break;"),
    ("every waiting call released at Kernel32_Shutdown", "vxd_hang.c", "if (state == WK_HANG_IDLE && (now >= deadline || (byThread", "if ((state == WK_HANG_IDLE && now >= deadline) || ((byThread"),
    ("the closed thread's write waited for", "wkhang.c",
     " ||\n            (hangThreadClosed && hangWriting == WK_HANG_BY_THREAD)", ""),
    ("the closed thread takes a claim", "wkhang.c", "(writer == WK_HANG_BY_THREAD && hangThreadClosed) || ", ""),
    ("waiting calls not told of the closing", "wkhang.c",
     "    hangThreadClosed = 1;\n    if (WkHangActive && hangEnv.Settled) hangEnv.Settled();", "    hangThreadClosed = 1;"),
    ("the 2 seconds left out", "vxd_hang.c", "(now >= deadline || (byThread", "((byThread"),
    ("2 seconds from each wake", "vxd_hang.c", "        state = WkHangWaitState(&wait.Core);\n    }", "        state = WkHangWaitState(&wait.Core);\n        if (now < deadline) deadline = WkSchedInterruptTime() + WAIT_TICKS;\n    }"),
    ("a writer at work not waited for", "vxd_hang.c", "if (state == WK_HANG_IDLE && (now", "if ((now"),
    ("a held claim waited for in a caller's pass", "vxd_hang.c", "(!WkSchedInEventPass() || passes != WkSchedCallerPasses())", "(passes != WkSchedCallerPasses())"),
    ("a caller's loop between events' passes not seen", "vxd_hang.c", "(!WkSchedInEventPass() || passes != WkSchedCallerPasses())", "(!WkSchedInEventPass())"),
    ("a held claim waited for wherever a caller pumps", "vxd_hang.c",
     "        if (state == WK_HANG_OPEN && (!WkSchedInEventPass() || passes != WkSchedCallerPasses())) break;\n", ""),
    ("no held claim waited for", "vxd_hang.c", "if (state == WK_HANG_OPEN && (!Wk", "if (state == WK_HANG_OPEN || (!Wk"),
    ("the passes counted from the asking", "vxd_hang.c", "        passes = WkSchedCallerPasses();\n", ""),
    ("events' passes counted as a caller's", "vxd_sched.c", "if (WkSchedLogServe && !eventPass) ++", "if (WkSchedLogServe) ++"),
    ("another volume flushed", "vxd_hang.c", "- 'a'), 0) == 0;", "- 'a' + 1), 0) == 0;"),
    ("the flush's error taken for a success", "vxd_hang.c", "- 'a'), 0) == 0;", "- 'a'), 0) != 1;"),
    ("the cache dropped", "vxd_hang.c", "- 'a'), 0) == 0;", "- 'a'), 1) == 0;"),
    ("drivers' timer routines run in the wait", "vxd_sched.c", "    (void)waitObjects(1, &header, FALSE, &timeout, NULL);", "    (void)waitWithTimerApcs(1, &header, FALSE, &timeout, NULL);"),
    ("a line asked for during a refused write left", "wkhang.c", "(result == WRITE_DONE || hangAsks != asks) &&", "result == WRITE_DONE &&"),
    ("a refused write tried again for the same asking", "wkhang.c", " || (asks && asks == hangRefusedAsk)", ""),
    ("the missing line not told", "vxd_hang.c", "if (sayAndWait(line)) return;", "sayAndWait(line); return;"),
    ("a thread with the log off", "vxd_hang.c", "if (!WkHangActive || threadMade) return;", "if (threadMade) return;"),
    ("a line with the log off", "vxd_host.h",
     "if (WK_HANG_CALLS()) WkHangCallBeginOn(", "WkHangCallBeginOn("),
    ("an answer's line with the log off", "vxd_host.h",
     "if (WK_HANG_CALLS()) WkHangCallEndOn(", "WkHangCallEndOn("),
    ("a wait above PASSIVE_LEVEL", "vxd_hang.c", "WkSchedPassHere() && WkIrql == PASSIVE_LEVEL &&", "WkSchedPassHere() &&"),
    ("a wait inside a floating-point pair", "vxd_hang.c", "WkSchedCallerHosted() && WkSchedPassHere()", "WkSchedInThread() && WkSchedPassHere()"),
    ("a wait on another VMM thread than the hosted one's", "vxd_hang.c", "WkSchedCallerHosted() && WkSchedPassHere() &&", "WkSchedCallerHosted() &&"),
    ("a caller's own write while the file worker has a request", "vxd_hang.c", "if (!WkFileCallerBlocks()) (void)WkHang", "(void)WkHang"),
    ("a pass run beside the worker's registry call after a write", "vxd_hang.c", "(BOOLEAN)(WkHangBegun() == begun);", "TRUE;"),
    ("a refused write not counted as one begun", "wkhang.c", "    ++hangBegun;\n", ""),
    ("the waiting threads not told", "wkhang.c", "if (waiters && hangEnv.Settled) hangEnv.Settled();", ""),
    ("a failed write waited past", "wkhang.c", "hangFailures != wait->Failures || hangStopped", "hangStopped"),
    ("the stop waited past", "wkhang.c", "hangFailures != wait->Failures || hangStopped", "hangFailures != wait->Failures"),
    ("what was asked for during a write forgotten", "wkhang.c", "if (more && hangEnv.Wake) hangEnv.Wake();", ""),
    ("every pumping caller writes", "vxd_sched.c", "old == PASSIVE_LEVEL && WkSchedPumpHere() && !WkSched", "old == PASSIVE_LEVEL && !WkSched"),
    ("another thread's loop taken for this one's", "vxd_sched.c", "pump && pump->Thread != thread;", "pump && 0;"),
)


def vxd_build(directory, image):
    return [*CC, "-std=c11", "-O1", "-w", "-DWK_HOST_TEST", "-DWK_VMM_HANG_HOST_TEST",
            "-DWK_XP_PRIVATE_TIMERS", "-I" + str(directory), "-I" + str(SRC / "kernel"),
            "-I" + str(SRC / "include"), "-I" + str(SRC / "qa"), "-I" + str(SRC / "qa" / "vmm_sched_host"),
            str(SRC / "qa" / "vmm_hang_test.c"), *(str(directory / n) for n in VXD_FILES), str(SRC / "kernel" / "wklog.c"),
            str(SRC / "qa" / "vmm_sched_model.c"), str(SRC / "host" / "hmathc.c"), "-o", str(image)]


def build_and_run(directory, vxd):
    image = directory / "probe"
    built = subprocess.run(
        vxd_build(directory, image) if vxd else
        [*CC, *FLAGS, "-I" + str(directory), "-I" + str(SRC / "kernel"), "-I" + str(SRC / "include"),
         str(SRC / "qa" / "wkhang_test.c"), str(directory / "wkhang.c"), str(directory / "wklog.c"),
         "-o", str(image)], capture_output=True, text=True, timeout=120)
    if built.returncode:
        raise SystemExit("wkhang_alter: does not compile\n" + built.stderr)
    try:
        return subprocess.run([str(image)], capture_output=True, text=True, timeout=60)
    except subprocess.TimeoutExpired:
        return None


def alter(cases, files, vxd):
    with tempfile.TemporaryDirectory() as temp:
        directory = Path(temp)

        def reset():
            for name, folder in files.items():
                shutil.copy(SRC / folder / name, directory / name)

        reset()
        control = build_and_run(directory, vxd)
        if control is None or control.returncode:
            raise SystemExit("wkhang_alter: the unaltered copy fails\n" + (control.stdout if control else ""))
        for case, name, old, new in cases:
            reset()
            text = (directory / name).read_text(encoding="ascii")
            if text.count(old) != 1:
                raise SystemExit(f"wkhang_alter: ambiguous alteration for {case}")
            (directory / name).write_text(text.replace(old, new), encoding="ascii")
            result = build_and_run(directory, vxd)
            if result is not None and (result.returncode == 0 or
                                       (result.returncode == 1 and "FAIL " not in result.stdout)):
                raise SystemExit(f"wkhang_alter: not caught: {case}")


def selftest():
    alter(CASES, FILES, False)
    alter(VXD_CASES, VXD_FILES, True)
    print(f"PASS wkhang_alter: {len(CASES) + len(VXD_CASES)} altered copies caught")


if __name__ == "__main__":
    if sys.argv[1:] != ["selftest"]:
        sys.exit("usage: wkhang_alter.py selftest")
    selftest()
