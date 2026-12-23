# The host's replay of the INF settings with their no-clobber markers (design
# record 0188, section 3.3): hpnp_addreg_test.c over the functions of hpnp.c,
# then the same with one fault planted at a time. Each altered copy must
# build and fail the check named for it.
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
REFUSE_PATH = ("    if (8 + WhWcsLen(driver->Service) + 8 + WhWcsLen(id) + (part ? 1 + WhWcsLen(part) : 0) >= 260)\n"
               "        return STATUS_NAME_TOO_LONG;\n")
REFUSE_PART = ("        if (*path && *path != L'\\\\') {     /* never a shorter name's key */\n"
               "            if (current != root) ZwClose(current);\n"
               "            return STATUS_NAME_TOO_LONG;\n        }\n")
PROBE = "    NTSTATUS status = ZwQueryValueKey(key, name, KeyValueBasicInformation, buffer, sizeof(buffer), &got);\n"
ALTERATIONS = (
    # (what is wrong, the text there, the faulty text, the check that must fail)
    ("no marker key passed", "copyTree(source, target, 0, FALSE, keep, kept);", "copyTree(source, target, 0, FALSE, NULL, kept);",
     "marked present value kept"),
    ("any status of the target taken as missing", "!WhAddRegKeep(marker, addRegProbe(to, name, kept))",
     "!NT_SUCCESS(addRegProbe(to, name, kept))", "reading failure keeps value"),
    ("the marker subkey not passed down", "status = copyTree(a, b, depth + 1, level600, marked, kept);",
     "status = copyTree(a, b, depth + 1, level600, NULL, kept);", "marked subkey value kept"),
    ("a missing marked value skipped", "!WhAddRegKeep(marker, addRegProbe(to, name, kept))", "!to", "marked missing value seeded"),
    ("a marker key that cannot be opened taken as none",
     "    if (status == STATUS_OBJECT_NAME_NOT_FOUND || status == STATUS_OBJECT_PATH_NOT_FOUND) return NULL;\n",
     "    if (!NT_SUCCESS(status)) return NULL;\n", "marker access error copies only missing"),
    ("a marker that cannot be read taken as none", "if (WhAddRegMissing(marker) ||", "if (!NT_SUCCESS(marker) ||",
     "deleted marker handle keeps value"),
    ("a long path cut", REFUSE_PATH, "", "long path refused"),
    ("a long component cut", REFUSE_PART, "", "long component refused"),
    ("the kept values not counted", "    ++kept->Kept;\n", "", "the kept values are counted"),
    ("a failed reading not told", PROBE, PROBE + "    if (!NT_SUCCESS(status)) return status;\n", "reading failure keeps value"),
)


def between(source, start, end):
    at = source.index(start)
    return source[at:source.index(end, at)]


def extract(source):
    defines = re.findall(r"^#define WH_(?:ADDREG|COPY_BUFFER_MAX)\w* [^\n]*$", source, re.M)
    return ("\n".join(defines) + "\n" + between(source, "static NTSTATUS growCopyBuffer(", "/* Share the buffer across the walk") +
            between(source, "static unsigned short foldInterfaceValueChar(", "/* PCI routing and identifiers belong"))


def main():
    code = extract((SRC / "host/hpnp.c").read_text(encoding="ascii"))
    cc = shlex.split(os.environ.get("CC", "cc"))
    with tempfile.TemporaryDirectory(dir=os.environ.get("TEMP", SRC / "build")) as folder:
        folder = Path(folder)
        exe = folder / "test"

        def run(text):
            (folder / "hpnp_addreg_under_test.h").write_text(text, encoding="ascii")
            subprocess.run(cc + ["-std=c11", "-fshort-wchar", "-Wall", "-Wextra", "-Werror", "-O2", "-I", str(folder),
                                 '-DHPURE="%s"' % (SRC / "host/hpure.h").as_posix(),
                                 '-DH600PURE="%s"' % (SRC / "host/h600pure.h").as_posix(),
                                 str(SRC / "qa/hpnp_addreg_test.c"), "-o", str(exe)], check=True)
            return subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)

        result = run(code)
        print(result.stdout, end="")
        if result.returncode:
            return 1
        missed = 0
        for what, old, new, expected in ALTERATIONS:
            assert code.count(old) == 1, (what, code.count(old))
            result = run(code.replace(old, new))
            if result.returncode != 1 or "FAIL %s (line" % expected not in result.stdout:
                missed += 1
                print("NOT CAUGHT: %s: exit %d, wanted '%s'\n%s" % (what, result.returncode, expected, result.stdout))
        print("hpnp_addreg_test: %d of %d altered copies caught" % (len(ALTERATIONS) - missed, len(ALTERATIONS)))
        return missed != 0


if __name__ == "__main__":
    sys.exit(main())
