# Exercise hbus.c's removal paths with the native C compiler.
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile


SRC = Path(__file__).resolve().parents[1]
ORDER = (
    "WhNodeFromDevice", "targetOf", "tellGone", "opFirstChild", "opNextSibling",
    "opParent", "treeOps", "hasStack", "setRemoveComplete", "finalRemove", "buildStack",
    "removeOne", "forget", "openHandles", "subtreeOpen", "surpriseAll", "removeAll",
    "finishBelow", "holdBelow", "removeBelow", "depart",
)
GUARD = "    if (n->RemoveComplete) return STATUS_SUCCESS;\n"
MARK = "    n->RemoveComplete = (BOOLEAN)(completed &&\n"
ALTERATIONS = (
    ("repeat REMOVE", GUARD, "", "!pdo->Deleted"),
    ("accept an incomplete REMOVE", MARK, MARK.replace("completed", "1"),
     "requests == 2 && n.Forgotten"),
)


def extract(source):
    chunks = []
    for name in ORDER:
        if name == "treeOps":
            pattern = r"^static const WH_TREE_OPS treeOps = [^\n]*;"
        else:
            pattern = (r"^[^\n]*\b" + name +
                       r"\([^;{}]*?\)(?: \{[^\n]*\}|\n\{.*?^\})")
        chunks.append(re.search(pattern, source, re.M | re.S)[0])
    return "\n\n".join(chunks) + "\n"


def main():
    code = extract((SRC / "host/hbus.c").read_text(encoding="ascii"))
    build = SRC / "build"
    build.mkdir(exist_ok=True)
    cc = shlex.split(os.environ.get("CC", "cc"))
    with tempfile.TemporaryDirectory(dir=build) as path:
        path = Path(path)
        header = path / "hbus_remove_under_test.h"
        exe = path / ("hbus_remove_test.exe" if os.name == "nt" else "hbus_remove_test")

        def run(source):
            header.write_text(source, encoding="ascii")
            subprocess.run(cc + ["-std=c89", "-Wall", "-Wextra", "-Werror",
                                 "-Wdeclaration-after-statement", "-O2",
                                 "-I", str(path), str(SRC / "qa/hbus_remove_test.c"),
                                 str(SRC / "host/htree.c"), "-o", str(exe)], check=True)
            return subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)

        result = run(code)
        if result.returncode:
            sys.exit(result.stdout or result.stderr)
        print(result.stdout, end="")
        for name, old, new, diagnostic in ALTERATIONS:
            if code.count(old) != 1:
                sys.exit("alteration must match once: " + name)
            result = run(code.replace(old, new, 1))
            if (result.returncode != 1 or not result.stdout.startswith("line ") or
                    diagnostic not in result.stdout):
                sys.exit("altered copy survived: " + name)
        print(f"hbus_remove_test: {len(ALTERATIONS)} altered copies caught")


if __name__ == "__main__":
    main()
