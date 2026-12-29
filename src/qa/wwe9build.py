"""Builds the Windows 98 family guest probes (WWE9*.SYS) with MSVC 6.0 and
the 2000 DDK, checks each image's static imports and writes PAYLOAD.sha256
and EXPECT.csv beside them.

    python wwe9build.py [--src DIR] [--out DIR] [--msvc DIR] [--w2kddk DIR]
                        [PROBE...]

Each probe is src/qa/wwe9<probe>.c with src/qa/wwxpe9.h: its DriverEntry
writes "WWE9<PROBE>: begin", one line per check ("check <n> ok" or
"check <n> FAIL"), logged values and "failures=<n>" to the debug console
port 0xE9, and returns STATUS_SUCCESS only when no check failed. The names a
probe reads are imported statically by their own import library, so a name
the supplement refuses stops the load before DriverEntry: the refusal probes
import exactly one name.

EXPECT.csv says, per probe, system (98 FE, 98 SE, Me) and WdmApproximate
setting (off or on), the names read
(native or supplied by WKW120.SYS) and the expected outcome. The 98 FE rows
of crit, critfe and posys assume an NTKERN image whose bindings are
fingerprinted; on an image that does not match, the critical-region pair is
refused. The reserved-mapping import probes expect refusal with the option
off and a successful load with it on.

--out defaults to <src>/build/wwe9. With PROBE names only those are built.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import csv
import hashlib
import os
import struct
import sys
from types import SimpleNamespace

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), 'installer'))

import build_msvc as bm  # noqa: E402
from kits import tools_kit  # noqa: E402
from mkw120sys import image_layout  # noqa: E402
from wkw120list import RESERVED_MAPPING_98  # noqa: E402

NT = 'ntoskrnl.exe'
HAL = 'hal.dll'
TARGET_CHANGE = 'IoReportTargetDeviceChangeAsynchronous'

# The names each probe reads, imported from its own import library. A
# suffix @n is the stdcall decoration the C source calls; the image imports
# the plain name.
KERNEL = {
    'mtx': 'KeWaitForMutexObject',
    'fe': ('IoCreateController IoAllocateController IoFreeController IoDeleteController '
           'MmIsAddressValid MmMapVideoDisplay MmUnmapVideoDisplay PsGetVersion RtlGetCallersAddress '
           'MmHighestUserAddress MmSystemRangeStart MmUserProbeAddress KdDebuggerEnabled'),
    'mtxlk': 'MmGetSystemRoutineAddress',
    'ftag': 'ExFreePoolWithTag',
    'crit': 'KeEnterCriticalRegion KeLeaveCriticalRegion',
    'critfe': 'KeEnterCriticalRegion KeLeaveCriticalRegion',
    'eject': 'IoRequestDeviceEject',
    'shwx': 'ExAcquireSharedWaitForExclusive',
    'evnt': 'IoCreateNotificationEvent IoCreateSynchronizationEvent',
    'pgmdl': 'MmAllocatePagesForMdl MmFreePagesFromMdl',
    'posys': 'PoRegisterSystemState PoUnregisterSystemState',
    'verif': 'MmIsDriverVerifying',
    'attsf': 'IoAttachDeviceToDeviceStackSafe',
    'asirp': 'IoMakeAssociatedIrp',
    'a1nt': 'KeDelayExecutionThread',
    'a1': ('ExInterlockedAddUlong ExInterlockedInsertHeadList ExInterlockedInsertTailList '
           'ExInterlockedRemoveHeadList IoGetAttachedDevice KeQueryTickCount '
           'KeAcquireInStackQueuedSpinLockAtDpcLevel KeReleaseInStackQueuedSpinLockFromDpcLevel '
           'IoCallDriver ExInterlockedExtendZone ExInitializeZone'),
    'rng': ('RtlInitializeRangeList@4 RtlAddRange@36 RtlGetFirstRange@12 RtlGetNextRange@12 '
            'RtlIsRangeAvailable@40 RtlFindRange@52 RtlCopyRangeList@8 RtlInvertRangeList@8 '
            'RtlFreeRangeList@4 RtlDeleteRange@24 RtlDeleteOwnersRanges@8'),
    'zon': 'ExInitializeZone ExExtendZone',
    'cond': 'VerSetConditionMask',
    'ffrc': 'RtlFindFirstRunClear',
    'sdc': 'ObLogSecurityDescriptor ObDereferenceSecurityDescriptor',
    'align': 'KeGetRecommendedSharedDataAlignment',
    'pref': 'RtlPrefetchMemoryNonTemporal',
    'rmlk': 'IoInitializeRemoveLockEx IoAcquireRemoveLockEx IoReleaseRemoveLockEx',
    'workitem': 'IoAllocateWorkItem IoQueueWorkItem IoFreeWorkItem',
    'wmip': 'IoWMIAllocateInstanceIds IoWMIRegistrationControl',
    'wmiw': 'IoWMIRegistrationControl IoWMIWriteEvent',
    'wmis': 'IoWMISuggestInstanceName',
    # Imports STREAM.SYS alone (STREAM_IMPORTS); no kernel name.
    'strm': '',
}
STREAM = 'stream.sys'
SUPPLEMENT = 'wkw120.sys'
# The one STREAM.SYS name: not supplied by WKW120 (98 FE and 98 SE have no
# per-filter reenumeration; class C); Me's STREAM.SYS exports it.
STREAM_IMPORTS = {
    'strm': 'StreamClassFilterReenumerateStreams',
}
HAL_IMPORTS = {
    'a1nt': 'KeAcquireSpinLockRaiseToSynch',
    'fe': 'HalMakeBeep',
    'a1': ('KeLowerIrql KeRaiseIrqlToSynchLevel '
           'KeAcquireInStackQueuedSpinLock KeReleaseInStackQueuedSpinLock'),
}
SCOPED_IMPORTS = {
    'a1': 'KeAcquireSpinLockRaiseToSynch KeDelayExecutionThread',
}
# Kernel names a probe uses for its own setup, from the same import library.
SUPPORT = {
    'crit': 'KeGetCurrentThread KeInitializeApc KeInsertQueueApc KeRemoveQueueApc',
    'asirp': 'KeGetCurrentThread',
    'fe': 'IoCreateDevice IoDeleteDevice',
}
# The DDK's macros turn the a1 probe's plain ExInterlocked* calls into these.
EXF = ('ExfInterlockedAddUlong ExfInterlockedInsertHeadList ExfInterlockedInsertTailList '
       'ExfInterlockedRemoveHeadList').split()
# Keep the numeric probe IDs even when a formerly refused name is supplied.
NUMBERED = (
    TARGET_CHANGE,
    'ZwYieldExecution',
    'KeRegisterBugCheckReasonCallback',
    'KeDeregisterBugCheckReasonCallback',
    'MmAllocateMappingAddress',
    'MmFreeMappingAddress',
    'MmMapLockedPagesWithReservedMapping',
    'MmUnmapReservedMapping',
    'IoWMIOpenBlock',
    'IoWMIQueryAllData',
    'IoWMIQueryAllDataMultiple',
    'IoWMIQuerySingleInstance',
    'IoWMIQuerySingleInstanceMultiple',
    'IoWMISetSingleInstance',
    'IoWMISetSingleItem',
    'IoWMIExecuteMethod',
    'IoWMIHandleToInstanceName',
    'IoWMIDeviceObjectToInstanceName',
    'IoWMISetNotificationCallback',
    'SeSinglePrivilegeCheck',
    'KeReadStateMutex',
)
KERNEL.update(('r%02d' % i, name) for i, name in enumerate(NUMBERED, 1))
# SeSinglePrivilegeCheck keeps its original probe ID and now makes calls.
IMPORT_ONLY = ('eject', 'shwx', 'strm') + tuple(
    key for key, name in KERNEL.items() if key[0] == 'r' and key[1:].isdigit()
    and name not in (TARGET_CHANGE, 'SeSinglePrivilegeCheck'))
OPTION_ONLY = {key for key in IMPORT_ONLY if KERNEL[key] in RESERVED_MAPPING_98}
PROBES = dict((key, 'WWE9' + key.upper() + '.SYS') for key in KERNEL)

ALL_SYSTEMS = ('98 FE', '98 SE', 'Me')
OPTIONS = ('off', 'on')
# 98 FE has no HAL export for KeAcquireSpinLockRaiseToSynch: the supplement publishes the
# exact form there to every driver (record 0109, section 3.2).
NATIVE = {
    'KeEnterCriticalRegion': ALL_SYSTEMS[1:],
    'KeLeaveCriticalRegion': ALL_SYSTEMS[1:],
    'KeDelayExecutionThread': ALL_SYSTEMS,
    'KeAcquireSpinLockRaiseToSynch': ALL_SYSTEMS[1:],
    'IoRequestDeviceEject': ALL_SYSTEMS[1:],
    'PoRegisterSystemState': ALL_SYSTEMS[1:],
    'PoUnregisterSystemState': ALL_SYSTEMS[1:],
    'ExInterlockedExtendZone': ('Me',),
    'ExInitializeZone': ('Me',),
    'ExExtendZone': ('Me',),
}
NATIVE.update((name, ALL_SYSTEMS[1:]) for name in KERNEL['rmlk'].split())
NATIVE.update((name, ('Me',)) for name in KERNEL['workitem'].split())
NATIVE.update((name, ALL_SYSTEMS) for name in EXF)
NATIVE.update((name, ALL_SYSTEMS) for name in KERNEL['wmip'].split())
NATIVE.update((name, ALL_SYSTEMS) for name in (KERNEL['wmiw'] + ' ' + KERNEL['wmis']).split())
NATIVE['StreamClassFilterReenumerateStreams'] = ('Me',)
# Import-only probes that load where the name is native; refused elsewhere.
SPLIT = {'eject': ('98 FE',), 'strm': ('98 FE', '98 SE')}


def names(text):
    return [symbol.split('@')[0] for symbol in text.split()]


def static_imports(data):
    """The (module, name) pairs of a PE image's import directory."""
    opt, _, offset, _ = image_layout(data)
    directory, _ = struct.unpack_from('<II', data, opt + 104)

    def read_string(rva):
        start = offset(rva)
        return data[start:data.index(0, start)].decode('ascii')

    imports = set()
    for entry in range(directory, directory + 20 * 64, 20):
        lookup, _, _, module_rva, iat = struct.unpack_from('<5I', data, offset(entry, 20))
        if not module_rva:
            return imports
        module = read_string(module_rva).lower()
        thunk = lookup or iat
        while True:
            symbol_rva, = struct.unpack_from('<I', data, offset(thunk, 4))
            if not symbol_rva:
                break
            imports.add((module, read_string(symbol_rva + 2)))
            thunk += 4
    raise ValueError('unterminated import directory')


