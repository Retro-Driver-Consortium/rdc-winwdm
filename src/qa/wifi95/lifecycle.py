# Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
# SPDX-License-Identifier: GPL-2.0-or-later

"""Check the new USB stack and its separate removal and shutdown events."""
import re


def halt_returned(trace, handle):
    return bool(re.search(r"^w95gate halt " + re.escape(handle) + r" \d+$", trace, re.M))


def replacement_stack(trace, hwid, old_number, observer):
    events = re.search(
        (r"^w95gate initialize (?P<handle>[0-9a-f]+) [0-9a-f]+$.*?" if observer else "")
        + r"^wkndis: adapter ready, number (?P<number>\d+)$"
        + r".*?^WINWDM PnP: (?P<node>" + re.escape(hwid) + r"\\[^\n]+?): START_DEVICE 00000000$",
        trace, re.M | re.S)
    if not events or events["number"] == str(old_number):
        return None
    node = r"^WINWDM PnP: " + re.escape(events["node"]) + r": "
    if re.search(node + r"request 9 .*withdrawn", trace, re.M):
        return None
    tail = trace[events.end():]
    if re.search(node + r"(?:STOP_DEVICE|SURPRISE_REMOVAL|REMOVE_DEVICE)\b", tail, re.M):
        return None
    handle = events.groupdict().get("handle")
    if handle and halt_returned(trace, handle):
        return None
    if re.search(node + r"system power S0 00000000$", tail, re.M):
        return events["node"], events["number"], handle
    return None


def final_shutdown_evidence(trace, node, handle, poweroff):
    begun = re.search(r"^WINWDM PnP: shutdown begun: (\d+) started stack", trace, re.M)
    tail = trace[begun.end():] if begun else ""
    ended = re.search(r"^WINWDM PnP: shutdown pass ended: (\d+) stack\(s\) told, 0 passed over$",
                      tail, re.M)
    power = r"^WINWDM PnP: " + re.escape(node) + r": system power shutdown 00000000$"
    evidence = dict(shutdown_accepted=bool(begun or poweroff),
                    shutdown_power_pass=bool(ended and int(ended[1]) > 0 and ended[1] == begun[1]),
                    replacement_shutdown=bool(ended and re.search(power, tail[:ended.start()], re.M)))
    if handle is not None:
        entered = re.search(r"^w95gate shutdown-enter " + re.escape(handle) + r"$", tail, re.M)
        returned = re.compile(r"^w95gate shutdown-return " + re.escape(handle) + r"$", re.M)
        evidence["shutdown_callback"] = bool(entered and ended and returned.search(
            tail, entered.end(), ended.start()))
        evidence["shutdown_no_halt"] = bool(ended and not halt_returned(tail, handle))
    return evidence
