"""Judge Step 11 guest markers, held imports and scoped debugger output.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
from pathlib import Path

from wdxp_step10_judge import judge
from wdxp_step11_manifest import PROBES


def debug_output(log, mode):
    return (log.count("WWXPDBG legacy 7") == 1 and log.count("WWXPDBG error 2a") == 1 and
            log.count("WWXPDBG filtered 9") == int(mode == "nt-host"))


def selftest():
    log = "WWXPDBG legacy 7\nWWXPDBG error 2a\nWWXPDBG: failures=0\n"
    assert judge(log, "WWXPDBG") and debug_output(log, "vmm")
    assert not debug_output(log, "nt-host")
    assert debug_output(log + "WWXPDBG filtered 9\n", "nt-host")
    assert not debug_output(log + "WWXPDBG error 2a\n", "vmm")
    refusal = "ntoskrnl.exe!IoReadPartitionTableEx\n"
    assert judge(refusal, "WWXPDSX", "IoReadPartitionTableEx")
    assert not judge(refusal + "WWXPDSX: failures=1\r\n", "WWXPDSX", "IoReadPartitionTableEx")
    print("wdxp_step11_judge: marker, filtered output, duplicate and named refusal checks passed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("probe", choices=("selftest", *(name.upper() for name in PROBES)))
    parser.add_argument("log", nargs="?", type=Path)
    parser.add_argument("--unresolved")
    parser.add_argument("--debug", choices=("vmm", "nt-host"))
    args = parser.parse_args()
    if args.probe == "selftest":
        selftest()
    else:
        if not args.log or (args.debug and (args.probe != "WWXPDBG" or args.unresolved)):
            parser.error("a log is required, and --debug applies to positive WWXPDBG readings")
        log = args.log.read_text(encoding="ascii", errors="replace")
        if not judge(log, args.probe, args.unresolved) or (args.debug and not debug_output(log, args.debug)):
            raise SystemExit("Step 11 guest reading failed")
