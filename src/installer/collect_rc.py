"""Collects what the guest readings take from this repository's whole build into
one folder with a manifest, as rdc-usb-windows's scripts/build-rc.ps1 does for
its own packages. Run it after build_msvc.py has made every group (the w32
group makes the programs and the INFs) and after build_gui.py --ndis has
staged NT3's NDIS files (w32 runs build_gui.py without --ndis, which removes
them):

    python collect_rc.py [--src DIR] [--build DIR] [--out DIR] [--medium NAME=FILE ...]

The build's own output is only read. --src is the repository's src folder
(default: the folder above this script), --build the folder build_msvc.py
wrote to (default: <src>/build); --out is made again each run (default:
<build>/rc, which is not tracked), and must not be, hold or lie inside what is
collected.

What it takes: each upper-case-named .SYS, .386, .EXE, .DLL, .DRV, .INF and .TXT file
of the build folder, and of its NT3, WIN95, DESKTOP, kitload and fsdiag folders
(the compiler's intermediate files, the link maps and the host tests, which
have lower-case names, are left out), written flat for the top folder and by
folder name for the others, so that a name is looked up by file name in
either; and <src>/ndis/wkndis95.inf as WKNDIS95.INF, the Windows 95 NDIS INF,
which no build group copies. DESKTOP is optional: make package makes it
with ANSI NSIS on Linux; when absent, one line says it was not collected.
When DESKTOP/SETUP.EXE or any route 0150 image is collected, all three route
images must match the build receipts and are collected at their build-relative
paths. Desktop Setup must also embed the same images.

It stops with exit 1, before it writes anything, when a file of this list is not
there: WDMHOST.SYS, WINWDM.SYS and WINWDM.386; kitload/WINWDM.386 and
fsdiag/WINWDM.386; HOSTCTL.EXE, LOADTEST.EXE and GATETEST.EXE; WKNDIS.SYS,
WKNDIS3.SYS, WKNDIS31.SYS, WKNDIS95.SYS and RDCN95.SYS with NT3/OEMSETUP.INF; WKBUS.INF,
WKFILT.INF and WKSTRM.INF, and RUN-LEVEL.TXT, RUN-NOTIFY.TXT and
RUN-NOTIFY31.TXT. A file is never a stand-in for another. Every other file
taken is whatever the build made.

--medium NAME=FILE copies a file of the user's own that a rig reads as a medium
(for example BOOT98SE.IMG, the MS-DOS 7.1 boot floppy of the Windows 95 set-up
start) into the folder under NAME, a plain file name of letters, digits, dot,
dash and underscore, its size and SHA-256 in the manifest. Such a file is not
made here and not tracked.

MANIFEST.TXT lists every file, its size and SHA-256, one per line (name, tab,
size, tab, hash), sorted by name, after the line "rc manifest: name, size,
SHA-256" and a "files: N" line.

Exit 0 when the folder and its manifest are made; 1 otherwise.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import hashlib
import os
import re
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from route0150 import IMAGES as ROUTE_IMAGES, check_desktop, release_images

TAKEN = ('.sys', '.386', '.exe', '.dll', '.drv', '.inf', '.txt')
FOLDERS = ('NT3', 'WIN95', 'DESKTOP', 'kitload', 'fsdiag')
MANIFEST = 'MANIFEST.TXT'
MEDIUM_NAME = re.compile(r'[A-Za-z0-9_][A-Za-z0-9_.-]{0,254}')
# Names Windows reads as devices, with or without an extension.
DEVICES = set(['con', 'prn', 'aux', 'nul', 'conin$', 'conout$'] + ['com%d' % i for i in range(1, 10)] +
              ['lpt%d' % i for i in range(1, 10)])

# Path in the build folder, with '/' separators.
REQUIRED = [
    'WDMHOST.SYS', 'WINWDM.SYS', 'WINWDM.386', 'kitload/WINWDM.386', 'fsdiag/WINWDM.386',
    'HOSTCTL.EXE', 'LOADTEST.EXE', 'GATETEST.EXE',
    'WKNDIS.SYS', 'WKNDIS3.SYS', 'WKNDIS31.SYS', 'WKNDIS95.SYS', 'RDCN95.SYS', 'NT3/OEMSETUP.INF',
    'WKBUS.INF', 'WKFILT.INF', 'WKSTRM.INF',
    'RUN-LEVEL.TXT', 'RUN-NOTIFY.TXT', 'RUN-NOTIFY31.TXT',
]
# A tracked source copied under another name: (name in the folder, path under src).
FROM_SRC = [('WKNDIS95.INF', 'ndis/wkndis95.inf')]


def taken(name):
    # The build writes its programs and images in upper case; the host tests
    # and the compiler's files are lower case.
    return name == name.upper() and name.lower().endswith(TAKEN)


def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''):
            h.update(block)
    return h.hexdigest()


def medium_name_ok(name):
    if not MEDIUM_NAME.fullmatch(name) or name.endswith('.'):
        return False
    return name.split('.')[0].lower() not in DEVICES


def canon(path):
    return os.path.normcase(os.path.realpath(path))


def within(parent, child):
    """True when child is parent or lies below it (both canonical)."""
    try:
        return os.path.commonpath([parent, child]) == parent
    except ValueError:  # another drive
        return False


def plan(build):
    """The (name in the folder, source path) pairs taken from the build, sorted."""
    out = []
    for name in sorted(os.listdir(build)):
        p = os.path.join(build, name)
        if os.path.isfile(p) and taken(name):
            out.append((name, p))
    for folder in FOLDERS:
        d = os.path.join(build, folder)
        if not os.path.isdir(d):
            continue
        for name in sorted(os.listdir(d)):
            p = os.path.join(d, name)
            if os.path.isfile(p) and taken(name):
                out.append((folder + '/' + name, p))
    return out


def missing(build, src):
    lack = [r for r in REQUIRED if not os.path.isfile(os.path.join(build, *r.split('/')))]
    lack += [n for n, r in FROM_SRC if not os.path.isfile(os.path.join(src, *r.split('/')))]
    return lack


def collect(src, build, out, media):
    src = os.path.abspath(src)
    build = os.path.abspath(build)
    out = os.path.abspath(out)
    lack = missing(build, src)
    if lack:
        raise SystemExit('collect_rc: not built: ' + ', '.join(lack))
    # The tracked source is the one copy of a name it supplies.
    own = set(n.lower() for n, _ in FROM_SRC)
    pairs = [(n, p) for n, p in plan(build) if n.lower() not in own and n not in ROUTE_IMAGES]
    desktop = any(n == "DESKTOP/SETUP.EXE" for n, _ in pairs)
    if desktop or any(os.path.exists(os.path.join(build, name)) for name in ROUTE_IMAGES):
        try:
            if desktop:
                check_desktop(build)
            else:
                release_images(build)
        except (OSError, ValueError) as error:
            raise SystemExit("collect_rc: " + str(error)) from error
        pairs += [(n, os.path.join(build, n)) for n in ROUTE_IMAGES]
    pairs += [(n, os.path.join(src, *r.split('/'))) for n, r in FROM_SRC]
    # A medium may not take the name of a file, of a folder of files, or of the manifest.
    taken_names = set(n.lower() for n, _ in pairs) | set([MANIFEST.lower()])
    taken_names |= set(n.split('/')[0].lower() for n, _ in pairs)
    for name, path in media:
        if not medium_name_ok(name):
            raise SystemExit('collect_rc: a medium name is a plain file name: %s' % name)
        if name.lower() in taken_names:
            raise SystemExit('collect_rc: medium %s is a name the folder holds already' % name)
        if not os.path.isfile(path):
            raise SystemExit('collect_rc: medium %s: %s is not a file' % (name, path))
        taken_names.add(name.lower())
        pairs.append((name, path))
    # The folder is removed and made again: it must not be, hold or lie inside
    # the build, and must hold no file collected from.
    cout = canon(out)
    if within(cout, canon(build)):
        raise SystemExit('collect_rc: --out %s is or holds the build folder' % out)
    if os.path.exists(out) and not os.path.isdir(out):
        raise SystemExit('collect_rc: --out %s is a file' % out)
    for name, path in pairs:
        # The file's resolved target, its own entry as named, and its entry in
        # the folder as that folder is resolved (a link to a folder, a link as
        # the file).
        entry = os.path.join(canon(os.path.dirname(os.path.abspath(path))), os.path.basename(path))
        if (within(cout, canon(path)) or within(os.path.normcase(out), os.path.normcase(os.path.abspath(path)))
                or within(cout, os.path.normcase(entry))):
            raise SystemExit('collect_rc: --out %s holds %s, which is collected' % (out, path))
    if os.path.isdir(out):
        shutil.rmtree(out)
    lines = []
    for name, path in pairs:
        dst = os.path.join(out, *name.split('/'))
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        shutil.copyfile(path, dst)
        h = sha256(dst)
        if h != sha256(path):
            raise SystemExit('collect_rc: %s differs after the copy' % name)
        lines.append('%s\t%d\t%s' % (name, os.path.getsize(dst), h))
    lines.sort(key=lambda s: s.split('\t')[0])
    text = '\r\n'.join(['rc manifest: name, size, SHA-256', 'files: %d' % len(lines)] + lines) + '\r\n'
    with open(os.path.join(out, MANIFEST), 'wb') as f:
        f.write(text.encode('ascii'))
    return len(lines)


def main(argv=None):
    here = os.path.dirname(os.path.abspath(__file__))
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--src', default=os.path.dirname(here))
    ap.add_argument('--build')
    ap.add_argument('--out')
    ap.add_argument('--medium', action='append', default=[], metavar='NAME=FILE')
    a = ap.parse_args(argv)
    build = a.build or os.path.join(a.src, 'build')
    out = a.out or os.path.join(build, 'rc')
    media = []
    for m in a.medium:
        name, sep, path = m.partition('=')
        if not sep:
            raise SystemExit('collect_rc: --medium wants NAME=FILE: %s' % m)
        media.append((name, path))
    n = collect(a.src, build, out, media)
    if not os.path.isdir(os.path.join(build, 'DESKTOP')):
        print('collect_rc: DESKTOP was not collected; make package makes it (ANSI NSIS, on Linux)')
    print('collect_rc: %s holds %d files; manifest %s' % (out, n, os.path.join(out, MANIFEST)))
    return 0


if __name__ == '__main__':
    sys.exit(main())
