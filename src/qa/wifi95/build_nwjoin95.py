# Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
# SPDX-License-Identifier: GPL-2.0-or-later

"""Link the Win95 NWJOIN transport against an existing WINWDM WPA build."""
import argparse
import os
from pathlib import Path
import subprocess

ap = argparse.ArgumentParser(description=__doc__)
ap.add_argument("--src", type=Path, required=True, help="WINWDM src directory")
ap.add_argument("--build", type=Path, required=True, help="existing output of build_w32.py and the WPA library")
ap.add_argument("--watcom", type=Path, required=True)
ap.add_argument("--out", type=Path, required=True, help="scratch build/output directory")
a = ap.parse_args()
src, build, watcom, out = (p.resolve() for p in (a.src, a.build, a.watcom, a.out))
out.mkdir(parents=True, exist_ok=True)
tool = watcom / "binnt64"
env = dict(os.environ, PATH=str(tool) + os.pathsep + os.environ["PATH"], WATCOM=str(watcom), TEMP=str(out), TMP=str(out),
           INCLUDE=os.pathsep.join(str(watcom / p) for p in ("h/nt", "h")))
obj = out / "nwjoin95.obj"
source = Path(__file__).resolve().with_name("nwjoin.c")
subprocess.run([str(tool / "wcc386.exe"), "-zq", "-bt=nt", "-3r", "-zl", "-s", "-wx", "-we",
                "-dNWJOIN95", "-i=" + str(src / "wpa/prog"), "-i=" + str(src / "wpa/port"), "-fo=" + str(obj), str(source)],
               cwd=out, env=env, check=True)
objects = [build / "rt/con32.obj", obj, build / "wkwpahost.obj", build / "wkwpaui.obj"]
libraries = [build / "rt/wkrt32.lib", build / "wpa/libwkwpa.a", "advapi32", "user32"]
response = out / "nwjoin95.lnk"
response.write_text(
    "system nt\noption quiet,nodefaultlibs,dosseg,start=_cstart_\nruntime console=3.10\n"
    'name NWJOIN95.EXE\nfile ' + ",".join(str(p) for p in objects) + "\n"
    'library ' + ",".join(str(p) for p in libraries) + "\n",
    encoding="ascii")
subprocess.run([str(tool / "wlink.exe"), "@nwjoin95.lnk"], cwd=out, env=env, check=True)
