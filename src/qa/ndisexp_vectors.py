"""Build loaded-image vectors and read them with the offline export oracle.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import struct
import sys

from vxd_export_tables import ADD_EXPORT_TABLE, LE, pushes, tables


def fixture(base=40, damage=None, first_index=2):
    """The C test's good image, with the operand fixups kept for the oracle."""
    image = LE.__new__(LE)
    image.objects = {k: bytearray(512) for k in range(1, 4)}
    image.fixups = set()
    data = image.objects[2]

    def register(k, pos, table, module, ordinal_base, functions, names, export_list=0):
        code = image.objects[k]
        data[table + 4:table + 5 + len(module)] = module + b"\0"
        for i, name in enumerate(names):
            at = table + 0x60 + 0x10 * i
            data[at:at + len(name) + 1] = name + b"\0"
        start = 2 * LE.BASE + table
        struct.pack_into("<II", data, table + 0x20, start + 0x60, start + 0x70)
        data[table + 0x30] = functions - 1
        for i in range(functions):
            target = k * LE.BASE + (0x21 if k == 1 else 0x19) + i
            struct.pack_into("<I", data, table + 0x40 + 4 * i, target)

        args = (export_list, start + 0x40, start + 0x30, start + 0x20,
                ordinal_base, len(names), functions, start + 4, start + 0x50)
        for i, value in enumerate(args):
            pointer = i in (1, 2, 3, 7, 8)
            if pointer:
                image.fixups.add((k, pos + 1))
            if i == damage and k == 3:
                code[pos:pos + 2] = bytes((0x50 if i else 0x90, 0))
                pos += 2
            elif pointer or i == 4 and ordinal_base > 127:
                code[pos:pos + 5] = b"\x68" + struct.pack("<I", value)
                pos += 5
            else:
                code[pos:pos + 2] = bytes((0x6A, value & 0xFF))
                pos += 2
        code[pos:pos + len(ADD_EXPORT_TABLE)] = ADD_EXPORT_TABLE
        return pos + len(ADD_EXPORT_TABLE)

    register(1, 0, 0, b"nDiS.SyS", base, 3, (b"NdisZeta", b"Ndisalpha"))
    data[0x30] = first_index
    register(1, 100, 128, b"ndis.sys.more", 90, 1, (b"Ignored",))
    end = register(3, 45, 256, b"NDIS.SYS", 12, 2, (b"NdisAlpha",), 0xFFFFFF80)
    del image.objects[3][end:]
    data[0x1E0:0x1E0 + len(ADD_EXPORT_TABLE)] = ADD_EXPORT_TABLE
    return image


def expected(image):
    """Use the oracle's calls and names, then read its indexes and addresses."""
    # The offline reader scans every object. Only code registrations are
    # relevant to the runtime decoder.
    calls = iter(tables(image))
    result = []
    layer_base = 0
    for k, code in sorted(image.objects.items()):
        site = code.find(ADD_EXPORT_TABLE)
        while site >= 0:
            module, names = next(calls)
            if k == 2:
                site = code.find(ADD_EXPORT_TABLE, site + 1)
                continue
            if module is None:
                return None
            if module.lower() == "ndis.sys":
                args = [value for value, _ in pushes(image, k, site)]
                addr_array, ord_array, base = args[1], args[2], args[4]
                layer_base = max(layer_base, base + args[6])
                for i, name in enumerate(names):
                    buf = image.objects[ord_array // LE.BASE]
                    index, = struct.unpack_from("<H", buf, ord_array % LE.BASE + 2 * i)
                    result.append((name.encode("ascii"), base + index,
                                   image.dword(addr_array + 4 * index)))
            site = code.find(ADD_EXPORT_TABLE, site + 1)
    assert next(calls, None) is None
    return sorted(result), layer_base


def vector(image, want):
    blocks = [(k * LE.BASE, int(k in (1, 3)), buf) for k, buf in image.objects.items()]
    blocks.append((0xFFFFFF80, 0, bytes(128)))
    yield struct.pack("<I", len(blocks))
    for address, code, buf in blocks:
        yield struct.pack("<III", address, len(buf), code)
        yield buf
    if want is None:
        yield struct.pack("<I", 1)
    else:
        entries, layer_base = want
        yield struct.pack("<III", 0, len(entries), layer_base)
        for name, ordinal, address in entries:
            yield struct.pack("<III", ordinal, address, len(name))
            yield name


def main(output):
    fixtures = [(fixture(), True), (fixture(0x006A6800, first_index=1), True),
                (fixture(damage=4), False), (fixture(damage=0), False)]
    parts = [struct.pack("<I", len(fixtures))]
    for image, readable in fixtures:
        want = expected(image)
        assert (want is not None) == readable
        if readable:
            assert len(want[0]) == 3
        parts.extend(vector(image, want))
    Path(output).write_bytes(b"".join(parts))
    print("ndisexp_vectors: %d oracle vectors written" % len(fixtures))


if __name__ == "__main__":
    main(sys.argv[1])
