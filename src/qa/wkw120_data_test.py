"""Check the WKW120 boot DATA definitions without requiring MSVC.

The host handle tests cover the values VXDLDR puts in the DATA slots.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""

import runpy
import sys
import tempfile
from pathlib import Path

SRC = Path(__file__).resolve().parents[1]
EXPECTED = {
    "ntoskrnl": {
        "ExEventObjectType", "ExSemaphoreObjectType", "IoDriverObjectType",
        "IoFileObjectType", "KdDebuggerNotPresent", "KeTickCount",
        "Mm64BitPhysicalAddress", "NlsMbCodePageTag",
    },
    "hal": {"KdComPortInUse"},
}


def selftest():
    generator = runpy.run_path(str(SRC / "installer/mkw120sys.py"))
    with tempfile.TemporaryDirectory() as out:
        generator["gen"](generator["read_native"](generator["NATIVE"]),
                         generator["read_common"](generator["COMMON"]), out)
        for module, expected in EXPECTED.items():
            lines = (Path(out) / (module + ".def")).read_text(encoding="ascii").splitlines()[2:]
            got = {line.split()[0] for line in lines if line.endswith(" DATA")}
            if got != expected:
                print("wkw120_data_test: {} DATA missing {}, unexpected {}".format(
                    module, sorted(expected - got), sorted(got - expected)))
                return 1
    print("wkw120_data_test: all nine boot data definitions use DATA")
    return 0


if __name__ == "__main__":
    if sys.argv[1:] != ["selftest"]:
        sys.exit("usage: wkw120_data_test.py selftest")
    sys.exit(selftest())
