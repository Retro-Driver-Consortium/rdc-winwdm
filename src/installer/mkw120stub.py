"""Generate the WDM 1.20 stub's import tables; run by the lane, not the build.

Usage: python3 -I -B src/installer/mkw120stub.py USBD.EXP USBD.LIB
       python3 -I -B src/installer/mkw120stub.py asked
Catalogs: the 2000 RTM usbd.exp, on wt/ndis51 as
scripts/imports/systems/w2k-rtm/usbd.exp.
Decorated symbols: Windows 2000 DDK libfre/i386/usbd.lib, read with
qa/wdm_level_surface.py's ar_members. No library bytes are emitted.

The stub binds an adopted driver's imports in the order of design record
0039, section 3.4: the override table (IoIsWdmVersionAvailable,
MmGetSystemRoutineAddress and the groups of design record 0041, section 4.4,
all WKW120.SYS exports), the system's names through
MmGetSystemRoutineAddress, the supplement's names whose State 2000 in
docs/testing/wdm-120-surface/native.csv is exact, its partial forms and
approximations when opted in, and, in the usbd build, usbd.sys. The
override, supplement and option names are WKW120.SYS exports imported
undecorated from its import library. The usbd names are imported decorated
from the 2000 RTM catalog, as the NDIS 5.1 stub does.

The second form writes src/kernel/wkw120ask.h, the names the stub and the
supplement may give the system's MmGetSystemRoutineAddress on 2000, from the
tracked catalogs scripts/imports/systems/w2k-rtm, w2k-sp1, w2k-sp3 and
w2k-sp4 (ntoskrnl.exp and hal.exp); the header says why. The self-test
checks the tracked header against the catalogs.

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
ASK_OUT = ROOT / "src/kernel/wkw120ask.h"
# The supplement's private exports the stub calls (wkw120stub.c).
PRIVATE_IMPORTS = ("WkW120Initialize", "WkW120SetSystemLookup", "WkW120SetOptions")
CATALOGS = ROOT / "scripts/imports/systems"
RELEASES_2000 = ("w2k-rtm", "w2k-sp1", "w2k-sp3", "w2k-sp4")

# The stub's override table (design record 0039, section 3.4; record 0041,
# section 4.4): every name bound to the supplement's form for the adopted
# driver alone, whatever the system has. Their order is the table's.
MDL_MAP_OVERRIDES = ("MmMapLockedPages", "MmMapLockedPagesSpecifyCache")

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
    "IoCreateDevice",
    "IoDeleteDevice",
    "IoAllocateErrorLogEntry",
    "IoWriteErrorLogEntry",
    "IoFreeErrorLogEntry",
) + MDL_MAP_OVERRIDES


def supplement_names(path):
    """The supplement's names whose State 2000 is exact, minus the
    override names, which the override table answers first."""
    import csv
    names = []
    with open(path, newline="", encoding="ascii") as f:
        for row in csv.DictReader(f):
            if row["State 2000"] == "exact":
                names.append(row["Name"])
    # These use the callback for the same address as runtime lookup.
    overrides = set(OVERRIDE_NAMES) | {"ExfInterlockedCompareExchange64", "VerSetConditionMask"}
    names = sorted(n for n in names if n not in overrides)
    return names


def option_names(path):
    """Partial forms on 2000 and names served there by an approximation.
    The stub uses these names only with WdmApproximate in force."""
    import csv
    names = []
    with open(path, newline="", encoding="ascii") as f:
        for row in csv.DictReader(f):
            state = row["State 2000"]
            if state == "partial" or (state == "none" and row.get("Approx", "-") == "kernel/wkw120opt.c"):
                names.append(row["Name"])
    overrides = set(OVERRIDE_NAMES)
    return sorted(n for n in names if n not in overrides)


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
    legacy_names = (
        "USBD_CalculateUsbBandwidth", "USBD_CreateConfigurationRequest",
        "USBD_GetInterfaceLength", "USBD_GetUSBDIVersion",
        "USBD_ParseConfigurationDescriptor", "USBD_RegisterHcFilter",
    )
    aliases = {}
    for name in legacy_names:
        if name in identifiers:
            _, width = symbols[name]
            if width is not None:
                alias = f"_{name}@{width}"
                if alias not in identifiers:
                    aliases[alias] = identifiers[name]
    lines += ['    { "%s", (void *)&%s },' % (n, identifiers[n]) for n in names if not n.startswith('_')]
    if aliases:
        lines.append("    /* Compatibility spellings reuse the statically imported plain stdcall cells. */")
        lines += ['    { "%s", (void *)&%s },' % (alias, identifier) for alias, identifier in aliases.items()]
    lines += ['    { "%s", (void *)&%s },' % (n, identifiers[n]) for n in names if n.startswith('_')]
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

    option = option_names(native)
    for name in option:
        lines.append("__declspec(dllimport) void __cdecl %s(void);" % name)
    lines += ["", "const WKPB_ENTRY Wk120Option[] = {"]
    lines += ['    { "%s", (void *)&%s },' % (n, n) for n in option]
    lines += ["};", "const unsigned long Wk120OptionCount = sizeof(Wk120Option) / sizeof(Wk120Option[0]);", ""]

    lines += usbd_lines(usbd_exp, usbd)
    Path(out).write_bytes(("\r\n".join(lines)).encode("ascii"))
    return len(overrides), len(supplement), len(option)


def catalog_names(path):
    names = [n.strip() for n in Path(path).read_text(encoding="ascii").splitlines()]
    return [n for n in names if n and not n.startswith("#")]


def asked(catalogs, releases):
    """The boundary and the names below it that every release exports. The
    boundary is the latest first name of ntoskrnl.exe and hal.dll in any
    release, in byte order, the order of the export name tables."""
    first = None
    below = None
    for release in releases:
        for m in ("ntoskrnl.exp", "hal.exp"):
            names = catalog_names(Path(catalogs) / release / m)
            if not names:
                raise ValueError("an empty catalog: %s/%s" % (release, m))
            low = min(names, key=lambda n: n.encode("ascii"))
            if first is None or low.encode("ascii") > first.encode("ascii"):
                first = low
    for release in releases:
        names = set()
        for m in ("ntoskrnl.exp", "hal.exp"):
            names.update(catalog_names(Path(catalogs) / release / m))
        names = set(n for n in names if n.encode("ascii") < first.encode("ascii"))
        below = names if below is None else below & names
    return first, sorted(below, key=lambda n: n.encode("ascii"))


ASK_HEAD = """/* Generated by: python3 -I -B src/installer/mkw120stub.py asked
 * Inputs: scripts/imports/systems/w2k-rtm, w2k-sp1, w2k-sp3 and w2k-sp4,
 * ntoskrnl.exp and hal.exp. Run the generator when these catalogs change.
 *
 * The names the 2000 stub and the supplement may give the system's
 * MmGetSystemRoutineAddress. On 2000 that routine searches ntoskrnl.exe's
 * export names, then hal.dll's, by a binary search whose upper index
 * underflows for a name sorting before a module's first name, so that such
 * a name absent from both faults rather than answering NULL (Geoff
 * Chappell's study of the routine, geoffchappell.com,
 * studies/windows/km/ntoskrnl/api/mm/sysload/bsearchbug.htm). A name at or
 * above WkW120AskFirst, the later of the two first names in every catalog,
 * is asked; below it only a name every catalog exports, which the search
 * finds in ntoskrnl.exe. Every other name answers NULL without asking. The
 * catalogs read the uniprocessor hal.dll of each release; the other HALs
 * are not read. Byte order, as the export name tables are sorted.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WKW120ASK_H
#define WKW120ASK_H
"""

ASK_TAIL = """
/* The character i of name, of width size (1 or 2). */
static __inline unsigned WkW120AskChar(const void *name, unsigned long i, unsigned size)
{
    return size == 1 ? ((const unsigned char *)name)[i] : ((const unsigned short *)name)[i];
}

