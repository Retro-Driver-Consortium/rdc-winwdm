"""Generates WKW120.SYS's export and import tables (design record 0041,
sections 3 and 10; design record 0039, section 3.4; design record 0042,
section 4.9).

Reads docs/testing/wdm-120-surface/native.csv (the per-name native table:
each exported name, its State on the four families, its Over names and its
Tree) and src/kernel/wkw120.common (401 catalog pairs), and
writes, into build/W120/:

  wkw120x.asm     one jump thunk _W120X_<Name> per exported name, each
                  'jmp dword [_W120Target + 4*i]', i its place in the
                  ascending list, so that a jump preserves every calling
                  convention
  wkw120.def      the export directory: each name as Name=W120X_<Name>, the
                  private exports WkW120Initialize, WkW120SetOptions,
                  WkW120SetRegistered, WkW120SetSystemLookup,
                  WkW120AvsAddress, WkW120BuildUsbRequest,
                  WkW120SetPortClsFactory and W120_PcNewInterruptSync
                  by their decorated names, and no ordinals, so that the
                  2000 stub's import library binds every name by name.
                  The 98-family VxD registers W120_PcNewInterruptSync as
                  the option's PortCls alias.
  wkw120tab.c     _W120Target, the table of (name, Form, In2000, Approx,
                  Override) that WkW120Initialize fills _W120Target from
                  (Form 1 a form of wkw120.c, Form 0 a name looked up in the
                  portable export tables, Form 2 no form but the
                  approximation; Approx bit 1 the approximation of
                  wkw120opt.c serving the 98 family, bit 2 an option name on
                  2000; Override a name of the 2000 stub's override set), the
                  count, and whether the 2000 opted-in set is complete
  wkw120-sets.txt the binding sets of design record 0042, section 4.6: per
                  system, each name bound by default and with the option,
                  and its implementation, and whether the opted-in set is
                  complete
  wkw120-exports.txt  one exported name a line, the list the VxD's list
                  generator checks against
  wkw120imp.asm   extern __imp__<Name> for each boot import and the table
                  of { name string, module index, the import slot } the
                  98-family lookup reads each bound address from
  ntoskrnl.def, hal.def   import-library .def files, LIBRARY and EXPORTS the
                  undecorated names, for build_msvc.py's lib_def

The names recorded none on a system with an approximation (native.csv's
Approx, src/kernel/wkw120opt.c) are exported too (design record 0042,
section 4.3), and so is the level name IoIsWdmVersionAvailable (section
4.2). The names the 2000 override groups of design record 0041, section
4.4, give on 2000 alone are forms of wkw120.c answered on 2000, marked
In2000, and served on the 98 family by their approximation; they and the
override names native.csv does not carry (present on 2000) are exported
for the 2000 stub's override table, marked Override, the latter never in
the VxD's 98-family list.
Every Over name of an exported name must be in the boot import set.

The binding sets are checked as they are written: every name of every set
exported, the default bindings kept unchanged by the option, no held name
(question 502) bound on a 98-family system, and a set marked complete only
where every absent name is bound.

The self-test checks the files and refusals from synthetic inputs, including
an excluded boot dependency. It also checks the tracked catalog's reduced
boot import set and tests the linked-image rules with synthetic images.

The linked image is held to the list (design record 0042, section 4.6):
--check-image reads the export directory of the WKW120.SYS the build
linked and requires exactly the listed names and the private exports.
It also requires one import descriptor per module and verifies that the
loader binds every IAT slot (design record 0041, section 3.2).

Usage, from src/:
  python3 installer/mkw120sys.py [--native CSV] [--common FILE] [--out DIR]
  python3 installer/mkw120sys.py --check-image IMAGE [--out DIR]
  python3 installer/mkw120sys.py selftest      (or --self-test)

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import csv
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.dirname(HERE)
NATIVE = os.path.join(SRC, "..", "docs", "testing", "wdm-120-surface", "native.csv")
COMMON = os.path.join(SRC, "kernel", "wkw120.common")
OUT = os.path.join(SRC, "build", "W120")

STATES = ("State 98 FE", "State 98 SE", "State ME", "State 2000")
SYSTEMS = ("98 FE", "98 SE", "ME", "2000")
MODULES = ("ntoskrnl.exe", "hal.dll")
DATA_EXPORT = "MmHighestUserAddress"

# x86 data exports in the Windows 2000 and XP DDK import libraries.
# The boot table uses their IAT addresses even for names only used by lookup.
BOOT_DATA = {
    "ntoskrnl.exe": frozenset({
        "ExEventObjectType", "ExSemaphoreObjectType", "IoDriverObjectType",
        "IoFileObjectType", "KdDebuggerNotPresent", "KeTickCount",
        "Mm64BitPhysicalAddress", "NlsMbCodePageTag",
    }),
    "hal.dll": frozenset({"KdComPortInUse"}),
}
SUPPLIED = ("exact", "partial")

# NTKERN forwards these to WMIDRV.sys, which cannot bind at Device_Init.
# Keep the catalog pairs for comparison and omit them from the boot image
# (design record 0041, section 3.1). No supplied form calls them.
BOOT_EXCLUDED = frozenset({
    ("ntoskrnl.exe", "IoWMIAllocateInstanceIds"),
    ("ntoskrnl.exe", "IoWMIRegistrationControl"),
    ("ntoskrnl.exe", "IoWMISuggestInstanceName"),
    ("ntoskrnl.exe", "IoWMIWriteEvent"),
})

# The approximation's file (design record 0042, section 4.6) and the level
# name, which native.csv does not carry (section 4.2).
APPROX_FILE = "kernel/wkw120opt.c"
LEVEL = "IoIsWdmVersionAvailable"

# The names of question 502, held on the 98 family until their readings
# (design record 0042, section 4.3); kept beside installer/wkw120list.py's
# WAIT_READING, which the self-test holds this to.
HELD98 = frozenset()

# The names of the 2000 override groups (design record 0041, section 4.4)
# whose native.csv rows are supplied on 2000 alone (State 2000 exact or
# partial, none on the 98 family): forms of wkw120.c on 2000, the
# approximation on the 98 family.
SECTION44 = frozenset(("IoFreeErrorLogEntry", "IoSetStartIoAttributes",
                       "KeAcquireInterruptSpinLock", "KeReleaseInterruptSpinLock", "MmAdvanceMdl"))

# The override names native.csv does not carry: present on every system, so
# absent from the table. Exported for the 2000 stub only; the level name,
# also an override, is LEVEL.
OVERRIDE_EXTRA = frozenset((
    "IoConnectInterrupt", "IoDisconnectInterrupt",
    "IoStartPacket", "IoStartNextPacket", "IoStartNextPacketByKey",
    "KeInitializeDeviceQueue", "KeInsertDeviceQueue", "KeInsertByKeyDeviceQueue",
    "KeRemoveDeviceQueue", "KeRemoveByKeyDeviceQueue", "KeRemoveEntryDeviceQueue",
    "IoCreateDevice", "IoDeleteDevice",
    "IoAllocateErrorLogEntry", "IoWriteErrorLogEntry",
))

# The private exports, in the order they are written and exported.
PRIVATE = (("WkW120AvsAddress", 4), ("WkW120Initialize", 0), ("WkW120SetOptions", 4),
           ("WkW120SetRegistered", 8), ("WkW120SetSystemLookup", 4), ("WkW120HasCx8", 0),
           ("WkW120BuildUsbRequest", 8), ("WkW120SetPortClsFactory", 4),
           ("W120_PcNewInterruptSync", 20))

# The trees whose names are served by a form of wkw120.c (design record 0041,
# section 4) or by a portable file's own non-static symbol (remove_lock.c).
FORM_TREES = frozenset(("kernel/wkw120.c", "kernel/remove_lock.c", "kernel/irp.c",
                        "kernel/devqueue.c", "kernel/wdmpages.h", "kernel/wdmcpu.c"))
TABLE_TREES = frozenset(("kernel/wdmrtl.c", "kernel/wdmsvc.c", "kernel/bitmap.c",
                         "kernel/csq.c", "kernel/wdmsd.c"))


class GenError(Exception):
    pass


def over_pair(token):
    """An Over name as (module, name): hal:Name under hal.dll, else ntoskrnl.exe."""
    if token.startswith("hal:"):
        return ("hal.dll", token[4:])
    return ("ntoskrnl.exe", token)


def read_native(path):
    with open(path, newline="", encoding="ascii") as f:
        rows = list(csv.DictReader(f))
    for r in rows:
        if None in r or None in r.values():
            raise GenError("native: %s %s has not one field per column" % (r["Module"], r["Name"]))
        r.setdefault("Approx", "-")
        if r["Approx"] not in ("-", APPROX_FILE):
            raise GenError("native: %s has Approx %r" % (r["Name"], r["Approx"]))
    return rows


def read_common(path):
    rows = []
    with open(path, newline="", encoding="ascii") as f:
        for line in f:
            line = line.rstrip("\r\n")
            if not line:
                raise GenError("common: a blank line")
            parts = line.split()
            if len(parts) != 2:
                raise GenError("common: line %r" % line)
            rows.append((parts[0], parts[1]))
    return rows


def kind_of(name, tree):
    """1 for a form of wkw120.c, 0 for a portable export-table lookup, 2 for
    a name with no form of this step, served by its approximation alone (a
    name with no tree)."""
    if tree == "-":
        return 2
    if tree == "kernel/wdmrtl.c":
        if name in ("InterlockedPopEntrySList", "InterlockedPushEntrySList"):
            return 1
        return 0
    if tree in TABLE_TREES:
        return 0
    if tree in FORM_TREES:
        return 1
    raise GenError("native: %s has tree %r" % (name, tree))


def approximated(r):
    return r.get("Approx", "-") == APPROX_FILE


def exports(rows):
    """The exported names of native.csv, ascending: every row exact or
    partial on some family, or approximated, under ntoskrnl.exe or
    hal.dll."""
    names = []
    for r in rows:
        if r["Module"].lower() not in MODULES:
            continue
        if not (any(r[s] in SUPPLIED for s in STATES) or approximated(r)):
            continue
        names.append(r["Name"])
    return sorted(names)


def approx_bits(r):
    """Bit 1: the approximation serves the 98 family (recorded none there
    and supplied on none of the three); bit 2: an option name on 2000."""
    bits = 0
    if approximated(r):
        if any(r[s] == "none" for s in STATES[:3]) and not any(r[s] in SUPPLIED for s in STATES[:3]):
            bits |= 1
        if r["State 2000"] == "none":
            bits |= 2
    return bits


def in2000(name, r):
    """Forms for the 2000 supplement table: 1 default, 2 opt-in."""
    if name == "ExfInterlockedCompareExchange64":
        return 0
    return {"exact": 1, "partial": 2}.get(r["State 2000"], 0)


def binding_sets(rows, names):
    """The binding sets of design record 0042, section 4.6, per system:
    {system: (default, opted, complete)}, each set {name: implementation},
    checked against the exported names."""
    exported = set(names)
    out = {}
    for system, state in zip(SYSTEMS, STATES):
        default, opted = {}, {}
        complete = True
        # The adopted stub resolves this XP-extra name through a CPU
        # check. An unconditional entry here would bypass that check.
        candidates = [r for r in rows if system != "2000" or r["Name"] != "ExfInterlockedCompareExchange64"]
        for r in candidates:
            if r["Module"].lower() not in MODULES:
                continue
            name, s = r["Name"], r[state]
            if s == "-":
                continue                    # present on the system: its own
            held = system != "2000" and name in HELD98
            if s in SUPPLIED and not held and not (system == "2000" and in2000(name, r) != 1):
                provider = r["Tree"]
                if system == "2000" and name == "RtlHashUnicodeString":
                    provider = "kernel/wkw120.c"
                default[name] = provider
                opted[name] = provider
            elif system == "2000" and s == "partial":
                opted[name] = r["Tree"]
            elif s == "none" and approximated(r) and not held:
                opted[name] = APPROX_FILE
            else:
                complete = False            # absent and not bound: held, or not yet supplied
        for name in list(default) + list(opted):
            if name not in exported:
                raise GenError("%s: %s is in a binding set but not exported" % (system, name))
        for name, impl in default.items():
            if opted.get(name) != impl:
                raise GenError("%s: the option changes the default binding of %s" % (system, name))
        if system != "2000":
            for name in HELD98:
                if name in opted:
                    raise GenError("%s: the held name %s is bound" % (system, name))
        if complete:
            for r in candidates:
                if r["Module"].lower() in MODULES and r[state] != "-" and r["Name"] not in opted:
                    raise GenError("%s: marked complete with %s absent" % (system, r["Name"]))
        out[system] = (default, opted, complete)
    return out


def exported_rows(rows):
    by_name = {}
    for r in rows:
        by_name.setdefault(r["Name"], r)
    out = []
    for name in exports(rows):
        r = by_name[name]
        if r["Module"].lower() not in MODULES:
            raise GenError("%s: module %r" % (name, r["Module"]))
        out.append((name, r))
    return out


def write_file(path, text):
    with open(path, "w", newline="", encoding="ascii") as f:
        f.write(text)


def gen(rows, common, out):
    common = [pair for pair in common if pair not in BOOT_EXCLUDED]
    common_set = set(common)
    # The names this step supplies: exact, partial or approximated on some
    # family, under ntoskrnl.exe or hal.dll, then the level name, then the
    # override names native.csv does not carry, for the 2000 stub.
    pairs = exported_rows(rows)
    extra = sorted(OVERRIDE_EXTRA)
    names = [name for name, r in pairs] + [LEVEL] + extra
    kinds = [kind_of(name, r["Tree"]) for name, r in pairs] + [1] + [1] * len(extra)
    for name, r in pairs:
        if kind_of(name, r["Tree"]) == 2 and not approx_bits(r):
            raise GenError("%s: no form and no approximation serving it" % name)
    sets = binding_sets(rows, [n for n in names if n not in OVERRIDE_EXTRA])
    for name, r in pairs:
        for t in r["Over"].split():
            if t == "-":
                continue
            if over_pair(t) not in common_set:
                raise GenError("%s: Over name %s is not in the boot import set" % (name, t))

    # The thunks: one per name, the same ascending order the .def and the
    # table use, so that i names the slot of _W120Target.
    lines = ["; WKW120.SYS's export thunks, generated from native.csv by",
             "; src/installer/mkw120sys.py (design record 0041, section 10). Each",
             "; name jumps to its slot of _W120Target, which WkW120Initialize",
             "; fills; a jump preserves every calling convention.", "",
             "        bits    32", "        section .text", "",
             "        extern  _W120Target", ""]
    for i, name in enumerate(names):
        lines.append("        global  _W120X_%s" % name)
        lines.append("_W120X_%s:" % name)
        lines.append("        jmp     dword [_W120Target + 4*%d]" % i)
        lines.append("")
    write_file(os.path.join(out, "wkw120x.asm"), "\n".join(lines) + "\n")

    # The export directory: the thunks first, then the private exports. link
    # adds the underscore to the plain thunk name and reads the decorated
    # private name as it stands. No ordinals: the 2000 stub's import library
    # then binds by name, so a changed export set never moves its binding.
    lines = ["EXPORTS"]
    for name in names:
        lines.append("    %s=W120X_%s" % (name, name))
    lines.append("    %s=WkW120HighestUserAddress DATA" % DATA_EXPORT)
    for name, bytes_args in PRIVATE:
        lines.append("    %s=_%s@%d" % (name, name, bytes_args))
    write_file(os.path.join(out, "wkw120.def"), "\n".join(lines) + "\n")

    # The table WkW120Initialize fills _W120Target from; In2000 marks the names
    # the supplement answers on 2000 by default, read by
    # W120_MmGetSystemRoutineAddress on its 2000 path, and Approx the names
    # wkw120opt.c's approximations serve (design record 0042, section 4.3).
    lines = ["/* WKW120.SYS's export table, generated from native.csv by",
             " * src/installer/mkw120sys.py (design record 0041, section 10). Form 1",
             " * is a form of wkw120.c, Form 0 a name looked up in the portable",
             " * export tables by WkW120Initialize, Form 2 a name with no form but",
             " * its approximation; In2000 is 1 for a default form, 2 for an opt-in",
             " * form; Approx bit 1 marks an approximation serving the 98 family,",
             " * bit 2 one serving 2000 (design record 0042, section 4.3); Override",
             " * marks the scoped 2000 overrides (design record 0041, section 4.4).", " */",
             "#include <ntddk.h>", "",
             "typedef struct { const char *Name; ULONG Form; ULONG In2000; ULONG Approx; ULONG Override; } WK_W120_TABENT;", "",
             "PVOID W120Target[%d];" % len(names), "",
             "WK_W120_TABENT WkW120Table[] = {"]
    for name, kind, r in zip(names, kinds, [r for n, r in pairs] + [None] * (1 + len(extra))):
        if name == LEVEL:
            lines.append("    { \"%s\", %d, 0, 0, 1 }," % (name, kind))
        elif r is None:
            lines.append("    { \"%s\", %d, 1, 0, 1 }," % (name, kind))
        else:
            lines.append('    { "%s", %d, %d, %d, %d },' % (name, kind, in2000(name, r), approx_bits(r),
                                                           int(name in SECTION44)))
    lines.append("};")
    lines.append("const ULONG WkW120Count = %d;" % len(names))
    lines.append("/* The 2000 opted-in set complete (design record 0042, section 4.6). */")
    lines.append("ULONG WkW120Complete2000 = %d;" % (1 if sets["2000"][2] else 0))
    write_file(os.path.join(out, "wkw120tab.c"), "\n".join(lines) + "\n")

    # The binding sets, for the reader of the build.
    lines = []
    for system in SYSTEMS:
        default, opted, complete = sets[system]
        lines.append("[%s] complete=%d" % (system, 1 if complete else 0))
        for name in sorted(opted):
            lines.append("%s %s %s" % ("default" if name in default else "option", name, opted[name]))
    write_file(os.path.join(out, "wkw120-sets.txt"), "".join(line + "\r\n" for line in lines))

    # The plain export list the VxD's list generator checks against, named so
    # that LINK's own WKW120.exp (the -implib export object) never overwrites
    # it on a case-insensitive build host.
    write_file(os.path.join(out, "wkw120-exports.txt"), "".join(n + "\r\n" for n in names + [DATA_EXPORT]))

    # The import table over the boot set.
    lines = ["; WKW120.SYS's boot import set, selected from wkw120.common by",
             "; src/installer/mkw120sys.py (design record 0039, section 3.4): one",
             "; import slot per pair, so that every boot import is in the image and",
             "; the 98-family lookup reads each bound address from its slot.", "",
             "        bits    32", "        section .rdata", ""]
    for module, name in common:
        lines.append("        extern  __imp__%s" % name)
    lines.append("")
    lines.append("WkW120ImpNames:")
    for i, (module, name) in enumerate(common):
        lines.append("WkW120ImpName%d:      db      '%s', 0" % (i, name))
    lines.append("")
    lines.append("        section .data")
    lines.append("        global  _WkW120Imports")
    lines.append("_WkW120Imports:")
    for i, (module, name) in enumerate(common):
        lines.append("        dd      WkW120ImpName%d" % i)
        lines.append("        dd      %d" % (0 if module == "ntoskrnl.exe" else 1))
        lines.append("        dd      __imp__%s" % name)
    lines.append("        dd      0")
    write_file(os.path.join(out, "wkw120imp.asm"), "\n".join(lines) + "\n")

    # The import-library .def files.
    by_module = {}
    for module, name in common:
        by_module.setdefault(module, []).append(name)
    for module in MODULES:
        lines = ["LIBRARY %s" % module, "EXPORTS"]
        lines.extend("    " + name + (" DATA" if name in BOOT_DATA[module] else "")
                     for name in by_module[module])
        stem = "ntoskrnl" if module == "ntoskrnl.exe" else "hal"
        write_file(os.path.join(out, stem + ".def"), "\n".join(lines) + "\n")

    return len(names) + 1, len(common)


# ---------------------------------------------------------------------------
# The linked image's export directory
# ---------------------------------------------------------------------------

def image_layout(data):
    if data[:2] != b"MZ":
        raise GenError("image: no MZ header")
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe:pe + 4] != b"PE\0\0":
        raise GenError("image: no PE signature")
    sections = struct.unpack_from("<H", data, pe + 6)[0]
    optional = struct.unpack_from("<H", data, pe + 20)[0]
    opt = pe + 24
    if struct.unpack_from("<H", data, opt)[0] != 0x10B:
        raise GenError("image: not PE32")
    table = opt + optional
    spans = [struct.unpack_from("<III", data, table + 40 * k + 12)
             for k in range(sections)]

    def offset(rva, size=1):
        for va, rawsize, raw in spans:
            relative = rva - va
            if 0 <= relative and relative + size <= rawsize and raw + relative + size <= len(data):
                return raw + relative
        raise GenError("image: RVA %#x outside section data" % rva)

    return opt, optional, offset


def image_exports(data):
    """The names of the export directory of a PE32 image."""
    def u32(o):
        return struct.unpack_from("<I", data, o)[0]

    try:
        opt, optional, offset = image_layout(data)
        if optional < 104:
            raise GenError("image: no export directory entry")
        export_rva = u32(opt + 96)
        if not export_rva:
            return []
        d = offset(export_rva, 40)
        count = u32(d + 24)
        names = offset(u32(d + 32), count * 4)
        out = []
        for k in range(count):
            at = offset(u32(names + 4 * k))
            end = data.index(b"\0", at)
            out.append(data[at:end].decode("ascii"))
        return out
    except (struct.error, ValueError) as e:
        raise GenError("image: malformed (%s)" % e)


def check_data_export(data):
    """Require a resident data cell with the VMM private address ceiling."""
    opt, optional, offset = image_layout(data)
    export_rva, export_size = struct.unpack_from("<II", data, opt + 96)
    exp = offset(export_rva, 40)
    functions, count, addresses, names, ordinals = struct.unpack_from("<5I", data, exp + 20)
    table = offset(names, 4 * count)
    ordinal_table = offset(ordinals, 2 * count)
    for index in range(count):
        at = offset(struct.unpack_from("<I", data, table + 4 * index)[0])
        if data[at:data.index(b"\0", at)] == DATA_EXPORT.encode("ascii"):
            ordinal = struct.unpack_from("<H", data, ordinal_table + 2 * index)[0]
            break
    else:
        raise GenError("image: missing " + DATA_EXPORT)
    if ordinal >= functions:
        raise GenError("image: invalid data export ordinal")
    rva = struct.unpack_from("<I", data, offset(addresses + 4 * ordinal, 4))[0]
    if export_rva <= rva < export_rva + export_size:
        raise GenError("image: forwarded data export")
    sections = struct.unpack_from("<H", data, opt - 18)[0]
    for index in range(sections):
        at = opt + optional + 40 * index
        va, raw_size = struct.unpack_from("<II", data, at + 12)
        if va <= rva and rva + 4 <= va + raw_size:
            flags = struct.unpack_from("<I", data, at + 36)[0]
            discardable, executable, writable = 0x02000000, 0x20000000, 0x80000000
            if flags & (discardable | executable | writable) or \
               struct.unpack_from("<I", data, offset(rva, 4))[0] != 0x7fffffff:
                raise GenError("image: invalid contents or section for " + DATA_EXPORT)
            return
    raise GenError("image: data export outside the image")


def check_boot_imports(data):
    """Check the IAT layout emitted by the supplement's two import libraries."""
    try:
        opt, optional, offset = image_layout(data)
        if optional < 200:
            raise GenError("image: no IAT directory entry")
        imports, size = struct.unpack_from("<II", data, opt + 104)
        iat, iat_size = struct.unpack_from("<II", data, opt + 192)
        if not imports or size < 40 or size % 20 or not iat or not iat_size or iat_size % 4:
            raise GenError("image: invalid import or IAT directory")
        offset(iat, iat_size)
        first = offset(imports, size)
        modules, ranges = [], []
        for pos in range(first, first + size - 20, 20):
            lookup, timestamp, chain, name, thunk = struct.unpack_from("<IIIII", data, pos)
            if not lookup or timestamp or chain or not name or not iat <= thunk < iat + iat_size:
                raise GenError("image: invalid boot import descriptor")
            start = offset(name)
            stop = data.index(b"\0", start)
            module = data[start:stop].decode("ascii").lower()
            modules.append(module)
            end = thunk
            while end < iat + iat_size:
                value = struct.unpack_from("<I", data, offset(end, 4))[0]
                expected = struct.unpack_from("<I", data, offset(lookup + end - thunk, 4))[0]
                if value != expected:
                    raise GenError("image: IAT and lookup differ at %#x" % end)
                end += 4
                if not value:
                    break
            else:
                raise GenError("image: unterminated IAT for %s" % module)
            ranges.append((thunk, end))
        if any(data[first + size - 20:first + size]):
            raise GenError("image: missing import descriptor terminator")
        next_slot = iat
        for start, end in sorted(ranges):
            if start != next_slot:
                raise GenError("image: IAT gap or overlap at %#x" % next_slot)
            next_slot = end
        if next_slot != iat + iat_size:
            raise GenError("image: uncovered IAT slots at %#x" % next_slot)
        if len(modules) != len(set(modules)):
            raise GenError("image: duplicate boot import module")
    except (struct.error, ValueError) as e:
        raise GenError("image: malformed (%s)" % e)


