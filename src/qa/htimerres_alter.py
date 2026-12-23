"""Altered copies of record 0183's timer code: each must build and then
fail the named check of qa/htimerres_test.c or qa/hnpxtimer_text.py.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
import hnpxtimer_text  # noqa: E402

SRC = Path(__file__).resolve().parents[1]
CC = shlex.split(os.environ.get("CC", "cc"))
FLAGS = ["-std=c11", "-Wall", "-Wextra", "-Werror", "-O2"]

CASES = (
    ("a release at a count of zero lowers the count", "        if (s->Count) --s->Count;", "        --s->Count;",
     "a release retries the pending release"),
    ("a higher request raises the clock", "            } else if (desired < s->Sent) {",
     "            } else if (desired != s->Sent) {", "a coarser set is counted without a call"),
    ("Sent compared with the kernel's answer", "            } else if (desired < s->Sent) {",
     "            } else if (desired < s->Current) {", "a lower request is sent"),
    ("no release at shutdown",
     "    status = ops->Set(ops->Context, s->Maximum, 0, &actual);\n    if (whTimerReleased(status)) s->Held = 0;",
     "    (void)ops;\n    actual = 0;\n    status = (long)actual;\n    s->Held = 0;",
     "the release at shutdown reaches the kernel"),
    ("Held left set after the release at shutdown", "    if (whTimerReleased(status)) s->Held = 0;\n    return s->Held ? status : 0;",
     "    return whTimerReleased(status) ? 0 : status;", "release at shutdown"),
    ("a failed shutdown release not answered", "    return s->Held ? status : 0;", "    return 0;",
     "a failed release at shutdown is answered"),
    ("the checksum not compared", "    return (sum ^ 0xfffffffful) == code->Sum;", "    return sum != 0;",
     "a byte changed in the set routine"),
    ("the query's checksum not compared", " || !whTimerCode(image, &row->Query)) return 3;", ") return 3;",
     "a byte changed in the query routine"),
    ("the code's section not judged", " || !image->Executable(image->Context, code->Rva, code->Length)) return 0;", ") return 0;",
     "the set routine past its section"),
    ("the code judged by its first byte's section", "image->Executable(image->Context, code->Rva, code->Length)",
     "image->Executable(image->Context, code->Rva, 1)", "the query routine past its section"),
    ("the service table not judged for the set", "        whTimerEntry(image, row, row->SetN) != image->Base + row->Set.Rva ||\n", "",
     "a table entry that is not the row's routine"),
    ("the image's base not judged", "    if (!row || image->Base != WH_TIMERRES_BASE) return 1;", "    if (!row) return 1;",
     "an image at another base"),
    ("the mutex's slots not judged", "    for (i = 0; i < 3; ++i) {\n        p = image", "    for (i = 0; i < 1; ++i) {\n        p = image",
     "wrong slot of the mutex taken"),
    ("a second release after the shutdown's", "        if (!s->Count && s->Held) {", "        if (!s->Count) {",
     "no second release after the shutdown's"),
    ("Held set before the kernel's success", "            if (!s->Held) {\n                if (ops->Set",
     "            if (!s->Held) {\n                s->Held = 1;\n                if (ops->Set", "a failed set changes nothing"),
    ("a row taken without the import-slot check", "        if (!p || whTimerWord(p) != image->Routines[i]) return 3;", "        if (!p) return 3;",
     "wrong slot of the HAL"),
    ("the descriptor limit not checked", "image->Descriptor[2] != row->Limit ||", "",
     "wrong descriptor limit"),
)

TEXT_CASES = (
    ("the work run inline", "host/hnpxtimer.c", "    if (!NT_SUCCESS(WhRunOnNewThread(timerWork, &call))) {",
     "    if (!NT_SUCCESS(timerWork(&call))) {", "the work always on a new System thread"),
    ("the call made in the caller's process", "host/hnpxtimer.c",
     "    return KeGetCurrentIrql() == PASSIVE_LEVEL && IoGetCurrentProcess() == PsInitialSystemProcess;",
     "    return KeGetCurrentIrql() == PASSIVE_LEVEL;", "the call made in the System process"),
    ("published without the factory", "host/hnpxtimer.c", "    if (!step && !systemReady) step = 6;\n", "",
     "published only with the System call machinery"),
    ("the shared answer before the host's", "host/hexport.c",
     "        if ((p = WhNpxTimerLookup(name))) return p;\n", "",
     "the kernel's own export first, the host's before the shared answer"),
    ("no shutdown step", "host/hmain.c", "            if (KeGetCurrentIrql() <= APC_LEVEL) WhTimerResShutdown();\n", "",
     "the timer's shutdown step before either shutdown path"),
    ("checks after hosted drivers start", "host/hmain.c", "    WhTimerResInit(systemReady);\n", "",
     "the timer checks after the factory, before any hosted driver"),
)


def selftest():
    original = (SRC / "host" / "htimerres.h").read_text(encoding="ascii")
    with tempfile.TemporaryDirectory() as temp:
        folder = Path(temp)
        image = folder / "htimerres_test"
        for name, old, new, expect in ((None, None, None, None),) + CASES:
            text = original
            if old is not None:
                assert original.count(old) == 1, (name, original.count(old))
                text = original.replace(old, new)
            (folder / "htimerres.h").write_text(text, encoding="ascii")
            subprocess.run([*CC, *FLAGS, "-I" + str(folder), str(SRC / "qa" / "htimerres_test.c"), "-o", str(image)],
                           check=True)
            run = subprocess.run([str(image)], capture_output=True, text=True, timeout=60)
            if name is None:
                assert run.returncode == 0, run.stdout
                continue
            assert run.returncode and ("FAIL " + expect) in run.stdout, (name, run.stdout[:3000])
    base = hnpxtimer_text.read()
    for name, path, old, new, expect in TEXT_CASES:
        texts = dict(base)
        assert texts[path].count(old) == 1, name
        texts[path] = texts[path].replace(old, new)
        try:
            hnpxtimer_text.check(texts)
        except AssertionError as error:
            assert str(error) == expect, (name, str(error))
        else:
            raise SystemExit("htimerres_alter: not caught: " + name)
    print(f"htimerres_alter: {len(CASES) + len(TEXT_CASES)} altered copies caught")


if __name__ == "__main__":
    selftest()
