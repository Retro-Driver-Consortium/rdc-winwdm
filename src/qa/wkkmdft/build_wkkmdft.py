"""Build WKKMDF9.SYS (KMDF 1.9) and WKKMDF11.SYS (KMDF 1.11) from wkkmdft.c,
and their PnP forms WKKMDP9.SYS and WKKMDP11.SYS (-DWKK_PNP).
Build WKKUSR.EXE, the control-device client, with MSVC 6.0 and kernel32.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later

Both use the WDK 7.1 x86 compiler and linker; the 1.11 build takes the
WDK 8.1 headers and libraries only. WKKMDF11.SYS is also built for x64
(x64/WKKMDF11.SYS: XP x64 and Server 2003 x64, design record 0127) with the
WDK 7.1 amd64 compiler and linker, the WDK 8.1 1.11 headers and x64 libraries.
"""

import argparse
import hashlib
import os
import subprocess
import sys
from pathlib import Path

# The kits folder (MSVC600, WinDDK71, wdk81, wdk10): WK_KITS, or name each kit with its option.
KITS = Path(os.environ.get("WK_KITS", "kits"))


def run(cmd, env):
    r = subprocess.run(cmd, env=env, capture_output=True, text=True)
    sys.stdout.write(r.stdout + r.stderr)
    if r.returncode:
        raise SystemExit("failed: " + cmd[0])


def build(name, minor, includes, libs, wdk71, out, src, defs=()):
    bindir = wdk71 / "bin" / "x86" / "x86"
    env = dict(os.environ)
    env["PATH"] = str(bindir) + os.pathsep + str(wdk71 / "bin" / "x86") + \
        os.pathsep + env["PATH"]
    obj = out / (name + ".obj")
    cl = [str(bindir / "cl.exe"), "/nologo", "/c", "/Zp8", "/Gy", "/GF", "/Gz",
          "/Oxs", "/Zl", "/GR-", "/GS-", "/W3", "/D_X86_=1", "/Di386=1",
          "/DSTD_CALL", "/DWINVER=0x0501", "/D_WIN32_WINNT=0x0501",
          "/DNTDDI_VERSION=0x05010000", "/DNDEBUG", "/DWKK_KMDF_MINOR=%d" % minor] + ["/D" + d for d in defs] + ["/Fo" + str(obj)]
    cl += ["/I" + str(i) for i in includes] + [str(src)]
    run(cl, env)
    link = [str(bindir / "link.exe"), "/nologo", "/driver", "/subsystem:native",
            "/entry:FxDriverEntry@8", "/base:0x10000", "/align:32",
            "/nodefaultlib", "/release", 
            "/version:4.0", "/osversion:4.00", "/out:" + str(out / (name + ".SYS")),
            str(obj)]
    link += ["/libpath:" + str(p) for p in libs]
    link += ["wdfldr.lib", "wdfdriverentry.lib", "ntoskrnl.lib", "hal.lib",
             "BufferOverflowK.lib"]
    run(link, env)
    data = (out / (name + ".SYS")).read_bytes()
    print(name + ".SYS", len(data), hashlib.sha256(data).hexdigest())


def build64(name, includes, libs, wdk71, out, src):
    """The x64 build: the unwind tests of record 0127, section 6 (WKK_UNWIND in wkkmdft.c)."""
    bindir = wdk71 / "bin" / "x86" / "amd64"
    env = dict(os.environ)
    env["PATH"] = str(bindir) + os.pathsep + str(wdk71 / "bin" / "x86") +         os.pathsep + env["PATH"]
    out = out / "x64"
    out.mkdir(parents=True, exist_ok=True)
    obj = out / (name + ".obj")
    cl = [str(bindir / "cl.exe"), "/nologo", "/c", "/Zp8", "/Gy", "/GF",
          "/Oxs", "/Zl", "/GR-", "/GS-", "/W3", "/D_WIN64", "/D_AMD64_", "/DAMD64",
          "/DWINVER=0x0502", "/D_WIN32_WINNT=0x0502", "/DNTDDI_VERSION=0x05020000",
          "/DNDEBUG", "/DWKK_KMDF_MINOR=11", "/Fo" + str(obj)]
    cl += ["/I" + str(i) for i in includes] + [str(src)]
    run(cl, env)
    link = [str(bindir / "link.exe"), "/nologo", "/driver", "/subsystem:native",
            "/machine:x64", "/entry:FxDriverEntry", "/nodefaultlib", "/release",
            "/out:" + str(out / (name + ".SYS")), str(obj)]
    link += ["/libpath:" + str(p) for p in libs]
    link += ["wdfldr.lib", "wdfdriverentry.lib", "ntoskrnl.lib", "hal.lib",
             "BufferOverflowK.lib"]
    run(link, env)
    data = (out / (name + ".SYS")).read_bytes()
    print("x64/" + name + ".SYS", len(data), hashlib.sha256(data).hexdigest())