def check_image(data, listed):
    """None when the image exports exactly the listed names and the private
    exports, else what differs."""
    want = set(listed) | set(name for name, _ in PRIVATE)
    got = image_exports(data)
    if len(got) != len(set(got)):
        return "a name exported twice"
    missing, extra = sorted(want - set(got)), sorted(set(got) - want)
    if missing or extra:
        return "missing %s, not listed %s" % (", ".join(missing) or "none", ", ".join(extra) or "none")
    return None


def synthetic_image(names):
    """A PE32 image of one section holding an export directory of NAMES, for
    the self-test."""
    va, raw = 0x1000, 0x200
    strings = b""
    rvas = []
    base = 40 + 4 * len(names)
    for n in names:
        rvas.append(va + base + len(strings))
        strings += n.encode("ascii") + b"\0"
    section = bytearray(40) + b"".join(struct.pack("<I", r) for r in rvas) + strings
    struct.pack_into("<I", section, 24, len(names))
    struct.pack_into("<I", section, 32, va + 40)
    size = (len(section) + 0x1FF) & ~0x1FF
    section += bytes(size - len(section))
    head = bytearray(raw)
    head[0:2] = b"MZ"
    struct.pack_into("<I", head, 0x3C, 0x40)
    head[0x40:0x44] = b"PE\0\0"
    struct.pack_into("<HH", head, 0x44, 0x14C, 1)
    struct.pack_into("<H", head, 0x54, 224)
    struct.pack_into("<H", head, 0x58, 0x10B)
    struct.pack_into("<I", head, 0x58 + 96, va)
    e = 0x58 + 224
    struct.pack_into("<IIII", head, e + 8, size, va, size, raw)
    return bytes(head) + bytes(section)


