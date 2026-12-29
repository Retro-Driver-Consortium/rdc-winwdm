"""Altered copies of the INF converter's rules for a filter that its device
does not copy and for a kernel driver with a user-mode subsystem
(qa/infconv/infconv_core.c; design record 0111, rules W8 and I8), each of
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
KERNEL = "a kernel driver with a user-mode subsystem has its missing functions listed"
CASES = (
    ("a file no section copies kept", "in->run->os == W95 && !filter_copied(", "0 && !filter_copied(", STAYS),
    ("left out on 98 and Me too", "in->run->os == W95 && !filter_copied(", "!filter_copied(", STAYS),
    ("one device's copy enough for all", "    *differ = copied && absent;\n    return !absent;",
     "    *differ = copied && absent;\n    return copied || !absent;", STAYS),
    ("a device that does not name the list counted", "            !names_addreg(in, hw, s, 0, &named))\n            continue;\n        if (copies",
     "            0)\n            continue;\n        if (copies", STAYS),
    ("devices that differ not told", "note(in->run, 1, differ ? FILTER_DIFFERS : \"W8 filter not registered, the install",
     "note(in->run, 1, 0 ? FILTER_DIFFERS : \"W8 filter not registered, the install", "or that the devices of one list differ"),
    ("a .sys taken for a user-mode image", "p->user && !ends(image->path, \".sys\") &&", "p->user &&", KERNEL),
    ("the kernel's importer taken for one", " && !pe_kernel(p);", ";", KERNEL),
    ("the first module alone looked at", "d += 20, available -= 20) {\n        const char *module", "available = 0) {\n        const char *module", KERNEL),
    ("the HAL not known", "equal(module, \"hal.dll\") || ", "", KERNEL),
    ("NDIS not known", " || equal(module, \"ndis.sys\")", "", KERNEL),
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
