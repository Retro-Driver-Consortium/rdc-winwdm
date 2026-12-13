"""Check that the Step 8 assertions catch altered portable providers.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import tempfile

from wdxp_step1_alter import SRC, check


def selftest():
    flags = ["-m32", "-I" + str(SRC / "include")]
    test = "wdxp_step8_test.c"
    rtl_helpers = ("kernel/bitmap.c", "host/hmathc.c")
    with tempfile.TemporaryDirectory() as temp:
        directory = Path(temp)
        check(directory, "step 8 control", "wdmrtl.c", None, None, test, flags,
              helpers=rtl_helpers)
        check(directory, "missing Unicode BMP mapping", "wdmrtl.c",
              "return WkXpUpcase(c);", "return rToWUpper(c);",
              test, flags, helpers=rtl_helpers)
        check(directory, "counted copy loses its length", "wdmrtl.c",
              "    if (target->Length) copyBytes(target->Buffer, source->Buffer, target->Length);",
              "    if (target->Length) copyBytes(target->Buffer, source->Buffer, target->Length);\n"
              "    target->Length = 0;", test, flags, helpers=rtl_helpers)
        check(directory, "missing carry in negate", "wdmrtl.c",
              "return (u64)0 - value;", "return ~value;", test, flags, helpers=rtl_helpers)
        check(directory, "option ignored", "wdmrtl.c",
              "if (!optedIn) return 0;", "(void)optedIn;", test, flags, helpers=rtl_helpers)
        check(directory, "bitmap skips the requested bit", "bitmap.c",
              "ULONG i = from;", "ULONG i = from + 1;", test, flags,
              helpers=("kernel/wdmrtl.c", "host/hmathc.c"))
    print("wdxp_step8_alter: case mapping, length, negate carry, option gate and run start alterations caught")


if __name__ == "__main__":
    selftest()
