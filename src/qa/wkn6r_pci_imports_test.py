"""Check Realtek's Windows 7 PCIe Ethernet miniport against WKN6R.SYS's binding order.

Record 0119, sections 4.3 and 4.10. The names are the pinned list
src/qa/wkn6r9x/pci-imports.txt (rt86win7.sys, hash in its header). Use
--rt86win7 FILE to compare the pinned image in place. On 98 SE and Me
every name must bind as the routed stub binds it, by the rules and tables
of src/qa/wkn6r_wifi_imports_test.py; the first edition is reported, not
failed (section 4.11). The check also holds the names the route answers for
this image itself (the two NDIS 5.1 alignment names in the layer's table,
IoVolumeDeviceToDosName and ObDereferenceObjectDeferDelete among the local
forms), so that dropping one fails here.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""

import argparse
from hashlib import sha256
from pathlib import Path
import runpy
import sys

SRC = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(SRC / "installer"), str(SRC / "qa")]
sys.dont_write_bytecode = True
import wkn6r_wifi_imports_test as wifi  # noqa: E402
import wkw120list  # noqa: E402
from wkn51probe import cng_names, ndis6_names  # noqa: E402

PINNED = SRC / "qa/wkn6r9x/pci-imports.txt"
IMAGE = "rt86win7.sys"
SHA256 = "80bbf53b6fd29c92f2bf215c107d1786cec8d65dd180254019a847067aa0831f"
LAYER_OWN = {"NdisGetSharedDataAlignment", "NdisMGetDmaAlignment"}
LOCAL_OWN = {"IoVolumeDeviceToDosName", "ObDereferenceObjectDeferDelete"}


def pinned():
    rows = set()
    for line in PINNED.read_text(encoding="ascii").splitlines():
        line = line.strip()
        if line and not line.startswith("#"):
            image, pair = line.split("|", 1)
            module, name = pair.split("!", 1)
            rows.add((image.lower(), module.lower(), name))
    return rows


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("mode", nargs="?", choices=["selftest"],
                        help="the check's run (make check passes selftest)")
    parser.add_argument("--rt86win7", type=Path, help="path to the pinned Windows 7 x86 rt86win7.sys")
    args = parser.parse_args()
    rows = pinned()
    imports = runpy.run_path(str(wifi.LISTS.parent / "check-imports.py"))
    if args.rt86win7:
        data = args.rt86win7.read_bytes()
        if sha256(data).hexdigest() != SHA256:
            print("rt86win7.sys SHA-256 differs from the pinned Windows 7 x86 image")
            return 1
        if not wifi.matches_pinned(rows, {IMAGE}, wifi.image_rows(IMAGE, data, imports["Image"])):
            return 1
    catalog = imports["disk_catalog"](wifi.LISTS)
    layer, forward, local = ndis6_names()
    supplement_rows = wkw120list.names()
    kmdf = {(row["module"], row["name"]) for row in wkw120list.kmdf_names(supplement_rows)}
    tables = (layer, forward, local, supplement_rows, kmdf, cng_names())
    failed = False
    names = {name for _, _, name in rows}
    if not (LAYER_OWN <= layer and LOCAL_OWN <= local and (LAYER_OWN | LOCAL_OWN) <= names):
        print("the route's own answers for rt86win7.sys are missing from its tables")
        failed = True
    for system in ("w98se", "me", "w98fe"):
        missing = wifi.unresolved(rows, system, catalog, tables)
        text = ", ".join("%s:%s!%s" % row for row in sorted(missing)) or "none"
        print("%s: unresolved %s%s" % (system, text, "" if system in wifi.GATED else " (reported)"))
        failed |= system in wifi.GATED and bool(missing)
    return int(failed)


if __name__ == "__main__":
    sys.exit(main())
