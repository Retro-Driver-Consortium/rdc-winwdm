"""Collects what the guest readings take from this repository's whole build into
one folder with a manifest, as rdc-usb-windows's scripts/build-rc.ps1 does for
its own packages. Run it after build_msvc.py has made every group (the w32
group makes the programs and the INFs), and build_gui.py with --ndis for
NT3's NDIS files:

    python collect_rc.py [--build DIR] [--out DIR] [--medium NAME=FILE ...]

The build's own output is only read. --build is the folder build_msvc.py wrote
to (default: <src>/build); --out is made again each run (default:
<build>/rc, which is not tracked) and must not be the build folder.

What it takes: each upper-case-named .SYS, .386, .EXE, .DLL, .INF and .TXT file
of the build folder, and of its NT3, WIN3 and WIN95 folders (the compiler's
intermediate files, the link maps and the host tests, which have lower-case
names, are left out), written flat for the top folder and by folder name for
the others, so that a name is looked up by file name in either.

It stops with exit 1 when a file the readings need is not in the build:
WDMHOST.SYS, WINWDM.SYS and WINWDM.386; HOSTCTL.EXE, LOADTEST.EXE and
GATETEST.EXE; WKNDIS.SYS, WKNDIS3.SYS, WKNDIS31.SYS and WKNDIS95.SYS with
NT3/OEMSETUP.INF; WKBUS.INF, WKFILT.INF and WKSTRM.INF, and RUN-LEVEL.TXT,
RUN-NOTIFY.TXT and RUN-NOTIFY31.TXT. A file is never a stand-in for another.

--medium NAME=FILE copies a file of the user's own that a rig reads as a medium
(for example BOOT98SE.IMG, the MS-DOS 7.1 boot floppy of the Windows 95 set-up
start) into the folder under NAME, its size and SHA-256 in the manifest. Such a
file is not made here and not tracked.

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
import shutil
import sys

TAKEN = ('.sys', '.386', '.exe', '.dll', '.inf', '.txt')
FOLDERS = ('NT3', 'WIN3', 'WIN95')

# Path in the build folder, with '/' separators.
REQUIRED = [
    'WDMHOST.SYS', 'WINWDM.SYS', 'WINWDM.386',
    'HOSTCTL.EXE', 'LOADTEST.EXE', 'GATETEST.EXE',
    'WKNDIS.SYS', 'WKNDIS3.SYS', 'WKNDIS31.SYS', 'WKNDIS95.SYS', 'NT3/OEMSETUP.INF',
    'WKBUS.INF', 'WKFILT.INF', 'WKSTRM.INF',
    'RUN-LEVEL.TXT', 'RUN-NOTIFY.TXT', 'RUN-NOTIFY31.TXT',
]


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


def plan(build):
    """The (relative name, source path) pairs to collect, sorted by name."""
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


def missing(build):
    return [r for r in REQUIRED if not os.path.isfile(os.path.join(build, *r.split('/')))]


def collect(build, out, media):
    build = os.path.abspath(build)
    out = os.path.abspath(out)
    if out == build or build.startswith(out + os.sep):
        raise SystemExit('collect_rc: --out %s holds or is the build folder' % out)
    lack = missing(build)
    if lack:
        raise SystemExit('collect_rc: not built: ' + ', '.join(lack))
    pairs = plan(build)
    for name, src in media:
        if not name or '/' in name or chr(92) in name:
            raise SystemExit('collect_rc: a medium name is a file name: %s' % name)
        if not os.path.isfile(src):
            raise SystemExit('collect_rc: medium %s: %s is not a file' % (name, src))
        if any(n.lower() == name.lower() for n, _ in pairs):
            raise SystemExit('collect_rc: medium %s is a name the build makes' % name)
        pairs.append((name, src))
    if os.path.isdir(out):
        shutil.rmtree(out)
    lines = []
    for name, src in pairs:
        dst = os.path.join(out, *name.split('/'))
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        shutil.copyfile(src, dst)
        h = sha256(dst)
        if h != sha256(src):
            raise SystemExit('collect_rc: %s differs after the copy' % name)
        lines.append('%s\t%d\t%s' % (name, os.path.getsize(dst), h))
    lines.sort(key=lambda s: s.split('\t')[0])
    text = '\r\n'.join(['rc manifest: name, size, SHA-256', 'files: %d' % len(lines)] + lines) + '\r\n'
    with open(os.path.join(out, 'MANIFEST.TXT'), 'wb') as f:
        f.write(text.encode('ascii'))
    return len(lines)


def main(argv=None):
    here = os.path.dirname(os.path.abspath(__file__))
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--build', default=os.path.join(os.path.dirname(here), 'build'))
    ap.add_argument('--out')
    ap.add_argument('--medium', action='append', default=[], metavar='NAME=FILE')
    a = ap.parse_args(argv)
    out = a.out or os.path.join(a.build, 'rc')
    media = []
    for m in a.medium:
        name, sep, path = m.partition('=')
        if not sep:
            raise SystemExit('collect_rc: --medium wants NAME=FILE: %s' % m)
        media.append((name, path))
    n = collect(a.build, out, media)
    print('collect_rc: %s holds %d files; manifest %s' % (out, n, os.path.join(out, 'MANIFEST.TXT')))
    return 0


if __name__ == '__main__':
    sys.exit(main())
