# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise hosted PortCls entry points with checked kernel and miniport doubles."""

import argparse
import re
import signal
from pathlib import Path
import subprocess
import tempfile

from portcls_lifetime_test import failed_assertion, function


def source(root, revision, file):
    name = "src/host/" + file
    if revision:
        return subprocess.check_output(["git", "show", revision + ":" + name], cwd=root, text=True)
    return (root / name).read_text(encoding="ascii")


def functions(text, names):
    return "".join(function(text, name) for name in names.split()
                   if re.search(r"^\w[^\n]*\b" + name + r"\([^;{}]*\)\s*\{", text, re.M))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--baseline")
    parser.add_argument("--case", help="Run only the named case")
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[2]
    adapter, misc, rt, service = (source(root, args.baseline, name) for name in
                                  ("pcadapter.c", "pcmisc.c", "pcwavert.c", "pcservice.h"))
    timeout = re.search(r"typedef struct \{\s*LIST_ENTRY Link;\s*PC_IO_TIMER.*?} PC_TIMEOUT;", adapter, re.S)
    group = misc[misc.index("#define PC_GROUP_MEMBERS"):misc.index("static NTSTATUS NTAPI groupQuery")]
    dma = re.search(r"typedef struct \{[^{}]+} PC_DMA;", misc).group()
    pieces = {
        "adapter": (timeout.group() + "\n" if timeout else "") +
        functions(adapter, "complete PcDispatchIrp armIoTimer setTimeoutActive "
                  "ioTimerDpc findTimeout x_PcRegisterIoTimeout x_PcUnregisterIoTimeout removeAdapter"),
        "group": group + functions(misc, "groupAddRef groupRelease") + service +
        functions(misc, "groupSupportDelayed groupDropDelay groupTimerDpc groupReplaceDelay "
                  "groupRequestDelayed groupCancelDelayed"),
        "dma": dma + "\n" + functions(misc, "dmaFreeBuffer dmaRelease dmaAllocateBuffer dmaGranted dmaStart dmaStop"),
        "events": functions(misc, "eventsAddRef eventsRelease PcPortEventDpc eventsGenerate"),
        "drm": adapter[adapter.index("/* Digital rights management"):adapter.index("#define E(name)")],
        "wavert": ("#define HIDDEN_RESULT 1\n" if "static PPHYSICAL_ADDRESS NTAPI rtPageAddress" in rt else "") +
        functions(rt, "rtPageCount rtPageAddress"),
    }
    cases = ("dispatch-null-arguments", "timeout-register", "timeout-unregister", "timeout-after-removal",
             "group-release-delayed", "group-replace-delayed", "group-replace-racing", "dma-release-stopped",
             "dma-allocate-contract", "dma-stop-mapped-transfer", "events-generate-deferred",
             "drm-rights", "drm-mixed", "drm-forward-device", "drm-forward-file",
             "drm-forward-interface", "wavert-page-address-abi")
    if args.case:
        if args.case not in cases:
            parser.error("unknown case " + args.case)
        cases = (args.case,)
    with tempfile.TemporaryDirectory() as directory:
        temp = Path(directory)
        for name, code in pieces.items():
            (temp / (name + "_source.h")).write_text(code, encoding="ascii")
        binary = temp / "portcls_contract_test"
        for library in (False, True):
            flags = ["-DWK_PCLIB"] if library else []
            if timeout:
                flags.append("-DPORTCLS_CONTRACTS")
            if "static NTSTATUS removeAdapter(" in adapter:
                flags.append("-DPORTCLS_REMOVE_ADAPTER")
            subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                            "-Wno-unused-function", "-Wno-unused-variable", *flags,
                            "-I" + directory, str(root / "src/qa/portcls_contract_test.c"),
                            "-o", str(binary)], check=True)
            for case in cases:
                result = subprocess.run([str(binary), case], cwd=temp, capture_output=True, text=True)
                if args.baseline:
                    rejected = failed_assertion(result, "portcls_contract_test.c")
                    if case == "dispatch-null-arguments":
                        rejected = rejected or result.returncode == -signal.SIGSEGV
                    if case == "timeout-after-removal":
                        rejected = rejected and "== STATUS_SUCCESS" in result.stderr
                    if not rejected:
                        raise SystemExit(case + " did not reject the baseline: " + result.stderr)
                elif result.returncode:
                    raise SystemExit(case + " failed: " + result.stderr)
                target = "Windows 95 PORTCLS" if library else "WDMHOST"
                print(target, case, "baseline rejected" if args.baseline else "passed")


if __name__ == "__main__":
    main()