/* Whether name, chars characters long, is entry; *order is its byte order
 * against entry. */
static __inline int WkW120AskSame(const void *name, unsigned long chars, unsigned size,
                                  const char *entry, int *order)
{
    unsigned long i;
    for (i = 0; i < chars; ++i) {
        unsigned c = WkW120AskChar(name, i, size), e = (unsigned char)entry[i];
        if (c != e) {
            *order = c < e ? -1 : 1;
            return 0;
        }
    }
    *order = entry[chars] ? -1 : 0;
    return *order == 0;
}

/* Whether the system's lookup may be given name, chars characters of width
 * size with no terminator needed. A name with a character of 0 or above 0x7f
 * is no export's and is not asked. */
static __inline int WkW120MayAsk(const void *name, unsigned long chars, unsigned size)
{
    const char *const *e;
    unsigned long i;
    int order;
    if (!chars)
        return 0;
    for (i = 0; i < chars; ++i) {
        unsigned c = WkW120AskChar(name, i, size);
        if (!c || c > 0x7f)
            return 0;
    }
    (void)WkW120AskSame(name, chars, size, WkW120AskFirst, &order);
    if (order >= 0)
        return 1;
    for (e = WkW120AskBelow; *e; ++e)
        if (WkW120AskSame(name, chars, size, *e, &order))
            return 1;
    return 0;
}

