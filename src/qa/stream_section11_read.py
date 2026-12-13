"""Verify STRMTEST's section11 floppy report.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import re
import sys
from collections import Counter
from pathlib import Path


EXPECTED = {
    "WKSTRM": 2,
    "StreamClassCallAtNewPriority": 1,
    "StrMiniPriorityRoutine": 6,
    "SRB_UNKNOWN_STREAM_COMMAND": 4,
    "SRB_UNKNOWN_DEVICE_COMMAND": 4,
    "SRB_GET_DATA_FORMAT": 7,
    "SRB_CHANGE_POWER_STATE": 4,
}

CHECK = re.compile(r"(\S+) (.+) status=[0-9a-fA-F]{8} value=\d+ (PASS|FAIL)")


def passed(report):
    lines = report.splitlines()
    if not lines or lines[-1] != "RESULT PASS (0 failure(s))":
        return False
    counts, seen = Counter(), set()
    for line in lines[:-1]:
        match = CHECK.fullmatch(line)
        if not match:
            # The existing filter discovery prints the selected interface.
            if line.startswith("filter "):
                continue
            return False
        name, check, result = match.groups()
        if result != "PASS" or (name, check) in seen:
            return False
        seen.add((name, check))
        counts[name] += 1
    return counts == EXPECTED


def selftest():
    checks = [
        f"{name} case {i} status=00000000 value=0 PASS"
        for name, count in EXPECTED.items()
        for i in range(count)
    ]
    final = "RESULT PASS (0 failure(s))"
    assert passed("\r\n".join(["filter example", *checks, final, ""]))
    assert not passed(final)
    assert not passed("\n".join(checks))
    assert not passed("\n".join(checks[1:] + [final]))
    assert not passed("\n".join(checks + [checks[0], final]))
    assert not passed("\n".join(checks + ["extra output", final]))
    assert not passed("\n".join(checks + ["RESULT FAIL (1 failure(s))"]))
    for name in EXPECTED:
        failed = [line[:-4] + "FAIL" if line.startswith(name + " ") else line for line in checks]
        assert not passed("\n".join(failed + [final]))
    print("stream_section11_read selftest: PASS")
    return 0


def main(arg):
    if arg == "selftest":
        return selftest()
    try:
        report = Path(arg).read_text(encoding="ascii")
    except (OSError, UnicodeError) as exc:
        print(f"stream_section11_read: {exc}", file=sys.stderr)
        return 1
    print(report, end="")
    return 0 if passed(report) else 1


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit("usage: stream_section11_read.py REPORT | selftest")
    sys.exit(main(sys.argv[1]))
