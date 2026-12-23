"""How WDMHOST.SYS resolves a hosted driver's imports on NT 3.1 to 4.0.

For each import list and each system, every name is resolved in the order of
src/host/hexport.c: the host's override table and its HAL configuration
calls first, on NT 3.1 to 3.51 its exact interlocked routines, its formatters and its IoInitializeIrp too.
On NT 3.1 and 3.50 the early contiguous
reserve wrappers precede the kernel's own routines for ntoskrnl.exe imports.
The free wrapper also precedes the kernel's on NT 3.51 and 4.0. Then the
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


def critical_region_overrides(system, own, kernel):
    """Return the pre-native NT 3.x bindings and the private query state."""
    apc_path = os.path.join(HOST, "hio120.c")
    apc_text = open(apc_path).read() if os.path.isfile(apc_path) else ""
    pe = struct.unpack_from("<I", kernel, 0x3c)[0]
    stamp = struct.unpack_from("<I", kernel, pe + 8)[0]
    checksum = struct.unpack_from("<I", kernel, pe + 24 + 64)[0]
    identified = apc_identity(apc_text, stamp, checksum) and "KeGetCurrentThread" in own
    region = {"KeEnterCriticalRegion", "KeLeaveCriticalRegion"}
    if region <= own:
        return {}, identified
    if system == "nt31" and identified and "KeLeaveCriticalRegion" in own:
        return {"KeEnterCriticalRegion": "exact"}, True
    if system != "nt40":
        return dict.fromkeys(region, "partial"), False
    return {}, False


def offset_identity(file, name, stamp, checksum):
    path = os.path.join(HOST, file)
    if not os.path.isfile(path):
        return False
    with open(path, encoding="ascii") as source:
        table = re.search(r"\b" + re.escape(name) + r"\[\] = \{(.*?)\n\s*\};", source.read(), re.S)
    return bool(table and any(
        (int(a, 16), int(b, 16)) == (stamp, checksum)
        for a, b in re.findall(r"\{\s*(0x[0-9a-f]+),\s*(0x[0-9a-f]+),", table[1], re.I)
    ))


def host_names(text):
    """Whether the host's sources hold this text (a tree may predate it)."""
    path = os.path.join(HOST, "hkernel2.c")
    return os.path.isfile(path) and text in open(path, encoding="ascii").read()


def audit_fallbacks(system, own, own_kernel, kernel):
    """Conditional imports after native lookup. Startup probes can still refuse an identity."""
    pe = struct.unpack_from("<I", kernel, 0x3c)[0]
    stamp = struct.unpack_from("<I", kernel, pe + 8)[0]
    image_size, _, checksum = struct.unpack_from("<III", kernel, pe + 24 + 56)
    audit = {
        "KeQueryPriorityThread": "host" if offset_identity("hwdm.c", "priorities", stamp, checksum) else None,
        "KeQueryRuntimeThread": "host" if offset_identity("hruntime.h", "known", stamp, checksum) else None,
        "KeQueryActiveProcessors": "host" if (
            "KeActiveProcessors" in own or offset_identity("hactive.h", "images", stamp, checksum)) else None,
        "RtlxAnsiStringToUnicodeSize": "system" if "RtlAnsiStringToUnicodeSize" in own_kernel else None,
        "RtlxUnicodeStringToAnsiSize": "system" if "RtlUnicodeStringToAnsiSize" in own_kernel else None,
    }
    # The kernel's own release for the current thread where only the fastcall
    # name is missing (NT 3.50; record 0096, "NT 3.50").
    if "ExReleaseResourceForThreadLite" in own_kernel and host_names("WhNativeReleaseResourceLite"):
        audit["ExReleaseResourceLite"] = "host"
    audit["RtlGetSaclSecurityDescriptor"] = "host"
    if os.path.isfile(os.path.join(HOST, "hsecurity.c")):
        audit["SeCaptureSecurityDescriptor"] = "host"
        audit["ZwSetSecurityObject"] = "host" if security_service_slot(kernel) is not None else None
    if system != "nt40" and os.path.isfile(os.path.join(HOST, "hsynctimer.h")):
        audit["KeInitializeTimerEx"] = "host"  # startup verifies the native dispatcher
    # Record 0090, sections 3.3 and 3.4: the held-lock pulse below NT 3.51,
    # and the marker flush where startup reads a processor count it can
    # serve (not a multiprocessor NT 3.1 or 3.50).
    if host_names("WhXpPulseEvent"):
        audit["KePulseEvent"] = "host" if system in ("nt31", "nt35") else None
    flush = os.path.join(HOST, "hwdm600.c")
    if os.path.isfile(flush) and "WhFlushQueuedDpcsRoutine" in open(flush, encoding="ascii").read():
        audit["KeFlushQueuedDpcs"] = "host"
    single = os.path.join(HOST, "hwdmwdf.c")
    if os.path.isfile(single) and "WhSingleTargetDpc" in open(single, encoding="ascii").read():
        # Conditional, as KeFlushQueuedDpcs is: startup gives it with one processor only.
        audit["KeSetTargetProcessorDpc"] = "host" if system in ("nt31", "nt35") else None
    if system == "nt31":
        audit["ExInterlockedExtendZone"] = "host" if "ExExtendZone" in own else None
        # NT 3.1's own Lite family is the host's (record 0096).
        for name in (host_table("WhNt31ResourceExports") if host_names("WhNt31ResourceExports[]") else ()):
            audit[name] = "host"
    if system == "nt40":
        suite_path = os.path.join(HOST, "hsuite.h")
        suite_text = open(suite_path).read() if os.path.isfile(suite_path) else ""
        images = re.findall(
            r"stamp == (0x[0-9a-f]+) && checksum == (0x[0-9a-f]+) && imageSize == (0x[0-9a-f]+)",
            suite_text)
        known = any(tuple(int(field, 16) for field in image) == (stamp, checksum, image_size)
                    for image in images)
        available = ("MmHighestUserAddress" not in own or "MmMapLockedPagesSpecifyCache" in own or known)
        audit["ExVerifySuite"] = "host" if available else None
    return audit