#endif
"""


def ask_text(first, below):
    for n in [first] + below:
        if not re.fullmatch(r"[A-Za-z0-9_@?$.]+", n):
            raise ValueError("a catalog name that is not a plain C string: " + n)
    body = ASK_HEAD + "\n"
    body += 'static const char WkW120AskFirst[] = "%s";\n' % first
    body += "static const char *const WkW120AskBelow[] = {\n"
    body += "".join('    "%s",\n' % n for n in below)
    body += "    0\n};\n"
    body += ASK_TAIL
    return body.replace("\n", "\r\n")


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
            "State 98 FE,State 98 SE,State ME,State 2000,Why,Approx\r\n"
            "NTOSKRNL.EXE,ExVerifySuite,absent,absent,absent,absent,absent,absent,absent,system-object,"
            "ZwOpenKey ZwQueryValueKey ZwClose,kernel/wkw120.c,exact,exact,exact,exact,a,-\r\n"
            "NTOSKRNL.EXE,IoFreeErrorLogEntry,absent,absent,absent,absent,absent,absent,absent,system-object,"
            "IoAllocateErrorLogEntry IoWriteErrorLogEntry,kernel/wkw120.c,none,none,none,exact,b,kernel/wkw120opt.c\r\n"
            "NTOSKRNL.EXE,IoStartPacket,present,present,present,present,present,present,present,system-object,"
            "-,kernel/devqueue.c,-,-,-,-,c,-\r\n"
            "NTOSKRNL.EXE,CmRegisterCallback,absent,absent,absent,absent,absent,absent,absent,hard,"
            "-,-,none,none,none,none,d,kernel/wkw120opt.c\r\n"
            "NTOSKRNL.EXE,KeNoneHere,absent,absent,absent,absent,absent,absent,absent,hard,"
            "-,-,none,none,none,none,e,-\r\n",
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
        if got != (24, 1, 1):
            return "counts %r" % (got,)
        text = out.read_text(encoding="ascii")
        # The override table holds every override name, in order, and the
        # supplement table the State 2000 name that is not an override.
        for n in OVERRIDE_NAMES:
            if '{ "%s", (void *)&%s },' % (n, n) not in text:
                return "override missing " + n
        header, tail = text.split("const WKPB_ENTRY Wk120Overrides[]", 1)
        tracked = (ROOT / "src/w120/wkw120stubsys.c").read_text(encoding="ascii")
        if not tracked.startswith(header + "const WKPB_ENTRY Wk120Overrides[]" + tail.split("};", 1)[0] + "};"):
            return "the tracked stub override table is not the generator's"
        if 'Wk120OverrideCount' not in text or 'Wk120SupplementCount' not in text:
            return "counts missing"
        supplement = text.split("const WKPB_ENTRY Wk120Supplement[] = {")[1].split("};")[0]
        if '{ "ExVerifySuite", (void *)&ExVerifySuite },' not in supplement:
            return "supplement missing"
        if "IoFreeErrorLogEntry" in supplement or "IoStartPacket" in supplement:
            return "override name left in the supplement table"
        # The option table: a name recorded none on 2000 with an
        # approximation, not one without, nor one the supplement has.
        option = text.split("const WKPB_ENTRY Wk120Option[] = {")[1].split("};")[0]
        if option.strip() != '{ "CmRegisterCallback", (void *)&CmRegisterCallback },' or \
           "Wk120OptionCount" not in text:
            return "option table %r" % option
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
        # The asked names: the boundary the later first name, and below it
        # only the names every release exports.
        for release, nt, hal in (("a", "Bb\nCc\nZz\n", "Dd\nEe\n"),
                                 ("b", "Bb\nBc\nCc\n", "Dd\n")):
            (Path(t) / release).mkdir()
            (Path(t) / release / "ntoskrnl.exp").write_text(nt, encoding="ascii")
            (Path(t) / release / "hal.exp").write_text(hal, encoding="ascii")
        first, below = asked(t, ("a", "b"))
        if (first, below) != ("Dd", ["Bb", "Cc"]):
            return "asked %r %r" % (first, below)
    # The stubs' import lists: their wkw120.sys rows are the override and
    # supplement names and the three private exports, each one WKW120.SYS
    # exports (installer/mkw120sys.py), so that the systems line's pass over
    # wkw120.sys (scripts/check-imports.py) leaves no row unchecked.
    sys_spec = importlib.util.spec_from_file_location("mkw120sys", str(ROOT / "src/installer/mkw120sys.py"))
    mkw120sys = importlib.util.module_from_spec(sys_spec)
    sys_spec.loader.exec_module(mkw120sys)
    rows = mkw120sys.read_native(str(NATIVE))
    exported = set(n for n, r in mkw120sys.exported_rows(rows) if mkw120sys.kind_of(n, r["Tree"]) is not None)
    exported |= set(mkw120sys.OVERRIDE_EXTRA) | set(n for n, _ in mkw120sys.PRIVATE)
    exported.add(mkw120sys.LEVEL)
    wanted = set(OVERRIDE_NAMES) | set(supplement_names(NATIVE)) | set(option_names(NATIVE)) | set(PRIVATE_IMPORTS)
    if not wanted <= exported:
        return "a stub name WKW120.SYS does not export: %s" % sorted(wanted - exported)
    for allow in ("wkw120l.sys.allow", "wkw120u.sys.allow", "wkw120a.sys.allow"):
        text = (ROOT / "scripts/imports" / allow).read_text(encoding="ascii")
        if "# own: wkw120.sys" not in text.splitlines():
            return allow + " does not name wkw120.sys its own"
        listed = set(l.split("!", 1)[1] for l in text.splitlines() if l.startswith("wkw120.sys!"))
        expected = wanted | {"WkW120AvsAddress"} if allow == "wkw120a.sys.allow" else wanted
        if listed != expected:
            return "%s: the wkw120.sys rows are not the stub's names: %s" % (allow, sorted(listed ^ expected))
    # The tracked header is the catalogs' generation.
    if ASK_OUT.read_bytes().decode("ascii") != ask_text(*asked(CATALOGS, RELEASES_2000)):
        return "src/kernel/wkw120ask.h is not the catalogs' generation"
    return None


def main(argv):
    if argv[1:] in (["selftest"], ["--self-test"]):
        failed = selftest()
        if failed:
            print("mkw120stub selftest FAILED: %s" % failed)
            return 1
        print("mkw120stub selftest passed")
        return 0
    if argv[1:] == ["asked"]:
        first, below = asked(CATALOGS, RELEASES_2000)
        ASK_OUT.write_bytes(ask_text(first, below).encode("ascii"))
        print("mkw120stub: %s, %d names below it, to %s" % (first, len(below), ASK_OUT))
        return 0
    if len(argv) != 3:
        raise SystemExit(__doc__)
    overrides, supplement, option = generate(str(NATIVE), argv[1], argv[2], str(OUT))
    print("mkw120stub: %d overrides, %d supplement names, %d option names to %s" % (overrides, supplement, option, OUT))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
