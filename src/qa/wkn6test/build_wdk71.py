# Copyright (c) 2026 Retro Driver Consortium.
# SPDX-License-Identifier: GPL-2.0-or-later

import argparse
import hashlib
import os
from pathlib import Path
import struct
import subprocess
import sys

HERE = Path(__file__).resolve().parent
sys.dont_write_bytecode = True
sys.path.insert(0, str(HERE.parents[1] / "installer"))
sys.path.insert(0, str(HERE.parent))
from check_nt_imports import PE32, imports
from pe_checksum import checksum


def main():
    parser = argparse.ArgumentParser(description="Build the x86 NDIS 6.20 test miniport.")
    parser.add_argument("--kit", type=Path, default=os.environ.get("KITS_WDK71"))
    args = parser.parse_args()
    if args.kit is None:
        parser.error("provide --kit or set KITS_WDK71")
    kit = args.kit.resolve(strict=True)
    bin_dir = kit / "bin" / "x86" / "x86"
    lib_dir = kit / "lib" / "win7" / "i386"
    out = HERE.parents[1] / "build" / "wkn6test"
    out.mkdir(parents=True, exist_ok=True)
    image = out / "WKN6TEST.SYS"
    sources = ("wkn6test", "wkn6tpure")
    env = os.environ.copy()
    for key in ("CL", "_CL_", "LINK", "_LINK_", "INCLUDE", "LIB"):
        env.pop(key, None)

    def run(program, *flags):
        subprocess.run([str(bin_dir / (program + ".exe")), *flags],
                       cwd=out, env=env, check=True)

    for name in sources:
        run("cl", "/nologo", "/c", "/TC", "/W3", "/WX", "/O2", "/Ob1", "/GS-", "/Zl",
            "/Gz", "/D_X86_=1", "/Di386=1", "/DWINVER=0x0601",
            "/D_WIN32_WINNT=0x0601", "/DNTDDI_VERSION=0x06010000",
            "/DNDIS_MINIPORT_DRIVER=1", "/DNDIS620_MINIPORT=1", "/DNDIS_WDM=1",
            *("/I" + str(kit / "inc" / folder) for folder in ("ddk", "api", "crt")),
            "/Fo" + name + ".obj", str(HERE / (name + ".c")))
    run("link", "/nologo", "/WX", "/driver", "/subsystem:native",
        "/filealign:4096", "/machine:x86", "/entry:DriverEntry@8", "/nodefaultlib",
        "/incremental:no", "/opt:ref", "/out:" + image.name,
        *(name + ".obj" for name in sources),
        *(str(lib_dir / (name + ".lib")) for name in ("ndis", "ntoskrnl", "hal", "usbd")))
    # This linker rejects subsystem 3.10. Match the repository's driver headers.
    pe = PE32(image)
    data = bytearray(pe.data)
    struct.pack_into("<HH", data, pe.opt + 40, 3, 10)
    struct.pack_into("<HH", data, pe.opt + 48, 3, 10)
    struct.pack_into("<I", data, pe.opt + 64, checksum(bytes(data), pe.opt + 64))
    image.write_bytes(data)
    names = imports(image)
    declared = (HERE.parents[1] / "ndis" / "wkndis6.def").read_text(encoding="ascii")
    ndis = {line.split("=", 1)[0].strip().split("@", 1)[0] for line in declared.splitlines() if line.startswith("    ")}
    if names.keys() - {"ndis.sys", "ntoskrnl.exe", "hal.dll"} or names.get("ndis.sys", set()) - ndis:
        raise SystemExit(f"Unexpected imports: {names}")
    print(f"{image.name} SHA-256 {hashlib.sha256(image.read_bytes()).hexdigest()}")
    for dll, symbols in sorted(names.items()):
        print(dll)
        for symbol in sorted(symbols):
            print(f"  {symbol}")


if __name__ == "__main__":
    main()
