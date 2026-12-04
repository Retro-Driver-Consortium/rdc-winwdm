"""How WDMHOST.SYS resolves a hosted driver's imports on NT 3.1 to 4.0.

For each import list and each system, every name is resolved in the order of
src/host/hexport.c: the host's override table and its HAL configuration
calls first, on NT 3.1 to 3.51 its exact interlocked routines, its formatters and its IoInitializeIrp too and on
NT 3.1 its critical region routines. On NT 3.1 and 3.50 the early contiguous
reserve wrappers precede the kernel's own routines for ntoskrnl.exe imports. Then the
running kernel's and HAL's own exports, then the host's fallback tables; a name none of them has would make the host refuse the
image. The host's tables are read from src/host/*.c; the systems' exports
from each system's own NTOSKRNL.EXE and HAL.DLL, which are not in this
repository (supply them).

    python3 -I src/qa/host_resolve.py --exports DIR LIST...

DIR holds one folder per system (nt31, nt35, nt351, nt40), each with that
system's NTOSKRNL.EXE and HAL.DLL as installed. A LIST is a text file with one
import per line, "module!name" first on the line ("#" starts a comment), the
form of rdc-usb-windows' scripts/imports/*.allow. Prints, for each list and
system, how many names the host supplies and which are missing; exit 1 when
any is missing.

Written for design record 0003. Python 3.5 or later, standard library only.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""

import argparse
import os
import re
import struct
import sys

SYSTEMS = ("nt31", "nt35", "nt351", "nt40")
HOST = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "host")
KERNEL = os.path.join(HOST, "..", "kernel")


def pe_exports(path):
    """The names a PE image exports."""
    data = open(path, "rb").read()
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    count, optional = struct.unpack_from("<H", data, pe + 6)[0], struct.unpack_from("<H", data, pe + 20)[0]
    table = pe + 24 + optional
    sections = [struct.unpack_from("<IIII", data, table + 40 * i + 8) for i in range(count)]

    def offset(rva):
        for size, address, raw_size, raw in sections:
            if address <= rva < address + max(size, raw_size):
                return raw + rva - address
        raise ValueError("%s: RVA %#x outside the sections" % (path, rva))

    directory = offset(struct.unpack_from("<I", data, pe + 24 + 96)[0])
    names, name_table = struct.unpack_from("<I", data, directory + 24)[0], struct.unpack_from("<I", data, directory + 32)[0]
    result = set()
    for i in range(names):
        at = offset(struct.unpack_from("<I", data, offset(name_table) + 4 * i)[0])
        result.add(data[at:data.index(b"\0", at)].decode("ascii"))
    return result


def host_table(name):
    """The names of one of the host's export tables, read from its source."""
    for folder in (HOST, KERNEL):
        for file in sorted(os.listdir(folder)):
            if not file.endswith(".c"):
                continue
            text = open(os.path.join(folder, file)).read()
            match = re.search(r"(?:WH_EXPORT|WK_RTL_EXPORT) %s\[\] = \{(.*?)\{ (?:NULL, NULL|0, 0) \}" % re.escape(name),
                              text, re.S)
            if match:
                return set(re.findall(r'"([A-Za-z_0-9]+)"', match.group(1)))
    raise SystemExit("host table %s not found under %s" % (name, HOST))


def apc_identity(text, stamp, checksum):
    """The conditional query's identified kernels; the startup probe may
    still refuse one. No offset is inferred from the release number."""
    table = re.search(r"apcIds\[\] = \{(.*?)\n\};", text, re.S)
    if not table:
        return False
    entries = re.findall(r"\{\s*(0x[0-9a-f]+),\s*(0x[0-9a-f]+),\s*(0x[0-9a-f]+),\s*([14])\s*\}", table.group(1), re.I)
    return any(int(a, 16) == stamp and int(b, 16) == checksum for a, b, _, _ in entries)


def read_list(path):
    names = []
    for line in open(path):
        line = line.split("#", 1)[0].strip()
        if line:
            names.append(line.split()[0])
    return names