def synthetic_data_export():
    """A PE32 export of a read-only cell, with a separate code section."""
    data = bytearray(synthetic_image([DATA_EXPORT]))
    opt, raw, va = 0x58, 0x200, 0x1000
    struct.pack_into("<H", data, 0x46, 2)
    struct.pack_into("<I", data, opt + 100, 0x80)
    struct.pack_into("<I", data, opt + 224 + 36, 0x40000040)
    struct.pack_into("<II", data, raw + 20, 1, 1)
    struct.pack_into("<I", data, raw + 28, va + 0x80)
    struct.pack_into("<I", data, raw + 36, va + 0x84)
    struct.pack_into("<I", data, raw + 0x80, va + 0x88)
    struct.pack_into("<I", data, raw + 0x88, 0x7fffffff)
    code_section = opt + 224 + 40
    struct.pack_into("<IIII", data, code_section + 8, 0x200, 0x2000, 0x200, len(data))
    struct.pack_into("<I", data, code_section + 36, 0x60000020)
    data.extend(struct.pack("<I", 0x7fffffff) + bytes(0x1fc))
    return data


def synthetic_imports():
    """An unbound PE32 image with two descriptors and two IAT ranges."""
    data = bytearray(synthetic_image(["A"]))
    opt, raw, va = 0x58, 0x200, 0x1000
    struct.pack_into("<II", data, opt + 104, va + 0x80, 60)
    struct.pack_into("<II", data, opt + 192, va + 0xD0, 16)
    struct.pack_into("<IIIII", data, raw + 0x80, va + 0xC0, 0, 0, va + 0xE0, va + 0xD0)
    struct.pack_into("<IIIII", data, raw + 0x94, va + 0xC8, 0, 0, va + 0xF0, va + 0xD8)
    for start in (0xC0, 0xD0):
        struct.pack_into("<IIII", data, raw + start, va + 0x110, 0, va + 0x118, 0)
    data[raw + 0xE0:raw + 0xEC] = b"ntoskrnl.exe"
    data[raw + 0xF0:raw + 0xF7] = b"hal.dll"
    data[raw + 0x112:raw + 0x114] = b"X\0"
    data[raw + 0x11A:raw + 0x11C] = b"Y\0"
    return data


