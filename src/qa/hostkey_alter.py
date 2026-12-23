# hostkey_test.c with one fault planted at a time in hnodekey.h or
# hostctl_nodekey.h (design record 0188, section 6.2). Each altered copy must
# build and fail the check named for it.
# Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
# SPDX-License-Identifier: GPL-2.0-or-later
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
HOST, TOOL = "host/hnodekey.h", "qa/hostctl_nodekey.h"
ALTERATIONS = (
    # (what is wrong, the file, the text there, the faulty text, the check that must fail)
    ("a key for a gone node", HOST, "if (r->Result == WK_HOST_KEY_LIVE) WhNodeKeyText", "WhNodeKeyText", "gone node has no key"),
    ("the strings in a short reply", HOST, "    if (size == sizeof(*r) && s->Found) {", "    if (s->Found) {", "short reply is header only"),
    ("the reply not zeroed", HOST, "bytes[i] = 0;", "(void)bytes;", "every byte zeroed"),
    ("a function PDO taken as a USB device", HOST, "else if (s->UsbFunction) r->Kind = WK_HOST_KEY_FUNCTION;",
     "else if (s->UsbId || s->UsbFunction) r->Kind = WK_HOST_KEY_USB;", "function PDO is FUNCTION"),
    ("any version taken", HOST, "        q->Version != WK_HOST_KEY_VERSION) return 0;", "        0) return 0;", "unknown version refused"),
    ("a header taken for a reply that fits", TOOL, "    if (received != r->Size) return HC_KEY_BAD;\n", "", "header-only fit is invalid"),
    ("a string with no end printed", TOOL, "if (!hcNodeKeyEnds(r->KeyPath, 160) ||", "if (", "unterminated string is invalid"),
    ("other units printed as a question mark", TOOL, "            out += sprintf(out, \"%%%04X\", c);\n",
     "            *out++ = '?';\n", "distinct keys print distinct"),
    ("a hyphen printed as itself", TOOL, "(c == ' ' || c == '-')", "(c == ' ')", "empty and hyphen differ"),
    ("any longer header taken", TOOL, "r->HeaderSize != WK_HOST_KEY_PREFIX_SIZE", "r->HeaderSize < WK_HOST_KEY_PREFIX_SIZE", "header size fixed"),
    ("no second request for a longer reply", TOOL, "#define HC_KEY_ASKS 5", "#define HC_KEY_ASKS 1", "extended reply read"),
    ("the first reply counted", TOOL, "for (printed = 0; r.NextNode", "for (printed = 1; r.NextNode",
     "exactly 4096 nodes, no truncation"),
    ("the first reply held to the order", TOOL, "if (printed && r.NextNode <= node) {",
     "if (r.NextNode <= (printed ? node : WK_HOST_KEY_FIRST)) {", "walk over a tree"),
)


def main():
    files = dict((name, (SRC / name).read_text(encoding="ascii").replace('"../include/', '"%s/' % (SRC / "include").as_posix()))
                 for name in (HOST, TOOL))
    cc = shlex.split(os.environ.get("CC", "cc"))
    with tempfile.TemporaryDirectory(dir=os.environ.get("TEMP", SRC / "build")) as folder:
        folder = Path(folder)
        exe = folder / "test"

        def run(altered):
            paths = {}
            for name, text in altered.items():
                paths[name] = folder / Path(name).name
                paths[name].write_text(text, encoding="ascii")
            subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Werror", "-O2", "-Wno-unused-function",
                                 '-DHNODEKEY="%s"' % paths[HOST].as_posix(), '-DNODEKEY="%s"' % paths[TOOL].as_posix(),
                                 str(SRC / "qa/hostkey_test.c"), "-o", str(exe)], check=True)
            return subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)

        result = run(files)
        if result.returncode:
            print(result.stdout)
            return 1
        missed = 0
        for what, name, old, new, expected in ALTERATIONS:
            assert files[name].count(old) == 1, (what, files[name].count(old))
            result = run(dict(files, **{name: files[name].replace(old, new)}))
            if result.returncode != 1 or "FAIL %s (line" % expected not in result.stdout:
                missed += 1
                print("NOT CAUGHT: %s: exit %d, wanted '%s'\n%s" % (what, result.returncode, expected, result.stdout))
        print("hostkey_alter: %d of %d altered copies caught" % (len(ALTERATIONS) - missed, len(ALTERATIONS)))
        return missed != 0


if __name__ == "__main__":
    sys.exit(main())
