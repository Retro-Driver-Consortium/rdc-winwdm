"""Verify the KS object-rule guest reading of WKKSK1.SYS under the driver host.

The fixture's checks are in the host log (HOSTCTL log, HOST.TXT), one line
each; AVSTEST.EXE's capture with a second pin instance is in AVSTEST.TXT.
The verdict ends with RESULT PASS (0 failure(s)) or RESULT FAIL (n failure(s)).

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import re
import sys
from pathlib import Path


FRAMES = 4
EXPECTED = (
    "KsAddItemToObjectBag same item twice",
    "KsRemoveItemFromObjectBag first of two references keeps the item",
    "KsRemoveItemFromObjectBag last reference frees the item",
    "KsMergeAutomationTables both NULL succeeds unchanged",
    "KsMergeAutomationTables two tables into a bag",
    "KsMergeAutomationTables bagged result with a third table",
    "KsMergeAutomationTables removes the bagged input after merging",
    "KsMergeAutomationTables merged sets keep their GUIDs",
    "KsAcquireDevice nonrecursive",
    "KsReleaseDevice leaves the device control free",
    "KsFilterGetChildPinCount excludes a pin still being created",
    "KsFilterGetFirstChildPin skips a pin still being created",
    "KsFilterGetChildPinCount counts only the instantiated pin",
    "KsPinGetNextSiblingPin skips a pin still being created",
    "KsStreamPointerGetIrp NULL for an unlocked stream pointer",
    "KsStreamPointerGetIrp after KsStreamPointerLock",
    "KsStreamPointerSetStatusCode accepted on a live frame",
    "KsStreamPointerGetIrp locked leading edge",
    "KsStreamPointerClone 64 KiB caller context",
    "KsStreamPointerClone 200 clones of one frame",
    "PostStart runs before the pending Start IRP is completed",
    "KsCompletePendingRequest completes the pending Start IRP",
    "KsCreateFilterFactory three extra factories",
    "KsFreeObjectCreateItemsByContext frees the factory whose context matches",
    "KsFreeObjectCreateItemsByContext nothing left STATUS_OBJECT_NAME_NOT_FOUND",
    "KsFreeObjectCreateItemsByContext unmatched context STATUS_OBJECT_NAME_NOT_FOUND",
    "KsFreeObjectCreateItemsByContext frees the other two",
    "KsPinAttemptProcessing during a pending pass runs the pass again in the same loop",
    "KsPinAttemptProcessing during a second pending pass runs it again too",
)
# Required only when the host log shows the host sent the query (the
# reading's unload sends QueryRemove; a restart would send QueryStop).
QUERIES = {
    "query remove": (
        "QueryRemove reaches the minidriver with Information 0",
        "Remove comes after the pending QueryRemove was completed",
    ),
    "query stop": (
        "QueryStop reaches the minidriver with Information 0",
    ),
}
OPTIONAL = tuple(name for names in QUERIES.values() for name in names)
MARKS = ("WKKSK1: device checks done", "WKKSK1: stream checks done", "WKKSK1: processing checks done")
CLIENT = ("PASS second pin instance opened and closed", f"AVSTEST: PASS {FRAMES} of {FRAMES} frames")
CHECK = re.compile(r"WKKSK1: (.+): status=([0-9a-fA-F]{8}) value=(\d+) (PASS|FAIL)")


def verdict(host, client):
    """Returns the report lines and the number of failures."""
    seen, lines, failures = {}, [], 0
    for line in host.splitlines():
        match = CHECK.fullmatch(line.strip())
        if not match:
            continue
        name, result = match.group(1), match.group(4)
        lines.append(line.strip())
        if name not in EXPECTED and name not in OPTIONAL:
            lines.append(f"unexpected check {name} FAIL")
            failures += 1
        elif result != "PASS":
            failures += 1
        seen[name] = seen.get(name, True) and result == "PASS"
    required = list(EXPECTED)
    for marker, names in QUERIES.items():
        if f"{marker} ->" in host:
            required.extend(names)
            # the host saw the pending query succeed, after the completion
            done = f"WKKSK1: Query{marker.split()[1].capitalize()} completed with KsCompletePendingRequest"
            at = host.find(done)
            answer = host.find(f"{marker} -> 0\n" if "\r" not in host else f"{marker} -> 0\r\n")
            if at < 0 or answer < 0 or answer < at:
                lines.append(f"{marker}: pending completion then success not seen FAIL")
                failures += 1
    for name in required:
        if name not in seen:
            lines.append(f"{name}: missing FAIL")
            failures += 1
    for mark in MARKS:
        if mark not in host:
            lines.append(f"{mark}: missing FAIL")
            failures += 1
    client_lines = [line.strip() for line in client.splitlines()]
    for mark in CLIENT:
        ok = mark in client_lines
        lines.append(f"AVSTEST {mark}: {'PASS' if ok else 'missing FAIL'}")
        failures += not ok
    lines.append(f"RESULT {'PASS' if not failures else 'FAIL'} ({failures} failure(s))")
    return lines, failures


def selftest():
    good = "\r\n".join(
        ["host: loading wkksk1"] +
        [f"WKKSK1: {name}: status=00000000 value=0 PASS" for name in EXPECTED] +
        list(MARKS) + [""])
    client = "\r\n".join(["filter x", *CLIENT, ""])
    lines, failures = verdict(good, client)
    assert failures == 0 and lines[-1] == "RESULT PASS (0 failure(s))", lines
    assert verdict(good, "")[1] == 2
    assert verdict(good.replace(" value=0 PASS", " value=0 FAIL", 1), client)[1] == 1
    assert verdict(good.replace(MARKS[1], ""), client)[1] == 1
    missing = good.replace(f"WKKSK1: {EXPECTED[5]}: status=00000000 value=0 PASS", "")
    assert verdict(missing, client)[1] == 1
    twice = good + f"WKKSK1: {EXPECTED[0]}: status=c0000001 value=0 FAIL\r\n"
    assert verdict(twice, client)[1] == 1
    assert verdict(good + "WKKSK1: other: status=00000000 value=0 PASS\r\n", client)[1] == 1
    removal = good + "host: node 2 query remove -> 0\r\n"
    assert verdict(removal, client)[1] == 3
    removal = good + "WKKSK1: QueryRemove completed with KsCompletePendingRequest\r\n" + \
        "host: node 2 query remove -> 0\r\n"
    assert verdict(removal, client)[1] == 2
    assert verdict(removal.replace("remove -> 0", "remove -> c0000001"), client)[1] == 3
    removal += "".join(f"WKKSK1: {name}: status=00000000 value=0 PASS\r\n" for name in QUERIES["query remove"])
    assert verdict(removal, client)[1] == 0
    print("avstream_k1_read selftest: PASS")
    return 0


def main(argv):
    if argv == ["selftest"]:
        return selftest()
    if len(argv) != 1:
        print("usage: avstream_k1_read.py FLOPPY_DIR | selftest", file=sys.stderr)
        return 2
    folder = Path(argv[0])
    try:
        host = (folder / "HOST.TXT").read_text(encoding="ascii", errors="replace")
        client = (folder / "AVSTEST.TXT").read_text(encoding="ascii", errors="replace")
    except OSError as exc:
        print(f"avstream_k1_read: {exc}")
        print("RESULT FAIL (1 failure(s))")
        return 1
    lines, failures = verdict(host, client)
    print("\n".join(lines))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
