"""Builds the Win32 test programs HOSTCTL.EXE, LOADTEST.EXE, GATETEST.EXE and
STRMTEST.EXE with Open Watcom 2 on a Windows host, by the rules of src/mk/gui.mk (design
record 0023: the run time of rt/, no library of Open Watcom's), and copies
the guest-round files that need no compile into the same folder.

    python build_w32.py [--src DIR] [--out DIR] [--watcom DIR] [--nasm FILE]

Make is not needed: the steps are those of gui.mk's W32CC, W32_CON, RT32 and
the four programs' rules, run in src with the files named relative to it.
The kits come from the options, else WATCOM and WK_NASM, else the repository's
tools folder (tools/watcom, tools/nasm/nasm.exe; installer/kits.py).

Written into <out> (default <src>/build), beside the kernel images:
    HOSTCTL.EXE LOADTEST.EXE GATETEST.EXE   built here
    STRMTEST.EXE                            built here
    WKBUS.INF WKFILT.INF WKSTRM.INF         copied from src/qa/wkbus.inf, wkfilt.inf and wkstrm.inf
    RUN-LEVEL.TXT                           copied from docs/testing/reported-levels/run-level.txt
    RUN-NOTIFY.TXT RUN-NOTIFY31.TXT         copied from docs/testing/wdm-110-notify/run-notify.txt, run-notify31.txt
The run time library and its objects are written to <out>/rt, the objects
and link maps of the programs to <out>, as gui.mk has them. Each tool's
output goes to <out>/w32-logs/<name>.log; the first failure stops the
build, its log printed.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import os
import shutil
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from kits import tools_kit, tools_file  # noqa: E402

RT32_C = ['rtstr', 'rtconv', 'rtfmt', 'rtfile', 'rtargs', 'rtw32', 'rtpath32', 'rtren32', 'rtfind32', 'rtmem32']
RT_WARN = ['-wx', '-we', '-os']

# (program, source, object stem, extra compile flags, extra libraries)
PROGRAMS = [('HOSTCTL', 'qa/hostctl.c', 'hostctl', [], ['advapi32']),
            ('LOADTEST', 'qa/load_client.c', 'load_client', [], []),
            ('GATETEST', 'qa/gate_client.c', 'gate_client', ['-i=include'], []),
            ('STRMTEST', 'qa/stream_client.c', 'stream_client', ['-wx', '-we'], ['advapi32'])]

# (published name, path from the repository root)
COPIES = [('WKBUS.INF', 'src/qa/wkbus.inf'),
          ('WKFILT.INF', 'src/qa/wkfilt.inf'),
          ('WKSTRM.INF', 'src/qa/wkstrm.inf'),
          ('RUN-LEVEL.TXT', 'docs/testing/reported-levels/run-level.txt'),
          ('RUN-NOTIFY.TXT', 'docs/testing/wdm-110-notify/run-notify.txt'),
          ('RUN-NOTIFY31.TXT', 'docs/testing/wdm-110-notify/run-notify31.txt')]


class W32:
    def __init__(self, src, out, watcom, nasm):
        self.src = os.path.abspath(src)
        self.out = os.path.abspath(out)
        self.watcom = os.path.abspath(watcom)
        self.nasm = os.path.abspath(nasm) if nasm else None
        self.logs = os.path.join(self.out, 'w32-logs')
        for d in (self.out, self.logs, os.path.join(self.out, 'rt', '32')):
            os.makedirs(d, exist_ok=True)
        sysroot = os.environ.get('SystemRoot')
        if not sysroot:
            raise SystemExit('build_w32: SystemRoot is not set')
        temp = os.environ.get('TEMP', self.out)
        w = self.watcom
        self.bin = os.path.join(w, 'binnt64' if os.name == 'nt' else 'binl64')
        self.env = {'PATH': os.pathsep.join([self.bin, os.path.join(sysroot, 'system32')]),
                    'SystemRoot': sysroot, 'TEMP': temp, 'TMP': temp, 'WATCOM': w,
                    'INCLUDE': os.pathsep.join([os.path.join(w, 'h', 'nt'), os.path.join(w, 'h')])}

    def run(self, name, argv):
        log = os.path.join(self.logs, name + '.log')
        with open(log, 'wb') as f:
            r = subprocess.run(argv, cwd=self.src, env=self.env, stdout=f, stderr=subprocess.STDOUT)
        if r.returncode != 0:
            with open(log, 'rb') as f:
                sys.stdout.write(f.read().decode('ascii', 'replace'))
            raise SystemExit('build_w32: %s failed (exit %d), log %s' % (name, r.returncode, log))

    def tool(self, name):
        return os.path.join(self.bin, name + ('.exe' if os.name == 'nt' else ''))

    def cc(self, name, source, obj, flags=()):
        # W32CC of gui.mk
        self.run(name, [self.tool('wcc386'), '-zq', '-bt=nt', '-3r', '-zl', '-s', '-i=rt'] + list(flags) +
                 ['-fo=' + obj, source])

    def link_con(self, name, exe, objs, libs):
        # W32_CON of gui.mk
        stem = os.path.splitext(exe)[0]
        self.run(name + '-link', [self.tool('wlink'), 'system', 'nt', 'option',
                                  'quiet,nodefaultlibs,dosseg', 'runtime', 'console=3.10', 'option',
                                  'start=_cstart_', 'file', os.path.join(self.out, 'rt', 'con32.obj'),
                                  'name', exe, 'option', 'map=' + stem + '.map',
                                  'file', ','.join(objs), 'library', ','.join(libs)])

    def runtime(self):
        rt = os.path.join(self.out, 'rt')
        objs = []
        for stem in RT32_C:
            o = os.path.join(rt, '32', stem + '.obj')
            self.cc('rt-' + stem, os.path.join('rt', stem + '.c'), o, RT_WARN)
            objs.append(o)
        o = os.path.join(rt, '32', 'rthelp32.obj')
        self.run('rt-rthelp32', [self.nasm, '-f', 'obj', os.path.join('rt', 'rthelp32.asm'), '-o', o])
        objs.append(o)
        self.cc('rt-con32', os.path.join('rt', 'rtstart.c'), os.path.join(rt, 'con32.obj'), RT_WARN + ['-dWK_CONSOLE'])
        lib = os.path.join(rt, 'wkrt32.lib')
        if os.path.exists(lib):
            os.remove(lib)
        self.run('rt-lib', [self.tool('wlib'), '-q', '-n', '-b', lib] + ['+' + o for o in objs])
        return lib

    def programs(self):
        lib = self.runtime()
        built = []
        for name, source, stem, flags, libs in PROGRAMS:
            obj = os.path.join(self.out, stem + '.obj')
            exe = os.path.join(self.out, name + '.EXE')
            self.cc(name, source.replace('/', os.sep), obj, flags)
            self.link_con(name, exe, [obj], [lib] + libs)
            built.append(exe)
        return built

    def copies(self):
        root = os.path.dirname(self.src)
        made = []
        for name, rel in COPIES:
            dest = os.path.join(self.out, name)
            shutil.copyfile(os.path.join(root, *rel.split('/')), dest)
            made.append(dest)
        return made


def main(argv):
    here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    p = argparse.ArgumentParser(description='Builds the Win32 test programs with Open Watcom 2.')
    p.add_argument('--src', default=here)
    p.add_argument('--out', default=None)
    p.add_argument('--watcom', default=os.environ.get('WATCOM') or tools_kit(['watcom'], 'h/stdio.h'))
    p.add_argument('--nasm', default=os.environ.get('WK_NASM') or tools_file('nasm/nasm.exe'))
    args = p.parse_args(argv)
    if args.out is None:
        args.out = os.path.join(args.src, 'build')
    if not args.watcom or not os.path.isfile(os.path.join(args.watcom, 'h', 'stdio.h')):
        print('build_w32: no Open Watcom 2 tree at %r (--watcom, WATCOM or tools/watcom)' % args.watcom)
        return 1
    if not (args.nasm and os.path.isfile(args.nasm)):
        print('build_w32: no NASM at %r (--nasm, WK_NASM or tools/nasm/nasm.exe)' % args.nasm)
        return 1
    b = W32(args.src, args.out, args.watcom, args.nasm)
    for path in b.programs() + b.copies():
        print('build_w32: wrote %s' % path)
    print('build_w32: done')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