def write_expectations(out, probes):
    writer = csv.writer(out, lineterminator='\r\n')
    writer.writerow(('probe', 'system', 'names', 'expectation', 'option'))
    for key in probes:
        targets = names(KERNEL[key]) + names(HAL_IMPORTS.get(key, '')) + names(STREAM_IMPORTS.get(key, ''))
        scoped = names(SCOPED_IMPORTS.get(key, ''))
        if key == 'a1':
            targets += EXF
        for system in ALL_SYSTEMS:
            normally_refused = system in SPLIT[key] if key in SPLIT else key in IMPORT_ONLY
            for option in OPTIONS:
                # The reserved-mapping probes load with the option on (record 0109).
                refused = normally_refused and not (option == 'on' and key in OPTION_ONLY)
                refused = refused or (TARGET_CHANGE in targets and option == 'off')
                if refused:
                    annotated = ['REFUSAL'] + targets + scoped
                else:
                    annotated = [name + (' [native]' if system in NATIVE.get(name, ()) else ' [supplied]')
                                 for name in targets]
                    annotated += [name + ' [scoped, wkw120.sys]' for name in scoped]
                outcome = 'refused' if refused else 'loads+failures=0'
                writer.writerow((key, system, '; '.join(annotated), outcome, option))


def selftest():
    """Each probe has its source; an import-only probe names exactly its
    one import; EXPECT.csv has both option rows per probe and system."""
    import io
    import re
    for key in PROBES:
        path = os.path.join(HERE, 'wwe9' + key + '.c')
        with open(path, encoding='ascii') as f:
            text = f.read()
        assert '#define PROBE "WWE9%s"' % key.upper() in text, path
        imported = set(re.findall(r'_imp__(\w+)', text))
        if key in IMPORT_ONLY:
            assert imported == set(names(KERNEL[key] + ' ' + STREAM_IMPORTS.get(key, ''))), (key, imported)
        else:
            assert imported <= set(names(KERNEL[key] + ' ' + HAL_IMPORTS.get(key, '') + ' ' +
                                         SUPPORT.get(key, '') + ' ' + SCOPED_IMPORTS.get(key, ''))), (key, imported)
    rows = io.StringIO()
    write_expectations(rows, list(PROBES))
    table = list(csv.reader(io.StringIO(rows.getvalue())))
    assert table[0] == ['probe', 'system', 'names', 'expectation', 'option']
    assert len(table) == 1 + len(OPTIONS) * len(ALL_SYSTEMS) * len(PROBES), len(table)
    options = {(key, system, option): (bindings, outcome)
               for key, system, bindings, outcome, option in table[1:]}
    target_probe = next(key for key, imports in KERNEL.items() if TARGET_CHANGE in names(imports))
    for system in ALL_SYSTEMS:
        assert options[(target_probe, system, 'off')] == (
            'REFUSAL; IoReportTargetDeviceChangeAsynchronous', 'refused')
        assert options[(target_probe, system, 'on')] == (
            'IoReportTargetDeviceChangeAsynchronous [supplied]', 'loads+failures=0')
        for key in PROBES:
            if key != target_probe and key not in OPTION_ONLY:
                assert options[(key, system, 'off')] == options[(key, system, 'on')]
        for key in OPTION_ONLY:
            assert options[(key, system, 'off')] == ('REFUSAL; ' + KERNEL[key], 'refused')
            assert options[(key, system, 'on')] == (KERNEL[key] + ' [supplied]', 'loads+failures=0')
    outcomes = {(r[0], r[1]): r[3] for r in table[1:] if r[4] == 'on'}
    assert outcomes[('eject', '98 FE')] == 'refused' and outcomes[('eject', 'Me')] == 'loads+failures=0'
    assert KERNEL['mtx'] == 'KeWaitForMutexObject'
    assert KERNEL['r21'] == 'KeReadStateMutex' and 'r22' not in PROBES
    for system in ALL_SYSTEMS:
        assert outcomes[('mtx', system)] == 'loads+failures=0'
        assert outcomes[('shwx', system)] == 'refused'
        assert outcomes[('r21', system)] == 'refused'
        assert outcomes[('r20', system)] == 'loads+failures=0'
        assert outcomes[('mtxlk', system)] == 'loads+failures=0'
    imports = {(r[0], r[1]): r[2].split('; ') for r in table[1:]}
    for system in ALL_SYSTEMS:
        for name in names(SCOPED_IMPORTS['a1']):
            assert name + ' [scoped, wkw120.sys]' in imports[('a1', system)]
            native = system != '98 FE' or name != 'KeAcquireSpinLockRaiseToSynch'
            assert name + (' [native]' if native else ' [supplied]') in imports[('a1nt', system)]
    for system in ALL_SYSTEMS:
        assert outcomes[('critfe', system)] == 'loads+failures=0'
    for system in ALL_SYSTEMS:
        assert outcomes[('a1nt', system)] == 'loads+failures=0'
    assert [s for s in ALL_SYSTEMS if outcomes[('strm', s)] == 'refused'] == ['98 FE', '98 SE']
    assert outcomes[('strm', 'Me')] == 'loads+failures=0'
    for key in ('wmiw', 'wmis'):
        assert all(outcomes[(key, s)] == 'loads+failures=0' for s in ALL_SYSTEMS)
    assert all(outcomes[(key, s)] == 'refused' for key in IMPORT_ONLY
               if key not in SPLIT and key not in OPTION_ONLY for s in ALL_SYSTEMS)
    assert OPTION_ONLY == {'r05', 'r06', 'r07', 'r08'}
    print('wwe9build selftest: %d probes, %d expectation rows' % (len(PROBES), len(table) - 1))
    return 0


