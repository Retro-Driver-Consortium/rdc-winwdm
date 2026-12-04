"""Judge one XP step 10 probe reading.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
from pathlib import Path
import re

from wdxp_step10_manifest import PROBES

MARKERS = tuple(probe.upper() for probe in sorted(PROBES))


def judge(log, probe, unresolved=None):
    markers = re.findall(rf"\b{probe}: failures=(\d+)[ \t]*\r?$", log, re.MULTILINE)
    if unresolved is None:
        return markers == ["0"]
    name = re.escape(unresolved)
    diagnostic = rf"(?:\b(?:unresolved|missing)\b[^\r\n]*\b{name}\b|^\s*ntoskrnl\.exe!{name}[ \t]*\r?$)"
    return not markers and bool(re.search(diagnostic, log, re.IGNORECASE | re.MULTILINE))


def selftest():
    assert judge("prefix WWXPSEC: failures=0\r\n", "WWXPSEC")
    for log in ("", "WWXPSEC: failures=1\n", "WWXPSEC: failures=0\nWWXPSEC: failures=0\n"):
        assert not judge(log, "WWXPSEC")
    missing = "host: unresolved ntoskrnl.exe!MmUserProbeAddress\n"
    assert judge(missing, "WWXPADR", "MmUserProbeAddress")
    assert judge("ntoskrnl.exe!MmUserProbeAddress\r\n", "WWXPADR", "MmUserProbeAddress")
    assert not judge(missing + "WWXPADR: failures=0\n", "WWXPADR", "MmUserProbeAddress")
    assert not judge(missing, "WWXPADR", "MmSystemRangeStart")
    print("wdxp_step10_judge: success, failure, duplicate and named refusal cases passed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("probe", choices=("selftest", *MARKERS))
    parser.add_argument("log", nargs="?", type=Path)
    parser.add_argument("--unresolved")
    args = parser.parse_args()
    if args.probe == "selftest":
        selftest()
    elif not args.log:
        parser.error("a guest log is required")
    elif not judge(args.log.read_text(encoding="ascii", errors="replace"), args.probe, args.unresolved):
        raise SystemExit("step 10 guest reading failed")
