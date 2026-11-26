"""Generate the WDM 1.20 stub's import tables; run by the lane, not the build.

Usage: python3 -I -B src/installer/mkw120stub.py USBD.EXP USBD.LIB
Catalogs: the 2000 RTM usbd.exp, on wt/ndis51 as
scripts/imports/systems/w2k-rtm/usbd.exp.
Decorated symbols: Windows 2000 DDK libfre/i386/usbd.lib, read with
qa/wdm_level_surface.py's ar_members. No library bytes are emitted.

The stub binds an adopted driver's imports in the order of design record
0039, section 3.4: the override table (IoIsWdmVersionAvailable,
MmGetSystemRoutineAddress and the groups of design record 0041, section 4.4,
all WKW120.SYS exports), the system's names through
MmGetSystemRoutineAddress, the supplement's names whose State 2000 in
docs/testing/wdm-120-surface/native.csv is exact or partial, and, in the
usbd build, usbd.sys. The override and supplement names are WKW120.SYS
exports, imported undecorated from its import library; the usbd names are
imported decorated from the 2000 RTM catalog, as the NDIS 5.1 stub does.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import importlib.util
from pathlib import Path
import re
import struct
import sys

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("surface", str(ROOT / "src/qa/wdm_level_surface.py"))
surface = importlib.util.module_from_spec(spec)
spec.loader.exec_module(surface)

NATIVE = ROOT / "docs/testing/wdm-120-surface/native.csv"
USBD_EXP = ROOT / "scripts/imports/systems/w2k-rtm/usbd.exp"
OUT = ROOT / "src/w120/wkw120stubsys.c"

# The stub's override table (design record 0039, section 3.4; record 0041,
# section 4.4): every name bound to the supplement's form for the adopted
# driver alone, whatever the system has. Their order is the table's.
OVERRIDE_NAMES = (
    "IoIsWdmVersionAvailable",
    "MmGetSystemRoutineAddress",
    "IoConnectInterrupt",
    "IoDisconnectInterrupt",
    "KeAcquireInterruptSpinLock",
    "KeReleaseInterruptSpinLock",
    "IoStartPacket",
    "IoStartNextPacket",
    "IoStartNextPacketByKey",
    "KeInitializeDeviceQueue",
    "KeInsertDeviceQueue",
    "KeInsertByKeyDeviceQueue",
    "KeRemoveDeviceQueue",
    "KeRemoveByKeyDeviceQueue",
    "KeRemoveEntryDeviceQueue",
    "KeRemoveByKeyDeviceQueueIfBusy",
    "IoSetStartIoAttributes",
    "IoDeleteDevice",
    "IoAllocateErrorLogEntry",
    "IoWriteErrorLogEntry",
    "IoFreeErrorLogEntry",
    "MmUnlockPages",
    "MmUnmapLockedPages",
    "IoFreeMdl",
    "MmAdvanceMdl",
)


def supplement_names(path):
    """The supplement's names whose State 2000 is exact or partial, minus the
    override names, which the override table answers first."""
    import csv
    names = []
    with open(path, newline="", encoding="ascii") as f:
        for row in csv.DictReader(f):
            if row["State 2000"] in ("exact", "partial"):
                names.append(row["Name"])
    overrides = set(OVERRIDE_NAMES)
    names = sorted(n for n in names if n not in overrides)
    return names


def decorations(path):
    found = {}
    for _, body in surface.ar_members(Path(path).read_bytes()):
        if len(body) < 20 or body[:4] != b"\0\0\xff\xff":
            continue
        size, = struct.unpack_from("<I", body, 12)
        symbol = body[20:20 + size].split(b"\0")[0].decode("ascii")
        ntype, = struct.unpack_from("<H", body, 18)
        export = surface.undecorate(symbol, (ntype >> 2) & 7)
        match = re.fullmatch(r"_?(\w+)@(\d+)", symbol)
        args = int(match.group(2)) if match else None
        if args is not None and args % 4:
            raise ValueError("unaligned argument size: " + symbol)
        if export in found and found[export] != (symbol, args):
            raise ValueError("conflicting import: " + export)
        found[export] = (symbol, args)
    return found


def usbd_lines(usbd_exp, usbd):
    """The usbd.sys table (design record 0039, section 3.2), as the NDIS 5.1
    stub's wkn51gen.py writes it, under the WKW120 guard and identifiers."""
    symbols = decorations(usbd)
    names = Path(usbd_exp).read_text(encoding="ascii").splitlines()
    names = sorted(n for n in names if n and not n.startswith("#"))
    lines = ["#ifdef WKW120_USBD"]
    identifiers = {}
    for name in names:
        if name not in symbols:
            raise ValueError("no import declaration for " + name)
        symbol, n = symbols[name]
        identifier = name
        if not re.fullmatch(r"[A-Za-z_]\w*", identifier) or (n is None and symbol != "_" + name):
            identifier = "Wk120Import_" + re.sub(r"\W", "_", name)
            local = "__imp__" + identifier + ("@%d" % n if n is not None else "")
            target = "__imp_" + symbol
            lines += ['/* import-alias: %s %s */' % (local, target),
                      '/* import-alias: %s %s */' % (local[len('__imp_'):], symbol)]
        if n:
            lines += ["typedef struct { unsigned char Bytes[%d]; } WK120_ARGS_%s;" % (n, identifier)]
        args = "WK120_ARGS_" + identifier if n else "void" if n == 0 else "void"
        identifiers[name] = identifier
        convention = "__stdcall" if n is not None else "__cdecl"
        lines += ["__declspec(dllimport) void %s %s(%s);" % (convention, identifier, args)]
    lines += ["", "const WKPB_ENTRY Wk120SystemUsbd[] = {"]
    lines += ['    { "%s", (void *)&%s },' % (n, identifiers[n]) for n in names]
    lines += ["};", "const unsigned long Wk120SystemUsbdCount = sizeof(Wk120SystemUsbd) / sizeof(Wk120SystemUsbd[0]);",
              "#endif", ""]
    return lines


