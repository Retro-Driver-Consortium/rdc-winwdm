#!/usr/bin/env python3
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
"""Altered copies of the test radio, each shown to fail its host test
(design record 0036 section 5; docs/testing/wpa-test-miniport.md).

Copies the radio, its headers and its test to a temporary folder. Each copy
changes one rule by one unique text replacement. The unaltered copy must
build and pass first. Compilation failures are errors, never caught copies.
Run from anywhere with: python3 src/qa/wkwltest/wkwl_alter.py [--cc gcc]
"""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
FILES = ("wkwlpure.c", "wkwlpure.h", "wkwlwire.h", "wkwlpure_test.c")
# Name, the rule changed, unique old text, replacement.
COPIES = [
    ("wep-cleared", "a new association clears the WEP keys given before it",
     "if (s->Keys[i].Kind == WKWL_KEY_80211) zero(", "if (1) zero("),
    ("mac-eotx", "the MAC options advertise end-of-transmit indications",
     "0x01 | 0x04 | 0x08, done, needed", "0x01 | 0x08 | 0x20, done, needed"),
    ("assoc-ap-address", "the association information leaves the current AP address out",
     "        copy(buf + 10, Nets[s->Net].Bssid, 6);\n", ""),
    ("ccmp-present", "CCMP without a key reads as enabled",
     "return s->Keys[0].Valid ? WKWL_ENC_CCMP : WKWL_ENC_CCMP_ABSENT;",
     "return WKWL_ENC_CCMP;"),
    ("pairwise-bssid", "a pairwise key for a different access point is accepted",
     "if (!s->Associated || (index & 0xFFu) || !same(buf + 12, Nets[s->Net].Bssid, 6)) return WKWL_INVALID_DATA;",
     "if (!s->Associated || (index & 0xFFu)) return WKWL_INVALID_DATA;"),
    ("receive-privacy", "unkeyed data is received",
     "if (!s->Associated || !wanted(s, frame) || gated(s, frame)) return WKWL_IN_DROP;",
     "if (!s->Associated || !wanted(s, frame)) return WKWL_IN_DROP;"),
    ("send-privacy", "unkeyed data is sent",
     "if (length < 14 || !s->Associated || gated(s, frame) || etherType(frame) == WKWL_ETHERTYPE) {",
     "if (length < 14 || !s->Associated || etherType(frame) == WKWL_ETHERTYPE) {"),
    ("send-control", "system traffic can send the experimental control type",
     "|| etherType(frame) == WKWL_ETHERTYPE) {", ") {"),
    ("deauth-source", "another access point can deauthenticate the station",
     "if (!s->Associated || !same(f + 6, Nets[s->Net].Bssid, 6)) return WKWL_IN_DROP;",
     "if (!s->Associated) return WKWL_IN_DROP;"),
    ("wpa3-joins", "SAE-only is treated as WPA2-PSK",
     "    case WKWL_NET_MIXED:\n        return s->Auth == WKWL_AUTH_WPA2PSK",
     "    case WKWL_NET_MIXED:\n    case WKWL_NET_WPA3:\n        return s->Auth == WKWL_AUTH_WPA2PSK"),
    ("transition-refused", "transition mode no longer accepts PSK",
     "    case WKWL_NET_MIXED:\n        return s->Auth == WKWL_AUTH_WPA2PSK && s->Encryption == WKWL_ENC_CCMP;",
     "        return s->Auth == WKWL_AUTH_WPA2PSK && s->Encryption == WKWL_ENC_CCMP;\n    case WKWL_NET_MIXED:\n        return 0;"),
    ("station-wpa", "a WPA vendor element replaces the station RSN element",
     "copy(s->StaIe, rsn, sizeof(rsn));", "copy(s->StaIe, IeWpa, sizeof(rsn));"),
    ("rsc-offset", "KeyRSC is read from the unaligned offset 20",
     "if (index & 0x20000000u) copy(k->Rsc, buf + 24, 8);",
     "if (index & 0x20000000u) copy(k->Rsc, buf + 20, 8);"),
    ("scan-alignment", "BSSID entries are no longer rounded to four bytes",
     "total = (BSSID_EX_FIXED + ie + 3) & ~3u;", "total = BSSID_EX_FIXED + ie;"),
    ("multicast-list", "any multicast address passes a nonempty list",
     "if (same(dst, s->Mcast[i], 6)) return 1;",
     "if (same(dst, s->Mcast[i], 6) || s->McastCount) return 1;"),
    ("reassociate-event", "the disconnection before reconnection is lost",
     "if (s->Shown) s->NeedDisconnect = 1;", "if (s->Shown) s->NeedDisconnect = 0;"),
    ("queue-oldest", "overflow evicts the oldest instead of dropping the newest",
     "        ++s->CtrlLost;\n        return 0;\n    }\n    c = &s->Ctrl[",
     "        ++s->CtrlLost;\n        s->CtrlHead = (s->CtrlHead + 1) % WKWL_CTRL_QUEUE;\n"
     "        --s->CtrlCount;\n    }\n    c = &s->Ctrl["),
]


def build(cc, work):
    exe = work / ("wkwlpure_test.exe" if os.name == "nt" else "wkwlpure_test")
    command = [cc, "-std=gnu99", "-O2", "-Wall", "-Wextra", "-Werror",
               str(work / "wkwlpure_test.c"), str(work / "wkwlpure.c"), "-o", str(exe)]
    result = subprocess.run(command, capture_output=True, text=True)
    if result.returncode:
        raise RuntimeError("build failed:\n" + result.stdout + result.stderr)
    return exe


def run(exe):
    return subprocess.run([str(exe)], capture_output=True, text=True, cwd=exe.parent)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default=os.environ.get("CC", "gcc"))
    args = parser.parse_args()
    source = (HERE / "wkwlpure.c").read_text(encoding="ascii")
    # Validate every edit even if the baseline cannot pass.
    for name, rule, old, new in COPIES:
        count = source.count(old)
        if count != 1 or old == new:
            raise RuntimeError(f"{name}: expected one replacement, found {count}: {rule}")
    with tempfile.TemporaryDirectory(prefix="wkwl-alter-") as folder:
        work = Path(folder)
        for name in FILES:
            shutil.copyfile(HERE / name, work / name)
        shutil.copyfile(HERE.parent / "wifi_fixture.h", work / "wifi_fixture.h")
        baseline = run(build(args.cc, work))
        if baseline.returncode:
            print(baseline.stdout, end="")
            print(baseline.stderr, end="")
            print("wkwl_alter: unaltered copy failed; altered copies not run")
            return 1
        caught = 0
        for name, rule, old, new in COPIES:
            (work / "wkwlpure.c").write_text(source.replace(old, new, 1), encoding="ascii")
            result = run(build(args.cc, work))
            if result.returncode:
                caught += 1
                print(f"caught {name}: {rule}")
            else:
                print(f"SURVIVED {name}: {rule}")
        survived = len(COPIES) - caught
        print(f"wkwl_alter: {len(COPIES)} altered copies, {caught} caught, {survived} survived")
        return int(survived != 0)


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, RuntimeError) as error:
        raise SystemExit(f"wkwl_alter: {error}")
