"""Altered copies of the INF converter's rules for a filter that its device
does not copy, for a kernel driver with a user-mode subsystem and for a
serial driver's settings on NT 3.1 to 4.0
(qa/infconv/infconv_core.c; design record 0111, rules W8, I8 and W30), each of
which the host test must catch in the check named.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

SRC = Path(__file__).resolve().parents[1]
CORE = "qa/infconv/infconv_core.c"
STAYS = "a filter's file that the device does not copy stays out on 95 only"
OWN = "a .HW section that needs itself or none names its own lists only"
KERNEL = "a kernel driver with a user-mode subsystem has its missing functions listed"
CASES = (
    ("a file no section copies kept", "in->run->os == W95 && !filter_copied(", "0 && !filter_copied(", STAYS),
    ("left out on 98 and Me too", "in->run->os == W95 && !filter_copied(", "!filter_copied(", STAYS),
    ("one device's copy enough for all", "    *differ = copied && absent;\n    return !absent;",
     "    *differ = copied && absent;\n    return copied || !absent;", STAYS),
    ("a device that does not name the list counted", "!name_addreg(in, hw, hw, &sections))",
     "(name_addreg(in, hw, hw, &sections), 1))", STAYS),
    ("a .HW section that goes round counted for every list", "    if (from->needs_mark == in->needs_pass)\n        return 1;",
     "    if (from->needs_mark == in->needs_pass)\n        return 0;", OWN),
    ("a service lost where its Needs go round", "    if (!s || s->needs_mark == in->needs_pass)\n        return NULL;",
     "    if (!s || s->needs_mark == in->needs_pass)\n        return s ? \"\" : NULL;", "a service whose Needs go round"),
    ("a service lost beside Needs of none", "    if (!s || s->needs_mark == in->needs_pass)\n        return NULL;",
     "    if (!s || s->needs_mark == in->needs_pass)\n        return s ? NULL : \"\";", "a service beside Needs that no section has"),
    ("a compressed VxD told for each name", "            media->told |= as;\n", "", "and once"),
    ("a driver under another name not told", "int as = sys || ends(dest, \".dll\") ? 1 : in->run", "int as = in->run",
     "a compressed driver under another name is told"),
    ("a net of Needs read without end", "    if (--*sections < 0)\n        return \"\";\n", "", "a wide net of Needs is not read without end"),
    ("devices that differ not told", "note(in->run, 1, differ ? FILE_DIFFERS : \"W8 filter not registered, the install",
     "note(in->run, 1, 0 ? FILE_DIFFERS : \"W8 filter not registered, the install", "or that the devices of one list differ"),
    ("a .sys taken for a user-mode image", "p->user && image->image != 1 && !ends(image->path, \".sys\") &&", "p->user &&", KERNEL),
    ("the kernel's importer taken for one", " && !pe_kernel(p);", ";", KERNEL),
    ("the first module alone looked at", "d += 20, available -= 20) {\n        const char *module", "available = 0) {\n        const char *module", KERNEL),
    ("the HAL not known", "equal(module, \"hal.dll\") || ", "", KERNEL),
    ("NDIS not known", " || equal(module, \"ndis.sys\")", "", KERNEL),
    ("a line that gives no value taken for one", "flags & 0x20 ? given != NULL : ", "",
     "W30 beside a line that gives no value"),
    ("a list past those HOSTCTL reads", "if (l && l->count < 64) {", "if (l && l->count < 65) {",
     "W30 beside a line with as many lists as HOSTCTL reads"),
    ("a value past those lists taken for one", "i < a->count && i < 64;", "i < a->count;", "W30 beside a value that HOSTCTL does not read"),
    ("a string of lists read as one name", "            if (n == l->count)\n                continue;\n            fields", "            if (n)\n                continue;\n            fields", "the lists that a string names are kept"),
    ("an unquoted string read up to its comma", "i = 1; l && i < l->count && b.n", "i = 1; 0 && i < l->count && b.n", "the lists that an unquoted string names are kept"),
    ("a list for another processor taken for one", "matching_section(in, list) ? section(in, list) : NULL;", "section(in, list);", "W30 beside a value in a list for another processor"),
    ("the names of a string left as they were in an edit", "    return name_lists(e) && !e->mem.failed;", "    return !e->mem.failed;", "a long name in a string of lists follows its section"),
    ("a value taken back left standing", "                if (flags & 4)\n                    given = NULL;", "                if (flags & 4)\n                    ;",
     "W30 beside a value that is taken back"),
    ("the setting before a line that takes it back", "            continue;\n        add = l;\n", "            continue;\n        if (add) continue;\n        add = l;\n", "W30 beside a value that is taken back"),
    ("a line that yields taken for the last word", " : !given || !(flags & 2)))", " : 1))", "W30 beside a value that a later line yields to"),
    ("a value that is replaced where it is there not seen", "flags & 0x20 ? given != NULL :", "flags & 0x20 ? 0 :", "W30 not for a printer port of a replaced value"),
    ("every image a kernel driver", "    report.user = p->user &&", "    report.user = 0 &&",
     "a user-mode DLL's unchecked imports are not missing functions"),
)


def selftest():
    cc = shlex.split(os.environ.get("CC", "cc"))
    text = (SRC / CORE).read_text(encoding="ascii")
    with tempfile.TemporaryDirectory(prefix="infconv-") as temporary:
        source, target = Path(temporary) / "infconv_core.c", Path(temporary) / "test"
        for name, before, after, diagnostic in CASES:
            assert text.count(before) == 1, (name, text.count(before))
            source.write_text(text.replace(before, after), encoding="ascii")
            subprocess.run([*cc, "-Iqa/infconv", "-Iqa", "-Iinclude", "-Irt", "-std=c99", "-w", "-O2", str(source),
                            "qa/infconv_test.c", "rt/rtsha256.c", "-o", str(target)], cwd=SRC, check=True, timeout=300)
            result = subprocess.run([str(target)], capture_output=True, text=True, timeout=120)
            assert result.returncode and diagnostic + " (line" in result.stdout + result.stderr, \
                (name, result.returncode, (result.stdout + result.stderr)[-1500:])
    print("infconv_alter: %d altered copies caught" % len(CASES))


if __name__ == "__main__":
    selftest()