def security_service_slot(kernel):
    """File-image equivalent of the host's relocated service-table check."""
    try:
        pe, = struct.unpack_from("<I", kernel, 0x3c)
        sections, = struct.unpack_from("<H", kernel, pe + 6)
        optional, = struct.unpack_from("<H", kernel, pe + 20)
        start = pe + 24
        image_base, = struct.unpack_from("<I", kernel, start + 28)
        export, export_size = struct.unpack_from("<II", kernel, start + 96)
        headers = start + optional
        spans = {}
        for i in range(sections):
            at = headers + i * 40
            size, rva, raw_size, raw = struct.unpack_from("<IIII", kernel, at + 8)
            name = kernel[at:at + 8].rstrip(b"\0")
            spans[name] = rva, min(size or raw_size, raw_size), raw

        def offset(rva, size):
            for base, extent, raw in spans.values():
                if base <= rva and rva + size <= base + extent:
                    return raw + rva - base
            raise ValueError("unmapped RVA")

        exp = offset(export, 40)
        functions, count, fn_rva, name_rva, ordinal_rva = struct.unpack_from("<IIIII", kernel, exp + 20)
        fn = offset(fn_rva, functions * 4)
        names = offset(name_rva, count * 4)
        ords = offset(ordinal_rva, count * 2)
        exports = {}
        for i in range(count):
            name, = struct.unpack_from("<I", kernel, names + i * 4)
            ord_, = struct.unpack_from("<H", kernel, ords + i * 2)
            if ord_ >= functions:
                return None
            at = offset(name, 1)
            address, = struct.unpack_from("<I", kernel, fn + ord_ * 4)
            if address and not export <= address < export + export_size:
                exports[kernel[at:kernel.index(b"\0", at)]] = address

        indices, addresses = [], []
        for name, args in ((b"Close", 4), (b"CreateFile", 44), (b"ReadFile", 36), (b"WriteFile", 36)):
            at = offset(exports[b"Zw" + name], 14)
            slot, = struct.unpack_from("<I", kernel, at + 1)
            if kernel[at] != 0xb8 or kernel[at + 5:at + 14] != b"\x8d\x54\x24\x04\xcd\x2e\xc2" + bytes((args, 0)):
                return None
            indices.append(slot)
            addresses.append(image_base + exports[b"Nt" + name])
        if indices != sorted(set(indices)) or indices[-1] >= 0x1000:
            return None
        target = image_base + exports[b"NtSetSecurityObject"]
        _, size, raw = spans[b".data"]
        values = struct.unpack_from("<%dI" % (size // 4), kernel, raw)
        tables = [base for base in range(len(values) - indices[-1])
                  if all(values[base + slot] == addr for slot, addr in zip(indices, addresses))]
        if len(tables) != 1:
            return None
        base = tables[0]
        hits = [slot for slot in range(indices[2] + 1, indices[3]) if values[base + slot] == target]
        return hits[0] if len(hits) == 1 else None
    except (KeyError, ValueError, struct.error):
        return None


def read_list(path):
    names = []
    for line in open(path):
        line = line.split("#", 1)[0].strip()
        if line:
            names.append(line.split()[0])
    return names


def resolve(exports, names, approximate=0):
    """{system: {name: "host", "system" or None}} for names given as "module!name"."""
    first = (host_table("WhKernelOverride") | host_table("halBusData") | host_table("WhIo120Override") |
             host_table("WhRegistryOverride") | host_table("WhMdlOverride") | host_table("WkSdExports") |
             host_table("WhPsCreateOverride"))  # before the kernel's below NT 5, so on all four
    fsd = host_table("WhFsdOverride")
    contiguous = host_table("WhEarlyContiguousOverride")
    exact = host_table("WhExactInterlocked")     # before the kernel's on NT 3.1 to 3.51
    exact |= host_table("WhNt3Formats")          # the same
    exact |= host_table("WhNt3IrpOverride")      # the same
    exact |= host_table("WhNt3PowerOverride")    # record 0185, section 1.3
    # An image that imports _except_handler3 is given the host's whole set of
    # the compiler's handlers, in place of the kernel's (hload.c; design record
    # 0007, section 4a); any other image resolves those names as any other.
    seh = host_table("WhSehSet")
    seh3 = "ntoskrnl.exe!_except_handler3" in [full.lower() for full in names]
    fallback = set()
    for name in ("WhKernelFallback", "WhKernelFallback2", "WhKernelFallback3", "WhKernelFallback4", "WhKernelFallback5",
                 "WhFileFallback", "WkSvcExports", "WkRtlExports", "WkExtExports", "WkRangeExports", "WhHalFallback"):
        fallback |= host_table(name)
    # The static profiles assume a processor with CMPXCHG8B. The running
    # host also qualifies the family against the detected CPU and topology.
    slist = set()
    resolver_path = os.path.join(HOST, "hexport.c")
    if os.path.isfile(resolver_path):
        with open(resolver_path, encoding="ascii") as resolver:
            if "WhXpSListLookup(name, FALSE, &p)" in resolver.read():
                slist = host_table("slistFamily")
    wdf = host_table("WhKernelFallbackWdf")
    security = host_table("WhSecurityFallback")
    result = {}
    for system in SYSTEMS:
        folder = os.path.join(exports, system)
        own_kernel = pe_exports(os.path.join(folder, "NTOSKRNL.EXE"))
        own = own_kernel | pe_exports(os.path.join(folder, "HAL.DLL"))
        kernel = open(os.path.join(folder, "NTOSKRNL.EXE"), "rb").read()
        audit = audit_fallbacks(system, own, own_kernel, kernel)
        region_overrides, apc = critical_region_overrides(system, own, kernel)
        where = result[system] = {}
        for full in names:
            module, _, name = full.rpartition("!")
            if module.lower() in ("ntoskrnl.exe", "hal.dll") and name in region_overrides:
                where[full] = "host"
            elif seh3 and name in seh and full.lower().startswith("ntoskrnl.exe!"):
                where[full] = "host"
            elif name == "KeAreApcsDisabled" and apc:
                where[full] = "host"
            elif name in fsd and full.lower().startswith("ntoskrnl.exe!"):
                where[full] = "host"
            elif name in first or (system != "nt40" and name in exact):
                where[full] = "host"
            elif (name in contiguous and full.lower().startswith("ntoskrnl.exe!") and
                  (system in ("nt31", "nt35") or name == "MmFreeContiguousMemory")):
                where[full] = "host"
            elif full.lower().startswith("ntoskrnl.exe!") and name == "KeSetSystemAffinityThread" and "KeRevertToUserAffinityThread" not in own:
                where[full] = "host"
            elif (system != "nt40" and "KeInitializeTimerEx" not in own and
                  name in {"KeCancelTimer", "KeSetTimer"} and module.lower() == "ntoskrnl.exe" and
                  os.path.isfile(os.path.join(HOST, "hsynctimer.h"))):
                where[full] = "host"
            elif name in own:
                where[full] = "system"
            elif module.lower() in ("ntoskrnl.exe", "hal.dll") and name in slist:
                where[full] = "host"
            elif full.lower().startswith("ntoskrnl.exe!") and name in audit:
                where[full] = audit[name]
            elif module.lower() == "ntoskrnl.exe" and name in ("RtlGetVersion", "RtlVerifyVersionInfo"):
                where[full] = "host" if approximate else None
            elif module.lower() == "ntoskrnl.exe" and name == "VerSetConditionMask":
                where[full] = "host"
            elif name in wdf and module.lower() == "ntoskrnl.exe" and (
                    name != "KeRevertToUserAffinityThread" or approximate == 2):
                where[full] = "host"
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
    parser.add_argument("--approximate", type=int, choices=(0, 1, 2), default=0)
    parser.add_argument("lists", nargs="+")
    args = parser.parse_args()
    failed = False
    for path in args.lists:
        names = read_list(path)
        where = resolve(args.exports, names, approximate=args.approximate)
        for system in SYSTEMS:
            hosted = sum(1 for full in names if where[system][full] == "host")
            missing = [full for full in names if where[system][full] is None]
            print("%-28s %-6s %3d imports, %2d from the host, missing: %s"
                  % (os.path.basename(path), system, len(names), hosted, " ".join(missing) or "none"))
            failed = failed or bool(missing)
    return 1 if failed else 0

if __name__ == "__main__":
    sys.exit(main())