def generate(native, usbd_exp, usbd, out):
    """Write wkw120stubsys.c: the override table, the supplement table and the
    usbd table, each entry the stub's own static import of WKW120.SYS or
    usbd.sys, so that the system's loader binds it and the stub takes its
    address."""
    header = ["/* Generated by: python3 -I -B src/installer/mkw120stub.py USBD.EXP USBD.LIB",
              " * Inputs: w2k-rtm/usbd.exp and the Windows 2000 DDK libfre/i386/",
              " * usbd.lib (decorated import symbols), and native.csv's State 2000.",
              " * The override and supplement names are WKW120.SYS exports, imported",
              " * undecorated from its import library; the usbd names decorated.",
              " * Run the generator when these inputs or the override list change.",
              " *",
              " * Copyright (c) 2026 Retro Driver Consortium.",
              " * SPDX-License-Identifier: GPL-2.0-or-later", " */",
              '#include "../kernel/pebind.h"', ""]
    lines = list(header)

    overrides = list(OVERRIDE_NAMES)
    for name in overrides:
        lines.append("__declspec(dllimport) void __cdecl %s(void);" % name)
    lines += ["", "const WKPB_ENTRY Wk120Overrides[] = {"]
    lines += ['    { "%s", (void *)&%s },' % (n, n) for n in overrides]
    lines += ["};", "const unsigned long Wk120OverrideCount = sizeof(Wk120Overrides) / sizeof(Wk120Overrides[0]);", ""]

    supplement = supplement_names(native)
    for name in supplement:
        lines.append("__declspec(dllimport) void __cdecl %s(void);" % name)
    lines += ["", "const WKPB_ENTRY Wk120Supplement[] = {"]
    lines += ['    { "%s", (void *)&%s },' % (n, n) for n in supplement]
    lines += ["};", "const unsigned long Wk120SupplementCount = sizeof(Wk120Supplement) / sizeof(Wk120Supplement[0]);", ""]

    lines += usbd_lines(usbd_exp, usbd)
    Path(out).write_bytes(("\r\n".join(lines)).encode("ascii"))
    return len(overrides), len(supplement)


def make_import(symbol, ntype):
    """A short import object for one symbol, the form ar_members reads: the
    signature, the machine, the string size at 12 and the name type at 18."""
    dll = b"usbd.sys"
    body = b"\0\0\xff\xff" + struct.pack("<H", 0x14C) + b"\0" * 6
    body += struct.pack("<I", len(symbol) + 1 + len(dll) + 1)
    body += struct.pack("<HH", 0, ntype << 2)
    body += symbol + b"\0" + dll + b"\0"
    return body