def main(argv=None):
    if (sys.argv[1:] if argv is None else argv) == ['selftest']:
        return selftest()
    src = os.path.dirname(HERE)
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--src', default=src)
    p.add_argument('--out', default=None)
    p.add_argument('--msvc', default=os.environ.get('WK_MSVC6') or tools_kit(['MSVC600', 'msvc6'], 'VC98/BIN/CL.EXE'))
    p.add_argument('--w2kddk', default=os.environ.get('WK_W2KDDK') or tools_kit(['ntddk'], 'inc/ddk/ntddk.h'))
    p.add_argument('probes', nargs='*', metavar='PROBE')
    args = p.parse_args(argv)
    unknown = sorted(set(args.probes) - set(PROBES))
    if unknown:
        p.error('unknown probes %s (known: %s)' % (', '.join(unknown), ', '.join(sorted(PROBES))))
    out = args.out or os.path.join(args.src, 'build', 'wwe9')
    for root, probe, how in ((args.msvc, 'VC98/BIN/CL.EXE', '--msvc or WK_MSVC6'),
                             (args.w2kddk, 'inc/ddk/ntddk.h', '--w2kddk or WK_W2KDDK')):
        if not root or not os.path.isfile(os.path.join(root, probe)):
            print('wwe9build: no %s under %r (%s)' % (probe, root, how))
            return 1
    probes = [key for key in PROBES if not args.probes or key in args.probes]
    os.makedirs(out, exist_ok=True)
    build = bm.Build(SimpleNamespace(
        src=args.src, out=out, msvc=args.msvc, w2kddk=args.w2kddk, nasm=None,
        jwlink=None, watcom=None, keep_going=True, stream_lock_trace=False,
        avstream_flags=[], usb_bridge_trace=False, avstream_trace=False, nt4ddk=None))
    for directory in (build.obj, build.logs):
        os.makedirs(os.path.join(directory, 'tests'), exist_ok=True)
    ddk_lib = os.path.join(build.w2k, 'libfre', 'i386')
    native_libs = [os.path.join(ddk_lib, name) for name in ('ntoskrnl.lib', 'hal.lib')]
    objects = dict((key, build.cc('tests/wwe9' + key, 'qa/wwe9' + key + '.c', build.ddk()))
                   for key in probes)
    build.check_compiled()

    hashes = []
    for key in probes:
        image = PROBES[key]
        nt = KERNEL[key].split() + SUPPORT.get(key, '').split()
        hal = HAL_IMPORTS.get(key, '').split()
        stream = STREAM_IMPORTS.get(key, '').split()
        libs = [build.import_lib('wwe9' + key + '-nt', NT, nt, undecorate=key == 'rng')] if nt else []
        if stream:
            libs.append(build.import_lib('wwe9' + key + '-st', STREAM, stream))
        if hal:
            libs.append(build.import_lib('wwe9' + key + '-hal', HAL, hal))
        scoped = SCOPED_IMPORTS.get(key, '').split()
        if scoped:
            libs.append(build.import_lib('wwe9' + key + '-w120', SUPPLEMENT, scoped))
        path = build.link(image, [objects[key]], libs + native_libs)
        with open(path, 'rb') as f:
            data = f.read()
        imports = static_imports(data)
        expected = set((NT, name) for name in names(' '.join(nt)))
        expected.update((HAL, name) for name in hal)
        expected.update((SUPPLEMENT, name) for name in scoped)
        expected.update((STREAM, name) for name in names(' '.join(stream)))
        if key == 'a1':
            expected.update((NT, name) for name in EXF)
        if expected - imports or (key in IMPORT_ONLY and imports != expected):
            print('wwe9build: %s imports: missing %s; additional %s' %
                  (image, sorted(expected - imports), sorted(imports - expected)))
            return 1
        if any(name.startswith('DbgPrint') for _, name in imports):
            print('wwe9build: %s imports DbgPrint' % image)
            return 1
        hashes.append((image, hashlib.sha256(data).hexdigest()))
        print('%s: verified %d static imports' % (image, len(imports)))
    with open(os.path.join(out, 'PAYLOAD.sha256'), 'w', encoding='ascii', newline='\r\n') as manifest:
        for image, digest in sorted(hashes):
            manifest.write('%s  %s\n' % (digest, image))
    with open(os.path.join(out, 'EXPECT.csv'), 'w', encoding='ascii', newline='') as table:
        write_expectations(table, probes)
    print('wwe9build: %d probes in %s' % (len(probes), out))
    return 0


if __name__ == '__main__':
    sys.exit(main())
