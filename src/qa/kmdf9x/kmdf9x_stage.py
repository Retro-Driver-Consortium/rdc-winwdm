"""Fills a stage folder for kmdf9x_rig.py and writes pay/SHA256.txt.

  python -I -B kmdf9x_stage.py --bundle W9XDIR --build SRC/build --vendor DIR --out STAGE [--usbd98 DIR]

--bundle: lane wdm6-9x's w9x folder (run.py, rig/, pay/WWCMST.EXE). --build: a build tree holding WKW120.VXD,
W120/, detect/, N51/, WKWDFX.EXE, HOSTCTL.EXE. --vendor: the user's vendor package folder (ax88179_178a.sys and
WdfCoInstaller01009.dll; nothing of it is tracked). --usbd98: a folder with 98fe/USBD.SYS and 98se/USBD.SYS, each the
system's own file taken from its base's WIN98 cabinet folder (the 98 FE and 98 SE bases have no USB support installed;
the vendor miniport imports USBD.SYS; without it the 98 FE and 98 SE readings refuse the stage). The stage is fixed after this: only the rig reads it.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import hashlib
import shutil
from pathlib import Path


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--bundle", type=Path, required=True)
    ap.add_argument("--build", type=Path, required=True)
    ap.add_argument("--vendor", type=Path, required=True)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--usbd98", type=Path)
    a = ap.parse_args()
    here = Path(__file__).resolve().parent
    out = a.out
    pay = out / "pay"
    for sub in ("rig", "pay"):
        shutil.rmtree(out / sub, ignore_errors=True)
    out.mkdir(parents=True, exist_ok=True)
    shutil.copytree(a.bundle / "rig", out / "rig", ignore=shutil.ignore_patterns("__pycache__"))
    shutil.copy(a.bundle / "run.py", out / "run.py")
    for n in ("kmdf9x_rig.py", "kmdf9x_judge.py", "run-kmdf9x.ps1"):
        shutil.copy(here / n, out / n)
    pay.mkdir()
    b = a.build
    for src, name in ((b / "WKW120.VXD", None), (b / "W120" / "WKW120.SYS", None), (b / "W120" / "WKW1209.SYS", None),
                      (b / "WKWDFX.EXE", None), (b / "HOSTCTL.EXE", None), (a.bundle / "pay" / "WWCMST.EXE", None),
                      (a.vendor / "ax88179_178a.sys", None), (a.vendor / "WdfCoInstaller01009.dll", None)):
        shutil.copy(src, pay / (name or src.name))
    if (b / "WINWDM.386").exists():
        shutil.copy(b / "WINWDM.386", pay / "WINWDM.386")
    (pay / "wkw120d").mkdir()
    for f in (b / "detect").glob("WKD*.SYS"):
        shutil.copy(f, pay / "wkw120d" / f.name)
    (pay / "wkn51").mkdir()
    for n in ("WKN51.VXD", "WKN51L.SYS", "WKN51M.SYS", "WKN51R.SYS", "WKN50F.SYS"):
        shutil.copy(b / "N51" / n, pay / "wkn51" / n)
    (pay / "wkn51d").mkdir()
    for f in (b / "N51" / "detect").glob("WKD*.SYS"):
        shutil.copy(f, pay / "wkn51d" / f.name)
    if a.usbd98:
        for system in ("98fe", "98se"):
            (pay / "usbd98" / system).mkdir(parents=True)
            shutil.copy(a.usbd98 / system / "USBD.SYS", pay / "usbd98" / system / "USBD.SYS")
    rows = []
    for f in sorted(pay.rglob("*")):
        if f.is_file() and f.name != "SHA256.txt" and not f.name.startswith("WKD"):
            rows.append("%s *%s" % (hashlib.sha256(f.read_bytes()).hexdigest(), f.relative_to(pay).as_posix()))
    (pay / "SHA256.txt").write_text("\n".join(rows) + "\n", encoding="ascii")
    print("%d hashed files (detectors not listed)" % len(rows))


if __name__ == "__main__":
    main()
