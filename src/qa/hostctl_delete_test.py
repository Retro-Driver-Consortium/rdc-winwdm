# The deletion of a recorded file (hostctl_record_win.h, recDeleteDisk):
# hostctl_delete_test.c over the function itself, then the same with one fault
# planted at a time.
# Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
# SPDX-License-Identifier: GPL-2.0-or-later
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
DISPOSE = "        else if (set(file, status, &gone, sizeof(gone), 13) >= 0) result = 1;"
ALTERATIONS = (
    ("the attributes changed for the deletion", DISPOSE, "        else if (SetFileAttributes(path, FILE_ATTRIBUTE_NORMAL) && set(file, status, &gone, sizeof(gone), 13) >= 0) result = 1;", "attributes stay"),
    ("another content deleted", "        if (strcmp(now, hash)) result = 0;", "        if (0) result = 0;", "another content stays"),
)


def run(folder, code):
    (folder / "hostctl_delete_under_test.h").write_text(code, encoding="ascii")
    subprocess.run(shlex.split(os.environ.get("CC", "cc")) + ["-std=c11", "-Wall", "-Wextra", "-Werror", "-O1", "-Wno-unused-function", "-Wno-unused-parameter",
                   "-I", str(folder), str(SRC / "qa/hostctl_delete_test.c"), "-o", str(folder / "test")], check=True)
    return subprocess.run([str(folder / "test")], capture_output=True, text=True, timeout=60)


def main():
    source = (SRC / "qa/hostctl_record_win.h").read_text(encoding="ascii")
    at = source.index("static int recDeleteDisk(")
    code = source[at:source.index("static int recNamesDisk(", at)]
    with tempfile.TemporaryDirectory() as name:
        folder = Path(name)
        done = run(folder, code)
        print(done.stdout.strip())
        if done.returncode:
            return 1
        caught = 0
        for what, old, new, told in ALTERATIONS:
            assert code.count(old) == 1, (what, code.count(old))
            done = run(folder, code.replace(old, new))
            if done.returncode and told in done.stdout:
                caught += 1
            else:
                print("not caught:", what)
        print("hostctl_delete_test: %d of %d altered copies caught" % (caught, len(ALTERATIONS)))
        return caught != len(ALTERATIONS)


if __name__ == "__main__":
    sys.exit(main())
