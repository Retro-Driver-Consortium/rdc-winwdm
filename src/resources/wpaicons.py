#!/usr/bin/env python3
"""Draw the icons of WKWPA.EXE, the Wireless networks window, from the pixel
grids below, and check them.

    python3 wpaicons.py                 write the four .ico files beside this script
    python3 wpaicons.py selftest        check the .ico files against the grids (make check)
    python3 wpaicons.py --preview DIR   also write PNG previews, magnified 8 times

Each icon holds two images, 32 by 32 and 16 by 16, in 16 colours (4 bits a
pixel, the standard VGA palette) with a 1-bit mask, the form every system
from NT 3.1 and Windows 95 on reads. The artwork is drawn here and nowhere
else: an antenna on a small radio box, with radio waves.

    wkwpa.ico    the program: blue waves, a padlock (resource 1, the window's
                 and the shortcut's icon)
    wpaoff.ico   notification area, not connected or no adapter: no waves, a red cross
    wpabusy.ico  notification area, looking for networks or connecting: two olive waves
    wpaon.ico    notification area, connected: three green waves

Resource numbers are those of src/wpa/prog/wkwpa.rc: 1 the program, then
2, 3 and 4 the notification-area icons in the order of WKUI_TRAY_OFF,
WKUI_TRAY_BUSY and WKUI_TRAY_ON (src/wpa/prog/wkwpaui.h). Only the Python
standard library is used.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import os
import struct
import sys
import tempfile
import zlib
from pathlib import Path

OUT = Path(__file__).resolve().parent
RC = OUT.parent / 'wpa' / 'prog' / 'wkwpa.rc'

PALETTE = [(0, 0, 0), (0, 0, 128), (0, 128, 0), (0, 128, 128), (128, 0, 0),
           (128, 0, 128), (128, 128, 0), (192, 192, 192), (128, 128, 128),
           (0, 0, 255), (0, 255, 0), (0, 255, 255), (255, 0, 0), (255, 0, 255),
           (255, 255, 0), (255, 255, 255)]
# One letter a palette entry; '.' is transparent (mask 1, colour 0).
COLOURS = {'K': 0, 'N': 1, 'G': 2, 'T': 3, 'M': 4, 'P': 5, 'O': 6, 'S': 7,
           'D': 8, 'B': 9, 'L': 10, 'C': 11, 'R': 12, 'Q': 13, 'Y': 14, 'W': 15}

# ---- 16 by 16 --------------------------------------------------------------
# Waves: i inner, m middle, o outer; each icon gives the letters their colour.
WAVES16 = [
    '..o..........o..',
    '.o..m......m..o.',
    '.o.m..i..i..m.o.',
    '.o.m.i....i.m.o.',
    '.o.m.i....i.m.o.',
    '.o.m..i..i..m.o.',
    '.o..m......m..o.',
    '..o..........o..',
    '................',
    '................',
    '................',
    '................',
    '................',
    '................',
    '................',
    '................',
]
# The antenna and its box; @ is the box's lamp, coloured by each icon.
RADIO16 = [
    '................',
    '................',
    '................',
    '.......RR.......',
    '.......MM.......',
    '.......DK.......',
    '.......DK.......',
    '.......DK.......',
    '.......DK.......',
    '.......DK.......',
    '.......DK.......',
    '.KKKKKKKKKKKKKK.',
    '.KBBBBBBBBBBBBK.',
    '.KN@@NNSNSNSNNK.',
    '.KNNNNNNNNNNNNK.',
    '.KKKKKKKKKKKKKK.',
]
CROSS16 = [
    '..........RR..RR',
    '...........RRRR.',
    '............RR..',
    '...........RRRR.',
    '..........RR..RR',
    '................',
    '................',
    '................',
    '................',
    '................',
    '................',
    '................',
    '................',
    '................',
    '................',
    '................',
]
LOCK16 = [
    '................',
    '................',
    '................',
    '................',
    '................',
    '................',
    '................',
    '................',
    '................',
    '...........KK...',
    '..........K..K..',
    '..........K..K..',
    '.........KKKKKK.',
    '.........KYWYYK.',
    '.........KYYYOK.',
    '.........KKKKKK.',
]

# ---- 32 by 32 --------------------------------------------------------------
WAVES32 = [
    '.....oo..................oo.....',
    '....oo....................oo....',
    '...oo...mm............mm...oo...',
    '...oo..mm..............mm..oo...',
    '..oo..mm................mm..oo..',
    '..oo..mm...ii......ii...mm..oo..',
    '..oo..mm..ii........ii..mm..oo..',
    '..oo..mm..ii........ii..mm..oo..',
    '..oo..mm..ii........ii..mm..oo..',
    '..oo..mm..ii........ii..mm..oo..',
    '..oo..mm..ii........ii..mm..oo..',
    '..oo..mm..ii........ii..mm..oo..',
    '..oo..mm...ii......ii...mm..oo..',
    '..oo..mm................mm..oo..',
    '...oo..mm..............mm..oo...',
    '...oo...mm............mm...oo...',
    '....oo....................oo....',
    '.....oo..................oo.....',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
]
RADIO32 = [
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '...............RR...............',
    '..............RWRR..............',
    '..............RRRM..............',
    '...............MM...............',
    '...............DK...............',
    '...............DK...............',
    '...............DK...............',
    '...............DK...............',
    '...............DK...............',
    '...............DK...............',
    '...............DK...............',
    '...............DK...............',
    '...............DK...............',
    '...............DK...............',
    '...............DK...............',
    '...............DK...............',
    '...KKKKKKKKKKKKKKKKKKKKKKKKKK...',
    '...KBBBBBBBBBBBBBBBBBBBBBBBBK...',
    '...KNNNNNNNNNNNNNNNNNNNNNNNNK...',
    '...KNN@@@NNNNNSNSNSNSNSNSNNNK...',
    '...KNN@@@NNNNNSNSNSNSNSNSNNNK...',
    '...KNNNNNNNNNNSNSNSNSNSNSNNNK...',
    '...KNNNNNNNNNNNNNNNNNNNNNNNNK...',
    '...KNNNNNNNNNNNNNNNNNNNNNNNNK...',
    '...KKKKKKKKKKKKKKKKKKKKKKKKKK...',
    '....KK..................KK......',
]
CROSS32 = [
    '.....................RR......RR.',
    '.....................RRR....RRR.',
    '......................RRR..RRR..',
    '.......................RRRRRR...',
    '........................RRRR....',
    '........................RRRR....',
    '.......................RRRRRR...',
    '......................RRR..RRR..',
    '.....................RRR....RRR.',
    '.....................RR......RR.',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
]
LOCK32 = [
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '................................',
    '.........................KKKK...',
    '........................KDSSDK..',
    '.......................KDK..KDK.',
    '.......................KDK..KDK.',
    '.......................KDK..KDK.',
    '......................KKKKKKKKKK',
    '......................KYWYYYYYOK',
    '......................KYYYKKYYOK',
    '......................KYYYKKYYOK',
    '......................KYYYKKYYOK',
    '......................KYYYYYYYOK',
    '......................KOOOOOOOOK',
    '......................KKKKKKKKKK',
]

# (file, resource number, the layers of each size bottom first, each layer a
# grid and its recolouring)
ICONS = [
    ('wkwpa', 1, {32: [(WAVES32, {'i': 'B', 'm': 'B', 'o': 'B'}), (RADIO32, {'@': 'L'}), (LOCK32, {})],
                  16: [(WAVES16, {'i': 'B', 'm': 'B', 'o': 'B'}), (RADIO16, {'@': 'L'}), (LOCK16, {})]}),
    ('wpaoff', 2, {32: [(RADIO32, {'@': 'R'}), (CROSS32, {})],
                   16: [(RADIO16, {'@': 'R'}), (CROSS16, {})]}),
    ('wpabusy', 3, {32: [(WAVES32, {'i': 'O', 'm': 'O', 'o': '.'}), (RADIO32, {'@': 'Y'})],
                    16: [(WAVES16, {'i': 'O', 'm': 'O', 'o': '.'}), (RADIO16, {'@': 'Y'})]}),
    ('wpaon', 4, {32: [(WAVES32, {'i': 'G', 'm': 'G', 'o': 'G'}), (RADIO32, {'@': 'L'})],
                  16: [(WAVES16, {'i': 'G', 'm': 'G', 'o': 'G'}), (RADIO16, {'@': 'L'})]}),
]
SIZES = (32, 16)


def compose(layers, size):
    """The size by size grid of palette indexes, None where transparent."""
    pixels = [[None] * size for _ in range(size)]
    for grid, recolour in layers:
        if len(grid) != size or any(len(row) != size for row in grid):
            raise ValueError('a grid of size %d is not %d by %d' % (size, size, size))
        for y, row in enumerate(grid):
            for x, ch in enumerate(row):
                ch = recolour.get(ch, ch)
                if ch == '.':
                    continue
                if ch not in COLOURS:
                    raise ValueError('grid letter %r at %d,%d has no colour' % (ch, x, y))
                pixels[y][x] = COLOURS[ch]
    return pixels


def image(pixels):
    """One icon image: BITMAPINFOHEADER, the palette, the XOR bits (4 bpp) and
    the AND mask (1 bpp), rows bottom up, each padded to 4 bytes."""
    size = len(pixels)
    xor_stride = (size * 4 + 31) // 32 * 4
    and_stride = (size + 31) // 32 * 4
    xor = bytearray()
    mask = bytearray()
    for row in reversed(pixels):
        line = bytearray(xor_stride)
        bits = bytearray(and_stride)
        for x, v in enumerate(row):
            if v is None:
                bits[x // 8] |= 0x80 >> (x % 8)
                v = 0
            line[x // 2] |= v if x % 2 else v << 4
        xor.extend(line)
        mask.extend(bits)
    header = struct.pack('<IiiHHIIiiII', 40, size, size * 2, 1, 4, 0, len(xor) + len(mask), 0, 0, 0, 0)
    return header + b''.join(bytes((b, g, r, 0)) for r, g, b in PALETTE) + bytes(xor) + bytes(mask)


def ico(sizes):
    """The .ico file of the composed images, largest first."""
    images = [image(sizes[s]) for s in SIZES]
    entries = []
    offset = 6 + 16 * len(images)
    for s, data in zip(SIZES, images):
        entries.append(struct.pack('<BBBBHHII', s, s, 16, 0, 1, 4, len(data), offset))
        offset += len(data)
    return struct.pack('<HHH', 0, 1, len(images)) + b''.join(entries) + b''.join(images)


def build():
    """{file name: (resource number, .ico bytes, {size: pixels})}"""
    made = {}
    for name, number, layers in ICONS:
        sizes = {s: compose(layers[s], s) for s in SIZES}
        made[name + '.ico'] = (number, ico(sizes), sizes)
    return made


def parse(data):
    """The images of an .ico file as {size: pixels}, checking its structure the
    way the systems' loaders read it; raises ValueError on any fault."""
    if len(data) < 6:
        raise ValueError('shorter than its header')
    reserved, kind, count = struct.unpack_from('<HHH', data, 0)
    if reserved != 0 or kind != 1 or count != len(SIZES):
        raise ValueError('header %d %d %d' % (reserved, kind, count))
    if len(data) < 6 + 16 * count:
        raise ValueError('shorter than its directory')
    out = {}
    end = 6 + 16 * count
    for n in range(count):
        w, h, colours, res, planes, bits, length, offset = struct.unpack_from('<BBBBHHII', data, 6 + 16 * n)
        if w != h or w != SIZES[n] or colours != 16 or res or planes != 1 or bits != 4:
            raise ValueError('entry %d: %dx%d %d colours, planes %d, %d bits' % (n, w, h, colours, planes, bits))
        if offset != end or offset + length > len(data):
            raise ValueError('entry %d: offset %d length %d' % (n, offset, length))
        end = offset + length
        size, width, height, planes, bits, compression, image_size, _, _, used, important = \
            struct.unpack_from('<IiiHHIIiiII', data, offset)
        xor_stride = (w * 4 + 31) // 32 * 4
        and_stride = (w + 31) // 32 * 4
        if (size, width, height, planes, bits, compression) != (40, w, 2 * w, 1, 4, 0) or used or important:
            raise ValueError('entry %d: BITMAPINFOHEADER' % n)
        if image_size != (xor_stride + and_stride) * w or length != 40 + 64 + image_size:
            raise ValueError('entry %d: image size %d, length %d' % (n, image_size, length))
        palette = data[offset + 40:offset + 104]
        if palette != b''.join(bytes((b, g, r, 0)) for r, g, b in PALETTE):
            raise ValueError('entry %d: not the VGA palette' % n)
        xor = data[offset + 104:offset + 104 + xor_stride * w]
        mask = data[offset + 104 + xor_stride * w:offset + length]
        pixels = [[None] * w for _ in range(w)]
        for row in range(w):
            y = w - 1 - row
            for x in range(w):
                byte = xor[row * xor_stride + x // 2]
                v = byte & 15 if x % 2 else byte >> 4
                transparent = mask[row * and_stride + x // 8] & (0x80 >> (x % 8))
                if transparent and v:
                    raise ValueError('entry %d: a transparent pixel at %d,%d has colour %d' % (n, x, y, v))
                pixels[y][x] = None if transparent else v
            if any(xor[row * xor_stride + (w * 4 + 7) // 8:(row + 1) * xor_stride]) or \
                    any(mask[row * and_stride + (w + 7) // 8:(row + 1) * and_stride]):
                raise ValueError('entry %d: padding of row %d is not zero' % (n, row))
        out[w] = pixels
    if end != len(data):
        raise ValueError('%d bytes after the last image' % (len(data) - end))
    return out


def rc_numbers():
    """{file name: resource number} as src/wpa/prog/wkwpa.rc names them."""
    numbers = {}
    for line in RC.read_text(encoding='ascii').splitlines():
        words = line.split()
        if len(words) == 3 and words[1] == 'ICON' and words[0].isdigit():
            numbers[words[2].strip('"').split('/')[-1]] = int(words[0])
    return numbers


def png(pixels, scale, background=(192, 192, 192)):
    """A PNG of the pixels magnified scale times, transparent shown as background."""
    size = len(pixels)
    raw = bytearray()
    for row in pixels:
        line = bytearray([0])
        for v in row:
            line.extend(bytes(background if v is None else PALETTE[v]) * scale)
        raw.extend(bytes(line) * scale)

    def chunk(kind, body):
        return struct.pack('>I', len(body)) + kind + body + struct.pack('>I', zlib.crc32(kind + body) & 0xffffffff)
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', size * scale, size * scale, 8, 2, 0, 0, 0)) +
            chunk(b'IDAT', zlib.compress(bytes(raw), 9)) + chunk(b'IEND', b''))


def write(folder=OUT):
    for name, (_, data, _) in build().items():
        (Path(folder) / name).write_bytes(data)


def preview(folder):
    folder = Path(folder)
    folder.mkdir(parents=True, exist_ok=True)
    written = []
    for name, (_, _, sizes) in build().items():
        for s in SIZES:
            for tag, bg in (('', (192, 192, 192)), ('-teal', (0, 128, 128))):
                path = folder / ('%s-%d%s.png' % (name[:-4], s, tag))
                path.write_bytes(png(sizes[s], 8, bg))
                written.append(path)
    return written


def check(folder=OUT):
    """Every fault found in the .ico files of folder, as text; [] when none."""
    faults = []
    numbers = rc_numbers()
    made = build()
    if sorted(numbers.values()) != list(range(1, len(ICONS) + 1)):
        faults.append('wkwpa.rc numbers %s' % sorted(numbers.values()))
    for name, (number, data, sizes) in made.items():
        if numbers.get(name) != number:
            faults.append('%s: wkwpa.rc gives %s, the script %d' % (name, numbers.get(name), number))
        path = Path(folder) / name
        try:
            tracked = path.read_bytes()
        except OSError as e:
            faults.append('%s: %s' % (name, e.strerror))
            continue
        try:
            if parse(tracked) != sizes:
                faults.append('%s: its pixels are not the grids\'' % name)
        except ValueError as e:
            faults.append('%s: %s' % (name, e))
        if tracked != data:
            faults.append('%s: not the bytes this script writes' % name)
    # Legible at 16 by 16: the four small images differ from each other.
    small = [sizes[16] for _, (_, _, sizes) in made.items()]
    if any(small[a] == small[b] for a in range(len(small)) for b in range(a)):
        faults.append('two 16 by 16 images are the same')
    return faults


def selftest():
    faults = check()
    if faults:
        for f in faults:
            print('wpaicons: ' + f)
        return 1
    made = build()
    # The check refuses a damaged copy: each fault is caught.
    damage = [
        ('header count', lambda d: d[:4] + b'\x01\x00' + d[6:]),
        ('entry size', lambda d: d[:6] + b'\x30' + d[7:]),
        ('entry bit count', lambda d: d[:12] + b'\x08' + d[13:]),
        ('entry offset', lambda d: d[:18] + struct.pack('<I', struct.unpack_from('<I', d, 18)[0] + 1) + d[22:]),
        ('bitmap height', lambda d: d[:38 + 8] + struct.pack('<i', 32) + d[38 + 12:]),
        ('palette', lambda d: d[:38 + 40] + b'\x01' + d[38 + 41:]),
        ('a pixel', lambda d: d[:38 + 104 + 200] + bytes([d[38 + 104 + 200] ^ 0x11]) + d[38 + 104 + 201:]),
        ('mask over colour', lambda d: d[:-4] + b'\xff\xff\xff\xff'),
        ('trailing byte', lambda d: d + b'\x00'),
        ('truncated', lambda d: d[:-1]),
    ]
    caught = 0
    with tempfile.TemporaryDirectory() as tmp:
        write(tmp)
        if check(tmp):
            print('wpaicons: a fresh copy fails its check')
            return 1
        name = 'wpaon.ico'
        good, sizes = made[name][1], made[name][2]
        for what, change in damage:
            # The structure check itself catches it, not only the byte compare.
            try:
                faulty = parse(change(good)) != sizes
            except ValueError:
                faulty = True
            Path(tmp, name).write_bytes(change(good))
            if not faulty or not check(tmp):
                print('wpaicons: damage not caught: ' + what)
                return 1
            caught += 1
        Path(tmp, name).write_bytes(good)
        os.remove(os.path.join(tmp, 'wpabusy.ico'))
        if not check(tmp):
            print('wpaicons: a missing file not caught')
            return 1
        caught += 1
    # A grid of the wrong width or with an unknown letter is refused.
    for bad in ([WAVES16[0] + '.'] + WAVES16[1:], ['Z' * 16] + WAVES16[1:]):
        try:
            compose([(bad, {})], 16)
        except ValueError:
            caught += 1
        else:
            print('wpaicons: a bad grid not refused')
            return 1
    print('wpaicons: %d icons, %d images checked; %d damaged copies refused' %
          (len(made), len(made) * len(SIZES), caught))
    return 0


def main(argv):
    p = argparse.ArgumentParser(description='Draw and check the icons of WKWPA.EXE.')
    p.add_argument('mode', nargs='?', choices=['selftest'], help='check the tracked .ico files (make check)')
    p.add_argument('--preview', metavar='DIR', help='also write PNG previews, magnified 8 times, into DIR')
    a = p.parse_args(argv)
    if a.mode == 'selftest':
        return selftest()
    write()
    if a.preview:
        for path in preview(a.preview):
            print(path)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