def make_archive(members):
    """A COFF archive of the members, one per short import object."""
    out = bytearray(b"!<arch>\n")
    for i, body in enumerate(members):
        name = ("s%06d" % i).encode("ascii") + b"/"
        header = name.ljust(16, b" ")
        header += b"0".ljust(12, b" ")          # mtime
        header += b"0".ljust(6, b" ")           # owner
        header += b"0".ljust(6, b" ")           # group
        header += b"0".ljust(8, b" ")           # mode
        header += ("%d" % len(body)).encode("ascii").ljust(10, b" ")  # size
        header += b"`\n"
        out += header
        out += body
        if len(body) & 1:
            out += b"\n"
    return bytes(out)


def selftest():
    import tempfile
    with tempfile.TemporaryDirectory() as t:
        native = Path(t) / "native.csv"
        native.write_text(
            "Module,Name,98 FE,98 SE,ME,2000 RTM,2000 SP1,2000 SP3,2000 SP4,Kind,Over,Tree,"
            "State 98 FE,State 98 SE,State ME,State 2000,Why\r\n"
            "NTOSKRNL.EXE,ExVerifySuite,absent,absent,absent,absent,absent,absent,absent,system-object,"
            "ZwOpenKey ZwQueryValueKey ZwClose,kernel/wkw120.c,exact,exact,exact,exact,a\r\n"
            "NTOSKRNL.EXE,IoFreeErrorLogEntry,absent,absent,absent,absent,absent,absent,absent,system-object,"
            "IoAllocateErrorLogEntry IoWriteErrorLogEntry,kernel/wkw120.c,none,none,none,exact,b\r\n"
            "NTOSKRNL.EXE,IoStartPacket,present,present,present,present,present,present,present,system-object,"
            "-,kernel/devqueue.c,-,-,-,-,c\r\n",
            encoding="ascii")
        exp = Path(t) / "usbd.exp"
        exp.write_text("USBD_AllocateDeviceName\nUSBD_CreateConfigurationRequestEx\n_USBD_ParseDescriptors@16\n",
                       encoding="ascii")
        lib = Path(t) / "usbd.lib"
        lib.write_bytes(make_archive([
            make_import(b"_USBD_AllocateDeviceName@4", 3),
            make_import(b"USBD_CreateConfigurationRequestEx", 1),
            make_import(b"_USBD_ParseDescriptors@16", 1),
        ]))
        out = Path(t) / "wkw120stubsys.c"
        got = generate(str(native), str(exp), str(lib), str(out))
        if got != (25, 1):
            return "counts %r" % (got,)
        text = out.read_text(encoding="ascii")
        # The override table holds every override name, in order, and the
        # supplement table the State 2000 name that is not an override.
        for n in OVERRIDE_NAMES:
            if '{ "%s", (void *)&%s },' % (n, n) not in text:
                return "override missing " + n
        if 'Wk120OverrideCount' not in text or 'Wk120SupplementCount' not in text:
            return "counts missing"
        supplement = text.split("const WKPB_ENTRY Wk120Supplement[] = {")[1].split("};")[0]
        if '{ "ExVerifySuite", (void *)&ExVerifySuite },' not in supplement:
            return "supplement missing"
        if "IoFreeErrorLogEntry" in supplement or "IoStartPacket" in supplement:
            return "override name left in the supplement table"
        # The usbd table: the stdcall name with its argument size, the cdecl
        # name by an import alias, and the decorated alias.
        if "WK120_ARGS_USBD_AllocateDeviceName" not in text:
            return "usbd args missing"
        if "Wk120Import_USBD_CreateConfigurationRequestEx" not in text:
            return "usbd cdecl alias missing"
        if "Wk120Import__USBD_ParseDescriptors_16" not in text:
            return "usbd decorated alias missing"
        if "const WKPB_ENTRY Wk120SystemUsbd[]" not in text:
            return "usbd table missing"
        # A catalog name with no import declaration is refused.
        exp.write_text("USBD_NoSuchName\n", encoding="ascii")
        try:
            generate(str(native), str(exp), str(lib), str(out))
        except ValueError:
            pass
        else:
            return "took a catalog name without a declaration"
    return None


def main(argv):
    if argv[1:] in (["selftest"], ["--self-test"]):
        failed = selftest()
        if failed:
            print("mkw120stub selftest FAILED: %s" % failed)
            return 1
        print("mkw120stub selftest passed")
        return 0
    if len(argv) != 3:
        raise SystemExit(__doc__)
    overrides, supplement = generate(str(NATIVE), argv[1], argv[2], str(OUT))
    print("mkw120stub: %d overrides, %d supplement names to %s" % (overrides, supplement, OUT))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
