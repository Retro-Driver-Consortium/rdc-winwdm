"""Judge a step 12 guest reading, including its terminal or refusal result.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
from pathlib import Path
import re

from wdxp_step10_judge import judge
from wdxp_step12_manifest import PROBES


def terminal(log):
    # The harness records STOP only after observing the final stop and its
    # arguments. WINWDM emits its own line before stopping.
    stops = list(re.finditer(
        r"^WWXPBUG STOP: ([0-9a-fA-F]{8}(?: [0-9a-fA-F]{8}){4})[ \t]*\r?$",
        log, re.MULTILINE,
    ))
    start = re.search(r"\bWWXPBUG: failures=0[ \t]*\r?$", log, re.MULTILINE)
    return (start is not None and len(stops) == 1 and start.end() < stops[0].start() and
            stops[0].group(1).lower() == "e257120c 00000000 00000000 00000000 00000000")


def reading(log, probe, unresolved=None):
    if probe == "WWXPRSN" and unresolved is None:
        return False
    if unresolved is not None and unresolved not in PROBES[probe.lower()]:
        return False
    if not judge(log, probe, unresolved):
        return False
    return probe != "WWXPBUG" or unresolved is not None or terminal(log)


def selftest():
    start = "WWXPBUG: failures=0\r\n"
    stop = "WWXPBUG STOP: E257120C 00000000 00000000 00000000 00000000\r\n"
    assert reading(start + stop, "WWXPBUG")
    assert not reading(start, "WWXPBUG")
    assert not reading(stop + start, "WWXPBUG")
    assert not reading(start + stop + stop, "WWXPBUG")
    assert not reading(start + stop.replace("00000000", "00000001", 1), "WWXPBUG")
    assert reading("WWXPRNG: failures=0\n", "WWXPRNG")
    assert reading("host: unresolved ntoskrnl.exe!RtlAddRange\n", "WWXPRNG", "RtlAddRange")
    missing = "ntoskrnl.exe!KeRegisterBugCheckReasonCallback\n"
    assert reading(missing, "WWXPRSN", "KeRegisterBugCheckReasonCallback")
    assert not reading(missing + "WWXPRSN: failures=0\n", "WWXPRSN", "KeRegisterBugCheckReasonCallback")
    print("wdxp_step12_judge: range marker, terminal arguments and named refusals checked")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("probe", choices=("selftest", *(name.upper() for name in PROBES)))
    parser.add_argument("log", nargs="?", type=Path)
    parser.add_argument("--unresolved")
    args = parser.parse_args()
    if args.probe == "selftest":
        selftest()
    elif not args.log:
        parser.error("a guest log is required")
    elif not reading(args.log.read_text(encoding="ascii", errors="replace"), args.probe, args.unresolved):
        raise SystemExit("step 12 guest reading failed")
