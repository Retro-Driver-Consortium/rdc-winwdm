"""Check the assembled WKCMSS descriptor, dispatch and CONFIGMG thunks.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import struct
import sys


def check(data):
    def word32(offset):
        return struct.unpack_from('<I', data, offset)[0]

    le = word32(0x3c)
    assert data[le:le + 2] == b'LE', 'expected an LE image'
    entries = le + word32(le + 0x5c)
    # Ordinal one exports the DDB at offset zero of the first LE object.
    assert data[entries:entries + 9] == bytes.fromhex('01 03 01 00 01 00 00 00 00')
    ddb = word32(le + 0x80)
    assert data[ddb:ddb + 20] == struct.pack('<IHHBBH8s', 0, 0x400, 0, 1, 0, 0, b'WKCMSS  ')
    assert struct.unpack_from('<5I', data, ddb + 60) == (
        0x50726576, 80, 0x52737631, 0x52737632, 0x52737633)
    control = ddb + word32(ddb + 24)
    assert control == ddb + 80
    # W32_DEVICEIOCONTROL, DIOCParams+12, and the pushad save slot for EAX.
    assert data[control:control + 10] == bytes.fromhex('83 f8 23 75 12 60 fc ff 76 0c')
    assert data[control + 10] == 0xe8
    assert data[control + 15:control + 25] == bytes.fromhex('83 c4 04 89 44 24 1c 61 f8 c3')

    offset = control + 25
    # Push cdecl arguments from last to first and discard them after int 20h.
    for ordinal, count in ((2, 3), (4, 3), (5, 3), (7, 4), (0x36, 4),
                           (0x40, 2), (0x41, 2), (0x4e, 3)):
        pushes = b''.join(bytes((0xff, 0x75, 4 + 4 * i)) for i in range(count, 0, -1))
        service = b'\xcd\x20' + struct.pack('<HH', ordinal, 0x33)
        cleanup = bytes((0x8d, 0x64, 0x24, 4 * count, 0x5d, 0xc3))
        thunk = b'\x55\x89\xe5' + pushes + service + cleanup
        assert data[offset:offset + len(thunk)] == thunk, f'CONFIGMG thunk {ordinal:02x}'
        offset += len(thunk)


if __name__ == '__main__':
    if sys.argv[1:] != ['selftest']:
        raise SystemExit('usage: cmss_abi_test.py selftest')
    image = Path(__file__).resolve().parents[1] / 'build/WKCMSS.VXD'
    if image.is_file():
        check(image.read_bytes())
        print('cmss_abi_test: descriptor, control and eight CONFIGMG thunks passed')
    else:
        print('cmss_abi_test: WKCMSS.VXD not built, not read')
