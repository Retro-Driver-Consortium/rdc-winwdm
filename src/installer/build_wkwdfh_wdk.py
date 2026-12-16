#!/usr/bin/env python3
"""Build the amd64 own KMDF owner and NT boot publisher (record 0101).

The default output is src/build/kmdf/amd64 for both images. WKWDFH.SYS
carries the same build sequence bounds as the package manifest. Both
drivers expose their kernel interface through DriverEntry and I/O, so
neither has a PE export table.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import os
from pathlib import Path
import subprocess
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
from build_wdfldr_wdk import SRC, TARGETS, run
from pe_normalise import normalise_file

OWNER = ("kmdf/wkwdfh.c", "kernel/pebind.c", "kernel/wkcarrier.c", "w120/wkwdfmod.c",
         "kernel/wdm600.c", "w120/wk600nt.c", "kernel/wdmcpu.c",
         "kernel/wdxpversion.c", "kernel/csq.c", "rt/rtsha256.c", "kernel/memory.c")


def build(wdk, out, logs, lo, hi):
    target = TARGETS["amd64"]
    out = out / "amd64"
    out.mkdir(parents=True, exist_ok=True)
    logs.mkdir(parents=True, exist_ok=True)
    tools = wdk / "bin/x86" / target["tool"]
    system = Path(os.environ["SystemRoot"])
    env = {"PATH": os.pathsep.join(map(str, (tools, tools.parent, system / "system32"))),
           "SystemRoot": str(system), "TEMP": str(logs), "TMP": str(logs), "INCLUDE": "", "LIB": ""}
    cl, link = tools / "cl.exe", tools / "link.exe"
    libdir = wdk.joinpath("lib", *target["libdir"])
    flags = ["/nologo", "/c", "/Zl", "/W3", "/WX", "/Gm-", "/Gy", "/GS-", "/Zp8", "/Oxs",
             "/D_WIN32_WINNT=0x0502", "/DNTDDI_VERSION=0x05020100", "/DWINVER=0x0502"]
    flags += ["/D" + item for item in target["defs"]]
    flags += ["/Iinclude", "/Ikernel"] + ["/I" + str(wdk / "inc" / item)
                                         for item in ("ddk", "api", "crt")]

    def compile_source(source, stem, extra=()):
        obj = logs / (stem + ".obj")
        run([cl, *flags, *extra, "/Fo" + str(obj), source], env, logs / (stem + ".log"), SRC)
        return obj

    # The kit import library omits IoCreateDriver. The three target catalogs
    # agree on the undecorated name (record 0101, section 9).
    definition = logs / "owner-imports.def"
    definition.write_bytes(b"LIBRARY ntoskrnl.exe\r\nEXPORTS\r\n    IoCreateDriver\r\n")
    imports = logs / "owner-imports.lib"
    run([link, "/lib", "/nologo", "/machine:x64", "/def:" + str(definition),
         "/out:" + str(imports)], env, logs / "owner-imports.log", logs)
    group_flags = ("/DWK_PE64", "/DWK_WDF_SERVES_MIN=%dUL" % lo, "/DWK_WDF_SERVES_MAX=%dUL" % hi)
    owner = []
    for source in OWNER:
        extra = group_flags
        if source == "kernel/memory.c":
            extra += ("/DWK_LOCAL_MEMSET", "/Oi-")
        if source == "kernel/csq.c":
            extra += ("/FIntddk.h",)
        owner.append(compile_source(source, Path(source).stem, extra))
    owner.append(compile_source("kmdf/wkwdfboot.c", "owner-capture"))
    asm = logs / "wk600nt64.obj"
    run([tools / "ml64.exe", "/nologo", "/c", "/Fo" + str(asm), "w120/wk600nt64.asm"],
        env, logs / "wk600nt64.log", SRC)
    owner.extend((asm, imports))
    # Compile the native stub client too, to keep the shared kernel ABI
    # covered by the WDK without turning on the own route in existing stubs.
    compile_source("kmdf/wkwdfclient.c", "wkwdfclient")
    publisher = [compile_source("kmdf/wkwdfbootsys.c", "wkwdfbootsys")]
    publisher.append(compile_source("kmdf/wkwdfboot.c", "boot-capture", ("/DWK_WDF_PUBLISH_BOOT",)))

    for name, objects in (("WKWDFH", owner), ("WKWDFB", publisher)):
        image = out / (name + ".SYS")
        run([link, "/nologo", "/driver", "/subsystem:native,5.02", "/entry:DriverEntry",
             "/machine:x64", "/base:0x10000", "/fixed:no", "/nodefaultlib", "/release",
             "/Brepro", "/debug:none", "/PDBPATH:NONE", "/out:" + str(image),
             *objects, libdir / "ntoskrnl.lib", libdir / "hal.lib"],
            env, logs / (name + "-link.log"), logs)
        normalise_file(image)
        audit = subprocess.run([sys.executable, "-IB", str(Path(SRC) / "qa/wkwdf_owner_image_test.py"),
                                str(image), str(lo), str(hi)], stdout=subprocess.PIPE,
                               stderr=subprocess.STDOUT, creationflags=subprocess.CREATE_NO_WINDOW)
        (logs / (name + "-audit.log")).write_bytes(audit.stdout)
        print(audit.stdout.decode("ascii", "replace"), end="")
        audit.check_returncode()
        print("build_wkwdfh_wdk: wrote %s" % image)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--wdk", type=Path, default=os.environ.get("WK_WDK71"))
    parser.add_argument("--out", type=Path, default=Path(SRC) / "build/kmdf")
    parser.add_argument("--logs", type=Path)
    parser.add_argument("--wdf-serves-min", type=int, default=1)
    parser.add_argument("--wdf-serves-max", type=int, default=2)
    args = parser.parse_args()
    if not args.wdk or not (args.wdk / "bin/x86/amd64/cl.exe").is_file():
        parser.error("set --wdk or WK_WDK71 to the WDK 7.1 root")
    if not 0 < args.wdf_serves_min <= args.wdf_serves_max <= 0xffffffff:
        parser.error("owner serves bounds must be ordered positive DWORDs")
    out = args.out.resolve()
    build(args.wdk.resolve(), out, args.logs.resolve() if args.logs else out / "obj-wkwdfh",
          args.wdf_serves_min, args.wdf_serves_max)


if __name__ == "__main__":
    main()
