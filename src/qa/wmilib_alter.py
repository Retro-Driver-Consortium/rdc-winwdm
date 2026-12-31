#!/usr/bin/env python3
"""wmilib_test.c over altered copies of kernel/wdmwmilib.c (design record 0213):
each bound of a request's buffer moved or taken out, the IRP completed past the
driver host's routine on NT 3.x, and the results left out. Every one has to fail.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
ALTERATIONS = (
    ("the kernel completes on NT 3.x", "WhNtVersion < 0x0400) WhNt3CompleteRequest", "WhNtVersion < 0x0300) WhNt3CompleteRequest"),
    ("the host completes on NT 4.0", "WhNtVersion < 0x0400) WhNt3CompleteRequest", "WhNtVersion < 0x0500) WhNt3CompleteRequest"),
    ("a count kept past a short buffer", "        if (size >= TOO_SMALL_BYTES) {\n            FIELD(buffer, ALL_BLOCK_OFFSET)",
     "        if (size >= TOO_SMALL_BYTES - 1) {\n            FIELD(buffer, ALL_BLOCK_OFFSET)"),
    ("a count not kept", "            FIELD(buffer, ALL_COUNT) = count;\n", ""),
    ("a too small answer past a short buffer", "        if (size >= TOO_SMALL_BYTES) {\n            /* Its", "        if (size >= TOO_SMALL_BYTES - 1) {\n            /* Its"),
    ("no too small answer where it just fits", "        if (size >= TOO_SMALL_BYTES) {\n            /* Its", "        if (size > TOO_SMALL_BYTES) {\n            /* Its"),
    ("a completion reads past a short buffer", "(size >= TOO_SMALL_BYTES ? FIELD(buffer, ALL_BLOCK_OFFSET) : 0)", "FIELD(buffer, ALL_BLOCK_OFFSET)"),
    ("no size check of a query of all data", "        if (size < offset) return context->QueryWmiDataBlock(device, irp, index, 0, count, NULL, 0, NULL);\n", ""),
    ("a query of all data with room to spare gets no buffer", "        if (size < offset) return context->Q", "        if (size <= offset + 37) return context->Q"),
    ("the count's product wraps", "count > ((ULONG)~0UL - ALL_TABLE - 7) / 8 ? (ULONG)~7UL : ", ""),
    ("one instance's fields one byte short", "(ULONG)METHOD_BYTES : (ULONG)ONE_BYTES))\n        return answer", "(ULONG)METHOD_BYTES : (ULONG)ONE_BYTES - 1))\n        return answer"),
    ("an item's fields one byte short", "(minor == MN_CHANGE_SINGLE_ITEM ? (ULONG)ITEM_BYTES :", "(minor == MN_CHANGE_SINGLE_ITEM ? (ULONG)ITEM_BYTES - 1 :"),
    ("a method's fields one byte short", "minor == MN_EXECUTE_METHOD ? (ULONG)METHOD_BYTES : (ULONG)ONE_BYTES))\n        return answer", "minor == MN_EXECUTE_METHOD ? (ULONG)METHOD_BYTES - 1 : (ULONG)ONE_BYTES))\n        return answer"),
    ("data past the end", "offset <= size && bytes <= size - offset", "offset <= size && bytes <= size - offset + 1"),
    ("data in the fields", "return offset >= fields && inside", "return inside"),
    ("a place behind the buffer", "if (offset < ONE_BYTES || offset > size)", "if (offset < ONE_BYTES)"),
    ("a place in the fields", "if (offset < ONE_BYTES || offset > size)", "if (offset > size)"),
    ("room of none given out", "avail ? buffer + offset : NULL);", "buffer + offset);"),
    ("a registration one byte short", "    if (needed > size) {", "    if (needed > size + 1) {"),
    ("a registration refused where it just fits", "    if (needed > size) {", "    if (needed >= size) {"),
    ("a registration's size past a short buffer", "if (size >= sizeof(ULONG)) FIELD(buffer, 0) = needed;", "FIELD(buffer, 0) = needed;"),
    ("more reported than the buffer holds", " || !inside(offset, used, size)))", "))"),
    ("the name not freed", "    if (name.Buffer) freePool(name.Buffer);\n    return status;", "    return status;"),
)


def main():
    if os.name == "nt":
        print("wmilib_alter: needs a guarded page, skipped")
        return
    source = (SRC / "kernel/wdmwmilib.c").read_text(encoding="ascii").replace("\r\n", "\n")
    cc = shlex.split(os.environ.get("CC", "cc")) + ["-DWK_HOST_TEST", "-std=c11", "-O0", "-w", "-fno-strict-aliasing",
                                                   "-I", str(SRC / "kernel"), "-I", str(SRC / "qa/wmilib_host")]
    with tempfile.TemporaryDirectory() as folder:
        copy, program = Path(folder) / "wdmwmilib.c", Path(folder) / "test"

        def passes(text):
            copy.write_text(text, encoding="ascii")
            subprocess.run(cc + [str(SRC / "qa/wmilib_test.c"), str(copy), "-o", str(program)], check=True)
            return subprocess.run([str(program)], capture_output=True).returncode == 0

        if not passes(source):
            sys.exit("wmilib_alter: the unaltered source fails")
        for what, old, new in ALTERATIONS:
            if source.count(old) != 1:
                sys.exit("wmilib_alter: expected one place for: " + what)
            if passes(source.replace(old, new)):
                sys.exit("wmilib_alter: not caught: " + what)
    print("wmilib_alter: %d altered copies caught" % len(ALTERATIONS))


if __name__ == "__main__":
    main()
