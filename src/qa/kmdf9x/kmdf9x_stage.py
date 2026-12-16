"""Fills a stage folder for kmdf9x_rig.py and writes pay/SHA256.txt.

  python -I -B kmdf9x_stage.py --bundle W9XDIR --build SRC/build --client SYS --coinstaller DLL --out STAGE

--bundle supplies the guest rig and WWCMST.EXE. --build supplies WKW120, its
detectors, WKWDFX.EXE and HOSTCTL.EXE. --client supplies a KMDF test driver
for a root-enumerated device. --coinstaller supplies WdfCoInstaller01009.dll.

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
    ap.add_argument("--client", type=Path, required=True)
    ap.add_argument("--coinstaller", type=Path, required=True)
    ap.add_argument("--out", type=Path, required=True)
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
                      (a.client, "KMDFCLNT.SYS"), (a.coinstaller, "WdfCoInstaller01009.dll")):
        shutil.copy(src, pay / (name or src.name))
    if (b / "WINWDM.386").exists():
        shutil.copy(b / "WINWDM.386", pay / "WINWDM.386")
    (pay / "wkw120d").mkdir()
    for f in (b / "detect").glob("WKD*.SYS"):
        shutil.copy(f, pay / "wkw120d" / f.name)
    rows = []
    for f in sorted(pay.rglob("*")):
        if f.is_file() and f.name != "SHA256.txt" and not f.name.startswith("WKD"):
            rows.append("%s *%s" % (hashlib.sha256(f.read_bytes()).hexdigest(), f.relative_to(pay).as_posix()))
    (pay / "SHA256.txt").write_text("\n".join(rows) + "\n", encoding="ascii")
    print("%d hashed files (detectors not listed)" % len(rows))


if __name__ == "__main__":
    main()
