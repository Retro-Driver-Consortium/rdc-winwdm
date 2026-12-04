"""Judge UUID samples across guest start and clock rollback logs.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
from pathlib import Path
import re

MARKER = re.compile(
    r"WWXPUUI: failures=(\d+) first=([0-9a-f]{8}-[0-9a-f]{4}-1[0-9a-f]{3}-"
    r"[89ab][0-9a-f]{3}-[0-9a-f]{12})(?=\s|$)", re.IGNORECASE,
)


def samples(logs):
    seen = set()
    for log in logs:
        readings = MARKER.findall(log)
        if len(readings) != 1 or readings[0][0] != "0":
            raise ValueError("expected one successful UUID probe per start")
        identifier = readings[0][1].lower()
        if identifier in seen:
            raise ValueError("UUID recurred across starts")
        seen.add(identifier)
    if len(seen) < 3:
        raise ValueError("need original, restart and clock rollback readings")
    return len(seen)


def selftest():
    first = "WWXPUUI: failures=0 first=5d23c140-c886-1df0-8000-089ed1234ace"
    restart = first.replace("c140", "c141")
    rollback = first.replace("-8000-", "-8001-")
    assert samples((first, restart, rollback)) == 3
    for logs, reason in (
        ((first, restart, first), "recurred"),
        ((first, restart, rollback.replace("failures=0", "failures=1")), "successful"),
        ((first, restart, ""), "successful"),
    ):
        try:
            samples(logs)
        except ValueError as error:
            assert reason in str(error)
        else:
            raise AssertionError("altered UUID logs passed")
    print("wdxp_step9_judge: restart collision, failure and missing marker caught")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", nargs="+")
    args = parser.parse_args()
    if args.logs == ["selftest"]:
        selftest()
    else:
        print(f"wdxp_step9_judge: {samples(Path(log).read_text(errors='replace') for log in args.logs)} distinct starts")
