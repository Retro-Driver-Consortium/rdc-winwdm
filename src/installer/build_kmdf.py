"""build_kmdf.py - build WDF01000.SYS, rdc-winwdm's own KMDF framework library,
from Microsoft's Windows Driver Frameworks source in src/kmdf/upstream and the
port in src/kmdf/port (design record 0101, section 11, step 1).

The framework is C++ and is built with the Windows Driver Kit 7.1's compiler
and linker (cl 15.00.30729.207, link 9.00), the one exception to MSVC 6.0
(record 0101, question 782); every other image stays with build_msvc.py.
No run time of the compiler is linked: /Zl and /NODEFAULTLIB, run-time type
information and exceptions off (/GR- /EHs-c-), the buffer-security check off
(/GS-). The x86 build compiles interlocked operations as calls
(NO_INTERLOCKED_INTRINSICS) for the 386/387 baseline checked by
src/installer/check_i386.py.

    python build_kmdf.py [--kit DIR] [--arch {x86,amd64}] [--out DIR] [--only FILE...]
                         [--jobs N] [--keep-going] [--no-link] [--peldr-loader WDFLDR.SYS]

--jobs compiles that many sources at once (default 8, 1 for one after the
other). The objects, their order at the link and the order of the printed
diagnostics do not depend on it.

The amd64 build uses the Server 2003 kit libraries, native x64 interlocked
intrinsics, and version 1 unwind records checked after link.

The kit is taken from --kit, else WK_WDK71, else tools/WinDDK71 (kits.py).
The objects and the image are written into src/build/kmdf/<arch>.
With --peldr-loader, build the 98-family pair and its registry metadata in
src/build/kmdf/peldr-x86 using the given build's own MSVC 6.0 WDFLDR.SYS.

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import collections
import concurrent.futures
import contextlib
import functools
import hashlib
import itertools
import json
import os
import re
import struct
import subprocess
import sys
from pathlib import Path

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import pe_layout  # noqa: E402
from kits import tools_kit  # noqa: E402
from pe_normalise import normalise, normalise_file  # noqa: E402

UP = os.path.join(SRC, 'kmdf', 'upstream', 'src')
FW = os.path.join(UP, 'framework')
PORT = os.path.join(SRC, 'kmdf', 'port')

# The library's translation units: the kernel-mode framework's sources, its
# user-mode folders and the companion and telemetry parts left out.
SHARED = """
core/fxcxdeviceinit.cpp core/fxcxdeviceinitapi.cpp core/fxdevice.cpp
core/fxdeviceapi.cpp core/fxdevicebase.cpp core/fxdevicecontrolapi.cpp
core/fxdeviceinit.cpp core/fxdeviceinitapi.cpp core/fxdisposelist.cpp
core/fxdriver.cpp core/fxdriverapi.cpp core/fxfileobject.cpp
core/fxfileobjectapi.cpp core/fxirpqueue.cpp core/fxlock.cpp
core/fxlookasidelist.cpp core/fxlookasidelistapi.cpp core/fxmemorybuffer.cpp
core/fxmemorybufferapi.cpp core/fxmemorybufferfromlookaside.cpp
core/fxmemorybufferfrompool.cpp core/fxmemorybufferpreallocated.cpp
core/fxmemorybufferpreallocatedapi.cpp core/fxmemoryobject.cpp
core/fxpagedlookasidelist.cpp core/fxrequest.cpp core/fxrequestapi.cpp
core/fxrequestbase.cpp core/fxrequestcontext.cpp core/fxrequestmemory.cpp
core/fxrequestoutputbuffer.cpp core/fxrequestsystembuffer.cpp
core/fxsyncrequest.cpp core/fxsystemworkitem.cpp core/fxtimer.cpp
core/fxtimerapi.cpp core/fxworkitem.cpp core/fxworkitemapi.cpp
core/verifierapi.cpp
enhancedverif/verifier.cpp enhancedverif/vfeventhooks.cpp
enhancedverif/km/vfwdfdynamics.cpp
irphandlers/default/fxdefaultirphandler.cpp irphandlers/general/fxpkggeneral.cpp
irphandlers/io/fxioqueue.cpp irphandlers/io/fxioqueueapi.cpp
irphandlers/io/fxpkgio.cpp irphandlers/package/fxpackage.cpp
irphandlers/pnp/devicepwrreqstatemachine.cpp irphandlers/pnp/eventqueue.cpp
irphandlers/pnp/fdopower.cpp irphandlers/pnp/fxinterruptapi.cpp
irphandlers/pnp/fxpkgfdo.cpp irphandlers/pnp/fxpkgpdo.cpp
irphandlers/pnp/fxpkgpnp.cpp irphandlers/pnp/interruptobject.cpp
irphandlers/pnp/notpowerpolicyownerstatemachine.cpp irphandlers/pnp/pdopower.cpp
irphandlers/pnp/pnpstatemachine.cpp irphandlers/pnp/poweridlestatemachine.cpp
irphandlers/pnp/powerpolicystatemachine.cpp irphandlers/pnp/powerstatemachine.cpp
irphandlers/pnp/poxinterface.cpp irphandlers/pnp/selfmanagediostatemachine.cpp
irphandlers/pnp/wakeinterruptstatemachine.cpp
object/dbgtrace.cpp object/fxobject.cpp object/fxobjectapi.cpp
object/fxobjectstatemachine.cpp object/fxtagtracker.cpp object/fxuserobject.cpp
object/fxuserobjectapi.cpp object/fxvalidatefunctions.cpp
object/fxverifierbugcheck.cpp object/fxverifierlock.cpp object/globals.cpp
object/handleapi.cpp object/wdfpool.cpp
support/fxcollection.cpp support/fxcollectionapi.cpp
support/fxdeviceinterfaceapi.cpp support/fxdevicetext.cpp
support/fxregistryapi.cpp support/fxregkey.cpp support/fxrequestbuffer.cpp
support/fxresourceapi.cpp support/fxresourcecollection.cpp
support/fxspinlock.cpp support/fxspinlockapi.cpp support/fxstring.cpp
support/fxstringapi.cpp support/fxtelemetry.cpp support/fxtransactionedlist.cpp
support/fxwaitlock.cpp support/fxwaitlockapi.cpp support/stringutil.cpp
targets/general/fxiotarget.cpp targets/general/fxiotargetapi.cpp
targets/general/fxiotargetremote.cpp targets/general/fxiotargetself.cpp
targets/usb/fxusbdevice.cpp targets/usb/fxusbdeviceapi.cpp
targets/usb/fxusbinterface.cpp targets/usb/fxusbinterfaceapi.cpp
targets/usb/fxusbpipe.cpp targets/usb/fxusbpipeapi.cpp targets/usb/usbutil.cpp
core/km/fxdeviceapikm.cpp core/km/fxdevicebasekm.cpp core/km/fxdeviceinitkm.cpp
core/km/fxdevicekm.cpp core/km/fxdriverapikm.cpp core/km/fxdriverkm.cpp
core/km/fxfileobjectapikm.cpp core/km/fxfileobjectkm.cpp
core/km/fxnpagedlookasidelistkm.cpp core/km/fxrequestkm.cpp
core/km/fxrequestsystembufferkm.cpp
irphandlers/io/km/fxioqueuekm.cpp irphandlers/pnp/km/eventqueuekm.cpp
irphandlers/pnp/km/fxpkgfdokm.cpp irphandlers/pnp/km/fxpkgpdokm.cpp
irphandlers/pnp/km/fxpkgpnpkm.cpp irphandlers/pnp/km/interruptobjectkm.cpp
irphandlers/pnp/km/pnpstatemachinekm.cpp
irphandlers/pnp/km/powerpolicystatemachinekm.cpp
irphandlers/pnp/km/powerstatemachinekm.cpp irphandlers/pnp/km/poxinterfacekm.cpp
irphandlers/pnp/km/supportkm.cpp
object/km/fxobjectkm.cpp object/km/globalskm.cpp object/km/wdfpoolkm.cpp
primitives/km/mxgeneralkm.cpp
support/km/fxdeviceinterfacekm.cpp support/km/fxregkeykm.cpp
support/km/fxrequestbufferkm.cpp support/km/fxresourcecollectionkm.cpp
targets/general/km/fxiotargetapikm.cpp targets/general/km/fxiotargetkm.cpp
targets/general/km/fxiotargetremotekm.cpp
targets/usb/km/fxusbdeviceapikm.cpp targets/usb/km/fxusbdevicekm.cpp
targets/usb/km/fxusbpipekm.cpp
""".split()

KMDF = """
core/fxbugcheckcallback.cpp core/fxchildlist.cpp core/fxchildlistapi.cpp
core/fxdevicefdoapi.cpp core/fxdevicepdoapi.cpp core/fxdpc.cpp core/fxdpcapi.cpp
core/fxsystemthread.cpp core/tracing.cpp
dma/base/fxcommonbuffer.cpp dma/base/fxcommonbufferapi.cpp
dma/base/fxdmaenabler.cpp dma/base/fxdmaenablerapi.cpp
dma/base/fxdmatransaction.cpp dma/base/fxdmatransactionapi.cpp
dynamic/version/version.cpp fxtosharedinterface/fxobject/fxobjectinfokm.cpp
irphandlers/wmi/fxwmiapi.cpp irphandlers/wmi/fxwmiinstance.cpp
irphandlers/wmi/fxwmiirphandler.cpp irphandlers/wmi/fxwmiprovider.cpp
librarycommon/fxlibrarycommon.cpp
support/fxqueryinterface.cpp support/fxqueryinterfaceapi.cpp
support/fxrelateddevice.cpp support/fxrelateddevicelist.cpp
support/probeandlock.c
""".split()

# The port's own C sources.
PORT_C = ['rdckmdfrt.c', 'rdckmdfguid.c', 'rdckmdfaux.c', 'rdckmdfkernel.c',
          'rdckmdfsec.c', 'rdckmdftelemetry.c', 'rdckmdfusb.c', 'rdckmdfdpc.c']

INCLUDES = [
    PORT,
    os.path.join(FW, 'shared', 'inc', 'primitives', 'common'),
    os.path.join(FW, 'shared', 'inc', 'primitives', 'km'),
    os.path.join(FW, 'shared', 'inc', 'private', 'common'),
    os.path.join(FW, 'shared', 'inc', 'private', 'km'),
    os.path.join(FW, 'kmdf', 'inc', 'private'),
    os.path.join(FW, 'shared', 'enhancedverif'),
    os.path.join(FW, 'shared', 'enhancedverif', 'km'),
    os.path.join(FW, 'shared', 'object'),
    os.path.join(FW, 'shared', 'support'),
    os.path.join(FW, 'shared', 'core'),
    os.path.join(FW, 'shared', 'irphandlers'),
    os.path.join(FW, 'shared', 'irphandlers', 'pnp'),
    os.path.join(FW, 'shared', 'irphandlers', 'pnp', 'km'),
    os.path.join(FW, 'shared', 'irphandlers', 'io'),
    os.path.join(FW, 'shared', 'targets', 'general'),
    os.path.join(FW, 'shared', 'targets', 'usb'),
    os.path.join(UP, 'publicinc', 'wdf', 'kmdf', '1.17'),
]

X86_DEFINES = ['_X86_=1', 'i386=1', 'STD_CALL']
AMD64_DEFINES = ['_AMD64_', 'AMD64', '_WIN64', 'WIN64']

DEFINES = [
    'CONDITION_HANDLING=1', 'NT_INST=0',
    'WIN32=100', '_NT1X_=100', 'WINNT=1', '_WIN32_WINNT=0x0601', 'WINVER=0x0601',
    '_WIN32_IE=0x0700', 'NTDDI_VERSION=0x06010000', 'DBG=0', 'FPO=1', 'NDEBUG',
    'NO_INTERLOCKED_INTRINSICS', 'WDF_DEVICE_NO_WDMSEC_H',
    'FX_CORE_MODE=1', 'FX_CORE_KERNEL_MODE=1', 'FX_CORE_USER_MODE=2',
    'EVENT_TRACING',
    '__WDF_MAJOR_VERSION=1', '__WDF_MINOR_VERSION=11', '__WDF_BUILD_NUMBER=7600',
    '__WDF_MAJOR_VERSION_STRING=01', '__WDF_MINOR_VERSION_STRING=011',
]

CFLAGS = ['/nologo', '/c', '/Gz', '/Zl', '/GR-', '/EHs-c-', '/GS-', '/W3', '/WX',
          '/O2', '/Oy-', '/Zp8', '/Gy', '/Zc:wchar_t-', '/FIrdckmdf.h']


def sources():
    out = [os.path.join(FW, 'shared', s) for s in SHARED]
    out += [os.path.join(FW, 'kmdf', 'src', s) for s in KMDF]
    out += [os.path.join(PORT, s) for s in PORT_C]
    return out


def tracing_includes(out):
    """Supply the generated WPP includes for a build with tracing disabled."""
    headers = Path(out) / 'wpp-off'
    headers.mkdir(parents=True, exist_ok=True)
    names = set()
    for source in Path(FW).rglob('*'):
        if source.suffix in ('.h', '.hpp', '.c', '.cpp'):
            names.update(re.findall(rb'^\s*#\s*include\s+"([^"]+\.tmh)"',
                                    source.read_bytes(), re.MULTILINE | re.IGNORECASE))
    for name in names:
        stub = headers / name.decode('ascii')
        stub.parent.mkdir(parents=True, exist_ok=True)
        stub.write_bytes(b'/* WPP is disabled. */\r\n')
    return str(headers)


def compile_source(cl, flags, language_flags, env, source, obj):
    """Compile one source. Returns the compiler's exit code and the text to
    print for this source; a file or process that fails is this source's
    failure, reported after what was said before it."""
    said = []
    try:
        return compile_passes(cl, flags, language_flags, env, source, obj, said), ''.join(said)
    except OSError as error:
        said.append('build_kmdf: %s: %s\n' % (source, error))
        return 1, ''.join(said)


def compile_passes(cl, flags, language_flags, env, source, obj, said):
    """Keep source locations in diagnostics without embedding the checkout path."""
    # CL 15 has no /pathmap and expands __FILE__ in some included headers to
    # a full path even when the source and include directories are relative.
    preprocessed = subprocess.run([cl, '/E'] + flags + language_flags + [source],
                                  cwd=SRC, env=env, stdout=subprocess.PIPE,
                                  stderr=subprocess.PIPE, creationflags=subprocess.CREATE_NO_WINDOW)
    if preprocessed.returncode or b'warning ' in preprocessed.stderr:
        said.append(preprocessed.stderr.decode('ascii', 'replace').replace('\r\n', '\n'))
    if preprocessed.returncode:
        return preprocessed.returncode
    # /E writes the filenames in #line directives and __FILE__ strings
    # with escaped backslashes. Keep the path relative to src.
    root = SRC.replace('\\', '/').encode('mbcs')
    separator = rb'(?:/|\\\\)'
    prefix = separator.join(map(re.escape, root.split(b'/'))) + separator
    # Limit path rewriting to line markers and the source filename arguments
    # of the framework's assertion and reference-counting macros.
    filename = prefix + rb'(?P<name>[^"\r\n]+\.(?:c|cpp|h|hpp))"'
    source_locations = (
        rb'(?P<lead>^\s*#(?:line\s+|\s*)\d+\s+"|'
        rb'\b(?:RtlAssert|WdfObjectReferenceActual|WdfObjectDereferenceActual|'
        rb'WdfDeviceStopIdleActual|WdfDeviceResumeIdleActual|AddRef|Release|'
        rb'AddRefOverride|ReleaseOverride)\s*\([^;\r\n]*?,\s*(?:\d+\s*,\s*)?")'
    )
    text = re.sub(source_locations + filename, rb'\g<lead>\g<name>"',
                  preprocessed.stdout, flags=re.IGNORECASE | re.MULTILINE)
    intermediate = Path(obj).with_suffix('.i')
    try:
        # An object of an earlier build is never taken for this one's.
        Path(obj).unlink(missing_ok=True)
        intermediate.write_bytes(text)
        code_flags = [flag for flag in flags if not flag.startswith(('/D', '/FI'))]
        language = '/TC' if source.endswith('.c') else '/TP'
        result = subprocess.run([cl] + code_flags + [language, '/Fo' + obj, str(intermediate)],
                                cwd=SRC, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                creationflags=subprocess.CREATE_NO_WINDOW)
    finally:
        # A file that stays does not take the compiler's text with it.
        with contextlib.suppress(OSError):
            intermediate.unlink(missing_ok=True)
    if result.returncode or b'warning ' in result.stdout:
        said.append(result.stdout.decode('ascii', 'replace').replace('\r\n', '\n'))
    if not result.returncode and not Path(obj).is_file():
        said.append('build_kmdf: CL wrote no %s\n' % obj)
        return 1
    return result.returncode


def compile_all(units, jobs):
    """Run each unit, a (name, function) pair, and yield (name, its result) in
    the list's order. A caller that stops early leaves the units not yet given
    to the pool unrun; the few already given, at most one for each worker, may
    still run and are waited for. The workers are processes: the path rewriting
    of a source's preprocessed text is Python's own work, which threads do one
    at a time. Each function has to be one that pickles."""
    if jobs == 1:
        for name, run in units:
            yield name, run()
        return
    jobs = min(jobs, 61)   # what Windows can wait for
    pool = concurrent.futures.ProcessPoolExecutor(max_workers=jobs)
    try:
        # No more than one unit for each worker ahead of the one read, so
        # that a failure stops the build about where a serial one stops.
        waiting = collections.deque()
        rest = iter(units)
        while True:
            for name, run in itertools.islice(rest, jobs - len(waiting)):
                waiting.append((name, pool.submit(run)))
            if not waiting:
                return
            name, future = waiting.popleft()
            yield name, future.result()
    finally:
        pool.shutdown(wait=True, cancel_futures=True)


def main():
    p = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    p.add_argument('--kit')
    p.add_argument('--arch', default='x86', choices=['x86', 'amd64'])
    p.add_argument('--out', default=os.path.join(SRC, 'build', 'kmdf'))
    p.add_argument('--only', nargs='*', help='compile only these sources (base names)')
    p.add_argument('--keep-going', action='store_true')
    p.add_argument('--jobs', type=int, default=8, metavar='N',
                   help='sources compiled at once (default 8)')
    p.add_argument('--no-link', action='store_true')
    p.add_argument('--peldr-loader', type=Path, metavar='WDFLDR.SYS',
                   help="build the 98-family pair using the kit's own x86 loader")
    a = p.parse_args()
    if a.jobs < 1:
        p.error('--jobs needs a number from 1')
    if a.peldr_loader and (a.no_link or not a.peldr_loader.is_file()):
        p.error('--peldr-loader needs an existing loader and a linked framework')
    if a.peldr_loader and a.arch != 'x86':
        p.error('--peldr-loader builds the x86 pair only')
    tool = 'bin/x86/%s/cl.exe' % a.arch
    a.kit = a.kit or os.environ.get('WK_WDK71') or tools_kit(['WinDDK71'], tool)
    if not a.kit or not os.path.isfile(os.path.join(a.kit, tool)):
        raise SystemExit('build_kmdf: no Windows Driver Kit 7.1 (--kit, WK_WDK71 or tools/WinDDK71)')
    a.kit = os.path.abspath(a.kit)
    a.out = os.path.abspath(a.out)
    out = os.path.join(a.out, 'peldr-x86' if a.peldr_loader else a.arch)
    obj = os.path.join(out, 'obj')
    os.makedirs(obj, exist_ok=True)
    # CL and _CL_ add options to every compile: a shared .pdb or another /Fo.
    env = {k: v for k, v in os.environ.items() if k.upper() not in ('CL', '_CL_')}
    env['TEMP'] = env['TMP'] = os.path.abspath(obj)
    env['PATH'] = os.pathsep.join([os.path.join(a.kit, 'bin', 'x86', a.arch),
                                   os.path.join(a.kit, 'bin', 'x86'), env.get('PATH', '')])
    # Start with relative paths before removing paths CL expands in headers.
    includes = [os.path.relpath(path, SRC) if Path(path).is_relative_to(SRC) else path
                for path in (*INCLUDES, tracing_includes(out))]
    env['INCLUDE'] = ';'.join(includes +
                              [os.path.join(a.kit, 'inc', d) for d in ('api', 'ddk', 'crt')])
    env['LIB'] = ''
    if a.arch == 'amd64':
        defines = AMD64_DEFINES + [d for d in DEFINES if d != 'NO_INTERLOCKED_INTRINSICS']
        flags = [f for f in CFLAGS if f not in ('/Gz', '/Oy-')]
    else:
        defines = X86_DEFINES + DEFINES
        flags = CFLAGS
    flags = flags + ['/D' + d for d in defines]
    cl = os.path.normpath(os.path.join(a.kit, tool))
    units = []
    for s in sources():
        base = os.path.splitext(os.path.basename(s))[0]
        o = os.path.join(obj, base + '.obj')
        if a.only and base not in a.only and os.path.basename(s) not in a.only:
            continue
        # WDK's kernel C build exposes the SEH keywords through excpt.h.
        language_flags = ['/Dtry=__try', '/Dexcept=__except'] if s.endswith('.c') else []
        if base == 'rdckmdfsec':
            language_flags.append('/DRDC_KMDF_NTIFS')
        # FxDpc::Cancel keeps its Wait across KeRemoveQueueDpc (rdckmdfdpc.h).
        if base == 'fxdpc':
            language_flags.append('/DRDC_KMDF_DPC_CANCEL')
        if base == 'fxusbdevice' and a.peldr_loader:
            language_flags.append('/FIrdckmdfusb.h')
        units.append((os.path.basename(s), functools.partial(compile_source, cl, flags, language_flags, env,
                                                             os.path.relpath(s, SRC), o)))
    compiled = 0
    failed = []
    for name, (result, text) in compile_all(units, a.jobs):
        sys.stdout.write(text)
        if result:
            sys.stdout.flush()
            failed.append(os.path.splitext(name)[0])
            if not a.keep_going:
                raise SystemExit('build_kmdf: %s failed' % name)
        else:
            compiled += 1
    if failed:
        raise SystemExit('build_kmdf: %d sources failed: %s' % (len(failed), ' '.join(failed)))
    print('build_kmdf: %d sources compiled' % compiled)
    if a.no_link:
        return
    objs = [os.path.join(obj, os.path.splitext(os.path.basename(s))[0] + '.obj') for s in sources()]
    link(a, env, out, objs)
    if a.peldr_loader:
        folder = Path(out)
        loader = lay_peldr(a.peldr_loader.read_bytes(), a.peldr_loader)
        framework = (folder / 'WDF01000.SYS').read_bytes()
        metadata = peldr_metadata(loader, 'WdfLdr')
        metadata.update(peldr_metadata(framework, 'Wdf01000'))
        (folder / 'WDFLDR.SYS').write_bytes(loader)
        (folder / 'build-metadata.json').write_text(json.dumps(metadata, indent=2) + '\n',
                                                   encoding='ascii')


# The loader's exports the library imports (fxldr.h; stdcall).
WDFLDR_EXPORTS = [('WdfRegisterLibrary', 12), ('WdfLdrDiagnosticsValueByNameAsULONG', 8)]


def link(a, env, out, objs):
    """Link WDF01000.SYS: no default library, the kernel's and the HAL's
    import libraries of the kit's XP x86 or Server 2003 amd64 target, and
    an import library for wdfldr.sys made here from its two names."""
    wide = a.arch == 'amd64'
    machine = '/machine:x64' if wide else '/machine:x86'
    bindir = os.path.join(a.kit, 'bin', 'x86', a.arch)
    target_libs = ('wnet', 'amd64') if wide else ('wxp', 'i386')
    libdir = os.path.join(a.kit, 'lib', *target_libs)
    deffile = os.path.join(out, 'wdfldr.def')
    with open(deffile, 'w') as f:
        f.write('LIBRARY wdfldr.sys\nEXPORTS\n')
        for name, _ in WDFLDR_EXPORTS:
            f.write('    %s\n' % name)
    ldrlib = os.path.join(out, 'wdfldr.lib')
    r = subprocess.run([os.path.join(bindir, 'link.exe'), '/lib', '/nologo', machine,
                        '/def:' + deffile, '/out:' + ldrlib], env=env,
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                       creationflags=subprocess.CREATE_NO_WINDOW)
    if r.returncode != 0:
        sys.stdout.write(r.stdout.decode('ascii', 'replace'))
        raise SystemExit('build_kmdf: the wdfldr.sys import library failed')
    image = os.path.join(out, 'WDF01000.SYS')
    cmd = [os.path.join(bindir, 'link.exe'), '/nologo', '/driver',
           '/subsystem:native,5.02' if wide else '/subsystem:native,5.00',
           '/entry:DriverEntry', '/nodefaultlib', '/base:0x10000', '/release',
           '/opt:ref', '/opt:icf', '/merge:_PAGE=PAGE', '/merge:_TEXT=.text',
           '/ignore:4078', '/map:' + os.path.join(out, 'WDF01000.map'),
           '/out:' + image] + objs + [
           os.path.join(libdir, 'ntoskrnl.lib'), os.path.join(libdir, 'hal.lib'), ldrlib]
    if a.peldr_loader:
        cmd += ['/filealign:4096']
    # The PE export names are undecorated. Bind the x86 stdcall references
    # to the corresponding import thunks without changing the call ABI.
    if wide:
        cmd += [machine, '/fixed:no', '/Brepro', '/debug:none', '/PDBPATH:NONE']
    else:
        cmd += ['/alternatename:_%s@%d=_%s' % (name, size, name)
                for name, size in WDFLDR_EXPORTS]
    r = subprocess.run(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                       creationflags=subprocess.CREATE_NO_WINDOW)
    text = r.stdout.decode('ascii', 'replace')
    sys.stdout.write(text)
    if r.returncode != 0:
        raise SystemExit('build_kmdf: the link of WDF01000.SYS failed')
    if a.peldr_loader:
        # WDK 7.1's linker refuses a native subsystem version below 5.00.
        # Give PELDR the same native subsystem version as the kit's loader.
        path = Path(image)
        path.write_bytes(lay_peldr(path.read_bytes(), path, subsystem_version=(3, 10)))
    else:
        normalise_file(image)
    print('build_kmdf: linked %s' % image)
    # The 386/387 baseline (record 0101, question 782), the image named alone:
    # check_i386's folder form passes over images of Microsoft's linker.
    if not wide:
        from check_i386 import check as check_i386
        if check_i386(image, map_path=os.path.join(out, 'WDF01000.map')):
            raise SystemExit('build_kmdf: WDF01000.SYS holds instructions above the 386/387 baseline')
    # The import contract and list, and the bind ABI the loader and clients
    # read (src/qa/kmdf_imports_test.py, src/qa/kmdf_bind_abi_test.py).
    qa = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'qa')
    tests = ['kmdf_imports_test.py', 'kmdf_bind_abi_test.py']
    if wide:
        tests.append('kmdf_unwind_test.py')
    for test in tests:
        result = subprocess.run([sys.executable, '-I', '-B', os.path.join(qa, test), image],
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                creationflags=subprocess.CREATE_NO_WINDOW)
        sys.stdout.write(result.stdout.decode('ascii', 'replace'))
        if result.returncode:
            raise SystemExit('build_kmdf: %s fails WDF01000.SYS' % test)


def lay_peldr(data, path, *, subsystem_version=None):
    """Lay and normalise a cold payload image before its metadata is written."""

    try:
        if pe_layout.mismatches(data):
            data = pe_layout.lay(data)
    except pe_layout.LayoutError as error:
        raise SystemExit('build_kmdf: %s: %s' % (path, error)) from error
    data = bytearray(data)
    optional = struct.unpack_from('<I', data, 0x3c)[0] + 24
    if subsystem_version is not None:
        struct.pack_into('<HH', data, optional + 48, *subsystem_version)
    return normalise(data)


def peldr_metadata(data, prefix):
    """Read a final native PE32 image and check PELDR's file layout (0084)."""
    pe = struct.unpack_from('<I', data, 0x3c)[0]
    signature, machine, sections = struct.unpack_from('<4sHH', data, pe)
    optional_size = struct.unpack_from('<H', data, pe + 20)[0]
    optional = pe + 24
    magic = struct.unpack_from('<H', data, optional)[0]
    entry = struct.unpack_from('<I', data, optional + 16)[0]
    section_align, file_align = struct.unpack_from('<II', data, optional + 32)
    version = struct.unpack_from('<HH', data, optional + 48)
    image_size = struct.unpack_from('<I', data, optional + 56)[0]
    subsystem = struct.unpack_from('<H', data, optional + 68)[0]
    if (data[:2] != b'MZ' or signature != b'PE\0\0' or machine != 0x14c
            or optional_size < 70 or magic != 0x10b or subsystem != 1 or version != (3, 10)
            or section_align != file_align or not 0 < entry < image_size <= 64 * 1024 * 1024
            or not 0 < len(data) <= 8 * 1024 * 1024):
        raise SystemExit('build_kmdf: invalid PELDR image: ' + prefix)
    if pe_layout.mismatches(data):
        raise SystemExit('build_kmdf: PELDR requires file offsets to match RVAs: ' + prefix)
    for i in range(sections):
        virtual_size, rva, raw_size, raw_offset = struct.unpack_from(
            '<IIII', data, optional + optional_size + i * 40 + 8)
        if (raw_size and (raw_offset != rva or raw_offset + raw_size > len(data))
                or virtual_size > raw_size or rva + max(virtual_size, raw_size) > image_size):
            raise SystemExit('build_kmdf: PELDR requires file offsets to match RVAs: ' + prefix)
    return {prefix + 'Size': len(data), prefix + 'Sha256': hashlib.sha256(data).hexdigest(),
            prefix + 'EntryRva': entry, prefix + 'ImageSize': image_size}


if __name__ == '__main__':
    main()
