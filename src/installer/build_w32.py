"""Builds every program of src/mk/gui.mk and installer/build_gui.py that Open
Watcom 2 builds, on a Windows host, by the rules of src/mk/gui.mk (design
record 0023: the run time of rt/, no library of Open Watcom's), and copies
the guest-round files that need no compile into the same folder: the run
time (both word sizes), the Win32 programs SETUP.EXE, HOSTCTL.EXE, LOADTEST.EXE,
GATETEST.EXE, STRMTEST.EXE, AVSTEST.EXE, KITCHK.EXE, WPADET.EXE, WAVETEST.EXE and WDMWAVE.DLL, the QA
client CMSS.EXE, the Win16 program
W16CHECK.EXE, and, through installer/build_gui.py, the Win16 programs of
build/WIN3 and the Win32 programs of build/NT3.

The Win16 programs are NE images, which no Make host with no Open Watcom of
its own could build before; scripts/check-imports.py holds them to the lists
of scripts/imports (docs/testing/import-lists.md).

    python build_w32.py [--src DIR] [--out DIR] [--watcom DIR] [--nasm FILE]

Make is not needed: the steps are those of gui.mk's W32CC, W16CC, W32_CON,
W32_WIN, RT32, RT16 and the programs' rules, run in src with the files named
relative to it. The kits come from the options, else WATCOM and WK_NASM, else
the repository's tools folder (tools/watcom, tools/nasm/nasm.exe;
installer/kits.py).

Written into <out> (default <src>/build), beside the kernel images:
    HOSTCTL.EXE LOADTEST.EXE GATETEST.EXE   built here
    STRMTEST.EXE AVSTEST.EXE CMSHUT.EXE CMSS.EXE REBOOT95.EXE built here
    KITCHK.EXE SETUP.EXE WPADET.EXE WAVETEST.EXE WDMWAVE.DLL built here
    WKWPASVC.EXE WKWPA.EXE                  built here with the port's library, build/wpa/libwkwpa.a,
                                            which make builds first (mk/wpaport.mk); not built without it
    W16CHECK.EXE                            built here (Win16)
    UNTEST PMCHECK HDALOAD W9DEVS ICHWAVE   built here, with PCTEST VENDTEST NTCHECK
    QAAGENT RTTEST WKLVREG                  (gui.mk's other Win32 programs)
    WIN3/*.EXE NT3/*.EXE                    by installer/build_gui.py, which copies the kernel
                                            images from <out> and so is not run (and says so)
                                            when they are not there
    WKBUS.INF WKFILT.INF WKSTRM.INF         copied from src/qa/wkbus.inf, wkfilt.inf and wkstrm.inf
    WKSCSIT.INF WKCLASS.INF WK51SVC.INF     copied from src/qa/wkscsit.inf, wkclass.inf and wk51svc.inf
    WKNOTIFY.REG                           copied from src/qa/wknotify.reg
    QAINFO.EXE                             built separately by build_msvc.py info-probe
    RUN-LEVEL.TXT                           copied from docs/testing/reported-levels/run-level.txt
    RUN-NOTIFY.TXT RUN-NOTIFY31.TXT         copied from docs/testing/wdm-110-notify/run-notify.txt, run-notify31.txt
The run time libraries and their objects are written to <out>/rt, the objects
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
from check_i386 import check as check_i386  # noqa: E402

RT16_C = ['rtstr', 'rtfmt', 'rtfile', 'rtw16']
RT32_C = ['rtstr', 'rtconv', 'rtfmt', 'rtfile', 'rtargs', 'rtw32', 'rtpath32', 'rtren32', 'rtfind32', 'rtmem32', 'rtsha256']
RT_WARN = ['-wx', '-we', '-os']

# (program, source, object stem, extra compile flags, extra libraries, console)
PROGRAMS = [('HOSTCTL', 'qa/hostctl.c', 'hostctl', [], ['advapi32'], True),
            ('LOADTEST', 'qa/load_client.c', 'load_client', [], [], True),
            ('GATETEST', 'qa/gate_client.c', 'gate_client', ['-i=include'], [], True),
            ('STRMTEST', 'qa/stream_client.c', 'stream_client', ['-wx', '-we'], ['advapi32'], True),
            ('AVSTEST', 'qa/avstream_client.c', 'avstream_client', ['-wx', '-we'], ['advapi32'], True),
            ('CMSHUT', 'qa/cm_shutdown.c', 'cm_shutdown', ['-wx', '-we'], [], False),
            ('CMSS', 'qa/cmss_client.c', 'cmss_client', ['-wx', '-we'], [], False),
            ('REBOOT95', 'qa/stream_reboot95.c', 'stream_reboot95', ['-wx', '-we'], [], False),
            ('KITCHK', 'qa/guest_check.c', 'guest_check', ['-i=include'], [], False),
            ('SETUP', 'gui/setup_launcher.c', 'setup_launcher', RT_WARN, [], False),
            ('WAVETEST', 'qa/wave_client.c', 'wave_client', ['-wx', '-we'], ['winmm'], True),
            ('UNTEST', 'qa/desktop_remove.c', 'desktop_remove', [], [], False),
            ('PMCHECK', 'qa/program_manager_check.c', 'program_manager_check', ['-i=include'], [], False),
            ('WKLVREG', 'qa/level_registry.c', 'level_registry', RT_WARN, ['advapi32'], True),
            ('HDALOAD', 'qa/wdmhda_load.c', 'wdmhda_load', [], [], False),
            ('W9DEVS', 'qa/win9x_devices.c', 'win9x_devices', [], [], False),
            ('ICHWAVE', 'qa/ich_wave.c', 'ich_wave', [], ['winmm'], False),
            ('PCTEST', 'qa/portcls_service.c', 'portcls_service', [], [], False),
            ('VENDTEST', 'qa/vendor_lifecycle.c', 'vendor_lifecycle', [], [], False),
            ('NTCHECK', 'qa/native_controls.c', 'native_controls', [], [], False),
            ('QAAGENT', 'qa/qaagent.c', 'qaagent', [], ['advapi32'], True),
            ('WKWLCANC', 'qa/wkwltest/wkwlcanc.c', 'wkwlcanc', RT_WARN, [], True),
            ('RTTEST', 'qa/rt_test.c', 'rt_test', ['-wx', '-we'], [], True)]

# W16CHECK.EXE's sources, as gui.mk's rule has them
W16CHECK_C = ['qa/win16_target_check.c', 'gui/probe.c', 'gui/target.c']

# (published name, path from the repository root)
COPIES = [('WKBUS.INF', 'src/qa/wkbus.inf'),
          ('WKFILT.INF', 'src/qa/wkfilt.inf'),
          ('WKSTRM.INF', 'src/qa/wkstrm.inf'),
          ('WKSCSIT.INF', 'src/qa/wkscsit.inf'),
          ('WKCLASS.INF', 'src/qa/wkclass.inf'),
          ('WKNOTIFY.REG', 'src/qa/wknotify.reg'),
          ('WK51SVC.INF', 'src/qa/wk51svc.inf'),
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
        for d in (self.out, self.logs, os.path.join(self.out, 'rt', '32'), os.path.join(self.out, 'rt', '16'),
                  os.path.join(self.out, 'w16check')):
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
        # the Win16 compiles take the 16-bit Windows headers (W16CC of gui.mk)
        self.env16 = dict(self.env, INCLUDE=os.pathsep.join([os.path.join(w, 'h', 'win'), os.path.join(w, 'h')]))

    def run(self, name, argv, env=None, cwd=None):
        log = os.path.join(self.logs, name + '.log')
        with open(log, 'wb') as f:
            r = subprocess.run(argv, cwd=cwd or self.src, env=env or self.env, stdout=f, stderr=subprocess.STDOUT)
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

    def cc16(self, name, source, obj, flags=()):
        # W16CC of gui.mk
        self.run(name, [self.tool('wcc'), '-zq', '-bt=windows', '-ml', '-zw', '-2', '-zl', '-s', '-i=rt'] +
                 list(flags) + ['-fo=' + obj, source], env=self.env16)

    def link_con(self, name, exe, objs, libs):
        # W32_CON of gui.mk
        stem = os.path.splitext(exe)[0]
        self.run(name + '-link', [self.tool('wlink'), 'system', 'nt', 'option',
                                  'quiet,nodefaultlibs,dosseg', 'runtime', 'console=3.10', 'option',
                                  'start=_cstart_', 'file', os.path.join(self.out, 'rt', 'con32.obj'),
                                  'name', exe, 'option', 'map=' + stem + '.map',
                                  'file', ','.join(objs), 'library', ','.join(libs)])

    def link_win(self, name, exe, objs, libs):
        # W32_WIN of gui.mk
        stem = os.path.splitext(exe)[0]
        self.run(name + '-link', [self.tool('wlink'), 'system', 'nt_win', 'option',
                                  'quiet,nodefaultlibs,dosseg', 'runtime', 'windows=3.10', 'option',
                                  'start=_wstart_', 'file', os.path.join(self.out, 'rt', 'gui32.obj'),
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
        for stem, define in (('con32', 'WK_CONSOLE'), ('gui32', 'WK_GUI'), ('dll32', 'WK_DLL')):
            self.cc('rt-' + stem, os.path.join('rt', 'rtstart.c'), os.path.join(rt, stem + '.obj'),
                    RT_WARN + ['-d' + define])
        lib = os.path.join(rt, 'wkrt32.lib')
        if os.path.exists(lib):
            os.remove(lib)
        self.run('rt-lib', [self.tool('wlib'), '-q', '-n', '-b', lib] + ['+' + o for o in objs])
        return lib

    def runtime16(self):
        # RT16_OBJS, RT_GUI16 and RT16 of gui.mk
        rt = os.path.join(self.out, 'rt')
        objs = []
        for stem in RT16_C:
            o = os.path.join(rt, '16', stem + '.obj')
            self.cc16('rt16-' + stem, os.path.join('rt', stem + '.c'), o, RT_WARN)
            objs.append(o)
        o = os.path.join(rt, '16', 'rtint16.obj')
        self.run('rt16-rtint16', [self.nasm, '-f', 'obj', os.path.join('rt', 'rtint16.asm'), '-o', o])
        objs.append(o)
        self.run('rt16-gui16', [self.nasm, '-f', 'obj', os.path.join('rt', 'rtstart16.asm'),
                                '-o', os.path.join(rt, 'gui16.obj')])
        lib = os.path.join(rt, 'wkrt16.lib')
        if os.path.exists(lib):
            os.remove(lib)
        self.run('rt16-lib', [self.tool('wlib'), '-q', '-n', '-b', lib] + ['+' + o for o in objs])
        return lib

    def programs(self):
        lib = self.runtime()
        built = []
        video = os.path.join(self.out, 'gate_video_client.obj')
        self.cc('gate_video_client', os.path.join('qa', 'gate_video_client.c'), video, ['-wx', '-we'])
        extras = {}
        for stem in ('camera_sample', 'wave_soak', 'soak_analysis'):
            obj = os.path.join(self.out, stem + '.obj')
            self.cc(stem, os.path.join('qa', stem + '.c'), obj, ['-wx', '-we', '-ox'])
            extras[stem] = obj
        for name, source, stem, flags, libs, console in PROGRAMS:
            obj = os.path.join(self.out, stem + '.obj')
            exe = os.path.join(self.out, name + '.EXE')
            self.cc(name, source.replace('/', os.sep), obj, flags)
            objects = [obj]
            if name in ('STRMTEST', 'AVSTEST'):
                objects.extend([video, extras['camera_sample']])
            if name == 'WAVETEST':
                objects.extend([extras['wave_soak'], extras['soak_analysis']])
            (self.link_con if console else self.link_win)(name, exe, objects, [lib] + libs)
            built.append(exe)
        objs = []
        for stem in ('wpadet_main', 'wpadet'):
            obj = os.path.join(self.out, stem + '.obj')
            self.cc(stem, os.path.join('wpa', stem + '.c'), obj, ['-wx', '-we'])
            objs.append(obj)
        exe = os.path.join(self.out, 'WPADET.EXE')
        self.link_con('WPADET', exe, objs, [lib])
        built.append(exe)
        # WDMWAVE.DLL, by gui.mk's rule: its link file, then the PE checksum
        obj = os.path.join(self.out, 'wdmwave.obj')
        dll = os.path.join(self.out, 'WDMWAVE.DLL')
        self.cc('WDMWAVE', os.path.join('mmdrv', 'wdmwave.c'), obj, ['-bd', '-ox', '-wx', '-we'])
        pcm = os.path.join(self.out, 'wavepcm32.obj')
        self.cc('wavepcm32', os.path.join('mmdrv', 'wavepcm.c'), pcm, ['-bd', '-ox', '-wx', '-we'])
        self.run('WDMWAVE-link', [self.tool('wlink'), '@mmdrv/wdmwave.lnk', 'option',
                                  'nodefaultlibs,dosseg,map=' + os.path.join(self.out, 'WDMWAVE.map'),
                                  'name', dll, 'file', os.path.join(self.out, 'rt', 'dll32.obj') + ',' + obj + ',' + pcm,
                                  'library', lib])
        self.run('WDMWAVE-checksum', [sys.executable, '-I', '-B', os.path.join('installer', 'pe_checksum.py'), dll])
        built.append(dll)
        return built

    def win16(self):
        """W16CHECK.EXE, by gui.mk's rule; the Win16 programs of build/WIN3 are
        built by gui(), after the run time."""
        lib = self.runtime16()
        objs = []
        for source in W16CHECK_C:
            stem = os.path.basename(source)[:-2]
            obj = os.path.join(self.out, 'w16check', stem + '.obj')
            self.cc16('W16CHECK-' + stem, source.replace('/', os.sep), obj, ['-i=include', '-i=gui'])
            objs.append(obj)
        exe = os.path.join(self.out, 'W16CHECK.EXE')
        self.run('W16CHECK-link', [self.tool('wlink'), 'system', 'windows', 'option',
                                   'quiet,nodefaultlibs,stack=16000,version=3.0,map=' +
                                   os.path.join(self.out, 'W16CHECK.map'),
                                   'name', os.path.basename(exe), 'file', ','.join([os.path.join(self.out, 'rt', 'gui16.obj')] + objs),
                                   'library', lib], cwd=self.out)
        return [exe, self.win16_audio(lib)]

    def win16_audio(self, lib):
        startup = os.path.join(self.out, 'rt', 'dll16.obj')
        self.run('rt16-dll16', [self.nasm, '-f', 'obj', os.path.join('rt', 'rtstart16dll.asm'),
                                '-o', startup])
        objects = [startup]
        for stem in ('wdmwav16', 'wavepcm'):
            obj = os.path.join(self.out, stem + '-16.obj')
            self.cc16(stem + '-16', os.path.join('mmdrv', stem + '.c'), obj,
                      ['-bd', '-zu', '-3', '-i=include', '-wx', '-we'])
            objects.append(obj)
        output = os.path.join(self.out, 'WIN95')
        os.makedirs(output, exist_ok=True)
        driver = os.path.join(output, 'WDMWAV16.DRV')
        self.run('WDMWAV16-link', [self.tool('wlink'), '@mmdrv/wdmwav16.lnk', 'name', driver,
                                   'option', 'map=' + os.path.join(output, 'WDMWAV16.map'),
                                   'file', ','.join(objects), 'library', lib])
        shutil.copyfile(os.path.join(self.src, 'mmdrv', 'wdmwav16.inf'),
                        os.path.join(output, 'WDMWAV16.INF'))
        return driver

    def gui(self):
        """The Setup, Info and Uninstall programs of build/WIN3 (Win16, NE) and
        build/NT3, by installer/build_gui.py, which reads the run time written
        above and copies the kernel images into the two folders."""
        # build_gui.py copies these into build/WIN3 and build/NT3; the groups
        # of build_msvc.py that make them run before this one
        missing = [n + ext for n in ('WINWDM', 'W100', 'W105', 'W110', 'W120', 'W130') for ext in ('.386', '.SYS')
                   if not os.path.isfile(os.path.join(self.out, n + ext))]
        if missing:
            print('build_w32: build/WIN3 and build/NT3 not built, the kernel images are not in %s: %s'
                  % (self.out, ' '.join(missing)))
            return []
        self.run('build_gui', [sys.executable, '-I', '-B', os.path.join('installer', 'build_gui.py'),
                               '--out', self.out], env=dict(self.env, WATCOM=self.watcom))
        return [os.path.join(self.out, d, n + '.EXE') for d in ('WIN3', 'NT3')
                for n in ('SETUP', 'INFO', 'UNINST') + (('NTSVC',) if d == 'NT3' else ())]

    def all(self):
        """Every program, in the order of the whole build."""
        return self.programs() + self.win16() + self.gui() + self.wpa_programs()

    def info_probe(self):
        """Instrumented INFO.EXE used only by the target-selection reading."""
        self.runtime()
        self.run('build_qa_info', [sys.executable, '-I', '-B', 'installer/build_gui.py',
                                   '--out', self.out, '--qa-info'])
        return os.path.join(self.out, 'QAINFO.EXE')

    def copies(self):
        root = os.path.dirname(self.src)
        made = []
        for name, rel in COPIES:
            dest = os.path.join(self.out, name)
            shutil.copyfile(os.path.join(root, *rel.split('/')), dest)
            made.append(dest)
        return made


    def wpa_programs(self):
        """The supplicant programs, linked with the port's library
        build/wpa/libwkwpa.a (mk/wpaport.mk, built by make with the i686
        MinGW-w64 GCC), as build_wpalib.py links WPACHECK.EXE. Without the
        library they are not built, and the build says so."""
        archive = os.path.join(self.out, 'wpa', 'libwkwpa.a')
        if not os.path.isfile(archive):
            print('build_w32: WKWPASVC.EXE and WKWPA.EXE not built, %s is missing: '
                  'build it with make build/wpa/libwkwpa.a first' % archive)
            return []
        lib = os.path.join(self.out, 'rt', 'wkrt32.lib')
        if not os.path.isfile(lib):
            lib = self.runtime()
        flags = ['-i=include', '-i=wpa/port', '-i=wpa/prog', '-wx', '-we']
        objects = {}
        for stem in ('wkwpaui', 'wkwpasd', 'wkwpahost', 'wkwpasvc'):
            obj = os.path.join(self.out, stem + '.obj')
            self.cc(stem, os.path.join('wpa', 'prog', stem + '.c'), obj, flags)
            objects[stem] = obj
        common = [objects['wkwpaui'], objects['wkwpahost']]
        exe = os.path.join(self.out, 'WKWPASVC.EXE')
        self.link_con('WKWPASVC', exe, [objects['wkwpasvc'], objects['wkwpasd']] + common,
                      [lib, archive, 'advapi32'])
        built = [exe]
        source = os.path.join('wpa', 'prog', 'wkwpa.c')
        if os.path.isfile(os.path.join(self.src, source)):
            obj = os.path.join(self.out, 'wkwpa.obj')
            self.cc('wkwpa', source, obj, flags)
            exe = os.path.join(self.out, 'WKWPA.EXE')
            self.link_win('WKWPA', exe, [obj] + common, [lib, archive, 'advapi32', 'user32'])
            built.append(exe)
        else:
            print('build_w32: WKWPA.EXE not built, wpa/prog/wkwpa.c is not present')
        if check_i386(self.out):
            raise SystemExit(1)
        return built


def main(argv):
    here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    p = argparse.ArgumentParser(description='Builds the Win32 and Win16 programs with Open Watcom 2.')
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
    for path in b.all() + b.copies():
        print('build_w32: wrote %s' % path)
    print('build_w32: done')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
