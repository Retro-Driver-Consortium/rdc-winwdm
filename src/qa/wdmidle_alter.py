"""Altered copies of idle detection (kernel/wdmpower.c), each of which
qa/wdmidle_test.c must catch in the check named (design record 0185,
section 1.7).

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

SRC = Path(__file__).resolve().parents[1]
POWER = SRC / "kernel/wdmpower.c"
INCREMENT = "            entry->Seen = WkSvcIncrement(&entry->Count);\n"
SEND = "entry->Requested = (BOOLEAN)NT_SUCCESS(WkSvcRequestPower(entry->Device, entry->State));"
CASES = (
    ("request made after the lock is let go", SEND,
     "WkSvcUnlock(old); " + SEND + " old = WkSvcLock();", ": holding\n"),
    ("refusal read before the lock is taken",
     "    old = WkSvcLock();\n    entry = NULL;\n    if (idleOpen && !WkSvcDeviceRefused(device)) {",
     "    {\n    BOOLEAN refused = WkSvcDeviceRefused(device);\n    old = WkSvcLock();\n    entry = NULL;\n"
     "    if (idleOpen && !refused) {", "!WkPoRegisterDeviceForIdleDetection(A, 1, 1, PowerDeviceD3)"),
    ("late seconds credited", "        WkPoIdleTick();\n        deadline = WkSvcIdleClock() + 1000;",
     "        for (; (LONG)(WkSvcIdleClock() - deadline) >= 0; deadline += 1000) WkPoIdleTick();",
     "idleOf(A)->Seen == 1 && !a.Requests"),
    ("request flag never cleared", "                entry->Seen = value;\n                entry->Requested = FALSE;",
     "                entry->Seen = value;", "a.Requests == 2"),
    ("registration wake taken for a tick", "            WkSvcIdleWait((ULONG)left);\n            continue;",
     "            WkSvcIdleWait((ULONG)left);", "milliseconds == 700 && idleOf(A)->Fresh"),
    ("thread woken before the entry is linked", "    old = WkSvcLock();\n    entry = NULL;\n",
     "    WkSvcIdleWake();\n    old = WkSvcLock();\n    entry = NULL;\n", "wokeCounting"),
    ("a refused request counted as made", SEND,
     "entry->Requested = TRUE; (void)WkSvcRequestPower(entry->Device, entry->State);", "path == 1 ? 11 : 1"),
    ("counted past the time-out", "        if (entry->Seen < entry->Timeout) {\n",
     "        if (entry->Seen < entry->Timeout || !entry->Requested) {\n", "!a.Requests"),
    ("busy looked for before the increment", INCREMENT,
     "            entry->Seen = entry->Count;\n            (void)WkSvcIncrement(&entry->Count);\n            ++entry->Seen;\n",
     "a.Requests == 1 && *cell == 2"),
    ("registration credited its first tick", "            entry->Fresh = FALSE;\n            continue;",
     "            entry->Fresh = FALSE;", "!a.Requests"),
    ("counted in a busy period", "!entry->Timeout || entry->Busy > 0)", "!entry->Timeout)", "!a.Requests && *cell == 1"),
    ("request in a period just begun", " || entry->Requested || entry->Busy > 0 ||", " || entry->Requested ||", "!a.Requests && ((LONG *)cell)"),
    ("request for a counter set back", " || entry->Count != entry->Seen)", ")", "!a.Requests && !*cell && idleOf(A)->Seen == 1"),
    ("busy period lost by a registration", "        entry->Count = entry->Seen = 0;\n", "        entry->Count = entry->Seen = entry->Busy = 0;\n",
     "((LONG *)cell)[WK_IDLE_BUSY] == 1"),
    ("busy count not set", "            entry->Busy = 0;            /* kept over a later registration */\n", "", "[WK_IDLE_BUSY]"),
    ("entry left at the deletion", "    if (entry)\n        *link = entry->Next;\n    WkSvcUnlock(old);\n    if (entry)\n        WkSvcFree(entry);\n}\n\n/* One second",
     "    WkSvcUnlock(old);\n}\n\n/* One second", "!idleDevices && !outstanding"),
)


def selftest():
    original = POWER.read_text(encoding="ascii")
    cc = shlex.split(os.environ.get("CC", "cc"))
    with tempfile.TemporaryDirectory(prefix="wdmidle-") as temporary:
        temporary = Path(temporary)
        target = temporary / "wdmidle_test"
        for name, before, after, diagnostic in CASES:
            assert original.count(before) == 1, name
            text = original.replace(before, after)
            if "refused = " in after:
                text = text.replace("    if (entry) {\n        entry->Enabled", "    }\n    if (entry) {\n        entry->Enabled", 1)
            if name.startswith("thread woken"):
                text = text.replace("        return NULL;\n    WkSvcIdleWake();\n", "        return NULL;\n", 1)
            (temporary / "wdmpower.c").write_text(text, encoding="ascii")
            subprocess.run([*cc, "-DWK_HOST_TEST", "-DWK_HOST", "-DWK_PO_IDLE", "-I", str(temporary), "-Ikernel",
                            "-Iinclude", "-Iqa/vmm_wdm_host", "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2",
                            "-pthread", "qa/wdmidle_test.c", "-o", str(target)], cwd=SRC, check=True, timeout=120)
            result = subprocess.run([str(target)], capture_output=True, text=True, timeout=120)
            assert result.returncode == 1 and diagnostic in result.stdout, (name, result)
    print("wdmidle_alter: %d altered copies caught" % len(CASES))


if __name__ == "__main__":
    selftest()