# ---------------------------------------------------------------------------
# Self-test
# ---------------------------------------------------------------------------

def override_out_of_98(rows):
    """None of the section 4.4 names may be supplied on the 98 family by a
    form (record 0042, section 4.3): each row it has records none there."""
    by_name = {}
    for r in rows:
        by_name.setdefault(r["Name"], r)
    for name in SECTION44 | OVERRIDE_EXTRA:
        r = by_name.get(name)
        if r is None:
            continue
        for st in STATES[:3]:
            if r[st] in SUPPLIED:
                return False
    return True


def selftest():
    from unittest.mock import patch
    import tempfile
    head = ("Module,Name,98 FE,98 SE,ME,2000 RTM,2000 SP1,2000 SP3,2000 SP4,Kind,Over,Tree,"
            "State 98 FE,State 98 SE,State ME,State 2000,Why,Approx\r\n")

    def native_of(t, body):
        path = os.path.join(t, "native.csv")
        with open(path, "w", newline="") as f:
            f.write(head + body)
        return read_native(path)

    with tempfile.TemporaryDirectory() as t:
        good = ("NTOSKRNL.EXE,IoForm,absent,present,present,present,present,present,present,portable,KeX,kernel/wkw120.c,exact,-,-,-,a,-\r\n"
                "NTOSKRNL.EXE,IoTable,absent,present,present,present,present,present,present,portable,KeX,kernel/wdmrtl.c,exact,-,-,-,b,-\r\n"
                "HAL.DLL,HalForm,absent,present,present,present,present,present,present,portable,hal:KfX,kernel/wkw120.c,exact,-,-,-,c,-\r\n"
                "NTOSKRNL.EXE,IoLock,absent,present,present,present,present,present,present,portable,KeX,kernel/remove_lock.c,exact,-,-,-,d,-\r\n"
                "NTOSKRNL.EXE,IoApprox,absent,absent,absent,absent,absent,absent,absent,system-object,-,-,none,none,none,none,g,kernel/wkw120opt.c\r\n"
                "NTOSKRNL.EXE,MmVerify,absent,absent,absent,absent,absent,absent,absent,system-object,-,kernel/wdmsvc.c,exact,exact,exact,none,h,kernel/wkw120opt.c\r\n")
        common = os.path.join(t, "common.txt")
        with open(common, "w", newline="") as f:
            f.write("ntoskrnl.exe KeX\r\nhal.dll KfX\r\n")
        out = os.path.join(t, "out")
        os.makedirs(out)
        rows = native_of(t, good)
        common_rows = read_common(common)
        got = gen(rows, common_rows, out)
        if got != (8 + len(OVERRIDE_EXTRA), 2):
            return "counts %r" % (got,)

        def text(name):
            with open(os.path.join(out, name), newline="") as f:
                return f.read()

        with open(os.path.join(out, "wkw120-exports.txt"), "rb") as f:
            exp = f.read()
        if exp != (b"HalForm\r\nIoApprox\r\nIoForm\r\nIoLock\r\nIoTable\r\nMmVerify\r\nIoIsWdmVersionAvailable\r\n" +
                   b"".join(n.encode("ascii") + b"\r\n" for n in sorted(OVERRIDE_EXTRA) + [DATA_EXPORT])):
            return "export list %r" % exp
        # No ordinals: the stub's import library then binds by name, so a
        # changed export set never moves an adopted driver's binding.
        if "    HalForm=W120X_HalForm\n" not in text("wkw120.def") or \
           "    IoIsWdmVersionAvailable=W120X_IoIsWdmVersionAvailable\n" not in text("wkw120.def") or \
           "    IoConnectInterrupt=W120X_IoConnectInterrupt\n" not in text("wkw120.def") or \
           "    WkW120Initialize=_WkW120Initialize@0\n" not in text("wkw120.def") or \
           "    MmHighestUserAddress=WkW120HighestUserAddress DATA\n" not in text("wkw120.def") or \
           DATA_EXPORT in text("wkw120x.asm") or " @" in text("wkw120.def"):
            return "def %r" % text("wkw120.def")
        if "jmp     dword [_W120Target + 4*0]" not in text("wkw120x.asm") or \
           "jmp     dword [_W120Target + 4*6]" not in text("wkw120x.asm"):
            return "thunks"
        tab = text("wkw120tab.c")
        if '    { "HalForm", 1, 0, 0, 0 },' not in tab or \
           '    { "IoTable", 0, 0, 0, 0 },' not in tab or \
           '    { "IoApprox", 2, 0, 3, 0 },' not in tab or \
           '    { "MmVerify", 0, 0, 2, 0 },' not in tab or \
           '    { "IoIsWdmVersionAvailable", 1, 0, 0, 1 },' not in tab or \
           '    { "IoConnectInterrupt", 1, 1, 0, 1 },' not in tab or \
           "PVOID W120Target[%d];" % (7 + len(OVERRIDE_EXTRA)) not in tab:
            return "table"
        if "ULONG WkW120Complete2000 = 1;" not in tab:
            return "the 2000 set not marked complete"
        sets = text("wkw120-sets.txt")
        if "[98 FE] complete=1\r\n" not in sets or "option IoApprox kernel/wkw120opt.c\r\n" not in sets or \
           "default MmVerify kernel/wdmsvc.c\r\n" not in sets or "option MmVerify kernel/wkw120opt.c\r\n" not in sets:
            return "sets %r" % sets
        if "__imp__KeX" not in text("wkw120imp.asm") or \
           "dd      1" not in text("wkw120imp.asm") or \
           "_WkW120Imports:" not in text("wkw120imp.asm"):
            return "imports"
        if "LIBRARY ntoskrnl.exe" not in text("ntoskrnl.def") or \
           "LIBRARY hal.dll" not in text("hal.def"):
            return "import defs"
        # A section 4.4 name is a form of wkw120.c answered on 2000 and an
        # override there, its 98-family approximation kept, and stays out of
        # the 98-family list.
        rows = native_of(t, "NTOSKRNL.EXE,IoFreeErrorLogEntry,absent,absent,absent,absent,absent,absent,absent,"
                            "system-object,-,kernel/wkw120.c,none,none,none,exact,e,kernel/wkw120opt.c\r\n")
        if not override_out_of_98(rows):
            return "a section 4.4 name with a 98 state is in the 98-family list"
        if gen(rows, common_rows, out) != (3 + len(OVERRIDE_EXTRA), 2):
            return "did not export a section 4.4 name"
        if '    { "IoFreeErrorLogEntry", 1, 1, 1, 1 },' not in text("wkw120tab.c") or \
           "ULONG WkW120Complete2000 = 1;" not in text("wkw120tab.c"):
            return "the section 4.4 name's row %r" % text("wkw120tab.c")
        # A name with no form and no approximation is refused.
        rows = native_of(t, "NTOSKRNL.EXE,IoNoForm,absent,absent,absent,absent,absent,absent,absent,"
                            "system-object,-,-,none,none,none,exact,e,-\r\n")
        if not _refused(gen, rows, common_rows, out):
            return "took a name with no form and no approximation"
        # The maintainer-approved event-state form is bound on all three systems.
        rows = native_of(t, "NTOSKRNL.EXE,KeReadStateEvent,absent,absent,absent,present,present,present,present,"
                            "system-object,-,kernel/wkw120.c,partial,partial,partial,-,r,-\r\n")
        sets = binding_sets(rows, ["KeReadStateEvent"])
        for system in SYSTEMS[:3]:
            default, opted, complete = sets[system]
            if default != {"KeReadStateEvent": "kernel/wkw120.c"} or opted != default or not complete:
                return "the approved event-state form is missing on " + system
        # A held name is bound on no 98-family system and leaves its set
        # incomplete.
        rows = native_of(t, "NTOSKRNL.EXE,IoTestHeld,absent,absent,absent,present,present,present,present,"
                            "system-object,-,kernel/wkw120.c,exact,exact,exact,-,r,-\r\n")
        with patch.dict(globals(), HELD98=frozenset({"IoTestHeld"})):
            sets = binding_sets(rows, ["IoTestHeld"])
        if any(sets[system] != ({}, {}, False) for system in SYSTEMS[:3]):
            return "a held name bound or its set complete"
        # The wdmcpu.c name is a form of wkw120.c and is exported.
        rows = native_of(t, "NTOSKRNL.EXE,ExIsProcessorFeaturePresent,absent,absent,absent,present,present,present,present,"
                            "portable,-,kernel/wdmcpu.c,exact,exact,exact,-,f,-\r\n")
        if gen(rows, common_rows, out) != (3 + len(OVERRIDE_EXTRA), 2):
            return "did not export a wdmcpu.c name"
        # An Over name outside the boot import set is refused.
        rows = native_of(t, "NTOSKRNL.EXE,IoForm,absent,present,present,present,present,present,present,"
                            "portable,KeMissing,kernel/wkw120.c,exact,-,-,-,a,-\r\n")
        if not _refused(gen, rows, common_rows, out):
            return "took an Over name outside the boot import set"
        excluded = native_of(t, good.replace(",KeX,", ",IoWMIWriteEvent,", 1))
        if not _refused(gen, excluded, common_rows + [("ntoskrnl.exe", "IoWMIWriteEvent")], out):
            return "a supplied row depends on an excluded WMI forwarder"

        # A set name the export list lacks is refused.
        rows = native_of(t, good)
        names = [n for n, r in exported_rows(rows)] + [LEVEL]
        if not _refused(binding_sets, rows, [n for n in names if n != "IoApprox"]):
            return "took a set name not exported"
    # Use the same list inputs as the VxD build, including further entries.
    # The Windows 2000 binding sets still describe the routine inventory.
    tracked = read_native(NATIVE)
    tracked_common = read_common(COMMON)
    exported = [n for n, r in exported_rows(tracked)] + [LEVEL]
    sys.path.insert(0, HERE)
    try:
        import wkw120list
    finally:
        sys.path.pop(0)
    if not override_out_of_98(tracked):
        return "an override name is in the 98-family list"
    if HELD98 or wkw120list.WAIT_READING:
        return "a question 502 reading gate remains"
    entries98 = [e for e in wkw120list.names() if e["library"].upper() == "WKW120.SYS"]
    data_entries = [e for e in entries98 if e["name"] == DATA_EXPORT]
    if len(data_entries) != 1 or data_entries[0]["module"] != "ntoskrnl.exe":
        return "the 98-family list lacks the kernel data export"
    names98 = {e["name"] for e in entries98}
    if len(names98) != 155 or len(entries98) != len(names98):
        return "the 98-family supplement list does not have 155 distinct names"
    if len(exported) != 155:
        return "the routine set is %d names, not 155" % len(exported)
    sets = binding_sets(tracked, exported)
    if tuple(sets[s][2] for s in SYSTEMS[:3]) != (True, False, False):
        return "the 98-family opted-in sets must be complete on FE only"
    if not sets["2000"][2]:
        return "the 2000 set not complete with the section 4.4 forms"
    if len([n for n in sets["2000"][1] if sets["2000"][1][n] == APPROX_FILE]) != 26:
        return "the 2000 option names are not 26"
    # The linked image's check: an image exporting the list and the private
    # exports taken; one missing a listed name, one with a name not listed,
    # and one with no export directory refused.
    private = [name for name, _ in PRIVATE]
    if check_image(synthetic_image(exported + private), exported) is not None:
        return "an image exporting the list refused"
    if image_exports(synthetic_image(["A", "Bc"])) != ["A", "Bc"]:
        return "the export directory misread"
    if check_image(synthetic_image([n for n in exported if n != "CmRegisterCallback"] + private), exported) is None:
        return "an image missing a listed name taken"
    if check_image(synthetic_image(exported + private + ["Extra"]), exported) is None:
        return "an image with a name not listed taken"
    if check_image(synthetic_image([]), exported) is None:
        return "an image with no export taken"
    image = synthetic_imports()
    check_boot_imports(image)
    for offset, word, error in (
        (0x58 + 196, 20, "uncovered IAT slots"),
        (0x200 + 0xD0, 0x1118, "IAT and lookup differ"),
        (0x200 + 0xD4, 0x1110, "IAT and lookup differ"),
        (0x200 + 0xA0, 0x10E0, "duplicate boot import module"),
    ):
        changed = bytearray(image)
        struct.pack_into("<I", changed, offset, word)
        try:
            check_boot_imports(changed)
        except GenError as failure:
            if error in str(failure):
                continue
        return "boot import check did not identify " + error
    data_image = synthetic_data_export()
    check_data_export(data_image)
    for offset, word, error in (
        (0x280, 0x2000, "invalid contents or section"),
        (0x280, 0x1040, "forwarded data export"),
        (0x288, 0, "invalid contents or section"),
        (0x58 + 224 + 36, 0xC0000040, "invalid contents or section"),
        (0x58 + 224 + 36, 0x42000040, "invalid contents or section"),
    ):
        changed = bytearray(data_image)
        struct.pack_into("<I", changed, offset, word)
        try:
            check_data_export(changed)
        except GenError as failure:
            if error in str(failure):
                continue
        return "data export check did not identify " + error

    with tempfile.TemporaryDirectory() as t:
        _, count = gen(tracked, tracked_common, t)
        with open(os.path.join(t, "wkw120-exports.txt"), encoding="ascii") as f:
            missing = names98 - set(f.read().splitlines())
        if missing:
            return "98-family bindings missing from the export list: " + ", ".join(sorted(missing))
        if count != 397:
            return "boot import set is %d pairs, wanted 397" % count
        for module, expected in (("ntoskrnl", 360), ("hal", 37)):
            with open(os.path.join(t, module + ".def"), encoding="ascii") as f:
                names = f.read().splitlines()[2:]
            if len(names) != expected:
                return "%s boot import definition has %d names, wanted %d" % (module, len(names), expected)
        for generated in ("ntoskrnl.def", "wkw120imp.asm"):
            with open(os.path.join(t, generated), encoding="ascii") as f:
                text = f.read()
            for name in ("IoWMIAllocateInstanceIds", "IoWMIRegistrationControl",
                         "IoWMISuggestInstanceName", "IoWMIWriteEvent"):
                if name in text:
                    return "%s includes %s, which cannot bind at boot" % (generated, name)
    return None


