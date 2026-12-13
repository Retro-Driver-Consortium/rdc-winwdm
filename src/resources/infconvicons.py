#!/usr/bin/env python3
"""Draw the icon of INFCONV.EXE, RDC INF Converter, and check it.

    python3 infconvicons.py                 write infconv.ico beside this script
    python3 infconvicons.py selftest        check infconv.ico against the drawing (make check)
    python3 infconvicons.py --preview DIR   also write PNG previews, magnified 8 times

The motif is "an INF in, a converted INF out": a sheet of paper with a
turned-down corner and lines of text, and a green arrow leaving it to the
right. The drawing is made here from rectangles and lines, nowhere else.

The icon holds four images: 32 by 32 and 16 by 16 in 16 colours (4 bits a
pixel, the standard VGA palette, the form every system from NT 3.1 and
Windows 95 on reads), then the same sizes in 256 colours (8 bits a pixel),
where the paper is shaded and the arrow has a lighter edge; systems that
show 256 colours or more take those. Each image has a 1-bit mask. It is
resource 1 of src/qa/infconv/infconv.rc, the first icon, so the shell shows
it for the program, and the window's class icon. Only the Python standard
library is used.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import struct
import sys
import zlib
from pathlib import Path

OUT = Path(__file__).resolve().parent
NAME = 'infconv.ico'

VGA = [(0, 0, 0), (0, 0, 128), (0, 128, 0), (0, 128, 128), (128, 0, 0),
       (128, 0, 128), (128, 128, 0), (192, 192, 192), (128, 128, 128),
       (0, 0, 255), (0, 255, 0), (0, 255, 255), (255, 0, 0), (255, 0, 255),
       (255, 255, 0), (255, 255, 255)]
# The 256-colour palette: the 16 VGA colours first, then the shades the
# 256-colour images add; the rest black.
EXTRA = [(236, 236, 228), (216, 216, 208), (64, 168, 64), (144, 216, 128)]
PALETTE256 = VGA + EXTRA + [(0, 0, 0)] * (256 - len(VGA) - len(EXTRA))

# The parts of the drawing and their colour in each depth (palette indexes).
#   outline, paper, paper shade, fold, text, arrow, arrow edge, arrow outline
COLOURS16 = {'o': 0, 'p': 15, 'q': 15, 'f': 7, 't': 8, 'a': 2, 'e': 10, 'n': 0}
COLOURS256 = {'o': 0, 'p': 15, 'q': 16, 'f': 17, 't': 8, 'a': 18, 'e': 19, 'n': 0}


def draw(size):
    """The size by size grid of part letters, None where transparent."""
    g = [[None] * size for _ in range(size)]

    def put(x, y, c):
        if 0 <= x < size and 0 <= y < size:
            g[y][x] = c

    def r(v):
        return int(round(v * size / 32.0))
    # The sheet: left, top, right, bottom; the top right corner (k pixels)
    # turned down along a diagonal.
    x0, y0, x1, y1, k = r(2), r(1), r(21), r(30), max(3, r(7))
    fx = x1 - k                                     # where the fold starts
    for y in range(y0, y1 + 1):
        for x in range(x0, x1 + 1):
            if x > fx and y < y0 + k and x - fx > y - y0:
                continue                            # the corner turned away
            put(x, y, 'p' if x < x1 - r(4) else 'q')
    for x in range(x0, fx + 1):
        put(x, y0, 'o')
    for x in range(x0, x1 + 1):
        put(x, y1, 'o')
    for y in range(y0, y1 + 1):
        put(x0, y, 'o')
    for y in range(y0 + k, y1 + 1):
        put(x1, y, 'o')
    for i in range(k + 1):
        put(fx + i, y0 + i, 'o')                    # the fold's diagonal
    for y in range(y0 + 1, y0 + k):                 # the flap under it
        for x in range(fx + 1, fx + (y - y0)):
            put(x, y, 'f')
    for x in range(fx, x1 + 1):
        put(x, y0 + k, 'o')
    for y in range(y0, y0 + k + 1):
        put(fx, y, 'o')
    # Lines of text, clear of the flap and of the edges.
    step = 4 if size >= 32 else 2
    for n, y in enumerate(range(y0 + step, y1 - 1, step)):
        right = fx - 2 if y <= y0 + k else x1 - 2
        if n % 3 == 2:
            right -= r(5)
        for x in range(x0 + 2, right + 1):
            put(x, y, 't')
    # The arrow out to the right: a shaft, a head to the tip at the right
    # edge, a lighter top edge, an outline.
    cy = r(19)
    half = 2 if size >= 32 else 1
    head = r(8)
    tip = size - 1
    hb = tip - head                                 # the head's base
    sx = r(9)
    for y in range(cy - half, cy + half + 1):
        for x in range(sx, hb + 1):
            put(x, y, 'a')
    for i in range(head + 1):
        for y in range(cy - (head - i), cy + (head - i) + 1):
            put(hb + i, y, 'a')
    for x in range(sx, hb + 1):
        put(x, cy - half, 'e')
    for i in range(head):
        put(hb + i, cy - (head - i), 'e')
    for x in range(sx, hb):
        put(x, cy - half - 1, 'n')
        put(x, cy + half + 1, 'n')
    for y in range(cy - half - 1, cy + half + 2):
        put(sx - 1, y, 'n')
    for i in range(head + 1):
        put(hb + i, cy - (head - i) - 1, 'n')
        put(hb + i, cy + (head - i) + 1, 'n')
    for y in range(cy - head - 1, cy - half):
        put(hb - 1, y, 'n')
    for y in range(cy + half + 1, cy + head + 2):
        put(hb - 1, y, 'n')
    put(tip, cy, 'a')
    return g


def pixels(grid, colours):
    return [[None if c is None else colours[c] for c in row] for row in grid]


def image(px, bits):
    """One icon image: BITMAPINFOHEADER, the palette, the XOR bits and the
    AND mask, rows bottom up, each padded to 4 bytes."""
    size = len(px)
    palette = VGA if bits == 4 else PALETTE256
    xor_stride = (size * bits + 31) // 32 * 4
    and_stride = (size + 31) // 32 * 4
    xor = bytearray()
    mask = bytearray()
    for row in reversed(px):
        line = bytearray(xor_stride)
        m = bytearray(and_stride)
        for x, v in enumerate(row):
            if v is None:
                m[x // 8] |= 0x80 >> (x % 8)
                v = 0
            if bits == 4:
                line[x // 2] |= v if x % 2 else v << 4
            else:
                line[x] = v
        xor.extend(line)
        mask.extend(m)
    header = struct.pack('<IiiHHIIiiII', 40, size, size * 2, 1, bits, 0, len(xor) + len(mask), 0, 0, 0, 0)
    return header + b''.join(bytes((b, g, r, 0)) for r, g, b in palette) + bytes(xor) + bytes(mask)


IMAGES = ((32, 4), (16, 4), (32, 8), (16, 8))


def build():
    """(.ico bytes, {(size, bits): pixels})"""
    made = {}
    for size, bits in IMAGES:
        made[(size, bits)] = pixels(draw(size), COLOURS16 if bits == 4 else COLOURS256)
    datas = [image(made[i], i[1]) for i in IMAGES]
    entries = []
    offset = 6 + 16 * len(datas)
    for (size, bits), data in zip(IMAGES, datas):
        entries.append(struct.pack('<BBBBHHII', size, size, 16 if bits == 4 else 0, 0, 1, bits, len(data), offset))
        offset += len(data)
    return struct.pack('<HHH', 0, 1, len(datas)) + b''.join(entries) + b''.join(datas), made


def parse(data):
    """{(size, bits): pixels} read back from .ico bytes."""
    reserved, kind, count = struct.unpack_from('<HHH', data, 0)
    if reserved or kind != 1:
        raise ValueError('not an icon file')
    out = {}
    for n in range(count):
        w, h, _, _, _, bits, length, offset = struct.unpack_from('<BBBBHHII', data, 6 + 16 * n)
        hsize, width, height, _, bpp = struct.unpack_from('<IiiHH', data, offset)
        if hsize != 40 or width != w or height != 2 * h or bpp != bits:
            raise ValueError('entry %d: header does not match the directory' % n)
        colours = 1 << bpp
        pix = offset + 40 + 4 * colours
        xor_stride = (w * bpp + 31) // 32 * 4
        and_stride = (w + 31) // 32 * 4
        if pix + h * (xor_stride + and_stride) != offset + length:
            raise ValueError('entry %d: size does not match' % n)
        px = [[None] * w for _ in range(h)]
        for row in range(h):
            y = h - 1 - row
            for x in range(w):
                if bpp == 4:
                    b = data[pix + row * xor_stride + x // 2]
                    v = b & 15 if x % 2 else b >> 4
                else:
                    v = data[pix + row * xor_stride + x]
                t = data[pix + h * xor_stride + row * and_stride + x // 8] & (0x80 >> (x % 8))
                if t and v:
                    raise ValueError('entry %d: a transparent pixel at %d,%d has colour %d' % (n, x, y, v))
                px[y][x] = None if t else v
        out[(w, bpp)] = px
    return out


def png(px, bits, scale=8, background=(192, 192, 192)):
    palette = VGA if bits == 4 else PALETTE256
    size = len(px)
    raw = bytearray()
    for row in px:
        line = bytearray([0])
        for v in row:
            line.extend(bytes(background if v is None else palette[v]) * scale)
        raw.extend(bytes(line) * scale)

    def chunk(kind, body):
        return struct.pack('>I', len(body)) + kind + body + struct.pack('>I', zlib.crc32(kind + body) & 0xffffffff)
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', size * scale, size * scale, 8, 2, 0, 0, 0)) +
            chunk(b'IDAT', zlib.compress(bytes(raw), 9)) + chunk(b'IEND', b''))


def selftest():
    data, made = build()
    tracked = (OUT / NAME).read_bytes()
    failures = 0
    if tracked != data:
        print('FAIL %s differs from the drawing; run infconvicons.py' % NAME)
        failures += 1
    if parse(data) != made:
        print('FAIL the icon does not read back as drawn')
        failures += 1
    for (size, bits), px in made.items():
        drawn = sum(v is not None for row in px for v in row)
        if not size * size // 3 < drawn < size * size:
            print('FAIL %dx%d %d-bit: %d pixels drawn' % (size, size, bits, drawn))
            failures += 1
    rc = (OUT.parent / 'qa' / 'infconv' / 'infconv.rc').read_text(encoding='ascii')
    first = [l.split() for l in rc.splitlines() if len(l.split()) == 3 and l.split()[1] == 'ICON']
    if not first or first[0][0] != '1' or first[0][2].strip('"').replace('\\', '/') != 'resources/' + NAME:
        print('FAIL infconv.rc does not name %s as icon 1' % NAME)
        failures += 1
    print('infconvicons: %d images, %d failures' % (len(made), failures))
    return 1 if failures else 0


def main(argv):
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument('mode', nargs='?', choices=['selftest'], help='check the tracked .ico file (make check)')
    p.add_argument('--preview', metavar='DIR', help='also write PNG previews, magnified 8 times, into DIR')
    a = p.parse_args(argv)
    if a.mode == 'selftest':
        return selftest()
    data, made = build()
    (OUT / NAME).write_bytes(data)
    if a.preview:
        folder = Path(a.preview)
        folder.mkdir(parents=True, exist_ok=True)
        for (size, bits), px in made.items():
            (folder / ('infconv-%d-%d.png' % (size, bits))).write_bytes(png(px, bits))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