def resolve(exports, names):
    """{system: {name: "host", "system" or None}} for names given as "module!name"."""
    first = (host_table("WhKernelOverride") | host_table("halBusData") | host_table("WhIo120Override") |
             host_table("WhRegistryOverride") | host_table("WhMdlOverride") | host_table("WkSdExports") |
             host_table("WhPsCreateOverride"))  # before the kernel's below NT 5, so on all four
    fsd = host_table("WhFsdOverride")
    contiguous = host_table("WhEarlyContiguousOverride")
    exact = host_table("WhExactInterlocked")     # before the kernel's on NT 3.1 to 3.51
    exact |= host_table("WhNt3Formats")          # the same
    exact |= host_table("WhNt3IrpOverride")      # the same
    nt31 = host_table("WhNt31Override")          # before the kernel's on NT 3.1
    # An image that imports _except_handler3 is given the host's whole set of
    # the compiler's handlers, in place of the kernel's (hload.c; design record
    # 0007, section 4a); any other image resolves those names as any other.
    seh = host_table("WhSehSet")
    seh3 = "ntoskrnl.exe!_except_handler3" in [full.lower() for full in names]
    fallback = set()
    for name in ("WhKernelFallback", "WhKernelFallback2", "WhKernelFallback3", "WhKernelFallback4", "WhKernelFallback5",
                 "WhFileFallback", "WkSvcExports", "WkRtlExports", "WkExtExports", "WhHalFallback"):
        fallback |= host_table(name)
    security = host_table("WhSecurityFallback")
    apc_path = os.path.join(HOST, "hio120.c")
    apc_text = open(apc_path).read() if os.path.isfile(apc_path) else ""
    result = {}
    for system in SYSTEMS:
        folder = os.path.join(exports, system)
        own = pe_exports(os.path.join(folder, "NTOSKRNL.EXE")) | pe_exports(os.path.join(folder, "HAL.DLL"))
        kernel = open(os.path.join(folder, "NTOSKRNL.EXE"), "rb").read()
        pe = struct.unpack_from("<I", kernel, 0x3c)[0]
        stamp = struct.unpack_from("<I", kernel, pe + 8)[0]
        checksum = struct.unpack_from("<I", kernel, pe + 24 + 64)[0]
        apc = apc_identity(apc_text, stamp, checksum) and {"KeEnterCriticalRegion", "KeLeaveCriticalRegion"} <= own
        where = result[system] = {}
        for full in names:
            name = full.split("!", 1)[-1]
            if seh3 and name in seh and full.lower().startswith("ntoskrnl.exe!"):
                where[full] = "host"
            elif name == "KeAreApcsDisabled" and apc:
                where[full] = "host"
            elif name in fsd and full.lower().startswith("ntoskrnl.exe!"):
                where[full] = "host"
            elif name in first or (system != "nt40" and name in exact) or (system == "nt31" and name in nt31):
                where[full] = "host"
            elif system in ("nt31", "nt35") and name in contiguous and full.lower().startswith("ntoskrnl.exe!"):
                where[full] = "host"
            elif name in own:
                where[full] = "system"
            elif name in security and {"ObOpenObjectByPointer", "ZwQuerySecurityObject"} <= own:
                where[full] = "host"
            elif name in fallback:
                where[full] = "host"
            else:
                where[full] = None
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--exports", required=True, help="folder with nt31, nt35, nt351 and nt40")
    parser.add_argument("lists", nargs="+")
    args = parser.parse_args()
    failed = False
    for path in args.lists:
        names = read_list(path)
        where = resolve(args.exports, names)
        for system in SYSTEMS:
            hosted = sum(1 for full in names if where[system][full] == "host")
            missing = [full for full in names if where[system][full] is None]
            print("%-28s %-6s %3d imports, %2d from the host, missing: %s"
                  % (os.path.basename(path), system, len(names), hosted, " ".join(missing) or "none"))
            failed = failed or bool(missing)
    return 1 if failed else 0

if __name__ == "__main__":
    sys.exit(main())
