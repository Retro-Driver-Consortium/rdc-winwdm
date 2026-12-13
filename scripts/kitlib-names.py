#!/usr/bin/env python3
"""Lists the names an import library of a kit (WDK 7.1 ntoskrnl.lib, hal.lib)
holds, one undecorated name a line, sorted (design record 0088, section 2).

usage: kitlib-names.py LIB [--dll ntoskrnl.exe]

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import re
import struct
import sys


def names(path, dll=None):
    data = open(path, 'rb').read()
    if data[:8] != b'!<arch>\n':
        raise SystemExit('not an archive: ' + path)
    pos = 8
    out = set()
    while pos + 60 <= len(data):
        size = int(data[pos + 48:pos + 58].decode().strip())
        body = data[pos + 60:pos + 60 + size]
        pos += 60 + size + (size & 1)
        if len(body) < 20:
            continue
        sig1, sig2, _, _, _, osize, _, flags = struct.unpack_from('<HHHHIIHH', body, 0)
        if sig1 != 0 or sig2 != 0xFFFF:
            continue
        rest = body[20:20 + osize]
        if len(rest) != osize or osize != len(body) - 20:
            raise SystemExit('bad import object in ' + path)
        parts = rest.split(bytes([0]))
        if len(parts) < 3:
            raise SystemExit('bad import object strings in ' + path)
        sym = parts[0].decode('ascii', 'replace')
        mod = parts[1].decode('ascii', 'replace')
        if dll and mod.lower() != dll.lower():
            continue
        kind = (flags >> 2) & 7            # 0 ordinal, 1 name, 2 no prefix, 3 undecorate
        if kind == 0:
            continue                       # by ordinal, no name
        if kind in (2, 3) and sym[:1] in ('?', '@', '_'):
            sym = sym[1:]
        if kind == 3:
            sym = sym.split('@', 1)[0]
        out.add(sym)
    return sorted(out)


def main(argv):
    dll = None
    if '--dll' in argv:
        i = argv.index('--dll')
        dll = argv[i + 1]
        del argv[i:i + 2]
    for n in names(argv[1], dll):
        sys.stdout.buffer.write((n + '\n').encode('ascii'))


if __name__ == '__main__':
    main(sys.argv)
