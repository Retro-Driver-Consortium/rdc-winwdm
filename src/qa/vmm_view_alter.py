"""Altered copies of the views of physical memory (kernel/vxd_wdm.c), each of
which qa/vmm_wdm_test.c must catch in the check named (design record 0185,
section 5.4).

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

SRC = Path(__file__).resolve().parents[1]
WDM = SRC / "kernel/vxd_wdm.c"
CONTAINS = ("physical >= mapping->Physical && bytes <= mapping->Bytes &&\n"
            "            physical - mapping->Physical <= mapping->Bytes - bytes")
CASES = (
    ("reuse by the exact range only", CONTAINS, "physical == mapping->Physical &&\n            bytes == mapping->Bytes",
     "part == whole + at && maps == made"),
    ("a mapping with an open view reused", "if (!mapping->ViewBytes && physical", "if (physical", "maps == 2"),
    ("the mapping not freed at unmap", "    if (found) found->ViewBytes = 0;\n", "",
     "STATUS_NOT_MAPPED_VIEW"),
    ("the whole mapping taken for the view", "        if (into >= mapping->ViewBytes) continue;\n",
     "        if (into + mapping->ViewAt >= mapping->Bytes) continue;\n", "unview(part + bytes) == STATUS_NOT_MAPPED_VIEW"),
    ("a view that begins at the address not taken first", "(!into && at) || (!into == !at && mapping", "(0 && at) || (mapping",
     "unview(v[orders"),
    ("the first view there taken, not the smallest", "(!into && at) || (!into == !at && mapping->ViewBytes < found->ViewBytes)",
     "(!into && at)", "unview(large) == STATUS_SUCCESS && unview(large)"),
    ("the larger of two that begin there taken", "!into == !at && mapping->ViewBytes < found->ViewBytes",
     "!into == !at && (into ? mapping->ViewBytes < found->ViewBytes : mapping->ViewBytes > found->ViewBytes)", "unview(large + 0x90000)"),
    ("linked free while the caller uses it", "        mapping->ViewBytes = bytes;    /* in use as it is linked */",
     "        mapping->ViewBytes = 0;", "STATUS_SUCCESS"),
    ("the first that will do, not the smallest", " && (!best || mapping->Bytes < best->Bytes)", "", "maps == made + 2"),
)
SOURCES = ("qa/vmm_sched_model.c", "kernel/wdremovedbg.c", "kernel/wdmsvc.c", "kernel/wdmpower.c", "kernel/vxd_hio.c",
           "kernel/vxd_sched.c", "kernel/vxd_obj.c", "host/hmathc.c")


def selftest():
    original = WDM.read_text(encoding="ascii")
    cc = shlex.split(os.environ.get("CC", "cc"))
    with tempfile.TemporaryDirectory(prefix="vmm-view-") as temporary:
        source = Path(temporary) / "vxd_wdm.c"
        target = Path(temporary) / "vmm_wdm_test"
        for name, before, after, diagnostic in CASES:
            assert original.count(before) == 1, name
            source.write_text(original.replace(before, after), encoding="ascii")
            subprocess.run([*cc, "-DWK_HOST_TEST", "-DWK_VMM_REMOVE_TEST", "-DWK_PO_IDLE", "-Ikernel", "-Iinclude",
                            "-Iqa/vmm_wdm_host", "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2", "qa/vmm_wdm_test.c",
                            str(source), *SOURCES, "-o", str(target)], cwd=SRC, check=True, timeout=180)
            result = subprocess.run([str(target)], capture_output=True, text=True, timeout=120)
            assert result.returncode and diagnostic in result.stdout, (name, result)
    print("vmm_view_alter: %d altered copies caught" % len(CASES))


if __name__ == "__main__":
    selftest()
