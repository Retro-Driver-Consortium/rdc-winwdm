"""Builds WWRNG.SYS (wwrng.c beside this script) with MSVC 6.0 and the 2000
DDK through src/installer/build_msvc.py, then lists its static imports and
SHA-256. The guest reading of the range-list names on 95, NT 3.1 to 4.0,
98 FE, SE, Me and the Windows XP SP3 reference
(docs/testing/wdm-120-98-family.md).

    python wwrngbuild.py --out DIR [--src DIR] [--msvc DIR] [--w2kddk DIR]
                         [--merge] [--e9] [--tag WWE9RNGX]

--e9 also writes the lines to port 0xE9 (the XP reading); --tag sets the
line prefix and image name and adds a closing "<tag>: failures=<n>" line
(the 98-family rig's probe, WWE9RNGX.SYS, is --tag WWE9RNGX --e9).

The range-list names come from a private import library with plain
(undecorated) names, as src/qa/wwe9build.py builds the 98 probe's; the rest
from the DDK's ntoskrnl.lib. --merge adds RtlMergeRangeLists.
"""
import argparse
import hashlib
import re
import os
import sys
from types import SimpleNamespace

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), 'installer'))
from kits import tools_kit  # noqa: E402

RANGE = ('RtlInitializeRangeList@4 RtlAddRange@36 RtlGetFirstRange@12 RtlGetNextRange@12 '
         'RtlIsRangeAvailable@40 RtlFindRange@52 RtlCopyRangeList@8 RtlInvertRangeList@8 '
         'RtlFreeRangeList@4 RtlDeleteRange@24 RtlDeleteOwnersRanges@8').split()


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--src', default=os.path.dirname(HERE))
    p.add_argument('--out', required=True)
    p.add_argument('--msvc', default=os.environ.get('WK_MSVC6') or tools_kit(['MSVC600', 'msvc6'], 'VC98/BIN/CL.EXE'))
    p.add_argument('--w2kddk', default=os.environ.get('WK_W2KDDK') or tools_kit(['ntddk'], 'inc/ddk/ntddk.h'))
    p.add_argument('--merge', action='store_true')
    p.add_argument('--tag', help='line prefix and image name (98 rig: WWE9RNGX); adds the failures= line')
    p.add_argument('--e9', action='store_true', help='also write the lines to port 0xE9 (XP comparison)')
    a = p.parse_args()
    if a.tag is not None and not re.fullmatch(r'[A-Z][A-Z0-9]{0,7}', a.tag):
        p.error("--tag must be an 8.3 image base name (A-Z, 0-9, at most 8): the probe's line buffers are sized for it")
    for root, probe, how in ((a.msvc, 'VC98/BIN/CL.EXE', '--msvc or WK_MSVC6'),
                             (a.w2kddk, 'inc/ddk/ntddk.h', '--w2kddk or WK_W2KDDK')):
        if not root or not os.path.isfile(os.path.join(root, probe)):
            print('wwrngbuild: no %s under %r (%s)' % (probe, root, how))
            return 1
    sys.path.insert(0, os.path.join(a.src, 'installer'))
    sys.path.insert(0, os.path.join(a.src, 'qa'))
    import build_msvc as bm
    from wwe9build import static_imports
    b = bm.Build(SimpleNamespace(
        src=a.src, out=a.out, msvc=a.msvc, w2kddk=a.w2kddk, nasm=None, jwlink=None, watcom=None,
        keep_going=False, stream_lock_trace=False, avstream_flags=[], usb_bridge_trace=False,
        avstream_trace=False, nt4ddk=None))
    flags = b.ddk((['-DWWRNG_MERGE'] if a.merge else []) + (['-DWWRNG_E9'] if a.e9 else []) +
                  (['-DWWRNG_TAG="%s"' % a.tag, '-DWWRNG_FAILURES_LINE'] if a.tag else []))
    obj = b.cc('wwrng', os.path.join(HERE, 'wwrng.c'), flags)
    b.check_compiled()
    names = RANGE + (['RtlMergeRangeLists@16'] if a.merge else [])
    ddk_lib = os.path.join(b.w2k, 'libfre', 'i386')
    libs = [b.import_lib('wwrng-nt', 'ntoskrnl.exe', names, undecorate=True),
            os.path.join(ddk_lib, 'ntoskrnl.lib'), os.path.join(ddk_lib, 'hal.lib')]
    path = b.link((a.tag or 'WWRNG') + '.SYS', [obj], libs)
    with open(path, 'rb') as f:
        data = f.read()
    imports = sorted(static_imports(data))
    for module, name in imports:
        print('import %s!%s' % (module, name))
    want = set(('ntoskrnl.exe', n.split('@')[0]) for n in names)
    missing = want - set(imports)
    if missing:
        print('wwrngbuild: range names not imported by plain name: %s' % sorted(missing))
        return 1
    print('%s  %s' % (hashlib.sha256(data).hexdigest(), path))
    return 0


if __name__ == '__main__':
    sys.exit(main())
