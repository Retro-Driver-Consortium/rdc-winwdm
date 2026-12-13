#!/usr/bin/env python3
"""Draw and check the Setup icon.

    python setupicons.py                 write setup.ico beside this script
    python setupicons.py --out PATH --preview DIR
    python setupicons.py selftest [--out PATH]

The icon holds 32- and 16-pixel VGA images with 1-bit transparency masks.
The previews render the same drawing at 16, 32 and 48 pixels, each enlarged
eight times on grey. Only the Python standard library is used.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import struct
import zlib
from pathlib import Path


VGA = [(0, 0, 0), (0, 0, 128), (0, 128, 0), (0, 128, 128), (128, 0, 0),
       (128, 0, 128), (128, 128, 0), (192, 192, 192), (128, 128, 128),
       (0, 0, 255), (0, 255, 0), (0, 255, 255), (255, 0, 0), (255, 0, 255),
       (255, 255, 0), (255, 255, 255)]
VGA_DIB = b''.join(bytes((b, g, r, 0)) for r, g, b in VGA)
SIZES = (32, 16)
ICON = Path(__file__).with_name('setup.ico')
DESCRIPTION = 'A teal floppy rises from an open gold Setup box with a pinned chip on its front.'


def draw(size):
    """Rasterize the drawing at the requested size in a 16-unit square."""
    grid = [[None] * size for _ in range(size)]

    def polygon(colour, *points):
        edges = list(zip(points, points[1:] + points[:1]))
        for y, row in enumerate(grid):
            py = (y + 0.5) * 16 / size
            crossings = sorted(x1 + (py - y1) * (x2 - x1) / (y2 - y1)
                               for (x1, y1), (x2, y2) in edges
                               if min(y1, y2) <= py < max(y1, y2))
            for left, right in zip(crossings[::2], crossings[1::2]):
                for x in range(size):
                    if left <= (x + 0.5) * 16 / size < right:
                        row[x] = colour

    def rect(colour, left, top, right, bottom):
        polygon(colour, (left, top), (right, top), (right, bottom), (left, bottom))

    # The box opening sits behind the disk. The bright left rim breaks the
    # silhouette where the dark outline of the disk meets the box.
    polygon(0, (1, 8), (4, 6), (12, 6), (15, 8), (15, 13),
            (11, 15), (1, 15))
    polygon(6, (2, 8), (4, 7), (12, 7), (14, 8), (11, 10), (2, 10))
    polygon(14, (2, 8), (4, 7), (5, 7), (3, 8))

    # The clipped corner, metal shutter and lighter left edge identify the disk.
    polygon(0, (4, 1), (10, 1), (12, 3), (12, 10), (4, 10))
    polygon(3, (5, 2), (10, 2), (11, 3), (11, 9), (5, 9))
    rect(11, 5, 2, 6, 8)
    rect(7, 7, 2, 10, 5)
    rect(15, 7, 2, 8, 5)
    rect(8, 9, 2, 10, 4)
    rect(11, 6, 7, 10, 8)

    # The front lip overlaps the disk. The angled seam gives the box depth.
    polygon(0, (1, 8), (15, 8), (11, 11), (1, 11))
    polygon(6, (12, 10), (14, 9), (14, 13), (12, 14))
    rect(14, 2, 9, 11, 14)
    rect(15, 2, 9, 11, 10)

    # Two pins per side leave a one-pixel gap at the smallest size.
    for y in (10, 12):
        rect(8, 3, y, 10, y + 1)
    rect(0, 4, 10, 9, 13)
    rect(3, 5, 10, 9, 12)
    rect(11, 5, 10, 6, 11)
    return grid


def image(grid):
    """Pack one bottom-up 4-bit DIB with a DWORD-aligned AND mask."""
    size = len(grid)
    xor_stride = (size + 7) // 8 * 4
    and_stride = (size + 31) // 32 * 4
    xor = bytearray()
    mask = bytearray()
    for row in reversed(grid):
        packed = bytearray(xor_stride)
        transparent = bytearray(and_stride)
        for x, colour in enumerate(row):
            if colour is None:
                transparent[x // 8] |= 0x80 >> (x % 8)
            else:
                packed[x // 2] |= colour << (0 if x % 2 else 4)
        xor.extend(packed)
        mask.extend(transparent)
    header = struct.pack('<IiiHHIIiiII', 40, size, size * 2, 1, 4, 0,
                         len(xor), 0, 0, 16, 0)
    return header + VGA_DIB + xor + mask


def build():
    entries = []
    images = []
    offset = 6 + 16 * len(SIZES)
    for size in SIZES:
        dib = image(draw(size))
        entries.append(struct.pack('<BBBBHHII', size, size, 16, 0, 1, 4,
                                   len(dib), offset))
        images.append(dib)
        offset += len(dib)
    return struct.pack('<HHH', 0, 1, len(images)) + b''.join(entries + images)


def png(grid, scale=8):
    size = len(grid) * scale
    background = (176, 176, 176)
    raw = bytearray()
    for row in grid:
        line = b''.join(bytes(background if c is None else VGA[c]) * scale
                        for c in row)
        raw.extend((b'\x00' + line) * scale)

    def chunk(kind, body):
        crc = zlib.crc32(kind + body)
        return struct.pack('>I', len(body)) + kind + body + struct.pack('>I', crc)

    header = struct.pack('>IIBBBBB', size, size, 8, 2, 0, 0, 0)
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', header) +
            chunk(b'IDAT', zlib.compress(bytes(raw), 9)) + chunk(b'IEND', b''))


def check_icon(data):
    """Verify the kit directory layout and decode the pixels and mask."""
    if struct.unpack_from('<HHH', data) != (0, 1, len(SIZES)):
        raise ValueError('invalid icon directory')
    end = 6 + 16 * len(SIZES)
    for i, size in enumerate(SIZES):
        entry = struct.unpack_from('<BBBBHHII', data, 6 + 16 * i)
        xor_size = size * size // 2
        mask_size = size * 4
        length = 40 + len(VGA_DIB) + xor_size + mask_size
        if entry != (size, size, 16, 0, 1, 4, length, end):
            raise ValueError('invalid %d-pixel directory entry' % size)
        header = struct.unpack_from('<IiiHHIIiiII', data, end)
        if header != (40, size, size * 2, 1, 4, 0, xor_size, 0, 0, 16, 0):
            raise ValueError('invalid %d-pixel bitmap header' % size)
        pixels = end + 40 + len(VGA_DIB)
        if data[end + 40:pixels] != VGA_DIB:
            raise ValueError('invalid VGA palette')
        for y, row in enumerate(reversed(draw(size))):
            for x, expected in enumerate(row):
                pair = data[pixels + y * (size // 2) + x // 2]
                colour = pair & 15 if x % 2 else pair >> 4
                mask = data[pixels + xor_size + y * 4 + x // 8]
                transparent = bool(mask & (0x80 >> (x % 8)))
                if (transparent, colour) != (expected is None, expected or 0):
                    raise ValueError('%d-pixel image differs at %d,%d' %
                                     (size, x, size - 1 - y))
        end += length
    if end != len(data):
        raise ValueError('unexpected data after the icon images')


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('mode', nargs='?', choices=['selftest'])
    parser.add_argument('--out', type=Path, default=ICON, metavar='PATH')
    parser.add_argument('--preview', type=Path, metavar='DIR')
    args = parser.parse_args()
    if args.mode == 'selftest':
        try:
            data = args.out.read_bytes()
            check_icon(data)
            if data != build():
                raise ValueError('icon differs from the drawing; run setupicons.py')
        except (ValueError, OSError, struct.error, IndexError) as error:
            print('FAIL setupicons: %s' % error)
            return 1
        print('PASS setupicons: 32- and 16-pixel VGA images and masks')
        return 0

    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_bytes(build())
    if args.preview:
        args.preview.mkdir(parents=True, exist_ok=True)
        for size in (16, 32, 48):
            (args.preview / ('setup-%dx8.png' % size)).write_bytes(png(draw(size)))
    print(DESCRIPTION)
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
