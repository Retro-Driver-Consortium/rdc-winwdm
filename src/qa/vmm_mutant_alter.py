"""Altered copies of the records of held mutexes, and of what tells them of
freed memory (kernel/vxd_sched.c, vxd_mem.c and wdxppool.c; design record
0215, section 3), and of the release of a semaphore (record 0212, section 4),
each of which its host test must catch in the check named.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

SRC = Path(__file__).resolve().parents[1]
SCHED, MEM, POOL = "kernel/vxd_sched.c", "kernel/vxd_mem.c", "kernel/wdxppool.c"
TESTS = {
    SCHED: ("qa/vmm_sched_host", ("qa/vmm_sched_test.c", "host/hmathc.c", "qa/vmm_sched_model.c")),
    MEM: ("qa/vmm_mem_host", ("qa/vmm_mem_test.c", "kernel/wdxpcache.c", POOL)),
    POOL: ("qa/vmm_mem_host", ("qa/wdxppool_test.c",)),
}
CASES = (
    ("the mutexes of freed memory kept", SCHED, "- (ULONG_PTR)start < bytes) dropHeld(at);", "- (ULONG_PTR)start < bytes && 0) dropHeld(at);",
     "GONE_CLEARED_KEPT ? 4 : 2"),
    ("more than the memory", SCHED, "- (ULONG_PTR)start < bytes) dropHeld(at);", "- (ULONG_PTR)start < bytes + 4096) dropHeld(at);",
     "WkSchedTestHeld() == 4"),
    ("a mutex released with its memory", SCHED, "- (ULONG_PTR)start < bytes) dropHeld(at);",
     "- (ULONG_PTR)start < bytes) { heldMutexes[at].Mutex->Header.SignalState = 1; dropHeld(at); }", "!memcmp(&was, gone"),
    ("an old mutex kept where one is made", SCHED, "    WkSchedForgetMutants(mutex, sizeof(*mutex));\n", "", "WkSchedTestHeld() == 3"),
    ("an overwritten mutex written at its owner's end", SCHED, "            dropHeld(at);\n            continue;",
     "            dropHeld(at);\n            mutex->Header.SignalState = 1;\n            continue;", "(what & 1 ? 0 : 0x5a)"),
    ("nothing abandoned at a hosted thread's end", SCHED, "    if (win95()) abandonHeld(thread, 0);\n", "", "heldBefore.Abandoned"),
    ("nothing abandoned at a native thread's end", SCHED, "    if (win95()) abandonHeld(&systemThread, id);\n", "", "heldBefore.Abandoned"),
    ("another thread's mutex counted for its APCs", SCHED, "heldMutexes[i].ApcDisable && heldMutexes[i].Native == native &&\n            heldMutexes[i].Owner == (thread ? thread : &systemThread);",
     "heldMutexes[i].ApcDisable;", "goneStep == 1 && !apcsOff()"),
    ("the room not grown", SCHED, "    if (heldCount < room / 2) return;", "    if (1) return;", "manyMode < 2 ? 64 : 200"),
    ("a mutex written past the room", SCHED, "    if (at == heldRoom) return;", "    if (at == heldRoom) at = 0;", "many[i].Abandoned"),
    ("a semaphore's waiter boosted", SCHED, "    if (adjustment) signalObject(&semaphore->Header, 0);",
     "    if (adjustment) signalObject(&semaphore->Header, hosted95 ? increment : 0);", "thirdRan && thirdRan - at <= 3"),
    ("a freed block's mutexes left", MEM, "            WkSchedForgetMutants(address, header->Bytes);\n", "", "forgets == 1"),
    ("a freed block's length not known", MEM, "    header->Bytes = bytes;\n", "    header->Bytes = 0;\n", "forgottenBytes == 100"),
    ("a guarded block's mutexes left", POOL, "                WkSchedForgetMutants(address, block->Bytes);\n", "", "forgotten / PAGE_SIZE"),
)


def selftest():
    cc = shlex.split(os.environ.get("CC", "cc"))
    with tempfile.TemporaryDirectory(prefix="vmm-mutant-") as temporary:
        for name, file, before, after, diagnostic in CASES:
            text = (SRC / file).read_text(encoding="ascii")
            assert text.count(before) == 1, (name, text.count(before))
            source = Path(temporary) / Path(file).name
            source.write_text(text.replace(before, after), encoding="ascii")
            host, others = TESTS[file]
            target = Path(temporary) / "test"
            subprocess.run([*cc, "-DWK_HOST_TEST", "-Ikernel", "-Iinclude", "-I" + host, "-std=c11", "-O2",
                            str(source), *others, "-o", str(target)], cwd=SRC, check=True, timeout=300)
            # Unbuffered: a copy caught in a check may then fault in the freed page.
            result = subprocess.run(["stdbuf", "-o0", str(target)], capture_output=True, text=True, timeout=120)
            assert result.returncode and any(line.startswith("FAIL") and diagnostic in line for line in result.stdout.splitlines()), \
                (name, result.returncode, result.stdout[-1500:])
    print("vmm_mutant_alter: %d altered copies caught" % len(CASES))


if __name__ == "__main__":
    selftest()