def _refused(fn, *args):
    try:
        fn(*args)
    except GenError:
        return True
    return False


def main(argv):
    if argv[1:] in (["selftest"], ["--self-test"]):
        failed = selftest()
        if failed:
            print("mkw120sys selftest FAILED: %s" % failed)
            return 1
        print("mkw120sys selftest passed")
        return 0
    ap = argparse.ArgumentParser(description="Generates WKW120.SYS's tables.")
    ap.add_argument("--native", default=NATIVE)
    ap.add_argument("--common", default=COMMON)
    ap.add_argument("--out", default=OUT)
    ap.add_argument("--check-image")
    a = ap.parse_args(argv[1:])
    if a.check_image:
        try:
            with open(os.path.join(a.out, "wkw120-exports.txt"), encoding="ascii") as f:
                listed = [line.strip() for line in f if line.strip()]
            with open(a.check_image, "rb") as f:
                data = f.read()
            check_boot_imports(data)
            check_data_export(data)
            failed = check_image(data, listed)
        except (OSError, GenError) as e:
            failed = str(e)
        if failed:
            print("mkw120sys: %s failed the linked-image check: %s" % (a.check_image, failed))
            return 1
        print("mkw120sys: %s covers its boot IAT and exports the %d listed names and the private exports" % (a.check_image, len(listed)))
        return 0
    try:
        os.makedirs(a.out, exist_ok=True)
        names, imports = gen(read_native(a.native), read_common(a.common), a.out)
    except GenError as e:
        print("mkw120sys FAILED: %s" % e)
        return 1
    print("mkw120sys: %d exports, %d imports to %s" % (names, imports, a.out))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
