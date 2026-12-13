"""Check the WKKUSR console output and WKKMDFT debug log from a guest reading.

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
SPDX-License-Identifier: GPL-2.0-or-later
"""

import argparse
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("console", type=Path)
    parser.add_argument("debug_log", type=Path)
    args = parser.parse_args()
    try:
        console = args.console.read_bytes().splitlines()
        debug_log = args.debug_log.read_bytes().splitlines()
    except OSError as error:
        parser.exit(1, f"FAIL: {error}\n")
    if console != [b"WKKMDFT IOCTL 00000000"]:
        parser.exit(1, f"FAIL: unexpected WKKUSR output: {console!r}\n")
    expected = b"KMDFT security before=1 status=00000000 after=1"
    if not any(expected in line for line in debug_log):
        parser.exit(1, "FAIL: missing successful user-thread ZwSetSecurityObject reading\n")
    print(expected.decode("ascii"))
    print(console[0].decode("ascii"))


if __name__ == "__main__":
    main()
