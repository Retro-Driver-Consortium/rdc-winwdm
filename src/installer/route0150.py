"""Check the two build inputs that carry design record 0150.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import sys

IMAGES = ("W120/WKW120.SYS", "WKW120.VXD")
SETUP_LEVELS = {"95": "95", "98-me": "98ME", "nt4": "NT4",
                "nt-x86": "NT5X86", "nt-x64": "NT5X64"}
ROUTE_MODES = ("route", "route ref-translate=1")
CLAIM = ".thread-provider-build"
BUILDING = ".thread-provider-building"


def payload_levels():
    return json.loads(Path(__file__).with_name("levels-payload.json").read_text(encoding="ascii"))


def embeds(table, level, image):
    levels = table["../build/" + image]["levels"]
    return level in levels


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


def package_images(build):
    build = Path(build)
    if (build / BUILDING).exists():
        raise ValueError(f"a thread provider build is in progress ({BUILDING}); delete it if no build is running")
    claim = build / CLAIM
    mode = claim.read_text(encoding="ascii").strip() if claim.is_file() else ""
    if mode != "route":
        raise ValueError("the build directory lacks a release route 0150 claim (mode 'route' required)")
    return {name: verified_image(build / name, mode) for name in IMAGES}


def release_images(build):
    return package_images(build)


def check_payloads(images, blocks, level, table):
    for name, data in images.items():
        if embeds(table, level, name) and data not in blocks[1:]:
            raise ValueError(f"Setup lacks the current {name} payload")


def reject_unassigned_payloads(images, blocks, level, table):
    for name, data in images.items():
        if not embeds(table, level, name) and data in blocks[1:]:
            raise ValueError(f"Setup embeds another level's {name} payload")


def check_setups(build, setups):
    from check_nsis import blocks
    table = payload_levels()
    for name in setups:
        try:
            level = SETUP_LEVELS[Path(name).parent.name]
            images = package_images(build)
            embedded = blocks(Path(build) / name)
            if any(embeds(table, level, image) for image in images):
                check_payloads(images, embedded, level, table)
            reject_unassigned_payloads(images, embedded, level, table)
        except (OSError, ValueError, KeyError, TypeError) as error:
            raise ValueError(f"{name}: {error}") from error


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--setups", nargs="+", help="also verify these Setups (paths relative to build)")
    args = parser.parse_args()
    # Isolated Python does not add the script's folder to the import path.
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    build = Path(__file__).resolve().parents[1] / "build"
    try:
        if args.setups:
            check_setups(build, args.setups)
        else:
            package_images(build)
    except (OSError, ValueError, KeyError, TypeError) as error:
        sys.exit(f"route0150.py: {error}. Build w120 wkw120vxd and run make package")
