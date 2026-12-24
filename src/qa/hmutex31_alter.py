"""Record 0200's test of a hosted driver's mutex on NT 3.1, on the header itself and on altered copies that it must refuse.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
CC = shlex.split(os.environ.get("CC", "cc"))
ALTERED = (
    ("two held", "    mutantInit(mutex, FALSE);\n", "    KeInitializeMutex(mutex, level);\n"),
    ("two held", "    (void)level;\n    mutantInit(mutex, FALSE);\n", "    KeInitializeMutex(mutex, level ? level : 1);\n"),
    ("two held", "    ((PUSHORT)mutex)[1] = WH_MUTEX31_MARK;\n", ""),
    ("two held", "    previous = mutantRelease(mutex, 1, FALSE, FALSE);\n    mutexLeave();\n",
     "    previous = mutantRelease(mutex, 1, FALSE, FALSE);\n"),
    ("two held", "    if (mutexTaken(status, FALSE, &mark, mark)) mutexEnter();\n", ""),
    ("two held", "    NTSTATUS status = KeWaitForSingleObject(object, reason, mode, alertable, timeout);\n    if (mutexTaken(status, FALSE, &mark, mark)) mutexEnter();\n",
     "    NTSTATUS status;\n    if (mark) mutexEnter();\n    status = KeWaitForSingleObject(object, reason, mode, alertable, timeout);\n"
     "    if (mark && !mutexTaken(status, FALSE, &mark, mark)) mutexLeave();\n"),
    ("order", "mutantRelease(mutex, 1, FALSE, FALSE);\n    mutexLeave();", "(mutexLeave(), mutantRelease(mutex, 1, FALSE, FALSE));"),
    ("order", "    if (wait && mutexWaitIrql) {\n", "    if (0) {\n"),
    ("order", "    if (wait && mutexWaitIrql) {\n", "    if (wait) {\n"),
    ("order", "            mutexLeave();\n            previous = mutantRelease(mutex, 1, FALSE, TRUE);\n",
     "            previous = mutantRelease(mutex, 1, FALSE, TRUE);\n            mutexLeave();\n"),
    ("order", "            KeRaiseIrql(DISPATCH_LEVEL, &irql);\n            mutexLeave();\n",
     "            mutexLeave();\n            KeRaiseIrql(DISPATCH_LEVEL, &irql);\n"),
    ("order", "            thread[mutexWaitIrql] = irql;\n", ""),
    ("raise", "        if (((const ULONG *)mutex)[6] == (ULONG)(ULONG_PTR)thread) {\n", "        {\n"),
    ("place", "        if (found || at < 0x100", "        if (at < 0x100"),
    ("place", " || code[i + 10] != 0xeb)", ")"),
    ("place", "code[i + 5] != (0x80 | thread)", "(code[i + 5] & 0xf8) != 0x80"),
    ("recursion", "    if (mutexTaken(status, FALSE, &mark, mark)) mutexEnter();\n", "    if (mark) mutexEnter();\n"),
    ("not taken", "    if (index >= WH_MUTEX31_OBJECTS) return 0;\n", "    if (index == STATUS_TIMEOUT) return 0;\n"),
    ("other objects", "header[0] == WH_MUTEX31_TYPE && header[1] == WH_MUTEX31_MARK", "header[0] == WH_MUTEX31_TYPE"),
    ("other objects", "    if (!mutexOurs(mutex)) return KeReleaseMutex(mutex, wait);\n", ""),
    ("abandoned", "    if (index >= 0x80 && index < 0x80 + WH_MUTEX31_OBJECTS) index -= 0x80;\n", ""),
    ("other objects", "    return all ? marked : (marks[index / 32] >> (index % 32)) & 1;", "    return all ? marked : 1;"),
    ("any", "    for (i = mutexTaken(status, (BOOLEAN)(type == WaitAll), marks, marked); i; --i) mutexEnter();\n",
     "    i = mutexTaken(status, (BOOLEAN)(type == WaitAll), marks, marked);\n"
     "    if (i && type != WaitAll) i = mutexOurs(objects[(ULONG)status & 0x3f]);\n    for (; i; --i) mutexEnter();\n"),
    ("abandoned", "    return all ? marked : (marks", "    return (marks"),
    ("index", "(marks[index / 32] >> (index % 32)) & 1", "(marks[0] >> (index % 32)) & 1"),
    ("index", "    if (count <= WH_MUTEX31_OBJECTS) {", "    if (count < WH_MUTEX31_OBJECTS) {"),
)


def test(folder, text, strict=()):
    (folder / "hmutex31_under_test.h").write_text(text, encoding="ascii")
    image = folder / "probe"
    subprocess.run([*CC, "-std=gnu11", *strict, "-fno-strict-aliasing", "-O2", "-I", str(folder),
                    str(SRC / "qa/hmutex31_test.c"), "-o", str(image)], check=True, timeout=300)
    return subprocess.run([str(image)], capture_output=True, text=True, timeout=60)


def main():
    text = (SRC / "host/hmutex31.h").read_text(encoding="ascii")
    with tempfile.TemporaryDirectory() as temp:
        folder = Path(temp)
        got = test(folder, text, ("-Wall", "-Wextra", "-Werror", "-Wno-clobbered"))
        print(got.stdout, end="")
        if got.returncode:
            raise SystemExit("hmutex31_alter: the header itself fails")
        for case, old, new in ALTERED:
            if text.count(old) != 1:
                raise SystemExit("hmutex31_alter: not one place for %s: %s" % (case, old))
            got = test(folder, text.replace(old, new))
            if got.returncode != 1 or not got.stdout.startswith("FAIL %s: " % case):
                raise SystemExit("hmutex31_alter: %s: exit %d %s\n%s" % (case, got.returncode, got.stdout, new))
    print("hmutex31_alter: %d altered copies failed their checks" % len(ALTERED))


if __name__ == "__main__":
    sys.exit(main())
