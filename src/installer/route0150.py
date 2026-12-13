"""Check the three build inputs that carry design record 0150.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import hashlib
from pathlib import Path
import sys

IMAGES = ("W120/WKW120.SYS", "WKW120.VXD", "N51/WKN6R.SYS")
ROUTE_MODES = ("route", "route ref-translate=1")
CLAIM = ".thread-provider-build"
BUILDING = ".thread-provider-building"


def identity(mode, data):
    return mode + "\n" + hashlib.sha256(data).hexdigest() + "\n"


def receipt(image):
    return image.with_suffix(image.suffix + ".ROUTE")


def verified_image(image, mode):
    try:
        data = image.read_bytes()
        if receipt(image).read_text(encoding="ascii") == identity(mode, data):
            return data
    except (OSError, UnicodeError):
        pass
    raise ValueError(f"{image} lacks a matching route 0150 build receipt")


def release_images(build):
    build = Path(build)
    if (build / BUILDING).exists():
        raise ValueError(f"a thread provider build is in progress ({BUILDING}); delete it if no build is running")
    claim = build / CLAIM
    mode = claim.read_text(encoding="ascii").strip() if claim.is_file() else ""
    if mode != "route":
        raise ValueError("the build directory lacks a release route 0150 claim (mode 'route' required)")
    return {name: verified_image(build / name, mode) for name in IMAGES}


def check_payloads(build, blocks):
    for name, data in release_images(build).items():
        if data not in blocks[1:]:
            raise ValueError(f"DESKTOP/SETUP.EXE lacks the current {name} payload")


def check_desktop(build):
    from check_nsis import blocks
    check_payloads(build, blocks(Path(build) / "DESKTOP/SETUP.EXE"))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--desktop", action="store_true", help="also verify the packaged Desktop Setup")
    args = parser.parse_args()
    # Isolated Python does not add the script's folder to the import path.
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    build = Path(__file__).resolve().parents[1] / "build"
    try:
        if args.desktop:
            check_desktop(build)
        else:
            release_images(build)
    except (OSError, ValueError) as error:
        sys.exit(f"route0150.py: {error}. Build w120 wkw120vxd ndis51vxd and run make package")
