#!/usr/bin/env python3
"""build_wdfldr_wdk.py - WDFLDR.SYS, the own KMDF loader (design record 0101,
section 7, item 1), built with the Windows Driver Kit 7.1's compiler for amd64
(and, with --x86, for x86 as a check of the same source): the loader must run
on XP x64, Server 2003 x64 and Vista x64, and MSVC 6.0 (build_msvc.py's wdfldr
group, which makes the x86 image the older systems take) cannot emit amd64.
One compile, one link, one import library, each tool run alone with an
environment of this script's own and nothing else inherited.

    python build_wdfldr_wdk.py --wdk <WDK 7.1 root> [--out DIR] [--x86]

Writes <out>/amd64/WDFLDR.SYS and WDFLDR.lib (the import library of its
exports, for test clients and the route's stub), and with --x86 <out>/x86/.
Both builds select the Server 2003 SP1 headers. The amd64 build links the
Server 2003 library (wnet/amd64); x86 links the XP libraries (wxp/i386).
Both images export undecorated names. The images are not signed. Each image
is checked right after its link (src/qa/wdfldr_image_test.py: DriverEntry
and the nine exports against the link map, the imports against the lists
and catalogs), and a failed check or a missing output fails the build.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from pe_normalise import normalise_file

SRC = os.path.dirname(HERE)

TARGETS = {
    'amd64': dict(tool='amd64', libdir=('wnet', 'amd64'), machine='x64',
                  defs=['_AMD64_', 'AMD64', '_WIN64', 'WIN64']),
    'x86': dict(tool='x86', libdir=('wxp', 'i386'), machine='x86',
                defs=['_X86_=1', 'i386=1', 'STD_CALL']),
}


def exports():
    """Public names from kmdf/ldr/wdfldr.def."""
    names = []
    with open(os.path.join(SRC, 'kmdf', 'ldr', 'wdfldr.def'), encoding='ascii') as f:
        for line in f:
            m = re.match(r'\s+(\w+)=(\w+@\d+)', line)
            if m:
                names.append(m.group(1))
    return names


def run(argv, env, log, cwd):
    with open(log, 'wb') as f:
        r = subprocess.run(argv, cwd=cwd, env=env, stdout=f, stderr=subprocess.STDOUT,
                           creationflags=subprocess.CREATE_NO_WINDOW)
    if r.returncode != 0:
        with open(log, 'rb') as f:
            sys.stdout.write(f.read().decode('ascii', 'replace'))
        raise SystemExit('build_wdfldr_wdk: %s failed (exit %d), log %s' % (os.path.basename(argv[0]), r.returncode, log))


def build(wdk, out, name):
    t = TARGETS[name]
    odir = os.path.join(out, name)
    os.makedirs(odir, exist_ok=True)
    tooldir = os.path.join(wdk, 'bin', 'x86', t['tool']) if t['tool'] != 'x86' else os.path.join(wdk, 'bin', 'x86', 'x86')
    sysroot = os.environ.get('SystemRoot')
    if not sysroot:
        raise SystemExit('build_wdfldr_wdk: SystemRoot is not set')
    temp = odir
    env = {'PATH': os.pathsep.join([tooldir, os.path.join(wdk, 'bin', 'x86'), os.path.join(sysroot, 'system32')]),
           'SystemRoot': sysroot, 'TEMP': temp, 'TMP': temp, 'INCLUDE': '', 'LIB': ''}
    cl = os.path.join(tooldir, 'cl.exe')
    link = os.path.join(tooldir, 'link.exe')
    inc = [os.path.join(wdk, 'inc', 'ddk'), os.path.join(wdk, 'inc', 'api'), os.path.join(wdk, 'inc', 'crt')]
    obj = os.path.join(odir, 'wdfldr.obj')
    flags = ['/nologo', '/c', '/Zl', '/W3', '/WX', '/Gm-', '/Oi', '/Gy', '/GS-', '/Zp8',
             '/D_WIN32_WINNT=0x0502', '/DNTDDI_VERSION=0x05020100', '/DWINVER=0x0502', '/DWINNT=1']
    flags += ['/D' + d for d in t['defs']]
    flags += ['/Ikmdf/ldr', '/Iinclude'] + ['/I' + i for i in inc]
    if name == 'x86':
        flags.append('/Gz')
    run([cl] + flags + ['/Fo' + obj, 'kmdf/ldr/wdfldr.c'], env, os.path.join(odir, 'cl.log'), SRC)
    deffile = os.path.join(odir, 'wdfldr.def')
    with open(deffile, 'w', encoding='ascii', newline='\r\n') as f:
        # NAME keeps the PE executable driver accepted by the own-package
        # and installed-image validators (LIBRARY sets IMAGE_FILE_DLL).
        f.write('NAME WDFLDR.SYS\nEXPORTS\n')
        # With /Gz and bare names the x86 linker emits stdcall import
        # symbols while keeping the exported names undecorated.
        for public in exports():
            f.write('    %s\n' % public)
    libdir = os.path.join(wdk, 'lib', *t['libdir'])
    libs = [os.path.join(libdir, 'ntoskrnl.lib')]
    if name == 'x86':
        libs.append(os.path.join(libdir, 'hal.lib'))
    image = os.path.join(odir, 'WDFLDR.SYS')
    reproducible = ['/Brepro', '/debug:none', '/PDBPATH:NONE'] if name == 'amd64' else []
    run([link, '/nologo', '/driver', '/subsystem:native', '/entry:DriverEntry', '/base:0x10000', '/release',
         '/machine:' + t['machine'], '/nodefaultlib', '/def:' + deffile, '/implib:' + os.path.join(odir, 'WDFLDR.lib'),
         '/map:' + os.path.join(odir, 'WDFLDR.map'), '/out:' + image, obj] + reproducible + libs,
        env, os.path.join(odir, 'link.log'), odir)
    for output in (image, os.path.join(odir, 'WDFLDR.map'), os.path.join(odir, 'WDFLDR.lib')):
        if not os.path.isfile(output):
            raise SystemExit('build_wdfldr_wdk: the link did not write %s' % output)
    normalise_file(image)
    # The linked image is checked at once (entry point and exports against
    # the map, imports against the lists and catalogs); a failure fails the build.
    check = subprocess.run([sys.executable, '-IB', os.path.join(SRC, 'qa', 'wdfldr_image_test.py'),
                            'amd64' if name == 'amd64' else 'x86-wdk', image],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           creationflags=subprocess.CREATE_NO_WINDOW)
    sys.stdout.write(check.stdout.decode('ascii', 'replace'))
    if check.returncode != 0:
        raise SystemExit('build_wdfldr_wdk: image check failed for %s' % image)
    if name == 'amd64':
        check = subprocess.run([sys.executable, '-IB', os.path.join(SRC, 'qa', 'kmdf_unwind_test.py'), image],
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                               creationflags=subprocess.CREATE_NO_WINDOW)
        sys.stdout.write(check.stdout.decode('ascii', 'replace'))
        if check.returncode:
            raise SystemExit('build_wdfldr_wdk: unwind check failed for %s' % image)
    print('build_wdfldr_wdk: wrote %s' % image)
    return image


def main(argv):
    p = argparse.ArgumentParser(description=__doc__.split('\n')[1])
    p.add_argument('--wdk', default=os.environ.get('WK_WDK71'))
    p.add_argument('--out', default=os.path.join(SRC, 'build', 'wdfldr-wdk'))
    p.add_argument('--x86', action='store_true', help='also build the x86 image with the same compiler generation')
    args = p.parse_args(argv)
    if not args.wdk or not os.path.isfile(os.path.join(args.wdk, 'bin', 'x86', 'amd64', 'cl.exe')):
        print('build_wdfldr_wdk: no bin/x86/amd64/cl.exe under %r (--wdk or WK_WDK71)' % args.wdk)
        return 1
    for name in ['amd64'] + (['x86'] if args.x86 else []):
        build(os.path.abspath(args.wdk), os.path.abspath(args.out), name)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
