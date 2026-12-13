"""Find a local variable that has the name of a function the same body calls.

MSVC 6 refuses the call (error C2063: not a function); a host compiler with
the DDK stubs does not see the driver at all. The check reads the probe
drivers' sources: a function defined in the file, a local declared with that
name, and a call of the name in the same function body.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import re
import sys

HERE = Path(__file__).resolve().parent
FILES = ("wwx_io95.c",)
DEFINE = re.compile(r"^(?:static\s+)?[\w\s\*]+?\b(\w+)\s*\([^;{]*\)\s*$")


def problems(text):
    lines = text.splitlines()
    names = set()
    for i, line in enumerate(lines[:-1]):
        m = DEFINE.match(line)
        if m and lines[i + 1].strip() == "{" and not line.startswith((" ", "\t", "#")):
            names.add(m.group(1))
    found, body, start = [], None, 0
    for i, line in enumerate(lines):
        if line == "{":
            body, start = [], i
        elif line == "}" and body is not None:
            code = "\n".join(body)
            for name in sorted(names):
                declared = re.search(r"^\s+(?:[A-Za-z_]\w*[\s\*]+)+" + name + r"\s*(?:;|\[|=|,)", code, re.M)
                called = re.search(r"\b" + name + r"\s*\(", code)
                if declared and called:
                    found.append("line %d: local '%s' hides the function it calls" % (start + 1, name))
            body = None
        elif body is not None:
            body.append(line)
    return found


def selftest():
    bad = "static VOID done(VOID)\n{\n}\n\nstatic int f(void)\n{\n    KEVENT done;\n    done();\n    return 0;\n}\n"
    good = bad.replace("KEVENT done;", "KEVENT started;")
    assert problems(bad) and not problems(good)
    failures = []
    for name in FILES:
        failures += ["%s: %s" % (name, p) for p in problems((HERE / name).read_text(encoding="ascii"))]
    if failures:
        print("\n".join(failures))
        return 1
    print("shadow_check: %d files, no local hides a function it calls" % len(FILES))
    return 0


if __name__ == "__main__":
    sys.exit(selftest())
