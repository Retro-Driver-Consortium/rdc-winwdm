"""Check four Windows 7 Wi-Fi miniports' imports against WKN6R.SYS's binding order.

Record 0119, section 4.3, for the 98 and Me Wi-Fi import plan (record 0122,
section 5.1). The names are the pinned list src/qa/wkn6r9x/wifi-imports.txt
(netr28u.sys, netw5v32.sys, NETw4v32.sys and rtwlanu.sys, hashes in its
header). Use --images FOLDER to compare the first three images or
--rtwlanu FILE to compare the pinned Realtek x86 image in place.
On 98 SE and Me every name must bind as the routed stub binds it: an
ndis.sys name by the layer's table or, on the native-forward list, by the
system's own NDIS.VXD export; a kernel or HAL name by the route's local
forms, the system's own export, the supplement's rows (held and level rows
excluded, a row whose required name the system exports excluded) or the KMDF
table; a wdfldr.sys name by the KMDF loader's exports; a cng.sys name
by the table of record 0116. The first edition is reported, not failed (record 0119,
section 4.11). The PCI part's four names (section 4.10) are reported while
the layer's table does not hold them.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""

import argparse
from hashlib import sha256
from pathlib import Path
import runpy
import struct
import sys

SRC = Path(__file__).resolve().parents[1]
LISTS = SRC.parent / "scripts/imports"
PINNED = SRC / "qa/wkn6r9x/wifi-imports.txt"
IMAGES = ("netr28u.sys", "netw5v32.sys", "NETw4v32.sys")
REALTEK = "rtwlanu.sys"
REALTEK_SHA256 = "2939cea2d2041c9b82fbe34463ecd061a9a828609363ac2f097f31b85cd891d0"
CATALOGS = {"ntoskrnl.exe": "ntoskrnl.exp", "hal.dll": "hal.exp", "ndis.sys": "ndis.exp"}
WDFLDR = {"WdfVersionBind", "WdfVersionUnbind", "WdfVersionBindClass", "WdfVersionUnbindClass"}
# The PCI part's names (section 4.10), answered by the PCI part's table rows.
# The PCI part (record 0119, section 4.10) serves its names from the layer table.
PENDING_PCI = set()
GATED = ("w98se", "me")
sys.path[:0] = [str(SRC / "installer"), str(SRC / "qa")]
sys.dont_write_bytecode = True
import wkw120list
from wkn51probe import cng_names, ndis6_names


def pinned():
    rows = set()
    for line in PINNED.read_text(encoding="ascii").splitlines():
        line = line.strip()
        if line and not line.startswith("#"):
            image, pair = line.split("|", 1)
            module, name = pair.split("!", 1)
            rows.add((image.lower(), module.lower(), name))
    return rows


def image_rows(image, data, pe_parser):
    pe = pe_parser(data)
    rows = set()
    for descriptor in pe.descriptors(1, 20):
        lookup, _, _, module_rva, iat = struct.unpack_from("<5I", data, descriptor)
        names = set()
        pe.thunks(lookup or iat, names)
        module = pe.string(module_rva).lower()
        rows.update((image.lower(), module, name) for name in names)
    return rows


def matches_pinned(rows, images, real):
    expected = {row for row in rows if row[0] in images}
    if real != expected:
        print("pinned list differs from the images: missing %s, extra %s"
              % (sorted(expected - real), sorted(real - expected)))
        return False
    print("pinned list matches %s (%d rows)" % (", ".join(sorted(images)), len(real)))
    return True


def unresolved(rows, system, catalog, tables):
    """The (image, module, name) rows that do not bind on the system."""
    layer, forward, local, supplement_rows, kmdf, cng = tables
    native = {(module, name) for module, filename in CATALOGS.items() for name in catalog(system, filename)}
    supplement = {
        (row["module"], row["name"]) for row in supplement_rows
        if not row["flags"] & (wkw120list.W120_HELD | wkw120list.W120_LEVEL)
        and (row["module"], row["requires"]) not in native
    }
    missing = set()
    for image, module, name in rows:
        if module == "ndis.sys":
            ok = name in layer or (name in forward and (module, name) in native) or name in PENDING_PCI
        elif module == "cng.sys":
            ok = name in cng
        elif module == "wdfldr.sys":
            ok = name in WDFLDR
        elif module in ("ntoskrnl.exe", "hal.dll"):
            ok = ((module == "ntoskrnl.exe" and name in local) or (module, name) in native
                  or (module, name) in supplement or (module, name) in kmdf)
        else:
            ok = False
        if not ok:
            missing.add((image, module, name))
    return missing


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("mode", nargs="?", choices=["selftest"],
                        help="the check's run (make check passes selftest)")
    parser.add_argument("--images", type=Path, help="folder holding netr28u.sys, netw5v32.sys and NETw4v32.sys")
    parser.add_argument("--rtwlanu", type=Path, help="path to the pinned Windows 7 x86 rtwlanu.sys")
    args = parser.parse_args()
    rows = pinned()
    imports = runpy.run_path(str(LISTS.parent / "check-imports.py"))
    if args.images:
        real = set()
        for image in IMAGES:
            real.update(image_rows(image, (args.images / image).read_bytes(), imports["Image"]))
        if not matches_pinned(rows, {image.lower() for image in IMAGES}, real):
            return 1
    if args.rtwlanu:
        data = args.rtwlanu.read_bytes()
        if sha256(data).hexdigest() != REALTEK_SHA256:
            print("rtwlanu.sys SHA-256 differs from the pinned Windows 7 x86 image")
            return 1
        real = image_rows(REALTEK, data, imports["Image"])
        if not matches_pinned(rows, {REALTEK}, real):
            return 1
    catalog = imports["disk_catalog"](LISTS)
    layer, forward, local = ndis6_names()
    supplement_rows = wkw120list.names()
    kmdf = {(row["module"], row["name"]) for row in wkw120list.kmdf_names(supplement_rows)}
    tables = (layer, forward, local, supplement_rows, kmdf, cng_names())
    pci = sorted({name for _, module, name in rows if module == "ndis.sys" and name in PENDING_PCI and name not in layer})
    print("pending the PCI part (section 4.10): %s" % (", ".join(pci) or "none"))
    failed = False
    for system in ("w98se", "me", "w98fe"):
        missing = unresolved(rows, system, catalog, tables)
        text = ", ".join("%s:%s!%s" % row for row in sorted(missing)) or "none"
        print("%s: unresolved %s%s" % (system, text, "" if system in GATED else " (reported)"))
        failed |= system in GATED and bool(missing)
    # The check itself: a name no table answers is caught.
    probe = {("probe.sys", "ntoskrnl.exe", "WkNoSuchExport"), ("probe.sys", "ndis.sys", "NdisMRegisterDevice")}
    probe.add(("probe.sys", "cng.sys", "BCryptUnknown"))
    if unresolved(probe, "w98se", catalog, tables) != probe:
        print("self-check: an unanswered name was not caught")
        failed = True
    return int(failed)


if __name__ == "__main__":
    sys.exit(main())
