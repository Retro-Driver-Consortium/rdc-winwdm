# Exercise the actual host scalar and extension routines over native-service models.
# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later
import os
from pathlib import Path
import re
import shlex
import subprocess
import tempfile

SRC = Path(__file__).resolve().parents[1]


def extract(source, name):
    return re.search(r"^[^\n]*\b" + name + r"\([^;{}]*?\)(?:\n\{.*?^\}| \{[^\n]*\})",
                     source, re.M | re.S)[0]


def main():
    functions = (
        ("host/hkernel.c", ("findDriverExtension", "ioAllocateDriverObjectExtension",
                            "ioGetDriverObjectExtension", "poSetDeviceBusy")),
        ("host/hkernel2.c", ("ioGetInitialStack", "ioSetSystemPartition")),
        ("kernel/wdmsvc.c", ("ioWMISuggestInstanceName",)),
        ("host/hpure.h", ("WhPubPrefixWant", "WhPubPrefixTail")),
        ("host/hpnp.c", ("WhHalGetBusDataByOffset",)),
    )
    bodies = []
    for file, names in functions:
        source = (SRC / file).read_text(encoding="ascii")
        bodies.extend(extract(source, name) for name in names)
    source = (SRC / "host/hbus.c").read_text(encoding="ascii")
    first = source.index("typedef struct {\n    KEVENT Done;")
    last = source.index("typedef struct WH_NAME", first)
    bodies.append(source[first:last])
    bodies.extend(extract(source, name) for name in ("targetOf", "drainCustom", "WhQueueCustom"))
    cc = shlex.split(os.environ.get("CC", "cc"))
    with tempfile.TemporaryDirectory(dir=os.environ.get("TEMP", SRC / "build")) as directory:
        directory = Path(directory)
        (directory / "hntio_b4_under_test.h").write_text("\n".join(bodies), encoding="ascii")
        binary = directory / ("hntio_b4_test.exe" if os.name == "nt" else "hntio_b4_test")
        subprocess.run(cc + ["-std=c89", "-fshort-wchar", "-Wall", "-Wextra", "-Werror",
                             "-Wdeclaration-after-statement", "-I", str(directory),
                             str(SRC / "qa/hntio_b4_test.c"), "-o", str(binary)], check=True)
        subprocess.run([str(binary)], check=True, timeout=30)


if __name__ == "__main__":
    main()
