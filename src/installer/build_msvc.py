"""Builds the kernel images with MSVC 6.0 and the DDKs on a Windows host
(design record 0028, sections 4.1 to 4.8).

    python build_msvc.py [--src DIR] [--out DIR] [--msvc DIR] [--w2kddk DIR]
                         [--nt4ddk DIR] [--nasm FILE] [--watcom DIR] [GROUP...]

GROUP is one of:
    nt        WINWDM.SYS, W100.SYS to W130.SYS and the SDK's winwdm.lib
    class     PORTCLS.SYS, KS.SYS and USBD.SYS, with their exports (PORTCLS.SYS
              against kernel/msvc/portcls.h, the C declarations of the PortCls
              interfaces, the 2000 DDK's portcls.h declaring them for C++ only),
              and WIN95/PORTCLS.SYS, the driver host's PortCls for Windows 95
    host      WDMHOST.SYS, the WDM driver host for NT 3.1 to 4.0, its 64-bit
              arithmetic from host/hmath.asm and host/hmathc.c, STREAM.SYS's
              locking routine from host/hstrlock.asm and host/hstrlockc.c
    tests     the test drivers of src/mk/nt.mk, ref.mk, w120.mk and v95.mk
              (WKS064.SYS to WKLIBV.SYS, WKGATE.SYS and WKEDUPNP.SYS), STREAM.SYS's
              test minidriver in its two builds (WKSTRM.SYS, WKSTRMU.SYS) and
              its kernel client (WKSTRMC.SYS), and the import
              libraries they link, against the 2000 DDK's libraries,
              host/hmath.asm's helpers in WKW110.SYS, WKW110V.SYS and
              WKGATE.SYS; needs the nt group's winwdm.lib and the class
              group's memory object first
    selftest  the MSVC forms of kernel/wkcc.h, by qa/wkcc_test.c, and the
              helpers of host/hmath.asm, by qa/hmath_test.c, and the exception
              frame of host/hstrlock.asm, by qa/strlock_w32.c, each built as a
              console program of the build host and run there
    vmm       WINWDM.386, W100.386 to W130.386, fsdiag/WINWDM.386, the test
              image kitload/WINWDM.386 (WK_KIT_LOAD, with kitload-check over
              the link maps), the probe image pldrprobe/WINWDM.386
              (WK_PELDR_PROBE, design record 0039, step 0, with
              pldrprobe-check over the link maps) and the SDK's
              winwdm-vmm.lib: the C objects by
              MSVC 6.0, laid out by coff_res.py, the assembly by NASM, linked
              by JWlink (--jwlink, else WK_JWLINK)
    wkw120vxd WKW120.VXD, the static VxD that registers WKW120.SYS's WDM 1.20
              names beside the system's own WDM on the 98 family (design
              records 0039, 0041 and 0042, section 4.9): its name list
              generated from native.csv by installer/wkw120list.py, the
              detector images by installer/mkdetect.py, the C objects laid
              out by coff_res.py and linked by JWlink
    ndis      WKNDIS.SYS, the NDIS 5 miniport host (design record 0030), with
              its exports from ndis/wkndis.def and host/hmath.asm's helpers;
              WKNDIS95.SYS, its translator for Windows 95,
              WKNDIS3.SYS and WKNDIS31.SYS, the NT translators
    wpavxd    WKNWPA.VXD, the supplicant's door on Windows 98 and ME (design
              record 0036, section 3.3): its C by MSVC 6.0, laid out by
              coff_res.py, its assembly by NASM, linked by JWlink
    wkwltest  WKWLTEST.SYS, the test miniport of the supplicant's emulator
              readings (design record 0036, section 5), a test build only and
              not part of the whole build
    w32       HOSTCTL.EXE, LOADTEST.EXE, GATETEST.EXE, STRMTEST.EXE, KITCHK.EXE,
              WAVETEST.EXE, WDMWAVE.DLL and the Win16 W16CHECK.EXE with Open
              Watcom 2, and, through build_gui.py, build/WIN3 (Win16) and
              build/NT3's programs (build_w32.py, by the rules of
              src/mk/gui.mk), and WKBUS.INF, WKFILT.INF, WKSTRM.INF and the
              RUN-*.TXT files copied from their tracked paths, all into the same
              folder as the images

With no GROUP the whole build runs: every group, in the order above with
w32 last.

The kits are taken from the options, else from the environment (WK_MSVC6,
WK_W2KDDK, WK_NT4DDK, and WK_NASM, NASM's executable, for the groups that
assemble), else from the repository's tools folder (tools/MSVC600 or
tools/msvc6, tools/ntddk, tools/nt4ddk, tools/nasm/nasm.exe and
tools/jwlink/jwlink.exe; installer/kits.py); a missing kit stops the build.
--src is the
repository's src folder (default: the folder above this script), --out the
folder the images are written to (default: <src>/build). Every tool runs with
a PATH, INCLUDE and LIB of this script's own and nothing else inherited. Each
compile and link writes its output to <out>/msvc-logs/<name>.log; the first
that fails stops the build, its log printed.

Each image is marked for NT 3.1 (subsystem and OS version 3.10), linked at
0x10000 with 4096-byte sections, its link time stamp set to 0 and its
checksum written (pe_checksum.py), as the GCC build's images are.

Exit 0 when every image of every group asked for was written; 1 otherwise.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import os
import re
import struct
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pe_checksum  # noqa: E402
from kits import tools_kit, tools_file  # noqa: E402

TARGET_IDS = ['100', '105', '110', '120', '130']
# The groups that assemble a NASM source and so need --nasm.
ASSEMBLING = ['host', 'tests', 'selftest', 'ndis', 'w32']
WHOLE = ['nt', 'class', 'host', 'tests', 'selftest', 'vmm', 'wkw120vxd', 'ndis', 'wpavxd', 'w32']

# The options rdc-usb-windows gives MSVC 6.0 for its NT 3.1 to 4.0 images,
# with the 2000 DDK's _WIN32_WINNT and -X (design record 0028, section 4.3).
BASE_FLAGS = ['-nologo', '-c', '-X', '-W3', '-WX', '-Gz', '-Gy', '-Zp8', '-O1', '-Gs99999', '-GX-', '-Zl',
              '-D_X86_=1', '-Di386=1', '-DSTD_CALL', '-DCONDITION_HANDLING=1', '-DNT_UP=1', '-DNT_INST=0',
              '-DWIN32=100', '-D_NT1X_=100', '-DWINNT=1', '-D_WIN32_WINNT=0x0500']
NO_COMDAT = 'no-comdat'
O1_NO_COMDAT = ['-Og', '-Os', '-Oy', '-Ob1']

LINK_DRIVER = ['-nologo', '-driver', '-subsystem:native,3.10', '-osversion:3.10', '-entry:DriverEntry@8',
               '-base:0x10000', '-align:4096', '-filealign:4096', '-fixed:no', '-nodefaultlib', '-release']


class Build:
    def __init__(self, args):
        self.src = os.path.abspath(args.src)
        self.out = os.path.abspath(args.out)
        # Absolute: compiles run in src and links in the object folder.
        self.msvc = os.path.abspath(args.msvc)
        self.w2k = os.path.abspath(args.w2kddk)
        self.nt4 = os.path.abspath(args.nt4ddk)
        self.nasm = os.path.abspath(args.nasm) if args.nasm else None
        self.jwlink = os.path.abspath(args.jwlink) if args.jwlink else None
        self.watcom = os.path.abspath(args.watcom) if args.watcom else None
        self.keep_going = args.keep_going
        self.failed = []
        self.logs = os.path.join(self.out, 'msvc-logs')
        self.obj = os.path.join(self.out, 'msvc-obj')
        for d in (self.out, self.logs, self.obj):
            os.makedirs(d, exist_ok=True)
        # The build host's Windows folder, which the tools need on PATH.
        sysroot = os.environ.get('SystemRoot')
        if not sysroot:
            raise SystemExit('build_msvc: SystemRoot is not set')
        temp = os.environ.get('TEMP', self.obj)
        self.env = {
            'PATH': os.pathsep.join([os.path.join(self.msvc, 'VC98', 'BIN'),
                                     os.path.join(self.msvc, 'Common', 'MSDev98', 'Bin'),
                                     os.path.join(sysroot, 'system32')]),
            'SystemRoot': sysroot, 'TEMP': temp, 'TMP': temp, 'INCLUDE': '', 'LIB': '',
        }
        self.ddk_inc = ['-I' + os.path.join(self.src, 'include'),
                        # this repository's stand-ins for headers the 2000 DDK lacks
                        '-I' + os.path.join(self.src, 'kernel', 'msvc'),
                        '-I' + os.path.join(self.w2k, 'inc', 'ddk'),
                        '-I' + os.path.join(self.w2k, 'inc', 'ddk', 'wdm'),
                        '-I' + os.path.join(self.w2k, 'inc'),
                        # excpt.h and stdarg.h, which the 2000 DDK leaves to the
                        # compiler; headers only, no library of it is linked.
                        '-I' + os.path.join(self.msvc, 'VC98', 'INCLUDE')]
        self.nt4lib = os.path.join(self.nt4, 'lib', 'i386', 'free')
        # Windows looks for the program on the caller's PATH, not the child's.
        self.tool = dict((t, os.path.join(self.msvc, 'VC98', 'BIN', t.upper() + '.EXE')) for t in ('cl', 'link', 'lib'))

    def run(self, name, argv, keep_going=False, cwd=None):
        log = os.path.join(self.logs, name + '.log')
        with open(log, 'wb') as f:
            r = subprocess.run(argv, cwd=cwd or self.obj, env=self.env, stdout=f, stderr=subprocess.STDOUT)
        if r.returncode != 0:
            with open(log, 'rb') as f:
                sys.stdout.write(f.read().decode('ascii', 'replace'))
            if keep_going and self.keep_going:
                self.failed.append(name)
                return
            raise SystemExit('build_msvc: %s failed (exit %d), log %s' % (name, r.returncode, log))

    def asm(self, name, source):
        """A NASM source assembled as vxd.asm is (design record 0028, section 4.9)."""
        obj = os.path.join(self.obj, name + '.obj')
        self.run(name, [self.nasm, '-f', 'win32', '-o', obj, source.replace('/', os.sep)], True, self.src)
        return obj

    def check_compiled(self):
        # With --keep-going every compile of a group runs before the first link.
        if self.failed:
            raise SystemExit('build_msvc: %d compiles failed: %s' % (len(self.failed), ' '.join(self.failed)))

    def cc(self, name, source, flags):
        obj = os.path.join(self.obj, name + '.obj')
        # Run in src with the file named relative to it, so that __FILE__ (the
        # 2000 DDK's remove-lock macros take it) names no folder of the build
        # host, as GCC's rules in src give it.
        base = BASE_FLAGS
        if NO_COMDAT in flags:
            # MSVC 6.0 has no -Gy- (it reads -Gy and an unknown -G-, warning
            # D4002). -Gy out, and -O1 (-Og -Os -Oy -Ob1 -Gs -Gf -Gy) given as
            # its parts but -Gf, whose pooled strings are COMDAT sections of
            # .data, and -Gy; -Gs99999 follows.
            base = sum([O1_NO_COMDAT if f == '-O1' else [] if f == '-Gy' else [f] for f in BASE_FLAGS], [])
            flags = [f for f in flags if f != NO_COMDAT]
        self.run(name, [self.tool['cl']] + base + flags + ['-Fo' + obj, source.replace('/', os.sep)], True, self.src)
        return obj

    # The flag sets of src/Makefile, as MSVC takes them.
    def driver(self, extra=()):
        return ['-I' + os.path.join(self.src, 'include'), '-I' + os.path.join(self.msvc, 'VC98', 'INCLUDE')] + list(extra)

    def ddk(self, extra=()):
        return self.ddk_inc + list(extra)

    def nt(self, extra=()):
        return self.ddk(['-FI' + os.path.join(self.src, 'kernel', 'nt_legacy.h')] + list(extra))

    def vmm(self, extra=()):
        return self.ddk(['-D_NTOSKRNL_', '-D_NTSYSTEM_', '-D_NTHAL_', '-D_NTHALDLL_', '-DWK_VMM'] + list(extra))

    def link(self, image, objs, libs, extra=()):
        path = os.path.join(self.out, image)
        base = os.path.splitext(path)[0]
        self.run(image, [self.tool['link']] + LINK_DRIVER + list(extra) + ['-map:' + base + '.map', '-out:' + path] +
                 objs + libs)
        finish_image(path)
        return path

    def lib(self, name, objs):
        path = os.path.join(self.out, name)
        self.run(name, [self.tool['lib'], '-nologo', '-out:' + path] + objs)
        return path

    def group_nt(self):
        """WINWDM.SYS and the W1xx.SYS targets, and winwdm.lib (src/mk/nt.mk)."""
        shared = [
            self.cc('ntdriver', 'kernel/control.c', self.nt()),
            self.cc('nt_queue', 'kernel/queue.c', self.nt()),
            self.cc('nt_csq', 'kernel/csq.c', self.nt()),
            self.cc('nt_remove_lock', 'kernel/remove_lock.c', self.nt()),
            self.cc('nt_irp', 'kernel/irp.c', self.nt()),
            self.cc('nt_worker', 'kernel/nt_worker.c', self.nt()),
            self.cc('nt_pci_device', 'kernel/pci_device.c', self.nt()),
            self.cc('nt_pci_bus', 'kernel/pci_bus.c', self.nt()),
            self.cc('check', 'kernel/check.c', self.vmm(['-DWK_NATIVE_TYPES'])),
            self.cc('bitmap', 'kernel/bitmap.c', self.driver()),
            self.cc('memory', 'kernel/memory.c', self.driver()),
        ]
        libs = [os.path.join(self.nt4lib, 'ntoskrnl.lib'), os.path.join(self.nt4lib, 'hal.lib')]
        images = [('600', 'WINWDM.SYS')] + [(t, 'W%s.SYS' % t) for t in TARGET_IDS]
        targets = [self.cc('target' + tid, 'kernel/target.c', self.driver(['-DWK_TARGET_INDEX=WK_INDEX_' + tid]))
                   for tid, image in images]
        sdk = [os.path.join(self.obj, 'bitmap.obj'), os.path.join(self.obj, 'nt_csq.obj'),
               os.path.join(self.obj, 'nt_remove_lock.obj'), os.path.join(self.obj, 'nt_irp.obj'),
               self.cc('nt_scsi', 'kernel/scsi.c', self.ddk()),
               self.cc('nt_dma', 'kernel/dma.c', self.ddk()),
               self.cc('nt_interrupt', 'kernel/interrupt.c', self.ddk())]
        self.check_compiled()
        for target, (tid, image) in zip(targets, images):
            self.link(image, [target] + shared, libs)
        self.lib('winwdm.lib', sdk)


    def exports_def(self, source, name):
        """The .def link reads, written from a .def of src for GNU ld (design record
        0028, section 4.7): each row External=Internal @ordinal, the external
        name the GCC image exports (the @N taken off where --kill-at takes it
        off), the routine's decorated name, and the ordinal GNU ld gives it,
        the exports numbered in the order of their names. A row marked DATA
        (a variable) keeps the mark; a ; line is a comment."""
        rows = []
        with open(os.path.join(self.src, source), encoding='ascii') as f:
            for line in f:
                line = line.strip()
                if not line or line.startswith(';') or line.upper().startswith(('LIBRARY', 'EXPORTS')):
                    continue
                data = ''
                if line.endswith(' DATA'):
                    line, data = line[:-len(' DATA')].rstrip(), ' DATA'
                if '=' in line:
                    external, internal = line.split('=', 1)
                    external = external.strip('"')
                else:
                    internal = line
                    external = line.split('@', 1)[0]
                rows.append((external, internal, data))
        rows.sort(key=lambda r: r[0].encode('ascii'))
        path = os.path.join(self.obj, name)
        with open(path, 'w', encoding='ascii', newline='\r\n') as f:
            f.write('EXPORTS\n')
            for i, (external, internal, data) in enumerate(rows, 1):
                # link reads a decorated (stdcall) internal name as the
                # object's symbol, the C name's leading underscore written
                # out, and adds the underscore itself to a plain (cdecl or
                # data) one.
                symbol = '_' + internal if '@' in internal else internal
                f.write('    %s=%s @%d%s\n' % (external, symbol, i, data))
        return path

    def link_exports(self, image, objs, libs, deffile):
        path = os.path.join(self.out, image)
        base = os.path.splitext(path)[0]
        self.run(image, [self.tool['link']] + LINK_DRIVER + ['-def:' + deffile, '-implib:' + base + '.lib',
                 '-map:' + base + '.map', '-out:' + path] + objs + libs)
        finish_image(path)
        return path

    def group_class(self):
        """PORTCLS.SYS, KS.SYS and USBD.SYS (src/mk/ref.mk)."""
        nt4 = lambda *n: [os.path.join(self.nt4lib, x) for x in n]
        ks_memory = self.cc('ks_memory', 'kernel/memory.c', self.driver(['-DWK_LOCAL_MEMSET']))
        ks = [self.cc('ks_property', 'kernel/ks_property.c', self.ddk()),
              self.cc('ks_connect', 'kernel/ks_connect.c', self.ddk()),
              self.cc('ks_intersection', 'kernel/ks_intersection.c', self.ddk())]
        usbd = [self.cc('usbd_legacy', 'kernel/usbd_legacy.c', self.ddk())]
        portcls = [self.cc('portcls', 'kernel/portcls.c', self.ddk()),
                   self.cc('portcls_resources', 'kernel/portcls_resources.c', self.ddk())]
        self.check_compiled()
        self.link_exports('PORTCLS.SYS', portcls + [ks_memory], nt4('ntoskrnl.lib', 'hal.lib'),
                          self.exports_def('kernel/portcls.def', 'portcls-msvc.def'))
        self.link_exports('KS.SYS', ks + [ks_memory], nt4('ntoskrnl.lib'),
                          self.exports_def('kernel/ks.def', 'ks-msvc.def'))
        self.link_exports('USBD.SYS', usbd + [ks_memory], nt4('ntoskrnl.lib'),
                          self.exports_def('kernel/usbd.def', 'usbd-msvc.def'))
        self.group_win95_portcls(portcls + [ks_memory])
        self.group_stream(ks_memory)

    def group_stream(self, memory):
        """STREAM.SYS, the stream class as a library for hosted minidrivers on
        both backends (design record 0033): its core and its WDM side, KS.SYS's
        property handlers and pin creation compiled in again without KS.SYS's
        entry (WK_PCLIB), the layout check of stream_layout.c compiled and
        not linked. Linked with the 2000 DDK's import libraries: its names are
        WDM's, which WINWDM.386 and the driver host both give."""
        for top in (self.obj, self.logs):
            os.makedirs(os.path.join(top, 'STREAM'), exist_ok=True)
        flags = self.ddk(['-DWK_PCLIB'])
        objs = [self.cc('STREAM/stream', 'kernel/stream.c', flags),
                self.cc('STREAM/stream_core', 'kernel/stream_core.c', flags)]
        objs += [self.cc('STREAM/' + n, 'kernel/%s.c' % n, flags) for n in ('ks_property', 'ks_connect')]
        self.cc('STREAM/stream_layout', 'kernel/stream_layout.c', flags)
        self.check_compiled()
        w2k = lambda *n: [os.path.join(self.w2k, 'libfre', 'i386', x) for x in n]
        self.link_exports('STREAM.SYS', objs + [memory], w2k('ntoskrnl.lib', 'hal.lib'),
                          self.exports_def('kernel/stream.def', 'stream-msvc.def'))

    # The driver host's PortCls (HOST_SOURCES' pc* files) as the Windows 95
    # PORTCLS.SYS builds it.
    PCLIB_SOURCES = ['pcadapter', 'pcmisc', 'pcport', 'pcevent', 'pcmidi', 'pcwavert']

    def group_win95_portcls(self, shared):
        """WIN95/PORTCLS.SYS: the driver host's PortCls built over the WDM
        kernel's own routines (WK_PCLIB, kernel/portcls_wdm.c) with the KS
        helpers it calls and PcNewInterruptSync's and the resource lists'
        objects of PORTCLS.SYS, exporting every name of the host's table
        WhPortClsExports (kernel/portcls95.def), for WINWDM.386's library
        loader on Windows 95 (design record 0025, section 3.6). Linked with
        the 2000 DDK's import libraries: its Plug and Play names are WDM's,
        which the NT 4.0 DDK's do not hold."""
        # The image's folder, and the same name for its objects and logs.
        for top in (self.obj, self.logs, self.out):
            os.makedirs(os.path.join(top, 'WIN95'), exist_ok=True)
        flags = self.ddk(['-DWK_PCLIB'])
        objs = [self.cc('WIN95/' + n, 'host/%s.c' % n, flags) for n in self.PCLIB_SOURCES]
        objs.append(self.cc('WIN95/portcls_wdm', 'kernel/portcls_wdm.c', flags))
        # KS.SYS's sources again, without KS.SYS's entry (ks_property.c).
        objs += [self.cc('WIN95/' + n, 'kernel/%s.c' % n, flags) for n in ('ks_property', 'ks_connect', 'ks_intersection')]
        self.check_compiled()
        w2k = lambda *n: [os.path.join(self.w2k, 'libfre', 'i386', x) for x in n]
        self.link_exports(os.path.join('WIN95', 'PORTCLS.SYS'), objs + shared, w2k('ntoskrnl.lib', 'hal.lib'),
                          self.exports_def('kernel/portcls95.def', 'portcls95-msvc.def'))

    # src/mk/nt.mk's HOST_SOURCES and HOST_REUSED.
    HOST_SOURCES = ['hmain', 'hlog', 'hload', 'hexport', 'hdriver', 'hkernel', 'hkernel2', 'hkernel3', 'hbus',
                    'htree', 'hrundown', 'hpnp', 'hdma', 'hwdm', 'hio120', 'hreg', 'hfile', 'husb', 'hksusb', 'hport',
                    'pcadapter', 'pcmisc', 'pcport', 'pcevent', 'pcmidi', 'pcwavert', 'hstrlockc']
    HOST_REUSED = ['portcls', 'portcls_resources', 'ks_property', 'ks_connect', 'ks_intersection',
                   'usbd_legacy', 'remove_lock', 'wdmsvc', 'wdmnotify', 'wdmrtl', 'wdmsd', 'wdmcpu', 'csq', 'irp']

    def group_host(self):
        """WDMHOST.SYS (src/mk/nt.mk)."""
        for top in (self.obj, self.logs):
            os.makedirs(os.path.join(top, 'host'), exist_ok=True)
        host = self.nt(['-DWK_HOST'])
        objs = [self.cc('host/' + n, 'host/%s.c' % n, host) for n in self.HOST_SOURCES]
        objs += [self.cc('host/k_' + n, 'kernel/%s.c' % n, host) for n in self.HOST_REUSED]
        objs.append(self.cc('host/hmathc', 'host/hmathc.c', self.driver()))
        # The bitmap routines and the export table over them, with no DDK header (kernel/wdmext.c).
        objs += [self.cc('host/k_' + n, 'kernel/%s.c' % n, self.driver()) for n in ('bitmap', 'wdmext')]
        objs.append(self.asm('host/hmath', 'host/hmath.asm'))
        # The compiler's handlers for hosted drivers built with __try, over the
        # kernel's RtlUnwind (design record 0007, section 4a).
        objs.append(self.cc('host/k_wkseh', 'kernel/wkseh.c', self.driver()))
        objs.append(self.asm_def('host/wkseh', 'kernel/wkseh.asm', 'WK_SEH_IMPORT'))
        # STREAM.SYS's MmProbeAndLockPages under an exception frame (design
        # record 0033, section 3.10).
        objs.append(self.asm('host/hstrlock', 'host/hstrlock.asm'))
        objs.append(self.cc('ks_memory', 'kernel/memory.c', self.driver(['-DWK_LOCAL_MEMSET'])))
        self.check_compiled()
        # The zero-initialized data in .data, so that no section of the image is
        # marked as uninitialized data for NT 3.1's loader, as the GCC build has it.
        self.link('WDMHOST.SYS', objs, [os.path.join(self.nt4lib, 'ntoskrnl.lib'),
                                        os.path.join(self.nt4lib, 'hal.lib')], ['-merge:.bss=.data'])

    def import_lib(self, name, dll, names, undecorate=False):
        """An import library from a .def that LIBRARY dll and EXPORTS names
        give, written into the object folder: each name imported by itself,
        the symbol its name with the C underscore (lib /def), as GCC's
        dlltool gives it from the same names. With undecorate, imported names
        lose their stdcall decoration so KeGetRecommendedSharedDataAlignment
        is imported by its plain name, which WINWDM's loaders resolve on both
        backends (record 0043, section 3.1)."""
        deffile = os.path.join(self.obj, name + '.def')
        with open(deffile, 'w', encoding='ascii', newline='\r\n') as f:
            f.write('LIBRARY %s\nEXPORTS\n' % dll)
            for n in names:
                f.write('    %s\n' % n)
        path = self.lib_def(name, deffile)
        if undecorate:
            # LIB keeps @n in the imported name even when it knows the
            # stdcall symbol. WINWDM exports plain names: mark the short
            # import objects IMPORT_OBJECT_NAME_UNDECORATE (PE/COFF).
            with open(path, 'rb') as f:
                data = bytearray(f.read())
            pos = 8
            while pos + 60 <= len(data):
                size = int(data[pos + 48:pos + 58])
                body = pos + 60
                if size >= 20 and data[body:body + 4] == b'\0\0\xff\xff':
                    kind, = struct.unpack_from('<H', data, body + 18)
                    struct.pack_into('<H', data, body + 18, (kind & ~28) | 12)
                pos = body + size + (size & 1)
            with open(path, 'wb') as f:
                f.write(data)
        return path

    def lib_def(self, name, deffile):
        path = os.path.join(self.obj, name + '.lib')
        self.run(name, [self.tool['lib'], '-nologo', '-machine:ix86', '-def:' + deffile, '-out:' + path])
        return path

    def link_def(self, image, objs, libs, rows):
        """An image whose exports are rows (external name, symbol), numbered
        from 1 in the order of their names, as GNU ld numbers them."""
        rows = sorted(rows, key=lambda r: r[0].encode('ascii'))
        deffile = os.path.join(self.obj, os.path.splitext(image)[0].lower() + '-exports.def')
        with open(deffile, 'w', encoding='ascii', newline='\r\n') as f:
            f.write('EXPORTS\n')
            for i, (external, symbol) in enumerate(rows, 1):
                f.write('    %s=%s @%d\n' % (external, symbol, i))
        return self.link(image, objs, libs, ['-def:' + deffile])

    def group_tests(self):
        """The test drivers (src/mk/nt.mk, ref.mk, w120.mk, v95.mk) and
        STREAM.SYS's test minidriver and kernel client (design record 0033,
        section 8, step 6), linked with the 2000 DDK's import libraries
        (design record 0028, section 4.1)."""
        lib = lambda *n: [os.path.join(self.w2k, 'libfre', 'i386', x) for x in n]
        winwdm = os.path.join(self.out, 'winwdm.lib')
        ks_memory = os.path.join(self.obj, 'ks_memory.obj')
        for need in (winwdm, ks_memory):
            if not os.path.isfile(need):
                raise SystemExit('build_msvc: tests needs %s (groups nt and class first)' % need)
        for top in (self.obj, self.logs):
            os.makedirs(os.path.join(top, 'tests'), exist_ok=True)
        d = lambda name, source, *e: self.cc('tests/' + name, source, self.ddk(list(e)))
        n = lambda name, source, *e: self.cc('tests/' + name, source, self.nt(list(e)))
        o = {}
        for size in ('064', '076'):
            o['WKS' + size] = [d('wks' + size, 'qa/scsi_registration.c', '-DWK_SCSI_DESCRIPTOR_SIZE=%d' % int(size))]
        o['WKEDUDMA'] = [d('edudma', 'qa/edu_dma.c')]
        o['WKEDUIRQ'] = [d('eduirq_dma', 'qa/edu_dma.c', '-DWK_EDU_INTERRUPT'),
                         d('eduirq_irq', 'qa/edu_interrupt.c', '-DWK_EDU_INTERRUPT')]
        for image, probe in (('WKSADPT', []), ('WKSPCI', ['-DWK_SCSI_PCI']), ('WKSCTRL', ['-DWK_SCSI_CONTROL'])):
            o[image] = [d(image.lower(), 'qa/scsi_registration.c', '-DWK_SCSI_DESCRIPTOR_SIZE=80', '-DWK_SCSI_ADAPT', *probe)]
        o['WKUSBT'] = [d('wkusbt', 'qa/usb_test_drv.c')]
        o['WKBUS'] = [d('wkbus', 'qa/bus_test.c')]
        o['WKLVLIB'] = [d('wklvlib', 'qa/level_drv.c', '-DWK_LEVEL_LIB')]
        for x in ('A', 'B'):
            o['WKLVL' + x] = [d('wklvl' + x.lower(), 'qa/level_drv.c', '-DWK_LEVEL_NAME="%s"' % x)]
        o['WKHID'] = [n('wkhid', 'qa/hid_client.c')]
        o['WKPCINT'] = [d('pcint_dma', 'qa/edu_dma.c', '-DWK_EDU_INTERRUPT', '-DWK_EDU_PORTCLS'),
                        d('pcint_irq', 'qa/edu_interrupt.c', '-DWK_EDU_INTERRUPT', '-DWK_EDU_PORTCLS'),
                        d('pcint_portcls', 'qa/portcls_interrupt.c', '-DWK_EDU_INTERRUPT', '-DWK_EDU_PORTCLS')]
        o['WKKS'] = [n('wkks_property', 'qa/ks_property_test.c'), n('wkks_intersection', 'qa/ks_intersection_test.c'),
                     d('wkks_pin', 'qa/ks_pin_io.c')]
        o['WKW110'] = [d('wkw110', 'qa/wdm110_test.c')]
        o['WKW110V'] = [d('wkw110v', 'qa/wdm110_test.c', '-DWK_VMM_NAMES')]
        o['WKLOADT'] = [d('wkloadt', 'qa/vmm_load_test.c')]
        o['WKGATE'] = [d('wkgate', 'qa/gate_drv.c')]
        o['WKEDUPNP'] = [d('edupnp_core', 'qa/edu_pnp_core.c'), d('edupnp', 'qa/edu_pnp.c')]
        o['WKSEHT'] = [d('wkseht', 'qa/seh_test.c')]
        # Compiled with __try, importing _except_handler3 (design record 0007).
        o['WKSEHC'] = [d('wksehc', 'qa/sehc_test.c')]
        o['WKSEHF'] = [d('wksehf', 'qa/sehc_test.c', '-DWK_SEHC_FAULTS')]
        # The VMM backend's faults (step 7): one more each, and one no handler takes.
        o['WKSEHV'] = [d('wksehv', 'qa/sehc_test.c', '-DWK_SEHC_VMM')]
        o['WKSEHU'] = [d('wksehu', 'qa/sehc_test.c', '-DWK_SEHC_UNHANDLED')]
        o['WKSEHS'] = [d('wksehs', 'qa/sehs_test.c')]
        o['WKLIBT'] = [d('wklibt', 'qa/vmm_lib_drv.c', '-DWK_LIB_LIBRARY')]
        o['WKLIBU'] = [d('wklibu', 'qa/vmm_lib_drv.c', '-DWK_LIB_USER=1')]
        o['WKLIBV'] = [d('wklibv', 'qa/vmm_lib_drv.c', '-DWK_LIB_USER=2')]
        # STREAM.SYS's test minidriver, with the class's synchronization on
        # and off, and its kernel client (design record 0033, section 8, step 6).
        o['WKSTRM'] = [d('wkstrm', 'qa/stream_mini.c')]
        o['WKSTRMU'] = [d('wkstrmu', 'qa/stream_mini.c', '-DWK_STRM_UNSYNC')]
        o['WKSTRMC'] = [d('wkstrmc', 'qa/stream_kclient.c')]
        # The test images of the probe of design record 0039, step 0
        # (qa/pldrprobe.c loads them with VXDLDR's PE loader).
        o['WKPRBSYS'] = [d('wkprbsys', 'qa/pldrprobe_img.c', '-DWK_PRB_SYS')]
        o['WKPRBIMP'] = [d('wkprbimp', 'qa/pldrprobe_img.c', '-DWK_PRB_IMP')]
        # wdm110_test.c's 64-bit multiply and divide and gate_drv.c's multiply:
        # MSVC calls _allmul and _alldiv, which GCC does inline; the driver
        # host's helpers.
        helpers = [self.cc('tests/hmathc', 'host/hmathc.c', self.driver())]
        self.check_compiled()
        helpers.append(self.asm('tests/hmath', 'host/hmath.asm'))
        # The import libraries of src/mk's dlltool rules and the libraries' links.
        wklvlib = self.import_lib('wklvlib', 'WKLVLIB.SYS', ['WkLevelAsk@0'])
        wklibt = self.import_lib('wklibt', 'WKLIBT.SYS', ['WkltValue', 'WkltPoke'])
        wklibx = self.lib_def('wklibx', os.path.join(self.src, 'qa', 'vmm_lib_absent.def'))
        w110 = [self.lib_def('wdm110-' + m, os.path.join(self.src, 'qa', 'wdm110_%s.def' % m)) for m in ('ntoskrnl', 'hal')]
        w110v = [self.lib_def('wdm110v-' + m, os.path.join(self.src, 'qa', 'wdm110v_%s.def' % m)) for m in ('ntoskrnl', 'hal')]
        # The probe images' imports: one name of each VxD that registers
        # names under ntoskrnl.exe or hal.dll, and the probe's test names.
        prbsys = [self.import_lib('prbsys-ntoskrnl', 'ntoskrnl.exe',
                                  ['IofCallDriver', 'KeInitializeDpc', 'KeQuerySystemTime', 'KeCancelTimer',
                                   'KeSaveFloatingPointState', 'MmPageEntireDriver']),
                  self.import_lib('prbsys-hal', 'hal.dll', ['KfAcquireSpinLock', 'KeGetCurrentIrql',
                                                            'KeQueryPerformanceCounter'])]
        prbimp = [self.import_lib('prbimp-ntoskrnl', 'ntoskrnl.exe', ['WkProbeName', 'IofCallDriver']),
                  self.import_lib('prbimp-hal', 'hal.dll', ['KeFlushWriteBuffer', 'KeQueryPerformanceCounter']),
                  self.import_lib('prbimp-ndis', 'ndis.sys', ['WkProbeNdisName'])]
        links = [
            ('WKS064', [], lib('scsiport.lib')), ('WKS076', [], lib('scsiport.lib')),
            ('WKEDUDMA', [winwdm], lib('ntoskrnl.lib', 'hal.lib')),
            ('WKEDUIRQ', [winwdm], lib('ntoskrnl.lib', 'hal.lib')),
            ('WKSADPT', [winwdm], lib('scsiport.lib')), ('WKSPCI', [winwdm], lib('scsiport.lib')),
            ('WKSCTRL', [winwdm], lib('scsiport.lib')),
            ('WKUSBT', [], lib('ntoskrnl.lib', 'usbd.lib')),
            ('WKBUS', [], lib('ntoskrnl.lib')),
            ('WKLVLA', [wklvlib], lib('ntoskrnl.lib', 'usbd.lib')),
            ('WKLVLB', [wklvlib], lib('ntoskrnl.lib', 'usbd.lib')),
            ('WKHID', [ks_memory], lib('hidparse.lib', 'ntoskrnl.lib', 'hal.lib')),
            ('WKPCINT', [winwdm], lib('portcls.lib', 'ntoskrnl.lib', 'hal.lib')),
            ('WKKS', [ks_memory], lib('ks.lib', 'ntoskrnl.lib', 'hal.lib')),
            ('WKW110', helpers + w110, []), ('WKW110V', helpers + w110v, []),
            ('WKLOADT', [], lib('ntoskrnl.lib')),
            # The timer's 64-bit due time: MSVC calls _allmul.
            ('WKGATE', helpers, lib('ntoskrnl.lib')),
            ('WKEDUPNP', [], lib('ntoskrnl.lib', 'hal.lib')),
            ('WKSEHT', [], lib('ntoskrnl.lib', 'hal.lib')),
            ('WKSEHC', [], lib('ntoskrnl.lib', 'hal.lib')),
            ('WKSEHF', [], lib('ntoskrnl.lib', 'hal.lib')),
            # WKLIBT's WkltPoke: a fault in another hosted image.
            ('WKSEHV', [wklibt], lib('ntoskrnl.lib', 'hal.lib')),
            ('WKSEHU', [], lib('ntoskrnl.lib', 'hal.lib')),
            ('WKSEHS', [], lib('ntoskrnl.lib', 'hal.lib')),
            ('WKLIBU', [wklibt], lib('ntoskrnl.lib')),
            ('WKLIBV', [wklibt, wklibx], lib('ntoskrnl.lib')),
            # The 2000 DDK's stream.lib names STREAM.SYS's exports undecorated,
            # as STREAM.SYS exports them.
            ('WKSTRM', [ks_memory], lib('stream.lib', 'ntoskrnl.lib', 'hal.lib')),
            ('WKSTRMU', [ks_memory], lib('stream.lib', 'ntoskrnl.lib', 'hal.lib')),
            ('WKSTRMC', [ks_memory], lib('ntoskrnl.lib', 'hal.lib')),
            ('WKPRBSYS', prbsys, []), ('WKPRBIMP', prbimp, []),
        ]
        for image, extra, libs in links:
            self.link(image + '.SYS', o[image] + extra, libs)
        # The libraries export under the names GCC gives them: WkLevelAsk@0 as
        # GNU ld writes a stdcall name, WKLIBT's names as --kill-at leaves them.
        # link takes a decorated (stdcall) symbol as written and adds the
        # underscore to a plain (cdecl) one.
        self.link_def('WKLVLIB.SYS', o['WKLVLIB'], lib('ntoskrnl.lib'), [('WkLevelAsk@0', '_WkLevelAsk@0')])
        self.link_def('WKLIBT.SYS', o['WKLIBT'], lib('ntoskrnl.lib'),
                      [('DllInitialize', '_DllInitialize@4'), ('WkltValue', 'WkltValue'), ('WkltPoke', 'WkltPoke')])

    def group_selftest(self):
        """wkcc.h's MSVC branch on the build host (design record 0028, section 8).
        A test program, not an image: it links MSVC 6.0's own C library."""
        self.strlock_w32()
        obj = os.path.join(self.obj, 'wkcc_test.obj')
        exe = os.path.join(self.out, 'wkcc_test.exe')
        self.run('wkcc_test', [self.tool['cl'], '-nologo', '-c', '-W3', '-WX', '-O1', '-Gz',
                               '-I' + os.path.join(self.msvc, 'VC98', 'INCLUDE'), '-Fo' + obj,
                               os.path.join('qa', 'wkcc_test.c')], cwd=self.src)
        self.run('wkcc_test-link', [self.tool['link'], '-nologo', '-subsystem:console', '-out:' + exe, obj,
                                    '-libpath:' + os.path.join(self.msvc, 'VC98', 'LIB')])
        self.run('wkcc_test-run', [exe])
        with open(os.path.join(self.logs, 'wkcc_test-run.log'), 'rb') as f:
            sys.stdout.write(f.read().decode('ascii', 'replace'))
        # hmath.asm's helpers, linked with hmathc.c as the images link them;
        # the program's C library is linked after them, so the compiler's
        # calls of _allmul and the others resolve to hmath.asm's.
        test = [self.asm('hmath_test-asm', 'host/hmath.asm')]
        for name, source in (('hmath_test-c', 'host/hmathc.c'), ('hmath_test', 'qa/hmath_test.c')):
            obj = os.path.join(self.obj, name + '.obj')
            self.run(name, [self.tool['cl'], '-nologo', '-c', '-W3', '-WX', '-O1', '-Gz',
                            '-I' + os.path.join(self.msvc, 'VC98', 'INCLUDE'), '-Fo' + obj,
                            source.replace('/', os.sep)], cwd=self.src)
            test.append(obj)
        exe = os.path.join(self.out, 'hmath_test.exe')
        self.run('hmath_test-link', [self.tool['link'], '-nologo', '-subsystem:console', '-out:' + exe] + test +
                 ['-libpath:' + os.path.join(self.msvc, 'VC98', 'LIB')])
        self.run('hmath_test-run', [exe])
        with open(os.path.join(self.logs, 'hmath_test-run.log'), 'rb') as f:
            sys.stdout.write(f.read().decode('ascii', 'replace'))
        self.sehw32()

    def sehw32(self):
        """qa/sehw32.c under the compiler's own handlers (sehcrt.exe) and under
        kernel/wkseh.c's and kernel/wkseh.asm's, linked before the compiler's
        library (sehw32.exe); each run, each must pass (design record 0007,
        section 5)."""
        cl = lambda name, source, extra: self.run(name, [self.tool['cl'], '-nologo', '-c', '-W3', '-WX', '-O1', '-Gz',
                                                         '-I' + os.path.join(self.msvc, 'VC98', 'INCLUDE')] + extra +
                                                  ['-Fo' + os.path.join(self.obj, name + '.obj'),
                                                   source.replace('/', os.sep)], cwd=self.src)
        libpath = '-libpath:' + os.path.join(self.msvc, 'VC98', 'LIB')
        cl('sehcrt', 'qa/sehw32.c', ['-DWK_SEH_CRT'])
        cl('sehw32', 'qa/sehw32.c', [])
        cl('sehw32-c', 'kernel/wkseh.c', [])
        cl('sehw32-disp', 'kernel/wkseh_disp.c', [])
        ours = [self.asm_def('sehw32-asm', 'kernel/wkseh.asm', 'WK_SEH_POINTER'),
                os.path.join(self.obj, 'sehw32-c.obj'), os.path.join(self.obj, 'sehw32-disp.obj')]
        # sehw32.exe links no C library, so that no handler of the compiler's
        # is in it (qa/sehw32.c).
        bare = ['-nodefaultlib', '-entry:sehEntry', 'kernel32.lib', 'user32.lib']
        for exe, objs, extra in (('sehcrt', [os.path.join(self.obj, 'sehcrt.obj')], ['user32.lib']),
                                 ('sehw32', ours + [os.path.join(self.obj, 'sehw32.obj')], bare)):
            path = os.path.join(self.out, exe + '.exe')
            self.run(exe + '-link', [self.tool['link'], '-nologo', '-subsystem:console', '-out:' + path] + objs +
                     extra + [libpath])
            self.run(exe + '-run', [path])
            with open(os.path.join(self.logs, exe + '-run.log'), 'rb') as f:
                sys.stdout.write(f.read().decode('ascii', 'replace'))

    def strlock_w32(self):
        """host/hstrlock.asm's frame with the probe and RtlUnwind by pointer
        (WK_STRLOCK_POINTER), under qa/strlock_w32.c on the build host
        (design record 0033, section 3.10)."""
        test = [self.asm_def('strlock_w32-asm', 'host/hstrlock.asm', 'WK_STRLOCK_POINTER')]
        obj = os.path.join(self.obj, 'strlock_w32.obj')
        self.run('strlock_w32', [self.tool['cl'], '-nologo', '-c', '-W3', '-WX', '-O1', '-Gz',
                                 '-I' + os.path.join(self.msvc, 'VC98', 'INCLUDE'), '-Fo' + obj,
                                 os.path.join('qa', 'strlock_w32.c')], cwd=self.src)
        test.append(obj)
        exe = os.path.join(self.out, 'strlock_w32.exe')
        self.run('strlock_w32-link', [self.tool['link'], '-nologo', '-subsystem:console', '-out:' + exe] + test +
                 ['-libpath:' + os.path.join(self.msvc, 'VC98', 'LIB')])
        self.run('strlock_w32-run', [exe])
        with open(os.path.join(self.logs, 'strlock_w32-run.log'), 'rb') as f:
            sys.stdout.write(f.read().decode('ascii', 'replace'))

    def group_w32(self):
        """The Win32 programs of src/mk/gui.mk and the files of the guest rounds
        that need no compile, by build_w32.py (Open Watcom 2, not MSVC)."""
        import build_w32
        w = build_w32.W32(self.src, self.out, self.watcom, self.nasm)
        for path in w.all() + w.copies():
            print('build_msvc: wrote %s' % path)

    def group_ndis(self):
        """WKNDIS.SYS, the NDIS 5 miniport host (design record 0030), a kernel
        library of the native subsystem like the host's other libraries
        (src/mk/ndis.mk): src/ndis/wkndis.c and src/ndis/ndispure.c with the
        DDK flags, as the class modules are, the local fill routine and the
        driver host's 64-bit helpers (host/hmath.asm, host/hmathc.c) they
        link; entry DriverEntry, against the 2000 DDK's ntoskrnl.lib and
        hal.lib; its exports from src/ndis/wkndis.def under the names GNU ld
        gives them with --kill-at (stdcall names undecorated, WkNdisAnchor as
        DATA, NdisWriteErrorLogEntry cdecl, DllInitialize among them). The
        image is held to scripts/imports/wkndis.sys.allow by make imports."""
        for top in (self.obj, self.logs):
            os.makedirs(os.path.join(top, 'ndis'), exist_ok=True)
        objs = [self.cc('ndis/wkndis', 'ndis/wkndis.c', self.ddk()),
                self.cc('ndis/wkndisnode', 'ndis/wkndisnode.c', self.ddk()),
                self.cc('ndis/ndispure', 'ndis/ndispure.c', self.ddk()),
                # The supplicant's door (design record 0036, section 3.3).
                self.cc('ndis/wkndwpa', 'ndis/wkndwpa.c', self.ddk()),
                self.cc('ndis/wknwpa', 'ndis/wknwpa.c', self.ddk()),
                self.cc('ndis/ndis51', 'ndis/ndis51.c', self.ddk()),
                self.cc('ndis/memory', 'kernel/memory.c', self.driver(['-DWK_LOCAL_MEMSET'])),
                # The timers' 64-bit due times: MSVC calls _allmul, which GCC
                # does inline; the driver host's helpers, as WKGATE.SYS links.
                self.cc('ndis/hmathc', 'host/hmathc.c', self.driver())]
        self.check_compiled()
        objs.append(self.asm('ndis/hmath', 'host/hmath.asm'))
        # The 2000 DDK's libraries, as the test drivers link: the NT 4.0
        # DDK's ntoskrnl.lib lacks the WDM names it imports
        # (IoOpenDeviceRegistryKey, PoCallDriver, PoStartNextPowerIrp),
        # which WINWDM provides.
        w2k = [os.path.join(self.w2k, 'libfre', 'i386', x) for x in ('ntoskrnl.lib', 'hal.lib')]
        # Record 0043: WINWDM supplies the alignment service on both
        # backends; the 2000 DDK's library predates its declaration.
        w2k.append(self.import_lib('ndis51-kernel', 'ntoskrnl.exe',
                                  ['KeGetRecommendedSharedDataAlignment@0'], undecorate=True))
        self.link_exports('WKNDIS.SYS', objs, w2k, self.exports_def('ndis/wkndis.def', 'wkndis-msvc.def'))
        self.group_ndis95()
        self.group_ndis_nt()
        self.group_wpap()
        self.group_ndis51()

    def ndis51_aliases(self, usb):
        # Import spellings include a variadic NDIS name and USB names: raw
        # cdecl symbols and decorated export names. COFF weak aliases
        # connect the generated C identifiers to the DDK library's exact
        # __imp_ symbols and function thunks (address-taking can use either),
        # without a newer linker's /alternatename option.
        with open(os.path.join(self.src, 'ndis', 'wkn51sys.c'), encoding='ascii') as f:
            aliases = re.findall(r'/\* import-alias: (\S+) (\S+) \*/', f.read())
        strings = bytearray(b'\0\0\0\0')
        symbols = bytearray()
        def symbol(name, storage, aux):
            offset = len(strings)
            strings.extend(name.encode('ascii') + b'\0')
            return struct.pack('<IIIhHBB', 0, offset, 0, 0, 0, storage, aux)
        for local, target in aliases:
            if not usb and 'USBD_' in target:
                continue
            index = len(symbols) // 18
            symbols.extend(symbol(local, 105, 1))
            symbols.extend(struct.pack('<II10x', index + 2, 3))
            symbols.extend(symbol(target, 2, 0))
        struct.pack_into('<I', strings, 0, len(strings))
        header = struct.pack('<HHIIIHH', 0x14c, 0, 0, 20, len(symbols) // 18, 0, 0)
        path = os.path.join(self.obj, 'ndis', 'wkn51aliases' + ('u' if usb else '') + '.obj')
        with open(path, 'wb') as f:
            f.write(header + symbols + strings)
        return path

    def group_ndis51(self):
        """Windows 2000 loader stubs (design record 0044, section 3.4).

        The generated system tables are tracked; the build never regenerates
        them. Only the USB form acquires a dependency on usbd.sys.
        """
        shared = [self.cc('ndis/pebind51', 'kernel/pebind.c', self.ddk()),
                  self.cc('ndis/pure51', 'ndis/ndis51.c', self.ddk()),
                  os.path.join(self.obj, 'ndis', 'memory.obj')]
        for suffix, flags in (('', []), ('u', ['-DWK51_USBD'])):
            objs = [self.cc('ndis/wkn51' + suffix, 'ndis/wkn51.c', self.ddk(flags)),
                    self.cc('ndis/wkn51sys' + suffix, 'ndis/wkn51sys.c', self.ddk(flags))]
            names = ['ndis.lib', 'ntoskrnl.lib', 'hal.lib']
            if suffix:
                names.append('usbd.lib')
            objs.append(self.ndis51_aliases(bool(suffix)))
            libs = [os.path.join(self.w2k, 'libfre', 'i386', n) for n in names]
            self.check_compiled()
            self.link('WKN51' + suffix.upper() + '.SYS', objs + shared, libs)

    def group_ndis95(self):
        """WKNDIS95.SYS, the translator for Windows 95 (design record 0030,
        sections 3.7 and 3.8): an NDIS 3.0 miniport of the native subsystem
        that Windows 95's NDIS.VXD loads, src/ndis/wkn95.c with the pure parts
        and the local fill routine, and src/ndis/wkn95vmm.asm's calls of the
        VMM and CONFIGMG (NASM); importing NDIS.SYS alone, through the 2000
        DDK's ndis.lib. Held to scripts/imports/wkndis95.sys.allow by make
        imports."""
        objs = [self.cc('ndis/wkn95', 'ndis/wkn95.c', self.driver()),
                self.cc('ndis/ndispure95', 'ndis/ndispure.c', self.driver()),
                os.path.join(self.obj, 'ndis', 'memory.obj')]
        self.check_compiled()
        objs.append(self.asm('ndis/wkn95vmm', 'ndis/wkn95vmm.asm'))
        self.link('WKNDIS95.SYS', objs, [os.path.join(self.w2k, 'libfre', 'i386', 'ndis.lib')])

    def group_ndis_nt(self):
        """The NT translators (design record 0030, section 3.7): WKNDIS3.SYS,
        the NDIS 3.0 miniport for NT 3.50 to 4.0, and WKNDIS31.SYS, the NDIS
        3.0 MAC for NT 3.1 (WKT_NT31: ObDereferenceObject, which NT 3.1
        exports, for the fastcall ObfDereferenceObject of NT 3.50 and later),
        each with the shared part ndis/wkntr.c, the DDK flags, entry
        DriverEntry, against the NT 4.0 DDK's ndis.lib, ntoskrnl.lib and
        hal.lib; WKNDIS31.SYS with its zero-initialized data in .data, as
        WDMHOST.SYS has it for NT 3.1's loader. Held to
        scripts/imports/wkndis3.sys.allow and wkndis31.sys.allow by make
        imports."""
        shared = [self.cc('ndis/wkntr', 'ndis/wkntr.c', self.ddk()),
                  os.path.join(self.obj, 'ndis', 'ndispure.obj'),
                  os.path.join(self.obj, 'ndis', 'memory.obj')]
        mini = [self.cc('ndis/wkn3mini', 'ndis/wkn3mini.c', self.ddk()),
                self.cc('ndis/wkntrnt', 'ndis/wkntrnt.c', self.ddk())]
        mac = [self.cc('ndis/wkn31mac', 'ndis/wkn31mac.c', self.ddk()),
               self.cc('ndis/wkntrnt31', 'ndis/wkntrnt.c', self.ddk(['-DWKT_NT31'])),
               self.cc('ndis/wknimage', 'ndis/wknimage.c', self.ddk())]
        self.check_compiled()
        nt4 = [os.path.join(self.nt4lib, x) for x in ('ndis.lib', 'ntoskrnl.lib', 'hal.lib')]
        self.link('WKNDIS3.SYS', mini + shared, nt4)
        self.link('WKNDIS31.SYS', mac + shared, nt4, ['-merge:.bss=.data'])

    # The VMM images (design record 0028, sections 4.6 and 7, step 5).
    def group_wpap(self):
        """WKNWPAP.SYS, the supplicant's door on Windows 2000 (design record
        0036, section 3.3): an NDIS 5.0 protocol driver, src/ndis/wknwpap.c
        with the door's shared files built with WKN_DOOR_PROTOCOL, the local
        fill routine and the 64-bit helpers as WKNDIS.SYS links them; entry
        DriverEntry, against the 2000 DDK's ndis.lib, ntoskrnl.lib and
        hal.lib. Held to scripts/imports/wknwpap.sys.allow by make imports."""
        flags = self.ddk(['-DNDIS50=1', '-DWKN_DOOR_PROTOCOL'])
        objs = [self.cc('ndis/wknwpap', 'ndis/wknwpap.c', flags),
                self.cc('ndis/wkndwpap', 'ndis/wkndwpa.c', flags),
                self.cc('ndis/wknwpap_pure', 'ndis/wknwpa.c', flags),
                self.cc('ndis/memoryp', 'kernel/memory.c', self.driver(['-DWK_LOCAL_MEMSET'])),
                self.cc('ndis/hmathcp', 'host/hmathc.c', self.driver())]
        self.check_compiled()
        objs.append(self.asm('ndis/hmathp', 'host/hmath.asm'))
        w2k = [os.path.join(self.w2k, 'libfre', 'i386', x) for x in ('ndis.lib', 'ntoskrnl.lib', 'hal.lib')]
        self.link('WKNWPAP.SYS', objs, w2k)

    VMM1 = [('vxd_io', 'kernel/vxd_io.c'), ('vxd_control', 'kernel/control.c'), ('vxd_queue', 'kernel/queue.c'),
            ('vxd_csq', 'kernel/csq.c'), ('vxd_remove_lock', 'kernel/remove_lock.c'), ('vxd_irp', 'kernel/irp.c'),
            ('vxd_resident', 'kernel/resident.c'), ('vxd_worker', 'kernel/vxd_worker.c'),
            ('vxd_loader', 'kernel/vxd_loader.c'), ('vxd_pci_device', 'kernel/pci_device.c'),
            ('vxd_pci_bus', 'kernel/pci_bus.c'), ('vxd_wdmsvc', 'kernel/wdmsvc.c'),
            ('vxd_wdmnotify', 'kernel/wdmnotify.c'),
            # The compiler's handlers and the dispatcher (design record 0007,
            # section 4, steps 5 and 6), shared with WDMHOST.SYS and the
            # build host's test.
            ('vxd_wkseh', 'kernel/wkseh.c'), ('vxd_wkseh_disp', 'kernel/wkseh_disp.c')]
    # VMM2_MODULES of src/mk/v95.mk and src/mk/w3x.mk.
    VMM2 = ['sched', 'obj', 'hio', 'mem', 'pci', 'dma', 'reg', 'irq', 'pnp', 'pnpid', 'seh', 'plat', 'wdm', 'file',
            'cm95', 'sync', 'gate', 'ini31', 'plat31', 'tree31', 'sehx', 'approx', 'lookup']

    def vmm_tools(self):
        if not self.jwlink or not os.path.isfile(self.jwlink):
            raise SystemExit('build_msvc: no JWlink at %r (--jwlink, WK_JWLINK or tools/jwlink/jwlink.exe)' % self.jwlink)

    def res(self, obj):
        """The resident layout of a VMM object (coff_res.py, in place of the
        objcopy rule of src/Makefile)."""
        out = obj[:-len('.obj')] + '.res.obj'
        name = os.path.relpath(out, self.obj)
        self.run(name, [sys.executable, '-I', '-B', os.path.join(self.src, 'installer', 'coff_res.py'), obj, out])
        return out

    def asm_def(self, name, source, define):
        """A NASM source assembled with one name defined (src/mk/v95.mk: the
        FS readings' counters of fsdiag, the load route of kitload)."""
        obj = os.path.join(self.obj, name + '.obj')
        self.run(name, [self.nasm, '-f', 'win32', '-d' + define, '-o', obj, source.replace('/', os.sep)],
                 True, self.src)
        return obj

    def asm_fs(self, name, source):
        """vxd_plat.asm with the FS readings' counters (src/mk/v95.mk, fsdiag)."""
        return self.asm_def(name, source, 'WK_FS_COUNT')

    def kitload_check(self, images):
        """src/mk/v95.mk's kitload-check over JWlink's maps: no release VMM
        image holds WkVxdLoad, the test image kitload/WINWDM.386 does."""
        def holds(image):
            with open(os.path.join(self.out, os.path.splitext(image)[0] + '.map'), 'rb') as f:
                return re.search(br'\b_WkVxdLoad\b', f.read()) is not None
        found = [image for image in images if holds(image)]
        if found:
            raise SystemExit('build_msvc: kitload-check: %s holds WkVxdLoad' % ' '.join(found))
        if not holds(os.path.join('kitload', 'WINWDM.386')):
            raise SystemExit('build_msvc: kitload-check: kitload/WINWDM.386 does not hold WkVxdLoad')
        print('build_msvc: kitload-check: no release VMM image holds WkVxdLoad; kitload/WINWDM.386 does')

    def pldrprobe_check(self, images):
        """src/mk/v95.mk's pldrprobe-check over JWlink's maps: no release VMM
        image holds WkPeldrProbe, the probe image pldrprobe/WINWDM.386 does."""
        def holds(image):
            with open(os.path.join(self.out, os.path.splitext(image)[0] + '.map'), 'rb') as f:
                return re.search(br'\b_WkPeldrProbe\b', f.read()) is not None
        found = [image for image in images if holds(image)]
        if found:
            raise SystemExit('build_msvc: pldrprobe-check: %s holds WkPeldrProbe' % ' '.join(found))
        if not holds(os.path.join('pldrprobe', 'WINWDM.386')):
            raise SystemExit('build_msvc: pldrprobe-check: pldrprobe/WINWDM.386 does not hold WkPeldrProbe')
        print('build_msvc: pldrprobe-check: no release VMM image holds WkPeldrProbe; pldrprobe/WINWDM.386 does')

    def vmm_lnk(self, name, replace=(), extra=()):
        """kernel/vxd.lnk, its objects named relative to the object folder,
        with those of a test build (fsdiag, kitload, pldrprobe) put in place
        of the release build's and a test build's own objects added."""
        with open(os.path.join(self.src, 'kernel', 'vxd.lnk'), encoding='ascii') as f:
            text = f.read()
        lines = []
        for line in text.splitlines():
            if line.startswith('file '):
                # Relative to the object folder, where JWlink runs: a folder
                # name with a space would split an absolute path.
                # vxd_end.obj is put after the target's object by jwlink_vxd,
                # so that _WkCodeEnd follows all of WINWDM's code (design
                # record 0007, section 4, step 7).
                objs = [dict(replace).get(o, o).replace('/', os.sep) for o in line[5:].split(',')
                        if o != 'vxd_end.obj'] + [o.replace('/', os.sep) for o in extra]
                line = 'file ' + ','.join(objs)
            lines.append(line)
        path = os.path.join(self.obj, name)
        with open(path, 'w', encoding='ascii', newline='\r\n') as f:
            f.write('\n'.join(lines) + '\n')
        return path

    def jwlink_vxd(self, image, lnk, target):
        path = os.path.join(self.out, image.replace('/', os.sep))
        os.makedirs(os.path.dirname(path), exist_ok=True)
        base = os.path.splitext(path)[0]
        self.run(image.replace('/', '_'), [self.jwlink, '@' + lnk, 'name', path, 'option', 'map=' + base + '.map',
                                            'file', target, 'file', 'vxd_end.obj'])
        return path

    def group_vmm(self):
        """WINWDM.386, the W1xx.386 targets, build/fsdiag/WINWDM.386, the test
        images build/kitload/WINWDM.386 and build/pldrprobe/WINWDM.386 and the SDK's
        winwdm-vmm.lib (src/mk/v95.mk, src/mk/w3x.mk)."""
        self.vmm_tools()
        for top in (self.obj, self.logs):
            for sub in ('fsdiag', 'host', 'kitload', 'pldrprobe'):
                os.makedirs(os.path.join(top, sub), exist_ok=True)
        # No COMDAT sections for JWlink (design record 0028, section 4.3).
        # _BLDR_: the 2000 DDK's ntddk.h declares every kernel and HAL routine
        # dllimport whenever _NTDDK_ is defined, which it defines itself, unless
        # _BLDR_ is (its lines 501 and 516); the VMM defines those routines.
        # ntddk.h and wkddk.h first in every VMM object: a file that reaches
        # wdm.h first (through queue.h, resident.h or vmm_event.h) would take
        # its routines dllimport, which wdm.h declares unconditionally;
        # wkddk.h marks wdm.h read once ntddk.h is in.
        fi = ['-FI' + os.path.join(self.w2k, 'inc', 'ddk', 'ntddk.h'),
              '-FI' + os.path.join(self.src, 'kernel', 'wkddk.h')]
        vmm = lambda *e: self.vmm([NO_COMDAT, '-D_BLDR_'] + fi + list(e))
        drv = lambda *e: self.driver([NO_COMDAT] + list(e))
        res = [self.cc(n, s, vmm()) for n, s in self.VMM1]
        res += [self.cc('vxd2_' + m, 'kernel/vxd_%s.c' % m, vmm()) for m in self.VMM2]
        res.append(self.cc('vxd_hmathc', 'host/hmathc.c', drv()))
        res.append(self.cc('vxd_wdmrtl', 'kernel/wdmrtl.c', drv('-DWK_VMM')))
        res.append(self.cc('vxd_wdmsd', 'kernel/wdmsd.c', drv('-DWK_VMM')))
        res.append(self.cc('vxd_wdmext', 'kernel/wdmext.c', drv()))
        res.append(self.cc('vxd_wdmcpu', 'kernel/wdmcpu.c', drv()))
        fs_plat = self.cc(os.path.join('fsdiag', 'vxd2_plat'), 'kernel/vxd_plat.c', vmm('-DWK_FS_COUNT'))
        # WK_IOCTL_LOAD only in the test image kitload/WINWDM.386 (design
        # record 0029, section 8: test builds only; src/mk/v95.mk, kitload).
        kit = [self.cc(os.path.join('kitload', n), s, vmm('-DWK_KIT_LOAD'))
               for n, s in (('vxd_loader', 'kernel/vxd_loader.c'), ('vxd2_gate', 'kernel/vxd_gate.c'))]
        # The probe of design record 0039, step 0, only in the probe image
        # pldrprobe/WINWDM.386 (src/mk/v95.mk, pldrprobe).
        probe = self.cc(os.path.join('pldrprobe', 'pldrprobe'), 'qa/pldrprobe.c', drv())
        plain = [self.cc('check', 'kernel/check.c', vmm('-DWK_NATIVE_TYPES')),
                 self.cc('bitmap', 'kernel/bitmap.c', drv()),
                 self.cc('memory', 'kernel/memory.c', drv())]
        images = [('600', 'WINWDM.386')] + [(t, 'W%s.386' % t) for t in TARGET_IDS]
        targets = dict((tid, self.cc('target' + tid, 'kernel/target.c', drv('-DWK_TARGET_INDEX=WK_INDEX_' + tid)))
                       for tid, image in images)
        self.check_compiled()
        for o in res + [fs_plat, probe] + kit:
            self.res(o)
        # The target object too, which GCC's rule links as it is: MSVC 6.0 keeps
        # target.c's table of versions in .rdata, which JWlink would make an
        # object of its own, where GCC folds it into the code.
        targets = dict((tid, self.res(o)) for tid, o in targets.items())
        self.asm('vxd', 'kernel/vxd.asm')
        self.asm('vxd2_platasm', 'kernel/vxd_plat.asm')
        self.asm('vxd2_plat31asm', 'kernel/vxd_plat31.asm')
        self.asm('vxd_wksehasm', 'kernel/wkseh.asm')
        self.asm('vxd_end', 'kernel/vxd_end.asm')
        self.asm_fs(os.path.join('fsdiag', 'vxd2_platasm'), 'kernel/vxd_plat.asm')
        self.asm_def(os.path.join('kitload', 'vxd'), 'kernel/vxd.asm', 'WK_KIT_LOAD')
        self.asm_def(os.path.join('pldrprobe', 'vxd'), 'kernel/vxd.asm', 'WK_PELDR_PROBE')
        hmath = os.path.join(self.obj, 'host', 'hmath.obj')
        if not os.path.isfile(os.path.join(self.src, 'host', 'hmath.asm')):
            raise SystemExit('build_msvc: no host/hmath.asm (design record 0028, section 4.9)')
        os.makedirs(os.path.dirname(hmath), exist_ok=True)
        self.asm(os.path.join('host', 'hmath'), 'host/hmath.asm')
        # With --keep-going an assembly that failed is only listed: stop
        # before an object of an earlier build is rewritten or linked.
        self.check_compiled()
        self.res(hmath)
        lnk = self.vmm_lnk('vxd-msvc.lnk')
        for tid, image in images:
            self.jwlink_vxd(image, lnk, targets[tid])
        fs = self.vmm_lnk('vxd-msvc-fsdiag.lnk', [('vxd2_plat.res.obj', 'fsdiag/vxd2_plat.res.obj'),
                                                  ('vxd2_platasm.obj', 'fsdiag/vxd2_platasm.obj')])
        self.jwlink_vxd('fsdiag/WINWDM.386', fs, targets['600'])
        kl = self.vmm_lnk('vxd-msvc-kitload.lnk', [('vxd.obj', 'kitload/vxd.obj'),
                                                   ('vxd_loader.res.obj', 'kitload/vxd_loader.res.obj'),
                                                   ('vxd2_gate.res.obj', 'kitload/vxd2_gate.res.obj')])
        self.jwlink_vxd('kitload/WINWDM.386', kl, targets['600'])
        self.kitload_check([image for tid, image in images])
        pl = self.vmm_lnk('vxd-msvc-pldrprobe.lnk', [('vxd.obj', 'pldrprobe/vxd.obj')],
                          ['pldrprobe/pldrprobe.res.obj'])
        self.jwlink_vxd('pldrprobe/WINWDM.386', pl, targets['600'])
        self.pldrprobe_check([image for tid, image in images])
        self.lib('winwdm-vmm.lib', [os.path.join(self.obj, 'bitmap.obj')] +
                 [os.path.join(self.obj, n + '.res.obj') for n in ('vxd_csq', 'vxd_remove_lock', 'vxd_irp')])

    def group_wkw120vxd(self):
        """WKW120.VXD, the static VxD that registers WKW120.SYS's WDM 1.20 names
        (design records 0039, 0041 and 0042, section 4.9; src/mk/w120.mk):
        its name list generated from native.csv by installer/wkw120list.py,
        the C objects laid out by coff_res.py, the assembly by NASM, linked
        by JWlink, and the detector images written by installer/mkdetect.py
        for the installer to place under System\\WKW120\\ (0041, section 6)."""
        self.vmm_tools()
        gen = os.path.join(self.obj, 'wkw120names.c')
        self.run('wkw120list', [sys.executable, '-I', '-B',
                                os.path.join(self.src, 'installer', 'wkw120list.py'), gen])
        flags = self.driver([NO_COMDAT, '-I' + os.path.join(self.src, 'kernel')])
        names = self.cc('wkw120names', gen, flags)
        core = self.cc('wkw120core', 'kernel/wkw120vxd.c', flags)
        plat = self.cc('wkw120plat', 'kernel/wkw120vxd_plat.c', flags)
        self.check_compiled()
        for o in (names, core, plat):
            self.res(o)
        self.asm('wkw120vxd', 'kernel/wkw120vxd.asm')
        lnk = os.path.join(self.obj, 'wkw120vxd.lnk')
        with open(os.path.join(self.src, 'kernel', 'wkw120vxd.lnk'), encoding='ascii') as f:
            text = f.read()
        with open(lnk, 'w', encoding='ascii', newline='\r\n') as f:
            f.write(text)
        path = os.path.join(self.out, 'WKW120.VXD')
        base = os.path.splitext(path)[0]
        self.run('WKW120.VXD', [self.jwlink, '@' + lnk, 'name', path, 'option', 'map=' + base + '.map'])
        detect = os.path.join(self.out, 'detect')
        self.run('mkdetect', [sys.executable, '-I', '-B',
                              os.path.join(self.src, 'installer', 'mkdetect.py'), detect])
        return path

    def group_wkwltest(self):
        """WKWLTEST.SYS, the test miniport of the supplicant's emulator
        readings (design record 0036, section 5; docs/testing/wpa-test-miniport.md),
        a test build only, never part of a release, so not in the whole build:
        src/qa/wkwltest/wkwltest.c with the DDK flags (NDIS_WDM, its own
        defines) and its radio, src/qa/wkwltest/wkwlpure.c, against the 2000
        DDK's ndis.lib and ntoskrnl.lib, entry DriverEntry. Held to
        scripts/imports/wkwltest.sys.allow by naming it to check-imports.py."""
        for top in (self.obj, self.logs):
            os.makedirs(os.path.join(top, 'wkwltest'), exist_ok=True)
        objs = [self.cc('wkwltest/wkwltest', 'qa/wkwltest/wkwltest.c', self.ddk()),
                self.cc('wkwltest/wkwlpure', 'qa/wkwltest/wkwlpure.c', self.driver())]
        self.check_compiled()
        libs = [os.path.join(self.w2k, 'libfre', 'i386', x) for x in ('ndis.lib', 'ntoskrnl.lib')]
        self.link('WKWLTEST.SYS', objs, libs)

    def group_wpavxd(self):
        """WKNWPA.VXD, the supplicant's door on Windows 98 first edition, SE
        and ME (design record 0036, section 3.3): a dynamic VxD, an NDIS 3.1
        protocol of the Windows 98 DDK's packet sample's form; src/ndis/wknwpav.c
        and the session's src/ndis/wknwpa.c by MSVC 6.0 with the driver flags
        and no COMDAT, laid out by coff_res.py as the VMM images' objects are,
        src/ndis/wknwpavx.asm (its descriptor block, control procedure and
        service calls) by NASM, linked by JWlink as a dynamic VxD. Held to
        scripts/imports/wknwpa.vxd.allow by make imports (src/mk/wpavxd.mk)."""
        self.vmm_tools()
        for top in (self.obj, self.logs):
            os.makedirs(os.path.join(top, 'wpavxd'), exist_ok=True)
        flags = self.driver([NO_COMDAT])
        objs = [self.cc(os.path.join('wpavxd', 'wknwpav'), 'ndis/wknwpav.c', flags),
                self.cc(os.path.join('wpavxd', 'wknwpa'), 'ndis/wknwpa.c', flags)]
        self.check_compiled()
        res = [self.res(o) for o in objs]
        asm = self.asm(os.path.join('wpavxd', 'wknwpavx'), 'ndis/wknwpavx.asm')
        self.check_compiled()
        # JWlink runs in the object folder; the objects named relative to it.
        lnk = os.path.join(self.obj, 'wpavxd', 'wknwpa.lnk')
        with open(lnk, 'w', encoding='ascii', newline='\r\n') as f:
            f.write('format windows vxd dynamic\n'
                    'option quiet, modname=WKNWPA\n'
                    'segment type code preload nondiscardable resident\n'
                    'segment type data preload nondiscardable resident\n'
                    'export _WkvDdb.1\n'
                    'file ' + ','.join(os.path.relpath(o, self.obj) for o in [asm] + res) + '\n')
        path = os.path.join(self.out, 'WKNWPA.VXD')
        self.run('WKNWPA.VXD', [self.jwlink, '@' + lnk, 'name', path, 'option',
                                'map=' + os.path.splitext(path)[0] + '.map'])


# The vmm group assembles vxd.asm, vxd_plat.asm, vxd_plat31.asm and hmath.asm.
ASSEMBLING.append('vmm')
# The wkw120vxd group assembles wkw120vxd.asm.
ASSEMBLING.append('wkw120vxd')
# The wpavxd group assembles ndis/wknwpavx.asm.
ASSEMBLING.append('wpavxd')


def finish_image(path):
    """The link time stamps set to 0, the file header's and the export
    directory's, and the checksum written again (question 174), so that a
    build gives the same bytes each time."""
    with open(path, 'rb') as f:
        data = bytearray(f.read())
    pe = struct.unpack_from('<I', data, 0x3c)[0]
    if data[pe:pe + 4] != b'PE\0\0':
        raise SystemExit('build_msvc: %s is not a PE image' % path)
    struct.pack_into('<I', data, pe + 8, 0)
    export = file_offset(data, pe, struct.unpack_from('<I', data, pe + 24 + 96)[0])
    if export is not None:
        struct.pack_into('<I', data, export + 4, 0)
    offset = pe + 24 + 64
    struct.pack_into('<I', data, offset, 0)
    struct.pack_into('<I', data, offset, pe_checksum.checksum(bytes(data), offset))
    with open(path, 'wb') as f:
        f.write(data)


def file_offset(data, pe, rva):
    """Where in the file the image's address rva lies, or None (rva 0 or in no section)."""
    if not rva:
        return None
    sections, optional = struct.unpack_from('<H', data, pe + 6)[0], struct.unpack_from('<H', data, pe + 20)[0]
    for i in range(sections):
        s = pe + 24 + optional + 40 * i
        size, address, raw_size, raw = struct.unpack_from('<IIII', data, s + 8)
        if address <= rva < address + max(size, raw_size):
            return raw + rva - address
    return None


def main(argv):
    here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    p = argparse.ArgumentParser(description='Builds the kernel images with MSVC 6.0 and the DDKs.')
    p.add_argument('--src', default=here)
    p.add_argument('--out', default=None)
    p.add_argument('--msvc', default=os.environ.get('WK_MSVC6') or tools_kit(['MSVC600', 'msvc6'], 'VC98/BIN/CL.EXE'))
    p.add_argument('--w2kddk', default=os.environ.get('WK_W2KDDK') or tools_kit(['ntddk'], 'inc/ddk/ntddk.h'))
    p.add_argument('--nt4ddk', default=os.environ.get('WK_NT4DDK') or tools_kit(['nt4ddk'], 'lib/i386/free/ntoskrnl.lib'))
    p.add_argument('--nasm', default=os.environ.get('WK_NASM') or tools_file('nasm/nasm.exe'))
    p.add_argument('--jwlink', default=os.environ.get('WK_JWLINK') or tools_file('jwlink/jwlink.exe'))
    p.add_argument('--keep-going', action='store_true', help='compile every file of a group before stopping')
    p.add_argument('--watcom', default=os.environ.get('WATCOM') or tools_kit(['watcom'], 'h/stdio.h'))
    p.add_argument('groups', nargs='*', choices=['nt', 'class', 'host', 'tests', 'selftest', 'vmm', 'wkw120vxd', 'ndis', 'wpavxd', 'w32',
                                                 'wkwltest'])
    args = p.parse_args(argv)
    if not args.groups:
        args.groups = list(WHOLE)
    if args.out is None:
        args.out = os.path.join(args.src, 'build')
    need = [(args.msvc, 'VC98/BIN/CL.EXE', '--msvc, WK_MSVC6 or tools/MSVC600'),
            (args.w2kddk, 'inc/ddk/ntddk.h', '--w2kddk, WK_W2KDDK or tools/ntddk'),
            (args.nt4ddk, 'lib/i386/free/ntoskrnl.lib', '--nt4ddk, WK_NT4DDK or tools/nt4ddk')]
    if args.groups == ['w32']:
        need = []
    if 'w32' in args.groups and not (args.watcom and os.path.isfile(os.path.join(args.watcom, 'h', 'stdio.h'))):
        print('build_msvc: no h/stdio.h under %r (--watcom, WATCOM or tools/watcom)' % args.watcom)
        return 1
    for root, probe, how in need:
        if not root or not os.path.isfile(os.path.join(root, probe)):
            print('build_msvc: no %s under %r (%s)' % (probe, root, how))
            return 1
    if set(args.groups) & set(ASSEMBLING) and not (args.nasm and os.path.isfile(args.nasm)):
        print('build_msvc: no NASM at %r (--nasm, WK_NASM or tools/nasm/nasm.exe)' % args.nasm)
        return 1
    if args.groups == ['w32']:
        # Open Watcom only: no MSVC state to set up.
        import build_w32
        w = build_w32.W32(args.src, args.out, args.watcom, args.nasm)
        for path in w.all() + w.copies():
            print('build_msvc: wrote %s' % path)
        print('build_msvc: w32 done')
        return 0
    b = Build(args)
    for g in args.groups:
        getattr(b, 'group_' + g)()
    print('build_msvc: %s done' % ', '.join(args.groups))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
