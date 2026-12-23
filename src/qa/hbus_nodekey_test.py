# WDMHOST's node key request (design record 0188, section 5.2):
# hbus_nodekey_test.c over the functions of hbus.c and hnodekey.h, then the
# same with one fault planted at a time. Each altered copy must build and
# fail the check named for it.
# Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
# SPDX-License-Identifier: GPL-2.0-or-later
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
NAMES = ("nodeByNumber", "WhNodeCreate", "inventoryWait", "WhNodeKeyQuery")
BUS, KEY = "hbus_nodekey_under_test.h", "hnodekey.h"
ALTERATIONS = (
    # (what is wrong, the file, the text there, the faulty text, the check that must fail)
    ("the input read after the output is zeroed", BUS,
     "    if (!WhNodeKeyInput(buffer, inputLength, &node)) return STATUS_INVALID_PARAMETER;\n",
     "    if (!WhNodeKeyInput(buffer, inputLength, &node)) return STATUS_INVALID_PARAMETER;\n"
     "    WhZero(buffer, capacity < 872 ? 40 : 872);\n    node = ((WK_HOST_KEY_QUERY *)buffer)->Node + 1;\n", "aliased input survives"),
    ("any version taken", KEY, "        q->Version != WK_HOST_KEY_VERSION) return 0;", "        0) return 0;", "unknown version refused"),
    ("the snapshot not freed at a timeout", BUS, "    if (status != STATUS_SUCCESS) {\n        WhFree(s);\n",
     "    if (status != STATUS_SUCCESS) {\n", "pool count back to zero"),
    ("a second lookup under treeLock", BUS, "        for (n = allNodes; n; n = n->NextAll) {\n            if ((n->Number",
     "        if (nodeByNumber(node)) s->Found = TRUE;\n        for (n = allNodes; n; n = n->NextAll) {\n            if ((n->Number",
     "treeLock taken once"),
    ("the next number taken as one more", BUS, "&& n->Number < s->NextNode) s->NextNode = n->Number;",
     "&& n->Number < s->NextNode) s->NextNode = node + 1;", "walk skips gaps"),
    ("a function PDO taken as a USB device", KEY, "else if (s->UsbFunction) r->Kind = WK_HOST_KEY_FUNCTION;",
     "else if (s->UsbId || s->UsbFunction) r->Kind = WK_HOST_KEY_USB;", "function PDO is FUNCTION"),
    ("the walk's number given to a node", KEY, "return next < 0xffffffffUL;", "(void)next; return 1;", "the walk's number is never given"),
    ("a key read past its empty first character", BUS, "if (*(volatile WCHAR *)n->KeyPath) WhWcsCopy((PWSTR)s->KeyPath, n->KeyPath, 160);",
     "WhWcsCopy((PWSTR)s->KeyPath + 1, n->KeyPath + 1, 159); s->KeyPath[0] = '?';", "no key until its first character"),
    ("treeLock taken before the PnP lock", BUS, "    status = inventoryWait();\n    if",
     "    KeAcquireSpinLock(&treeLock, &old);\n    KeReleaseSpinLock(&treeLock, old);\n    status = inventoryWait();\n    if",
     "treeLock taken once"),
)


def main():
    source = (SRC / "host/hbus.c").read_text(encoding="ascii")
    functions = []
    for name in NAMES:
        functions.append(re.search(r"^[^\n]*\b" + name + r"\([^;{}]*?\)\n\{.*?^\}", source, re.M | re.S)[0])
    files = {
        BUS: "\n\n".join(functions) + "\n",
        KEY: (SRC / "host/hnodekey.h").read_text(encoding="ascii").replace("../include/", (SRC / "include").as_posix() + "/"),
    }
    # The list is in the order of the numbers: WhNodeCreate takes the number
    # and links the node at the end in one hold of the lock.
    create = functions[1]
    held = create[create.index("KeAcquireSpinLock("):create.rindex("KeReleaseSpinLock(")]
    assert "n->Number = nextNumber++;" in held and "if (lastNode) lastNode->NextAll = n; else allNodes = n;" in held
    cc = shlex.split(os.environ.get("CC", "cc"))
    with tempfile.TemporaryDirectory(dir=os.environ.get("TEMP", SRC / "build")) as folder:
        folder = Path(folder)
        exe = folder / "test"

        def run(altered):
            for name, text in altered.items():
                (folder / name).write_text(text, encoding="ascii")
            subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Werror", "-O2", "-Wno-unused-function", "-I", str(folder),
                                 '-DHNODEKEY="%s"' % (folder / KEY).as_posix(),
                                 str(SRC / "qa/hbus_nodekey_test.c"), "-o", str(exe)], check=True)
            return subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)

        result = run(files)
        print(result.stdout, end="")
        if result.returncode:
            return 1
        missed = 0
        for what, name, old, new, expected in ALTERATIONS:
            assert files[name].count(old) == 1, (what, files[name].count(old))
            result = run(dict(files, **{name: files[name].replace(old, new)}))
            if result.returncode != 1 or "FAIL %s (line" % expected not in result.stdout:
                missed += 1
                print("NOT CAUGHT: %s: exit %d, wanted '%s'\n%s" % (what, result.returncode, expected, result.stdout))
        print("hbus_nodekey_test: %d of %d altered copies caught" % (len(ALTERATIONS) - missed, len(ALTERATIONS)))
        return missed != 0


if __name__ == "__main__":
    sys.exit(main())
