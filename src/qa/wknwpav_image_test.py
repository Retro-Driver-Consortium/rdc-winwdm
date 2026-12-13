"""Check the dynamic load contract of the built WKNWPA.VXD.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
from struct import error, unpack_from
import sys

from vxd_export_tables import LE


def check_image(data):
    le, = unpack_from("<I", data, 0x3c)
    if data[:2] != b"MZ" or data[le:le + 4] != b"LE\0\0":
        raise ValueError("expected an MZ/LE image")
    flags, = unpack_from("<I", data, le + 0x10)
    if flags & 0x38000 != 0x38000:
        raise ValueError("expected a dynamic VxD")
    table, count = unpack_from("<II", data, le + 0x40)
    entry, = unpack_from("<I", data, le + 0x5c)
    entries, kind, obj, entry_flags, ddb = unpack_from("<BBHBI", data, le + entry)
    if not entries or kind & 0x7f != 3 or obj != 1 or not entry_flags & 1:
        raise ValueError("ordinal 1 must export the 32-bit DDB in object 1")

    size, _, flags = unpack_from("<III", data, le + table)
    # Win9x VXDLDR rejects a DDB in a static, pageable or init object.
    # The single preload, nondiscardable code object must be locked (2045h).
    if count != 1 or flags != 0x2045:
        raise ValueError("DDB must be in one locked object (flags 2045h, found %04xh)" % flags)

    image = LE(data, le)
    sdk, device, major, minor, name, init_order, control = unpack_from(
        "<HHBB2x8sII", image.objects[obj], ddb + 4)
    if (sdk, device, major, minor, name, init_order) != (0x40a, 0, 3, 10, b"WKNWPA  ", 0x54006000):
        raise ValueError("invalid WKNWPA descriptor")
    if ddb + 0x50 > size or not image.pointer(obj * LE.BASE + ddb + 0x18):
        raise ValueError("incomplete DDB or missing control procedure fixup")
    if not obj * LE.BASE <= control < obj * LE.BASE + size:
        raise ValueError("control procedure must be in the locked object")


if __name__ == "__main__":
    path = Path(sys.argv[1])
    try:
        check_image(path.read_bytes())
    except (error, IndexError, OSError, ValueError) as exc:
        sys.exit("%s: %s" % (path, exc))
    print("%s: dynamic VxD with a locked DDB and control procedure" % path)
