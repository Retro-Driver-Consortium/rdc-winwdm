"""Altered copies of the PnP manager's side of the file worker's registry
calls, and of the memory of devices its requests delete (kernel/vxd_pnp.c),
each of which qa/vmm_pnplife_test.c must catch in the check named (design
records 0021, section 3.5, and 0215).

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

SRC = Path(__file__).resolve().parents[1]
PNP, NOTIFY = "vxd_pnp.c", "wdmnotify.c"
CASES = (
    ("a request waited for behind a registry call", PNP, "    if (WkFileNativeBusy()) {\n        pnpLogNode",
     "    if (0) {\n        pnpLogNode", "refused behind a registry call"),
    ("a START waited for behind a registry call", PNP, "&& !WkSchedInPass() && !WkFileNativeBusy() &&",
     "&& !WkSchedInPass() &&", "!WkPnpTestStartWaitContextAvailable()"),
    ("a pump that spins behind a registry call", PNP, "WkFileNativeHeld() : WkFileNativeBusy()",
     "WkFileNativeHeld() : 0", "withdrawn behind a registry call"),
    ("a caller that waits for a worker held up by a lock", PNP, "WkFileNativeHeld() : WkFileNativeBusy()",
     "0 : WkFileNativeBusy()", "clockMs - startMs < 1100"),
    ("a caller that gives up a registry call it let run", PNP, "blocked ? WkFileNativeHeld() :",
     "blocked ? WkFileNativeBusy() :", "clockMs - startMs >= 1000"),
    ("a pass run while the worker is in a registry call", PNP, "        blocked = WkFileNativeBusy() && WkFileBlockCaller(&sync->Done);\n",
     "        blocked = FALSE;\n", "passesWhileBusy == 0"),
    ("a submission to CONFIGMG from an event of the wait", PNP, "WkSchedInPass() || WkFileCallerWaiting() || !WkTree->CallAtAppyTime",
     "WkSchedInPass() || !WkTree->CallAtAppyTime", "!callersWaiting"),
    ("a stop not committed before STOP_DEVICE", PNP, "    if (!commitStop(WkFileCallerYields())) {",
     "    if (!commitStop(FALSE)) {", "config_(h, WK_CONFIG_STOP, 0) == WK_CR_SUCCESS"),
    ("a stop committed by a caller that cannot let the worker run", PNP, "commitStop(WkFileCallerYields())", "commitStop(TRUE)", "clockMs - startMs >= 10000 && clockMs - startMs < 10100"),
    ("no pass asked for after the wait", PNP, "    WkPlatRequestPass();               /* for a submission", "    /* for a submission", "passesAsked == 1"),
    ("an appy callback inside CONFIGMG's own call", PNP, "nativePnp.State == NATIVE_QUEUED && WkFileCallerWaiting()) {", "0) {",
     "appyCount == 1 && appyAttempts == attempts + 2"),
    ("an appy callback of a wait lost", PNP, "         * attempt used up. */\n        nativePnp.State = NATIVE_SUBMIT;\n", "         * attempt used up. */\n        finishNativePnp(WK_CR_FAILURE);\n",
     "appyCount == 1 && appyAttempts == attempts + 2"),
    ("a cancellation dropped behind a registry call", PNP,
     "refused behind a registry call\", kind);\n        cancelLater(kind, node);",
     "refused behind a registry call\", kind);", "== queriesBefore + 1"),
    ("a shutdown that waits behind a registry call", PNP, "        !WkFileNativeBusy() && waited <", "        waited <",
     "the isolated case of a request behind a registry call"),
    ("the sound setting read before the worker runs", PNP, "    if (WkFileWorkerStatus() == WK_FILE_WORKER_PENDING) {\n        mediaRetryAt",
     "    if (0) {\n        mediaRetryAt", "!WkPnpAudioPolicy()"),
    ("a committed request that spins behind the worker", PNP, "            blocked = WkFileBlockCaller(&sync->Done);\n",
     "            blocked = sync->Committed ? FALSE : WkFileBlockCaller(&sync->Done);\n", "callerBlocks == 3 && clockMs - startMs < 1000"),
    ("a committed request that spins past its 10 seconds", PNP, "            if (!WkFileNativeBusy() || !WkFileBlockCaller(&sync->Done)) {\n                WkSchedPass();\n                (void)WkFileBlockCaller(&sync->Done);\n            }\n",
     "            WkSchedPass();\n", "callerBlocks == 3000"),
    ("a caller gone on still taken for the hang log's writer", PNP, "    WkSchedPumpLeave(&pump);\n    WkPlatRequestPass();", "    WkPlatRequestPass();",
     "logServes > 0 && !WkSchedPumpHere()"),
    ("a waiting caller that is not the hang log's writer", PNP, "    WkSchedPumpEnter(&pump);           /* round", "    pump.Thread = 0; /* round",
     "WkSchedPumpHere()"),
    ("a pass run after the caller is to leave", PNP, "        if (sync->Committed && WkFileLeaveCaller()) break;\n",
     "        if (sync->Committed && WkFileLeaveCaller()) { WkSchedPass(); break; }\n", "passesAfterLeave == 0"),
    ("a request not committed that spins behind the worker", PNP, "            blocked = WkFileBlockCaller(&sync->Done);\n",
     "            blocked = sync->Committed ? WkFileBlockCaller(&sync->Done) : FALSE;\n", "callerBlocks == 3 && clockMs - before < 1000"),
    ("a caller left behind a worker that never runs again", PNP, "            if (leave) {                       /*",
     "            if (0) {         /*",
     "a caller spins without end"),
    ("a stopping stack told of a veto at the shutdown", PNP, "return leave == WK_FILE_LEAVE_CLOSED && (kind",
     "return 0 && (kind", "config_(h, WK_CONFIG_PREREMOVE, 0) =="),
    ("a stop told as done while the driver still runs", PNP, "return leave == WK_FILE_LEAVE_CLOSED && (kind",
     "return leave && (kind", "config_(h, WK_CONFIG_PREREMOVE, 0) =="),
    ("an APM query told as agreed at the shutdown", PNP, "                    STATUS_SUCCESS : STATUS_CANCELLED;",
     "                    STATUS_SUCCESS : STATUS_SUCCESS;", "apm(c, WK_CONFIG_APM_TEST_SUSPEND) == WK_CR_APM_VETOED"),
    ("a driver's request that does not keep what it deletes", PNP,
     "    WkIoHoldDeletes();                 /* a device the driver deletes meanwhile keeps its memory */\n"
     "    status = WkIoSendAndWait(node->Pdo, irp);\n    WkIoReleaseDeletes();\n",
     "    status = WkIoSendAndWait(node->Pdo, irp);\n", "blocksOut == blocks"),
)
SOURCES = ("qa/vmm_sched_model.c", "kernel/vxd_cm95.c", "kernel/vxd_seh.c", "kernel/vxd_pnpid.c", "kernel/vxd_hio.c",
           "kernel/vxd_sched.c", "kernel/vxd_obj.c", "host/hmathc.c")


def selftest():
    cc = shlex.split(os.environ.get("CC", "cc"))
    flags = ["-DWK_HOST_TEST", "-Ikernel", "-Iinclude", "-Iqa/vmm_pnplife_host", "-std=c11", "-Wall", "-Wextra", "-O2"]
    with tempfile.TemporaryDirectory(prefix="vmm-native-") as temporary:
        folder = Path(temporary)

        def compiled(source, name):
            target = folder / (name + ".o")
            subprocess.run([*cc, *flags, "-c", str(source), "-o", str(target)], cwd=SRC, check=True, timeout=300)
            return str(target)

        common = [compiled("qa/vmm_pnplife_test.c", "test")] + [compiled(s, Path(s).stem) for s in SOURCES]
        whole = dict((name, compiled("kernel/" + name, name)) for name in (PNP, NOTIFY))
        for name, file, before, after, case in CASES:
            text = (SRC / "kernel" / file).read_text(encoding="ascii")
            assert text.count(before) == 1, name
            # Compiled as if in kernel/, for the includes beside it.
            altered = folder / file
            altered.write_text(text.replace(before, after).replace('"../include/', '"').replace('"../host/', '"%s/' % (SRC / "host")),
                               encoding="ascii")
            objects = dict(whole)
            objects[file] = compiled(altered, "altered")
            target = folder / "vmm_pnplife_test"
            subprocess.run([*cc, *common, *objects.values(), "-o", str(target)], cwd=SRC, check=True, timeout=180)
            result = subprocess.run([str(target)], capture_output=True, text=True, timeout=120)
            caught = [line for line in result.stdout.splitlines() if line.startswith("FAIL") and case in line]
            assert result.returncode and caught, (name, result.stdout[-3000:])
    print("vmm_native_alter: %d altered copies caught" % len(CASES))


if __name__ == "__main__":
    selftest()
