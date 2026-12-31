"""Builds every program of src/mk/gui.mk and installer/build_gui.py that Open
Watcom 2 builds, on a Windows host, by the rules of src/mk/gui.mk (design
record 0023: the run time of rt/, no library of Open Watcom's), and copies
the guest-round files that need no compile into the same folder: the run
time (both word sizes), the Win32 programs SETUP.EXE, HOSTCTL.EXE, LOADTEST.EXE,
GATETEST.EXE, STRMTEST.EXE, AVSTEST.EXE, KITCHK.EXE, WAVETEST.EXE, INFCONV.EXE,
INFCONVC.EXE and WDMWAVE.DLL, the QA clients CMSS.EXE and INFREAD.EXE, the Win16 programs
W16CHECK.EXE and INFREAD9.EXE, and, through installer/build_gui.py, the Win16 programs of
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
    KITCHK.EXE SETUP.EXE WAVETEST.EXE WDMWAVE.DLL built here
    INFCONV.EXE INFCONVC.EXE                built here: RDC INF Converter (design record 0111)
    INFREAD.EXE                             built here: its SetupAPI reading (QA, not in the kit)
    W16CHECK.EXE                            built here (Win16)
    INFREAD9.EXE                            built here (Win16): the RDC INF Converter's SETUPX reading (QA, not in the kit)
    UNTEST PMCHECK HDALOAD W9DEVS ICHWAVE   built here, with PCTEST VENDTEST NTCHECK
    QAAGENT RTTEST WKLVREG                  (gui.mk's other Win32 programs)
    WIN3/*.EXE NT3/*.EXE                    by installer/build_gui.py, which copies the kernel
                                            images from <out> and so is not run (and says so)
                                            when they are not there
    WKBUS.INF WKFILT.INF WKSTRM.INF         copied from src/qa/wkbus.inf, wkfilt.inf and wkstrm.inf
    WKSCSIT.INF WKCLASS.INF     copied from src/qa/wkscsit.inf, wkclass.inf
    WKKEY.INF                              copied from src/qa/wkkey.inf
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
import re
import hashlib
import os
import shutil
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from kits import tools_kit, tools_file  # noqa: E402
from check_i386 import check as check_i386  # noqa: E402
from ar_normalise import normalise_file as normalise_archive  # noqa: E402
from pe_normalise import normalise_file  # noqa: E402

RT16_C = ['rtstr', 'rtfmt', 'rtfile', 'rtw16']
RT32_C = ['rtstr', 'rtconv', 'rtfmt', 'rtfile', 'rtargs', 'rtw32', 'rtpath32', 'rtren32', 'rtfind32', 'rtmem32', 'rtsha256']
RT_WARN = ['-wx', '-we', '-os']

# (program, source, object stem, extra compile flags, extra libraries, console)
PROGRAMS = [('HOSTCTL', 'qa/hostctl.c', 'hostctl', ['-i=include'], ['advapi32'], True),
            ('WKWDFX', 'qa/wkwdfx/wkwdfx.c', 'wkwdfx', RT_WARN, ['advapi32'], True),
            ('LOADTEST', 'qa/load_client.c', 'load_client', [], [], True),
            ('GATETEST', 'qa/gate_client.c', 'gate_client', ['-i=include'], [], True),
            ('WKFPUSE', 'qa/wkfpuse.c', 'wkfpuse', ['-wx', '-we'], [], True),
            ('WKGHAND', 'qa/wkgaps_client.c', 'wkghand', ['-wx', '-we', '-dWK_GAPS_TYPE'], [], True),
            ('WKGBCAST', 'qa/wkgaps_client.c', 'wkgbcast', ['-wx', '-we'], [], True),
            ('STRMTEST', 'qa/stream_client.c', 'stream_client', ['-wx', '-we'], ['advapi32'], True),
            ('AVSTEST', 'qa/avstream_client.c', 'avstream_client', ['-wx', '-we'], ['advapi32'], True),
            ('CMSHUT', 'qa/cm_shutdown.c', 'cm_shutdown', ['-wx', '-we'], [], False),
            ('CMSS', 'qa/cmss_client.c', 'cmss_client', ['-wx', '-we'], [], False),
            ('REBOOT95', 'qa/stream_reboot95.c', 'stream_reboot95', ['-wx', '-we'], [], False),
            ('KITCHK', 'qa/guest_check.c', 'guest_check', ['-i=include'], [], False),
            ('SETUP', 'gui/setup_launcher.c', 'setup_launcher', RT_WARN, ['advapi32'], False),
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
            ('RTTEST', 'qa/rt_test.c', 'rt_test', ['-wx', '-we'], [], True),
            ('INFCONV', 'qa/infconv/infconv.c', 'infconv', RT_WARN, ['user32', 'gdi32', 'comdlg32'], False),
            ('INFCONVC', 'qa/infconv/infconvc.c', 'infconvc', RT_WARN, [], True),
            ('INFREAD', 'qa/infread.c', 'infread', RT_WARN, [], True)]

HOSTCTL_COLLECTOR = (
    ('hostctl_collect', 'qa/hostctl_collect.c', []),
    ('hostctl_collect_win', 'qa/hostctl_collect_win.c', ['-dWK_KIT_VERSION={kit_version}']),
    ('hostctl_collect_evlog', 'kernel/wkevlog.c', ['-dWK_EVLOG_VXD', '-i=include']),
)
WKWDFX_C = ('wkwdfx_win', 'wkwdfx_core', 'wkcab', 'wkclaim', 'wkclaim_win')
MEDIA_C = ('camera_sample', 'wave_soak', 'soak_analysis')
KE2CALL_C = ('qa/ke2call.c', [])

# The objects RDC INF Converter's two programs share (design record 0111)
INFCONV_C = ['infconv_core', 'infconv_win']

# W16CHECK.EXE's sources, as gui.mk's rule has them
W16CHECK_C = ['qa/win16_target_check.c', 'gui/probe.c', 'gui/target.c']

# (published name, path from the repository root)
COPIES = [('WKBUS.INF', 'src/qa/wkbus.inf'),
          ('WKFILT.INF', 'src/qa/wkfilt.inf'),
          ('WKKEY.INF', 'src/qa/wkkey.inf'),
          ('WKSTRM.INF', 'src/qa/wkstrm.inf'),
          ('WKSCSIT.INF', 'src/qa/wkscsit.inf'),
          ('WKCLASS.INF', 'src/qa/wkclass.inf'),
          ('WKNOTIFY.REG', 'src/qa/wknotify.reg'),
          ('RUN-LEVEL.TXT', 'docs/testing/reported-levels/run-level.txt'),
          ('RUN-NOTIFY.TXT', 'docs/testing/wdm-110-notify/run-notify.txt'),
          ('RUN-NOTIFY31.TXT', 'docs/testing/wdm-110-notify/run-notify31.txt')]


def check_win16_exports(stem):
    """The link script exports what the module definition lists."""
    def read(path):
        with open(path, encoding='ascii') as f:
            return f.read()
    listed = {(name.upper(), number) for name, number in
              re.findall(r'^\s+(\w+)\s+@(\d+)\s*$', read(stem + '.def'), re.M)}
    linked = {(name.upper(), number) for name, number in
              re.findall(r'^export\s+(\w+)\.(\d+)\s*$', read(stem + '.lnk'), re.M)}
    if not listed or listed != linked:
        sys.exit('build_w32: %s.lnk does not export what %s.def lists: %s'
                 % (stem, stem, sorted(listed ^ linked)))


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
            r = subprocess.run(argv, cwd=cwd or self.src, env=env or self.env, stdout=f, stderr=subprocess.STDOUT,
                               creationflags=subprocess.CREATE_NO_WINDOW if os.name == 'nt' else 0)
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

    def link_pe(self, name, exe, argv, resources=None):
        self.run(name + '-link', [self.tool('wlink'), *argv])
        if resources:
            source, flags = resources
            res = os.path.splitext(exe)[0] + '.res'
            self.run(name + '-rc', [self.tool('wrc'), '-q', '-r', '-bt=nt',
                                    *flags, '-fo=' + res, source])
            self.run(name + '-res', [self.tool('wrc'), '-q', '-bt=nt', res, exe])
        normalise_file(exe)

    def link_program(self, name, exe, objs, libs, *, console=False, con_start=False, resources=None):
        # The GUI helper uses main() without allocating a console.
        subsystem = 'nt' if console else 'nt_win'
        runtime = 'console=3.10' if console else 'windows=3.10'
        startup = 'con32.obj' if console or con_start else 'gui32.obj'
        entry = 'start=_cstart_' if console or con_start else 'start=_wstart_'
        stem = os.path.splitext(exe)[0]
        self.link_pe(name, exe, ['system', subsystem, 'option', 'quiet,nodefaultlibs,dosseg',
                                'runtime', runtime, 'option', entry,
                                'file', os.path.join(self.out, 'rt', startup),
                                'name', exe, 'option', 'map=' + stem + '.map',
                                'file', ','.join(objs), 'library', ','.join(libs)], resources)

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
        return self.runtime_library(rt, 'wkrt32.lib', objs)

    def runtime_library(self, rt, name, objs):
        lib = os.path.join(rt, name)
        if os.path.exists(lib):
            os.remove(lib)
        # Watcom emits absolute THEADR names and build-host dependencies in OMF.
        members = ['+' + os.path.relpath(obj, rt) for obj in objs]
        self.run(name, [self.tool('wlib'), '-q', '-n', '-b', '-t', '-zld', name] + members, cwd=rt)
        normalise_archive(lib)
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
        return self.runtime_library(rt, 'wkrt16.lib', objs)

    def kit_version(self):
        with open(os.path.join(self.src, 'installer', 'kit_version.nsh'), encoding='ascii') as f:
            version = re.search(r'^!define KIT_VERSION "([0-9.]+)"\s*$', f.read(), re.M)
        if not version:
            raise SystemExit('build_w32: installer/kit_version.nsh has no KIT_VERSION')
        return version[1]

    def programs(self):
        kit_version = self.kit_version()
        version_flag = '-dWK_KIT_VERSION=' + kit_version
        lib = self.runtime()
        built = []
        video = os.path.join(self.out, 'gate_video_client.obj')
        self.cc('gate_video_client', os.path.join('qa', 'gate_video_client.c'), video, ['-wx', '-we'])
        extras = {}
        for stem in MEDIA_C:
            obj = os.path.join(self.out, stem + '.obj')
            self.cc(stem, os.path.join('qa', stem + '.c'), obj, ['-wx', '-we', '-ox'])
            extras[stem] = obj
        wkwdfx = []
        carrier = os.path.join(self.out, 'wkclaim_carrier.obj')
        if any(program[0] == 'WKWDFX' for program in PROGRAMS):
            self.cc('wkclaim_carrier', os.path.join('kernel', 'wkcarrier.c'), carrier, RT_WARN)
        for stem in WKWDFX_C:
            obj = os.path.join(self.out, stem + '.obj')
            self.cc(stem, os.path.join('qa', 'wkwdfx', stem + '.c'), obj, RT_WARN)
            wkwdfx.append(obj)
        infconv = []
        # INFCONVC /install (design record 0197).
        drvlogic = os.path.join(self.out, 'drvlogic.obj')
        self.cc('drvlogic', os.path.join('gui', 'drvlogic.c'), drvlogic, RT_WARN)
        for stem in INFCONV_C:
            obj = os.path.join(self.out, stem + '.obj')
            self.cc(stem, os.path.join('qa', 'infconv', stem + '.c'), obj,
                    RT_WARN + ([version_flag] if stem == 'infconv_core' else []))
            infconv.append(obj)
        for name, source, stem, flags, libs, console in PROGRAMS:
            obj = os.path.join(self.out, stem + '.obj')
            exe = os.path.join(self.out, name + '.EXE')
            self.cc(name, source.replace('/', os.sep), obj, flags + ([version_flag] if name in ('INFCONV', 'SETUP') else []))
            objects = [obj]
            if name == 'HOSTCTL':
                for part, path, extra in HOSTCTL_COLLECTOR:
                    extra = [flag.format(kit_version=kit_version) for flag in extra]
                    collect_obj = os.path.join(self.out, part + '.obj')
                    self.cc(part, path.replace('/', os.sep), collect_obj, RT_WARN + extra)
                    objects.append(collect_obj)
            if name in ('HOSTCTL', 'WKWDFX'):
                # The Setup claims (wkclaim*) are WKWDFX's alone.
                objects.extend(o for o in wkwdfx if name == 'WKWDFX' or 'wkclaim' not in o)
                if name == 'WKWDFX':
                    objects.append(carrier)
            if name in ('INFCONV', 'INFCONVC'):
                objects.extend(infconv)
                if name == 'INFCONVC':
                    objects.append(drvlogic)
            if name in ('STRMTEST', 'AVSTEST'):
                objects.extend([video, extras['camera_sample']])
            if name == 'WAVETEST':
                objects.extend([extras['wave_soak'], extras['soak_analysis']])
            resources = {
                'SETUP': (os.path.join('resources', 'gui.rc'), ['-dWK_SETUP', '-dWK_STARTER']),
                'INFCONV': (os.path.join('qa', 'infconv', 'infconv.rc'), []),
            }.get(name)
            self.link_program(name, exe, objects, [lib] + libs, console=console, resources=resources)
            if name == 'WKWDFX':
                # DESKTOP Setup carries the same program linked for the GUI
                # subsystem (no console in a silent Setup) and checks the copy
                # it unpacks against this digest.
                gui = os.path.join(self.out, 'WKWDFXG.EXE')
                self.link_program('WKWDFXG', gui, objects, [lib] + libs, con_start=True)
                with open(gui, 'rb') as f, open(os.path.join(self.out, 'WKWDFXG.SHA'), 'w') as out:
                    out.write(hashlib.sha256(f.read()).hexdigest().upper())
                built.append(gui)
            built.append(exe)
        # WDMWAVE.DLL, by gui.mk's rule.
        obj = os.path.join(self.out, 'wdmwave.obj')
        dll = os.path.join(self.out, 'WDMWAVE.DLL')
        self.cc('WDMWAVE', os.path.join('mmdrv', 'wdmwave.c'), obj, ['-bd', '-ox', '-wx', '-we', '-i=include'])
        pcm = os.path.join(self.out, 'wavepcm32.obj')
        self.cc('wavepcm32', os.path.join('mmdrv', 'wavepcm.c'), pcm, ['-bd', '-ox', '-wx', '-we'])
        mix = os.path.join(self.out, 'wkmix32.obj')
        self.cc('wkmix32', os.path.join('mmdrv', 'wkmix.c'), mix, ['-bd', '-ox', '-wx', '-we'])
        self.link_pe('WDMWAVE', dll, ['@mmdrv/wdmwave.lnk', 'option',
                                  'nodefaultlibs,dosseg,map=' + os.path.join(self.out, 'WDMWAVE.map'),
                                  'name', dll, 'file', os.path.join(self.out, 'rt', 'dll32.obj') + ',' + obj + ',' + pcm + ',' + mix,
                                  'library', lib])
        built.append(dll)
        # RDCSHA.DLL, which DESKTOP Setup carries (gui.mk's rule).
        obj = os.path.join(self.out, 'rdcsha.obj')
        dll = os.path.join(self.out, 'RDCSHA.DLL')
        self.cc('RDCSHA', os.path.join('rt', 'rdcsha.c'), obj, ['-bd', '-ox', '-wx', '-we'])
        self.link_pe('RDCSHA', dll, ['@rt/rdcsha.lnk', 'option',
                                     'nodefaultlibs,dosseg,map=' + os.path.join(self.out, 'RDCSHA.map'),
                                     'name', dll, 'file', os.path.join(self.out, 'rt', 'dll32.obj') + ',' + obj,
                                     'library', lib])
        built.append(dll)
        return built

    def win16(self):
        """W16CHECK.EXE, by gui.mk's rule; the Win16 programs of build/WIN3 are
        built by gui(), after the run time."""
        lib = self.runtime16()
        startup = os.path.join(os.path.dirname(lib), 'gui16.obj')
        startup = os.path.relpath(startup, self.out)
        runtime = os.path.relpath(lib, self.out)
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
                                   'name', os.path.basename(exe), 'file',
                                   ','.join([startup] + [os.path.relpath(obj, self.out) for obj in objs]),
                                   'library', runtime], cwd=self.out)
        # WLINK can put the output pathname in the NE name table.
        # Link INFREAD9.EXE by basename, as infconv.mk does.
        obj = os.path.join(self.out, 'infread9.obj')
        reader = os.path.join(self.out, 'INFREAD9.EXE')
        self.cc16('INFREAD9', os.path.join('qa', 'infread9.c'), obj, RT_WARN)
        self.run('INFREAD9-link', [self.tool('wlink'), 'system', 'windows', 'option',
                                   'quiet,nodefaultlibs,stack=8192,version=3.10,map=' +
                                   os.path.join(self.out, 'INFREAD9.map'),
                                   'name', os.path.basename(reader), 'file',
                                   ','.join([startup, os.path.relpath(obj, self.out)]),
                                   'library', runtime], cwd=self.out)
        return [exe, reader, self.win16_audio(lib)]

    def win16_audio(self, lib):
        startup = os.path.join(self.out, 'rt', 'dll16.obj')
        self.run('rt16-dll16', [self.nasm, '-f', 'obj', os.path.join('rt', 'rtstart16dll.asm'),
                                '-o', startup])
        objects = [startup]
        for stem in ('wdmwav16', 'wavepcm', 'wkmix'):
            obj = os.path.join(self.out, stem + '-16.obj')
            self.cc16(stem + '-16', os.path.join('mmdrv', stem + '.c'), obj,
                      ['-bd', '-zu', '-3', '-i=include', '-wx', '-we'])
            objects.append(obj)
        # wlink reads the .lnk, not the .def: a message entry missing from it
        # is a whole service Windows never asks for.
        check_win16_exports(os.path.join(self.src, 'mmdrv', 'wdmwav16'))
        output = os.path.join(self.out, 'WIN95')
        os.makedirs(output, exist_ok=True)
        driver = os.path.join(output, 'WDMWAV16.DRV')
        self.run('WDMWAV16-link', [self.tool('wlink'), '@mmdrv/wdmwav16.lnk', 'name', driver,
                                   'option', 'map=' + os.path.join(output, 'WDMWAV16.map'),
                                   'file', ','.join(objects), 'library', lib])
        return driver

    def gui(self):
        """The Setup, Info and Uninstall programs of build/WIN3 (Win16, NE) and
        build/NT3, by installer/build_gui.py, which reads the run time written
        above and stages the files Setup reads in each folder."""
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
        return self.programs() + self.win16() + self.gui() + [self.dos()]

    def dos(self):
        """WKFPDOS.COM, the DOS program of design record 0184's reading."""
        com = os.path.join(self.out, 'WKFPDOS.COM')
        self.run('WKFPDOS', [self.nasm, '-f', 'bin', os.path.join('qa', 'wkfpdos.asm'), '-o', com])
        return com

    def ke2call(self):
        runtime = self.runtime()
        obj = os.path.join(self.out, 'ke2call.obj')
        exe = os.path.join(self.out, 'KE2CALL.EXE')
        source, flags = KE2CALL_C
        self.cc('ke2call', source.replace('/', os.sep), obj, flags)
        self.link_program('KE2CALL', exe, [obj], [runtime], console=True)
        return exe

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
