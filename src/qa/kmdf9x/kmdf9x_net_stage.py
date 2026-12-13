"""Fills a stage folder for kmdf9x_net_rig.py and writes SHA256.txt.

  python -I -B kmdf9x_net_stage.py --ndisrig DIR --build SRC/build --vendor DIR --emu DIR --e0cm EXE --out STAGE

--ndisrig: lane ndis98fe's rig folder (wkn51n_rig.py, tests/guests, the shared bundle). --build: a build tree with
WKW120.VXD, W120/, detect/, N51/, WKWDFX.EXE. --vendor: the user's vendor package folder (ax88179_178a.sys and
WdfCoInstaller01009.dll; never tracked). --emu: a folder with emu/ (usb-wdm-free's emulators, unchanged) and the
rig's emuwrap.py and k2kemu.py (src/qa/kmdf9x, src/qa/kmdf2k).

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import hashlib
import shutil
from pathlib import Path


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--ndisrig', type=Path, required=True)
    ap.add_argument('--build', type=Path, required=True)
    ap.add_argument('--vendor', type=Path, required=True)
    ap.add_argument('--emu', type=Path, required=True)
    ap.add_argument('--e0cm', type=Path, required=True)
    ap.add_argument('--out', type=Path, required=True)
    a = ap.parse_args()
    here = Path(__file__).resolve().parent
    out = a.out
    for sub in ('pay', 'kit', 'w120', 'e0cm', 'emu', 'emurig', 'tests', 'guest', 'guest-ndis'):
        shutil.rmtree(out / sub, ignore_errors=True)
    out.mkdir(parents=True, exist_ok=True)
    ign = shutil.ignore_patterns('__pycache__')
    shutil.copytree(a.ndisrig / 'tests', out / 'tests', ignore=ign)
    shutil.copy(a.ndisrig / 'wkn51n_rig.py', out / 'wkn51n_rig.py')
    shutil.copytree(a.ndisrig / 'guest', out / 'guest-ndis')
    for n in ('kmdf9x_net_rig.py', 'run-kmdf9x-net.ps1'):
        shutil.copy(here / n, out / n)
    shutil.copytree(here / 'guest', out / 'guest')
    (out / 'emurig').mkdir()
    shutil.copy(here / 'emuwrap.py', out / 'emurig' / 'emuwrap.py')
    shutil.copy(here.parent / 'kmdf2k' / 'k2kemu.py', out / 'emurig' / 'k2kemu.py')
    shutil.copytree(a.emu / 'emu', out / 'emu', ignore=ign)
    (out / 'e0cm').mkdir()
    shutil.copy(a.e0cm, out / 'e0cm' / 'E0CM.EXE')
    (out / 'pay').mkdir()
    b = a.build
    shutil.copy(b / 'WKWDFX.EXE', out / 'pay' / 'WKWDFX.EXE')
    for n in ('ax88179_178a.sys', 'WdfCoInstaller01009.dll'):
        shutil.copy(a.vendor / n, out / 'pay' / n)
    (out / 'kit').mkdir()
    for n in ('WKN51.VXD', 'WKN51L.SYS', 'WKN51M.SYS', 'WKN51R.SYS', 'WKN50F.SYS'):
        shutil.copy(b / 'N51' / n, out / 'kit' / n)
    for f in (b / 'N51' / 'detect').glob('WKD*.SYS'):
        shutil.copy(f, out / 'kit' / f.name)
    (out / 'w120').mkdir()
    shutil.copy(b / 'WKW120.VXD', out / 'w120' / 'WKW120.VXD')
    for n in ('WKW120.SYS', 'WKW1209.SYS'):
        shutil.copy(b / 'W120' / n, out / 'w120' / n)
    for f in (b / 'detect').glob('WKD*.SYS'):
        shutil.copy(f, out / 'w120' / f.name)
    rows = []
    for sub in ('pay', 'kit', 'w120', 'e0cm'):
        for f in sorted((out / sub).rglob('*')):
            if f.is_file() and not f.name.startswith('WKD'):
                rows.append('%s *%s/%s' % (hashlib.sha256(f.read_bytes()).hexdigest(), sub, f.name))
    (out / 'SHA256.txt').write_text('\n'.join(rows) + '\n', encoding='ascii')
    print('%d hashed files (detectors not listed)' % len(rows))


if __name__ == '__main__':
    main()
