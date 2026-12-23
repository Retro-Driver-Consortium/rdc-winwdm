# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
"""Run the PortCls lifetime paths over a checked allocator, timer and worker."""

import argparse
from pathlib import Path
import re
import signal
import subprocess
import tempfile


def function(source, name):
    start = re.search(r"^\w[^\n]*\b" + name + r"\([^;{}]*\)\s*\{", source, re.M)
    depth = 1
    for brace in re.finditer(r"[{}]", source[start.end():]):
        depth += 1 if brace[0] == "{" else -1
        if not depth:
            return source[start.start():start.end() + brace.end()] + "\n"
    raise ValueError(name)


def failed_assertion(result, source):
    location = r"\b" + re.escape(source) + r":\d+: .+: Assertion .+ failed\."
    return result.returncode == -signal.SIGABRT and re.search(location, result.stderr)


def build(root, temp, baseline, library):
    def read(filename):
        relative = "src/host/" + filename
        if baseline:
            return subprocess.check_output(
                ["git", "show", baseline + ":" + relative], cwd=root, text=True
            )
        return (root / relative).read_text(encoding="ascii")

    port = read("pcport.c")
    rt = read("pcwavert.c")
    event = read("pcevent.c")
    current = "static void pinEndCall(" in port
    functions = ["portAddRef"]
    if current:
        functions += ["destroyPort"]
    functions += ["portRelease", "portSinkQuery", "portSinkAddRef", "portSinkRelease",
                  "portSinkService"]
    if current:
        functions += ["PcPinAddRef", "PcPinRelease", "pinBeginCall", "pinEndCall",
                      "armPinTimer", "pinStartTimer", "pinStopTimer", "finishPinClose"]
    else:
        functions += ["freePin"]
    header = "#define PIN_RUNDOWN %d\n" % current
    if current:
        header += re.search(r"typedef struct PC_PORT_SINK \{.*?\} PC_PORT_SINK;", port, re.S)[0]
        header += "\n"
    header += "".join(function(port, name) for name in functions)
    if current:
        header += function(port, "PcPinPosition")
    header += re.search(r"typedef struct PC_CLOCK \{.*?\} PC_CLOCK;", event, re.S)[0] + "\n"
    clocks = ["physicalTime", "clockTime", "fnTime", "fnCorrelated", "PcClockCreate", "PcClockClose"]
    if "void PcClockDetach(" in event:
        clocks.append("PcClockDetach")
    header += "".join(function(event, name) for name in clocks)
    if "static void closePin(" in port:
        header += function(port, "closePin")
    header += "".join(function(port, name) for name in (
        "PcObjectClose", "pciStreamQuery", "pciStreamAddRef", "pciStreamRelease",
        "pinTimer", "pinSinkQuery", "pinSinkAddRef", "pinSinkRelease", "pinSinkService"))
    header += "".join(function(rt, name) for name in ("rtQuery", "rtAddRef", "rtRelease"))
    (temp / "portcls_lifetime_source.h").write_text(header, encoding="ascii")
    binary = temp / "portcls_lifetime_test"
    flags = ["-DPORTCLS_CURRENT"] if current else []
    if "void PcClockDetach(" not in event:
        flags.append("-DPORTCLS_CLOCK_HOLD")
    if library:
        flags.append("-DWK_PCLIB")
    subprocess.run(["cc", "-std=c89", "-pedantic", "-Wall", "-Wextra", "-Werror",
                    *flags,
                    "-I" + str(temp), str(root / "src/qa/portcls_lifetime_test.c"),
                    "-o", str(binary)], check=True)
    return binary


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--baseline", help="Git revision whose implementation must fail each case")
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[2]
    for library in (False, True):
        target = "Windows 95 PORTCLS" if library else "WDMHOST"
        with tempfile.TemporaryDirectory() as temp:
            binary = build(root, Path(temp), args.baseline, library)
            for name in ("sink-query", "sink", "pci", "rt", "port-sink",
                         "service-close", "timer-close", "timer-cancel",
                         "pin-before-clock", "clock-time-after-close", "clock-before-pin"):
                result = subprocess.run([str(binary), name], cwd=temp, capture_output=True, text=True)
                if args.baseline:
                    if not failed_assertion(result, "portcls_lifetime_test.c"):
                        raise SystemExit("%s did not fail an assertion: %s" % (name, result.stderr))
                    print(target, "lifetime baseline rejected:", name)
                elif result.returncode:
                    raise SystemExit("%s: %s" % (name, result.stderr))
                else:
                    print(target, "lifetime passed:", name)


if __name__ == "__main__":
    main()