def build_client(msvc, src, out):
    vc = msvc / "VC98"
    env = dict(os.environ)
    env["PATH"] = str(vc / "BIN") + os.pathsep + str(msvc / "Common" / "MSDev98" / "Bin") + \
        os.pathsep + env["PATH"]
    obj = out / "wkkusr.obj"
    exe = out / "WKKUSR.EXE"
    run([str(vc / "BIN" / "CL.EXE"), "/nologo", "/c", "/W3", "/WX", "/Zl",
         "/O1", "/I" + str(vc / "INCLUDE"), "/Fo" + str(obj), str(src)], env)
    run([str(vc / "BIN" / "LINK.EXE"), "/nologo", "/nodefaultlib", "/entry:start",
         "/subsystem:console,3.10", "/libpath:" + str(vc / "LIB"),
         "/out:" + str(exe), str(obj), "kernel32.lib"], env)
    data = exe.read_bytes()
    print(exe.name, len(data), hashlib.sha256(data).hexdigest())


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", required=True)
    ap.add_argument("--msvc", default=str(KITS / "MSVC600"))
    ap.add_argument("--wdk71", default=str(KITS / "WinDDK71"))
    ap.add_argument("--sal", default=str(KITS / "wdk10/nupkg-sdkcpp/c/Include/10.0.28000.0/shared"),
                    help="folder holding SAL 2 sal.h and specstrings.h")
    ap.add_argument("--wdk81", default=str(KITS / "wdk81/kit/Windows Kits/8.1"))
    ap.add_argument("--e9-summary", action="store_true",
                    help="also write the PnP summary to debug port 0xE9")
    a = ap.parse_args()
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    w7 = Path(a.wdk71)
    w8 = Path(a.wdk81)
    src = Path(__file__).with_name("wkkmdft.c")
    k9 = ([w7 / "inc/wdf/kmdf/1.9", w7 / "inc/ddk", w7 / "inc/api",
           w7 / "inc/crt"],
          [w7 / "lib/wdf/kmdf/i386/1.9", w7 / "lib/wxp/i386"])
    k11 = ([w8 / "Include/wdf/kmdf/1.11", w8 / "Include/km",
            w8 / "Include/km/crt", w8 / "Include/shared", Path(a.sal)],
           [w8 / "Lib/wdf/kmdf/x86/1.11", w8 / "Lib/win7/km/x86"])
    pnp_defs = ("WKK_PNP", "WKK_E9_SUMMARY") if a.e9_summary else ("WKK_PNP",)
    for name, minor, kit, defs in (("WKKMDF9", 9, k9, ()),
                                   ("WKKMDF11", 11, k11, ()),
                                   ("WKKMDP9", 9, k9, pnp_defs),
                                   ("WKKMDP11", 11, k11, pnp_defs)):
        build(name, minor, kit[0], kit[1], w7, out, src, defs)
    k11x64 = (k11[0], [w8 / "Lib/wdf/kmdf/x64/1.11", w8 / "Lib/win7/km/x64"])
    build64("WKKMDF11", k11x64[0], k11x64[1], w7, out, src)
    build_client(Path(a.msvc), src.with_name("wkkusr.c"), out)


if __name__ == "__main__":
    main()
