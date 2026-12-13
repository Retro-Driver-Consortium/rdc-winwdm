"""Check the linked Native 802.11 face in the release images.

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
SPDX-License-Identifier: GPL-2.0-or-later
"""

import argparse
import struct
from pathlib import Path


BUILD = Path(__file__).resolve().parents[1] / "build"
IMAGES = ("WKNDIS6.SYS", "N51/WKN6R.SYS", "WKN62K/WKN6.SYS",
          "WKN6XP/WKN6.SYS", "WKN6X64/WKN6.SYS")
# BSSID through INFRASTRUCTURE_MODE in faceOids (ndis/wkn6wglue.c).
# The upper OID handler uses this table, so it survives linking.
FACE_OIDS = struct.pack("<5I", 0x0D010101, 0x0D010102, 0x0D010204,
                        0x0D010206, 0x0D010108)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--allow-missing", action="store_true",
                        help="skip unbuilt images during host checks")
    args = parser.parse_args()
    failed = False
    for name in IMAGES:
        image = BUILD / name
        if not image.is_file():
            if args.allow_missing and not image.exists():
                print(f"wkn6release_wifi_test: {name}: not built, skipped")
            else:
                print(f"wkn6release_wifi_test: {name}: required image missing or not a file")
                failed = True
            continue
        if FACE_OIDS not in image.read_bytes():
            print(f"wkn6release_wifi_test: {name}: missing Wi-Fi face OID signature")
            failed = True
        else:
            print(f"wkn6release_wifi_test: {name}: Wi-Fi face OID signature present")
    return int(failed)


if __name__ == "__main__":
    raise SystemExit(main())
