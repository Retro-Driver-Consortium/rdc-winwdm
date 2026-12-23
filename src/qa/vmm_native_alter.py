"""Altered copies of the PnP manager's side of the file worker's registry
calls (kernel/vxd_pnp.c), each of which qa/vmm_pnplife_test.c must catch in
the check named (design record 0021, section 3.5).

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
    ("a pump that spins behind a registry call", PNP, "!sync->Committed && WkFileNativeBusy()) {",
     "!sync->Committed && 0) {", "withdrawn behind a registry call"),
    ("a cancellation dropped behind a registry call", PNP,
     "refused behind a registry call\", kind);\n        cancelLater(kind, node);",
     "refused behind a registry call\", kind);", "== queriesBefore + 1"),
    ("a shutdown that waits behind a registry call", PNP, "        !WkFileNativeBusy() && waited <", "        waited <",
     "the isolated case of a request behind a registry call"),
    ("the sound setting read before the worker runs", PNP, "    if (WkFileWorkerStatus() == WK_FILE_WORKER_PENDING) {\n        mediaRetryAt",
     "    if (0) {\n        mediaRetryAt", "!WkPnpAudioPolicy()"),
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
