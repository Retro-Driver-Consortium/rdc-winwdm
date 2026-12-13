#!/usr/bin/env python3
"""The 64-bit build group (design record 0088, section 3).

Builds x64 kernel images with the amd64 compiler and linker of WDK 7.1 against
lib/wnet/amd64 (the Windows XP x64 and Server 2003 x64 level, the lowest x64
target), optionally test signs them. The 32-bit images stay with build_msvc.py.

usage: build_x64.py --kit KITDIR --src SRCDIR --out OUTDIR [--sign PFX --pass-file FILE] IMAGE...
       IMAGE is a name of IMAGES below, or "smoke" for the toolchain's proof image.

The route C stub WKN6.SYS (design record 0089) is built here too, from the same kit: wkn6xp
for Windows XP and Server 2003 x86 (the x86 compilers and lib/wxp/i386, with the portable
WDM 6.00 table built in) and wkn6x64 for Windows XP x64 and Server 2003 x64. Each is written
to OUTDIR/WKN6XP/WKN6.SYS and OUTDIR/WKN6X64/WKN6.SYS, as scripts/imports names them. The
image is for the release; with WKN6_TRACE=1 in the environment the image is the trace build,
written to OUTDIR/WKN6XPT or OUTDIR/WKN6X64T and never the release's folder.
Both normal targets build the Native 802.11 face and the built-in CNG table (record 0122).
The wkn6x64wifi target retains the qualification output path OUTDIR/WKN6X64WIFI/WKN6.SYS
(WKN6X64WIFIT for tracing) for the same build configuration.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import os
import re
import struct
import subprocess
import sys

# image name -> (output file, sources relative to src, extra defines[, options])
# options: 'imports' = [(dll, [.inc files of WK_IMPORT(name) rows])], names the kit's
# libraries lack, imported through a library made here from those names (the x64
# symbol of an import is its plain name).
# What the stubs build in beside their own source: the portable 6.00 table and its NT backend.
SUPPLEMENT = ['kernel/wdm600.c', 'w120/wk600nt.c', 'w120/wk600nt64.asm', 'kernel/wdmcpu.c',
              'kernel/wdxpversion.c', 'kernel/csq.c', 'w120/wkwdfmod.c', 'w120/wkstubreg.c']
# The route C stub: the loader, the 32 bit NDIS 6 layer, the PE binder and the WDF binder; on
# x86 the portable 6.00 table (and the lookup that gives the loader its names) is built in.
WKN6_CORE = ['ndis/wkn6load.c', 'ndis/wkn6wdf.c', 'ndis/ndis6pure.c', 'kernel/pebind.c', 'ndis/wkn6sys.c',
             'ndis/wkn6usbd.c', 'kernel/usbd_w7.c', 'kernel/wkdevicesec.c']
WKN6_TABLE = ['kernel/wdm600.c', 'w120/wk600nt.c', 'kernel/wdmsvc.c', 'kernel/wdmcpu.c', 'kernel/wdxpversion.c',
              'kernel/csq.c', 'kernel/wdmext.c', 'kernel/bitmap.c', 'kernel/wdmpower.c',
              'w120/wks600stubsys.c', 'ndis/wkn6xp2.c', 'host/hmathc.c',
              # The cng.sys names the loader binds from WkCngExports (record 0116; record 0122, section 5.1).
              'kernel/wkcng.c', 'kernel/wkcngalg.c', 'kernel/wkcngtab.c']
WKN6_DEFINES = ['-DNDIS_MINIPORT_DRIVER=1', '-DNDIS51_MINIPORT=1']
CARRIER = ['ndis/wkn6carrier.c', 'kernel/wkunwv1.c']
WKS600 = ['w120/wkw600stub.c', 'w120/wks600stubsys.c', 'kernel/pebind.c',
          'kmdf/wkwdfboot.c', 'kmdf/wkwdfclient.c'] + SUPPLEMENT + CARRIER
WKS600_DEFINES = ['-DWK_PE64', '-DWK_WDF_NATIVE_ROUTE']
WKN6_WIFI = ['ndis/wkn6wglue.c', 'ndis/wkn6wifi.c']
WKN6_X64 = (WKN6_CORE + ['ndis/wkn6carrier.c', 'ndis/wkn6w600.c', 'w120/wks600stubsys.c']
            + ['kmdf/wkwdfboot.c', 'kmdf/wkwdfclient.c']
            + SUPPLEMENT + WKN6_WIFI + ['kernel/wkcng.c', 'kernel/wkcngalg.c', 'kernel/wkcngtab.c'])
WKN6_X64_DEFINES = WKN6_DEFINES + ['-DWK_PE64', '-DWKN6_W600', '-DWKN6_NATIVE_WIFI', '-DWKN6_CNG',
                                  '-DWKN6_OWN_KMDF']
WKN6_X64_OPTIONS = {'libs': ['ndis.lib'], 'fixed': False, 'trace': True}
IMAGES = {
    'smoke': ('WKX64S.SYS', ['installer/x64smoke.c'], []),
    'wk6usb': ('WK6USB.SYS', ['qa/wk6usb.c'], [], {'libs': ['usbd.lib'], 'relocs': True}),
    # The WDM 6.00 loader stubs (record 0088, section 4.3) and the probes.
    # On XP x64 and Server 2003 x64 an adopted image with a version 2 unwind record runs in a carrier with a translated table
    # (record 0127): the carrier's planner and check, and the translator.
    'wks600l': ('WKS600L.SYS', WKS600, WKS600_DEFINES, {'repro': True}),
    'wks600u': ('WKS600U.SYS', WKS600, WKS600_DEFINES + ['-DWKS600_USBD'],
                {'repro': True, 'libs': ['usbd.lib']}),
    'wkw69t': ('WKW69T.SYS', ['qa/wkw69t/probe.c', 'qa/wkw69t/services.c'], [],
                {'relocs': True, 'imports': [('ntoskrnl.exe', ['qa/wkw69t/version.inc', 'qa/wkw69t/services.inc',
                                                               'qa/wkw69t/events.inc'])]}),
    'wkw69l': ('WKW69L.SYS', ['qa/wkw69t/probe.c'], ['-DWK_LEVEL_ONLY'],
                {'relocs': True, 'imports': [('ntoskrnl.exe', ['qa/wkw69t/events.inc'])]}),
    'wkw69b': ('WKW69B.SYS', ['qa/wkw69t/probe.c'], ['-DWK_BASELINE_ONLY'],
                {'relocs': True, 'imports': [('ntoskrnl.exe', ['qa/wkw69t/events.inc'])]}),
    # WKN6.SYS (record 0089, section 3). 'arch' x86 takes the kit's x86 compilers and lib/wxp/i386;
    # 'wdf' the KMDF library whose binder the image links; 'fixed' False leaves the linker's default.
    'wkn6xp': ('WKN6.SYS', WKN6_CORE + WKN6_TABLE + WKN6_WIFI,
               WKN6_DEFINES + ['-DWKN6_XP_TABLE', '-DWKN6_NATIVE_WIFI', '-DWK_WDK71'],
               {'arch': 'x86', 'folder': 'WKN6XP', 'libs': ['ndis.lib'], 'wdf': '1.9', 'fixed': False,
                'trace': True, 'subsystem': '5.01'}),
    # x64: the vendor image in a carrier the system loads, the 6.00 supplement as the kernel
    # resolver's second source (record 0121).
    'wkn6x64': ('WKN6.SYS', WKN6_X64, WKN6_X64_DEFINES, dict(WKN6_X64_OPTIONS, folder='WKN6X64')),
    'wkn6x64wifi': ('WKN6.SYS', WKN6_X64, WKN6_X64_DEFINES,
                    dict(WKN6_X64_OPTIONS, folder='WKN6X64WIFI')),
    # Supplicant protocol door and the test-only USB miniport for R11 (record 0036).
    'wknwpapx64': ('WKNWPAP.SYS',
                   ['ndis/wknwpap.c', 'ndis/wkndwpa.c', 'ndis/wknwpa.c', 'kernel/memory.c'],
                   ['-DNDIS50=1', '-DWKN_DOOR_PROTOCOL', '-DWK_LOCAL_MEMSET', '-Oi-'],
                   {'libs': ['ndis.lib'], 'folder': 'WKNWPAPX64', 'warnings': '-W4'}),
    'wkwltestx64': ('WKWLTEST.SYS',
                    ['qa/wkwltest/wkwltest.c', 'qa/wkwltest/wkwlpure.c', 'kernel/memory.c'],
                    ['-DWK_LOCAL_MEMSET', '-Oi-'],
                    {'libs': ['ndis.lib'], 'folder': 'WKWLTESTX64', 'warnings': '-W4'}),
}

DEFINES = ['-D_WIN64', '-D_AMD64_', '-DAMD64', '-DNTDDI_VERSION=0x05020000',
           '-D_WIN32_WINNT=0x0502', '-DWINVER=0x0502', '-D_NT_TARGET_VERSION=0x0502']
CFLAGS = ['-nologo', '-c', '-W3', '-WX', '-Gz', '-Gy', '-GS-', '-Zl', '-Oxs']
LIBS = ['ntoskrnl.lib', 'hal.lib', 'BufferOverflowK.lib']
# The 32 bit images: Windows XP, the lowest x86 target of the kit's libraries.
DEFINES_X86 = ['-D_X86_', '-Di386', '-DSTD_CALL', '-DNTDDI_VERSION=0x05010000',
               '-D_WIN32_WINNT=0x0501', '-DWINVER=0x0501', '-D_NT_TARGET_VERSION=0x0501']
LIBS_X86 = ['ntoskrnl.lib', 'hal.lib']


class Build:
    def __init__(self, args):
        self.kit = os.path.abspath(args.kit)
        self.src = os.path.abspath(args.src)
        self.out = os.path.abspath(args.out)
        self.cl = os.path.join(self.kit, 'bin', 'x86', 'amd64', 'cl.exe')
        self.link = os.path.join(self.kit, 'bin', 'x86', 'amd64', 'link.exe')
        self.ml = os.path.join(self.kit, 'bin', 'x86', 'amd64', 'ml64.exe')
        self.sign = os.path.join(self.kit, 'bin', 'x86', 'SignTool.exe')
        self.lib = os.path.join(self.kit, 'lib', 'wnet', 'amd64')
        self.cl86 = os.path.join(self.kit, 'bin', 'x86', 'x86', 'cl.exe')
        self.link86 = os.path.join(self.kit, 'bin', 'x86', 'x86', 'link.exe')
        self.lib86 = os.path.join(self.kit, 'lib', 'wxp', 'i386')
        self.pfx = os.path.abspath(args.sign) if args.sign else None
        self.pw = None
        if args.pass_file:
            with open(args.pass_file) as f:
                self.pw = f.read().strip()
        sysroot = os.environ.get('SystemRoot')
        if not sysroot:
            raise SystemExit('build_x64: SystemRoot is not set')
        bindirs = [os.path.join(self.kit, 'bin', 'x86', 'amd64'), os.path.join(self.kit, 'bin', 'x86'),
                   os.path.join(sysroot, 'system32')]
        temp = self.out
        self.env = {'PATH': os.pathsep.join(bindirs), 'SystemRoot': sysroot, 'TEMP': temp, 'TMP': temp}
        self.env86 = dict(self.env, PATH=os.pathsep.join([os.path.join(self.kit, 'bin', 'x86', 'x86')] + bindirs[1:]))
        os.makedirs(self.out, exist_ok=True)

    def run(self, argv, cwd, env=None):
        r = subprocess.run(argv, cwd=cwd, env=env or self.env, stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT, creationflags=subprocess.CREATE_NO_WINDOW)
        text = r.stdout.decode('ascii', 'replace')
        if r.returncode != 0:
            sys.stdout.write(text)
            raise SystemExit('build_x64: failed: ' + ' '.join(argv[:2]))
        return text

    def import_lib(self, tag, dll, incs):
        """An x64 import library from the WK_IMPORT(name) rows of .inc files."""
        names = []
        for inc in incs:
            with open(os.path.join(self.src, inc), encoding='ascii') as f:
                names += re.findall(r'^WK_IMPORT\((\w+)\)$', f.read(), re.M)
        deffile = os.path.join(self.out, tag + '.def')
        with open(deffile, 'w', encoding='ascii', newline='\r\n') as f:
            f.write('LIBRARY %s\nEXPORTS\n' % dll)
            for n in sorted(set(names)):
                f.write('    %s\n' % n)
        path = os.path.join(self.out, tag + '.lib')
        self.run([self.link, '-lib', '-nologo', '-machine:x64', '-def:' + deffile, '-out:' + path], self.out)
        return path

    @staticmethod
    def has_relocations(path):
        """Whether the PE32+ image has a base relocation directory (data directory 5)."""
        with open(path, 'rb') as f:
            data = f.read(4096)
        pe = struct.unpack_from('<I', data, 0x3C)[0]
        rva, size = struct.unpack_from('<II', data, pe + 24 + 112 + 5 * 8)
        return bool(rva and size)

    def image(self, name):
        entry = IMAGES[name]
        out, sources, extra = entry[:3]
        options = entry[3] if len(entry) > 3 else {}
        x86 = options.get('arch') == 'x86'
        cl, link, libdir = (self.cl86, self.link86, self.lib86) if x86 else (self.cl, self.link, self.lib)
        env = self.env86 if x86 else self.env
        folder = self.out
        if name.startswith('wks600') and os.environ.get('WKS600_TRACE') == '1':
            if os.path.basename(os.path.realpath(folder)).lower() == 'w600sx64':
                raise SystemExit('build_x64: use a separate --out folder for WKS600_TRACE')
            extra = list(extra) + ['-DWKS600_TRACE']   # a test build: the stub says what it does on port 0xE9
        objdir = 'obj-' + name
        traced = False
        if options.get('trace') and os.environ.get('WKN6_TRACE') == '1':
            extra = list(extra) + ['-DWKN6_TRACE']     # a test build: the image traces to the debugger; its own folder
            objdir += 'T'                               # and its own object folder: a trace never reuses a plain object
            traced = True
        if 'folder' in options:
            folder = os.path.join(self.out, options['folder'] + ('T' if traced else ''))
            os.makedirs(folder, exist_ok=True)
        inc = [os.path.join(self.kit, 'inc', d) for d in ('ddk', 'api', 'crt')]
        incs = ['-I' + os.path.join(self.src, 'include'), '-I' + os.path.join(self.src, 'kernel')]
        if 'folder' in options:
            incs += ['-I' + os.path.join(self.src, 'ndis'), '-I' + os.path.join(self.src, 'w120')]
        incs += ['-I' + d for d in inc]
        flags = list(CFLAGS)
        if options.get('warnings') == '-W4':
            # WDK ndis.h uses anonymous unions and explicitly aligned structures.
            # Keep warnings about conversions and pointer widths enabled.
            flags.remove('-W3')
            flags += ['-W4', '-wd4201', '-wd4324']
        defines = DEFINES_X86 if x86 else DEFINES
        objs = []
        for s in sources:
            # one object folder for each image: the stubs' L and U builds differ only by defines
            os.makedirs(os.path.join(self.out, objdir), exist_ok=True)
            obj = os.path.join(objdir, os.path.splitext(os.path.basename(s))[0] + '.obj')
            if s.endswith('.asm'):
                self.run([self.ml, '-nologo', '-c', '-Fo' + os.path.join(self.out, obj),
                          os.path.join(self.src, s)], self.out)
            else:
                cflags = [f for f in flags if f != '-WX'] if s in options.get('nowx', []) else flags
                self.run([cl] + cflags + defines + extra + incs + ['-Fo' + os.path.join(self.out, obj),
                          os.path.join(self.src, s)], self.out, env)
            objs.append(os.path.join(self.out, obj))
        target = os.path.join(folder, out)
        libs = [os.path.join(libdir, l) for l in (LIBS_X86 if x86 else LIBS) + options.get('libs', [])]
        if 'wdf' in options:
            libs.append(os.path.join(self.kit, 'lib', 'wdf', 'kmdf', 'i386' if x86 else 'amd64', options['wdf'], 'wdfldr.lib'))
        for dll, files in options.get('imports', []):
            libs.insert(0, self.import_lib(os.path.splitext(out)[0].lower() + '-' + os.path.splitext(dll)[0].lower() + '-imports', dll, files))
        argv = [link, '-nologo', '-DRIVER', '-SUBSYSTEM:NATIVE,' + options.get('subsystem', '5.02'), '-ENTRY:DriverEntry',
                '-NODEFAULTLIB', '-RELEASE'] + ([] if options.get('fixed') is False else ['-FIXED:NO'])
        if x86:
            argv.append('-ALIGN:32')   # the sections of a 32 bit image of the lowest XP loaders: 32 byte alignment
        if options.get('repro'):
            argv += ['/Brepro', '/debug:none', '/PDBPATH:NONE']
        self.run(argv + ['-OUT:' + target] + objs + libs, self.out, env)
        if options.get('relocs') and not self.has_relocations(target):
            raise SystemExit('build_x64: %s has no base relocation directory, which the stub binder needs' % out)
        if self.pfx:
            self.run([self.sign, 'sign', '-f', self.pfx, '-p', self.pw, '-fd', 'sha1', target], self.out)
            # the test root is not installed on the build host, so verify answers
            # with exit 1 and the one "not trusted" chain error for a good test
            # signature; any other answer is a fault
            r = subprocess.run([self.sign, 'verify', '-pa', target], cwd=self.out, env=self.env,
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                               creationflags=subprocess.CREATE_NO_WINDOW)
            text = ' '.join(r.stdout.decode('ascii', 'replace').split())
            if r.returncode != 0 and not (r.returncode == 1 and 'Number of errors: 1' in text and
                    'terminated in a root certificate which is not trusted' in text):
                print(text)
                raise SystemExit('build_x64: signature check failed on ' + target)
        return target


def main(argv):
    p = argparse.ArgumentParser()
    p.add_argument('--kit', required=True)
    p.add_argument('--src', required=True)
    p.add_argument('--out', required=True)
    p.add_argument('--sign')
    p.add_argument('--pass-file')
    p.add_argument('images', nargs='+')
    args = p.parse_args(argv)
    if bool(args.sign) != bool(args.pass_file):
        raise SystemExit('build_x64: --sign and --pass-file go together')
    b = Build(args)
    for name in args.images:
        if name not in IMAGES:
            raise SystemExit('build_x64: unknown image ' + name)
        print(b.image(name))


if __name__ == '__main__':
    main(sys.argv[1:])
