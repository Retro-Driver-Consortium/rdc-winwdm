"""Build the KMDF conformance client twice and its guest tool.

  RDCKC9.SYS   against the KMDF 1.9 headers and stub libraries (WDK 7.1)
  RDCKC11.SYS  against the KMDF 1.11 headers and stub libraries (WDK 8.1),
               linked with WDK 7.1's linker
  KCONFD.EXE   the guest tool, MSVC 6.0, run in the guest (x86)

Copyright (c) 2026 Retro Driver Consortium.
Contributors: ages2001 and yeokm1.
SPDX-License-Identifier: GPL-2.0-or-later

  python build_kconf.py --out <folder> [--kits <folder>]

The kits folder (--kits or the environment variable KCONF_KITS) holds
MSVC600, WinDDK71, wdk81/kit/Windows Kits/8.1 and the SAL 2 headers of a
Windows 10 kit (wdk10/nupkg-sdkcpp/c/Include/10.0.28000.0/shared); each can
also be named on its own (--msvc, --wdk71, --wdk81, --sal). The kits are
Microsoft's and are only read and linked, never tracked. The
stub libraries (wdfdriverentry.lib, wdfldr.lib) are linked into the client
and are not copied anywhere else. Prints the source commit (and whether
this folder differs from it) and each output's size and SHA-256.
"""
import argparse
import hashlib
import os
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent


def run(cmd, env):
    r = subprocess.run(cmd, env=env, capture_output=True, text=True)
    sys.stdout.write(r.stdout + r.stderr)
    if r.returncode:
        raise SystemExit("failed: " + str(cmd[0]))


def build_sys(name, minor, includes, libs, wdk71, out, src, defs=(), entry="FxDriverEntry@8"):
    bindir = wdk71 / "bin" / "x86" / "x86"
    env = dict(os.environ)
    env["PATH"] = str(bindir) + os.pathsep + str(wdk71 / "bin" / "x86") + os.pathsep + env["PATH"]
    obj = out / (name + ".obj")
    cl = [str(bindir / "cl.exe"), "/nologo", "/c", "/Zp8", "/Gy", "/GF", "/Gz", "/Oxs", "/Zl", "/GR-", "/GS-",
          "/W3", "/D_X86_=1", "/Di386=1", "/DSTD_CALL", "/DWINVER=0x0501", "/D_WIN32_WINNT=0x0501",
          "/DNTDDI_VERSION=0x05010000", "/DNDEBUG", "/DKC_MINOR=%d" % minor, "/I" + str(HERE),
          "/Fo" + str(obj)]
    cl += ["/D" + d for d in defs] + ["/I" + str(i) for i in includes] + [str(src)]
    run(cl, env)
    link = [str(bindir / "link.exe"), "/nologo", "/driver", "/subsystem:native", "/entry:" + entry,
            "/base:0x10000", "/align:32", "/nodefaultlib", "/release", "/version:5.1", "/osversion:5.01",
            "/out:" + str(out / (name + ".SYS")), str(obj)]
    link += ["/libpath:" + str(p) for p in libs]
    link += ["wdfldr.lib", "wdfdriverentry.lib", "ntoskrnl.lib", "hal.lib", "BufferOverflowK.lib"]
    run(link, env)


def build_tool(msvc, src, out):
    vc = msvc / "VC98"
    env = dict(os.environ)
    env["PATH"] = str(vc / "BIN") + os.pathsep + str(msvc / "Common" / "MSDev98" / "Bin") + os.pathsep + env["PATH"]
    obj = out / "kconfd.obj"
    exe = out / "KCONFD.EXE"
    run([str(vc / "BIN" / "CL.EXE"), "/nologo", "/c", "/W3", "/O1", "/I" + str(vc / "INCLUDE"), "/I" + str(HERE),
         "/Fo" + str(obj), str(src)], env)
    run([str(vc / "BIN" / "LINK.EXE"), "/nologo", "/subsystem:console", "/libpath:" + str(vc / "LIB"),
         "/out:" + str(exe), str(obj), "kernel32.lib", "user32.lib", "advapi32.lib", "setupapi.lib"], env)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", required=True)
    ap.add_argument("--kits", default=os.environ.get("KCONF_KITS"), help="kits folder (or KCONF_KITS)")
    ap.add_argument("--msvc")
    ap.add_argument("--wdk71")
    ap.add_argument("--wdk81")
    ap.add_argument("--sal", help="folder holding SAL 2 sal.h and specstrings.h")
    a = ap.parse_args()
    for name, sub in (("msvc", "MSVC600"), ("wdk71", "WinDDK71"), ("wdk81", "wdk81/kit/Windows Kits/8.1"),
                      ("sal", "wdk10/nupkg-sdkcpp/c/Include/10.0.28000.0/shared")):
        if getattr(a, name) is None:
            if not a.kits:
                raise SystemExit("--kits (or KCONF_KITS) is needed, or --%s" % name)
            setattr(a, name, str(Path(a.kits) / sub))
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    w7, w8 = Path(a.wdk71), Path(a.wdk81)
    src = HERE / "kconf.c"
    k9 = ([w7 / "inc/wdf/kmdf/1.9", w7 / "inc/ddk", w7 / "inc/api", w7 / "inc/crt"],
          [w7 / "lib/wdf/kmdf/i386/1.9", w7 / "lib/wxp/i386"])
    k11 = ([w8 / "Include/wdf/kmdf/1.11", w8 / "Include/km", w8 / "Include/km/crt", w8 / "Include/shared", Path(a.sal)],
           [w8 / "Lib/wdf/kmdf/x86/1.11", w8 / "Lib/win7/km/x86"])
    for name, minor, kit in (("RDCKC9", 9, k9), ("RDCKC11", 11, k11)):
        build_sys(name, minor, kit[0], kit[1], w7, out, src)
    # the class-bind variants: an unregistered class in the stub's section, the entry point wrapping the stub's
    for name, minor, kit in (("RDCKB9", 9, k9), ("RDCKB11", 11, k11)):
        build_sys(name, minor, kit[0], kit[1], w7, out, src, ("KC_CLASSBIND",), "KcEntry@8")
    build_tool(Path(a.msvc), HERE / "kconfd.c", out)
    # the commit the images are built from, and whether this folder differs from it
    try:
        head = subprocess.run(["git", "-C", str(HERE), "rev-parse", "HEAD"], capture_output=True, text=True)
        dirty = subprocess.run(["git", "-C", str(HERE), "status", "--porcelain", "--", "."], capture_output=True,
                               text=True)
        if head.returncode or dirty.returncode or not head.stdout.strip():
            raise OSError("git failed")
        print("source commit %s %s" % (head.stdout.strip(), "modified" if dirty.stdout.strip() else "clean"))
    except OSError:
        print("source commit unknown")
    for n in ("RDCKC9.SYS", "RDCKC11.SYS", "RDCKB9.SYS", "RDCKB11.SYS", "KCONFD.EXE"):
        d = (out / n).read_bytes()
        print(n, len(d), hashlib.sha256(d).hexdigest())


if __name__ == "__main__":
    main()
