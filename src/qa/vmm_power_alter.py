"""Altered copies of the VMM backend's PoRequestPowerIrp and of its deletion
of a device (kernel/vxd_hio.c), each of which qa/vmm_hio_test.c must catch in
the check named (design records 0185, section 1.7, and 0215).

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

SRC = Path(__file__).resolve().parents[1]
HIO = SRC / "kernel/vxd_hio.c"
CASES = (
    ("the device given not held", (
        ("    WkObjectReference(device);\n    WkObjectReference(top);\n    WkPlatRestore(token);",
         "    WkObjectReference(top);\n    WkPlatRestore(token);"),
        ("    WkObjectDereference(request->Top);\n    WkObjectDereference(request->Device);",
         "    WkObjectDereference(request->Top);"),
        ("        WkObjectDereference(top);\n        WkObjectDereference(device);\n", "        WkObjectDereference(top);\n")),
     "pwWhole(device) && minor"),
    ("memory had between the walk and the references", (
        ("    WkObjectReference(device);\n    WkObjectReference(top);\n    WkPlatRestore(token);", "    WkPlatRestore(token);"),
        ("    request->Device = device;\n", "    WkObjectReference(top);\n    WkObjectReference(device);\n    request->Device = device;\n"),
        ("        WkObjectDereference(top);\n        WkObjectDereference(device);\n", "")),
     "pwWhole(pwUpper)"),
    ("a deletion on the way not looked for", (("if (extra && extra->Deleted) {", "if (0 && extra) {"),),
     "== STATUS_DELETE_PENDING"),
    ("references kept when there is no memory", (
        ("        WkObjectDereference(top);\n        WkObjectDereference(device);\n", ""),), "blocksOut == before"),
    ("PoSetDeviceBusy does nothing", (("*(volatile ULONG *)idle = 0;", "(void)idle;"),), "!busy"),
    ("a deleted device's memory not kept", (("    BOOLEAN held = deletesHeld != 0;", "    BOOLEAN held = FALSE;"),),
     "blocksOut == all && WkIoExtra(one) && *("),
    ("a deleted device's memory given back by the inner request", (("    if (!--deletesHeld) {", "    if (--deletesHeld, 1) {"),),
     "blocksOut == all && WkIoExtra(one) && WkIoExtra(two)"),
    ("only one kept device given back", (("        device = next;\n", "        device = NULL; (void)next;\n"),),
     "blocksOut == before + 1"),
    ("a deleted device's memory never given back", (("    if (!--deletesHeld) {", "    if (!--deletesHeld && 0) {"),),
     "blocksOut == before + 1"),
    ("a device kept with no request out", (("    BOOLEAN held = deletesHeld != 0;", "    BOOLEAN held = TRUE;"),), "blocksOut == before"),
)
SOURCES = ("qa/vmm_sched_model.c", "kernel/vxd_sched.c", "kernel/vxd_obj.c", "host/hmathc.c")


def selftest():
    original = HIO.read_text(encoding="ascii")
    cc = shlex.split(os.environ.get("CC", "cc"))
    with tempfile.TemporaryDirectory(prefix="vmm-power-") as temporary:
        source = Path(temporary) / "vxd_hio.c"
        target = Path(temporary) / "vmm_hio_test"
        for name, changes, diagnostic in CASES:
            text = original
            for before, after in changes:
                assert text.count(before) == 1, (name, before)
                text = text.replace(before, after)
            source.write_text(text, encoding="ascii")
            subprocess.run([*cc, "-DWK_HOST_TEST", "-Ikernel", "-Iinclude", "-Iqa/vmm_hio_host", "-std=c11", "-Wall",
                            "-Wextra", "-Werror", "-O2", "qa/vmm_hio_test.c", str(source), *SOURCES, "-o", str(target)],
                           cwd=SRC, check=True, timeout=180)
            result = subprocess.run([str(target)], capture_output=True, text=True, timeout=120)
            assert result.returncode and diagnostic in result.stdout, (name, result)
    print("vmm_power_alter: %d altered copies caught" % len(CASES))


if __name__ == "__main__":
    selftest()
