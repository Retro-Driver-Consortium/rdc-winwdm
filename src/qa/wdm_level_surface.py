"""The WDM import surface of a driver kit's wdm.lib, each backend's cover of it,
and the checks of the level each backend reports.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later

A WDM driver links against its kit's wdm.lib, so the names that library
imports from NTOSKRNL.EXE and HAL.DLL are the names a driver of that kit's
level can import (design record 0005). This reads them from the library
itself (no header is parsed and nothing of the kit is copied) and sets them
beside the names each backend of this tree supplies:

  vmm   WINWDM.386's second stage: every name of a WK_EXPORT table in
        src/kernel/vxd_*.c and of kernelExports in src/kernel/vxd_loader.c,
        and of the portable files of SHARED that the VMM backend links
  host  WDMHOST.SYS: every name of a WH_EXPORT table in src/host/*.c and of
        the portable files of SHARED that the host links, the names the host
        links to its own code before the kernel's; the approximations of
        WhApproximateExports only where the user's opt-in is read (design
        record 0040, section 5.2)

Usage, from src/:
  python3 qa/wdm_level_surface.py surface WDM.LIB [WDM.LIB ...]
  python3 qa/wdm_level_surface.py cover LEVEL-WDM.LIB FLOOR-WDM.LIB OUT.csv
  python3 qa/wdm_level_surface.py resolve EXPORTS CSV
  python3 qa/wdm_level_surface.py levelcheck
  python3 qa/wdm_level_surface.py names WDM.LIB PREFIX [vmm]
  python3 qa/wdm_level_surface.py selftest

cover writes the form of docs/testing/wdm-120-surface/wdm120-surface.csv: one
row per name of the level's library (the Windows XP DDK's, WDM 1.20), its
module, whether the floor's library (the Windows 2000 DDK's, WDM 1.10) has it
too, whether each backend's tables have it, and where WDMHOST.SYS finds it on
NT 3.1, 3.5, 3.51 and 4.0. Those four columns are not read from a library:
they are carried over by name from the OUT.csv that cover replaces, and a
name OUT.csv has no row for gets "unread". resolve rewrites the four columns
of CSV from the systems' own files, EXPORTS being the folder that
host_resolve.py --exports takes: "system", "host" or "missing", in that
script's order of resolution. The readiness list identifies the host's
partial implementations, including those available only with the option.

levelcheck is the surface check and the readiness gate of design record 0040,
section 5, which make check runs. It reads the tracked surface CSV, the
tracked readiness list docs/testing/wdm-120-surface/wdm120-state.csv, the WDM
1.0 floor of docs/testing/wdm-10-surface/coverage.csv (design record 0022),
the backends' tables, and the levels in their headers: WK_WDM_IMPLEMENTED
and WK_WDM_IMPLEMENTED_OPTED (src/kernel/vxd_host.h; 0x100 where the opted
level is not defined), WH_WDM_MAJOR with WH_WDM_MINOR and
WH_WDM_MINOR_OPTED (src/host/htree.h; 0x10 where the opted level is not
defined). It fails when a header states a level whose names are not all
there (on the VMM, in a table, and for the opted level in the tables with
WkApproximateExports; on the host, in a table or the system's on all
four NT releases by the CSV), when the CSV or the list disagrees with the
tables, and when a header states 1.20 while a row of that backend is not
ready: on the VMM and for WH_WDM_MINOR every row exact, for
WK_WDM_IMPLEMENTED_OPTED and WH_WDM_MINOR_OPTED every row exact or carrying
"option". It checks names and what the records say of them, not the code
behind a name.

names writes PREFIX_names.h, PREFIX_ntoskrnl.def and PREFIX_hal.def, the
import lists of a test driver that imports every name, or with vmm every name
the VMM backend supplies (its loader refuses an image with a missing import).
"""
import ast
import csv
import os
import re
import shutil
import struct
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import host_resolve

SRC = Path(__file__).resolve().parents[1]
SURFACE_CSV = SRC.parent / "docs" / "testing" / "wdm-120-surface" / "wdm120-surface.csv"
STATE_CSV = SRC.parent / "docs" / "testing" / "wdm-120-surface" / "wdm120-state.csv"
FLOOR10_CSV = SRC.parent / "docs" / "testing" / "wdm-10-surface" / "coverage.csv"
# The names of the Windows XP DDK's wdm.lib (docs/testing/wdm-120-ndis51-gap.md, section 2).
LEVEL_ROWS = 466


def ar_members(data):
    """Yield (name, body) of each member of a COFF archive, the linker members skipped."""
    if data[:8] != b"!<arch>\n":
        raise ValueError("not an archive")
    pos = 8
    while pos + 60 <= len(data):
        header = data[pos:pos + 60]
        name = header[:16].decode("ascii", "replace").strip()
        size = int(header[48:58].decode("ascii").strip())
        body = data[pos + 60:pos + 60 + size]
        pos += 60 + size + (size & 1)
        if name in ("/", "//"):
            continue
        yield name, body


def import_of(body):
    """Return (dll, name) of an import member, or None.

    Two forms: the short import object (signature 0, FFFF), whose name and
    DLL follow its 20-byte header; and the long form the older linkers wrote,
    a COFF object whose .idata$6 section holds the hint and the name and
    whose archive member is named for the DLL."""
    if len(body) >= 20:
        sig1, sig2 = struct.unpack_from("<HH", body, 0)
        if sig1 == 0 and sig2 == 0xFFFF:
            size, = struct.unpack_from("<I", body, 12)
            ntype, = struct.unpack_from("<H", body, 18)
            strings = body[20:20 + size].split(b"\0")
            symbol, dll = strings[0].decode("ascii"), strings[1].decode("ascii")
            kind = (ntype >> 2) & 7
            return dll.upper(), undecorate(symbol, kind)
    if len(body) < 20:
        return None
    machine, nsect = struct.unpack_from("<HH", body, 0)
    optsize, = struct.unpack_from("<H", body, 16)
    if machine != 0x14C:
        return None
    found = None
    for i in range(nsect):
        off = 20 + optsize + 40 * i
        sname = body[off:off + 8].rstrip(b"\0")
        rsize, rptr = struct.unpack_from("<II", body, off + 16)
        # The import descriptor (.idata$2) and the null thunk (.idata$3)
        # are members too; their .idata$6 is the DLL's name, not an import.
        if sname in (b".idata$2", b".idata$3"):
            return None
        if sname == b".idata$6" and rsize > 2:
            raw = body[rptr + 2:rptr + rsize]
            found = None, raw.split(b"\0")[0].decode("ascii")
    return found


def undecorate(symbol, kind):
    """The export name of a short import object's symbol, by its name type:
    0 ordinal, 1 the symbol as is, 2 no prefix, 3 no prefix and no @n."""
    if kind == 1:
        return symbol
    if symbol[:1] in "_@?":
        symbol = symbol[1:]
    if kind == 3:
        symbol = symbol.split("@")[0]
    return symbol


def surface(path):
    """The set of (MODULE, name) a wdm.lib imports."""
    data = Path(path).read_bytes()
    result = set()
    for member, body in ar_members(data):
        found = import_of(body)
        if not found:
            continue
        dll, name = found
        if dll is None:
            dll = member.rstrip("/").upper()
        if dll in ("NTOSKRNL.EXE", "HAL.DLL") and name:
            result.add((dll, name))
    return result


TABLE = re.compile(r"(?:static\s+)?(?:const\s+)?(WK_EXPORT|WH_EXPORT|WK_RTL_EXPORT|EXPORT)\s+(\w+)\s*\[\s*\]\s*=\s*\{(.*?)\n[ \t]*\};",
                   re.S)
# An entry is { "Name", ... } or, in the host's tables, E("Name", ...).
ENTRY = re.compile(r"(?:\{|\bE\()\s*\"([A-Za-z_][\w@]*)\"\s*,")
VMM_KINDS = ("WK_EXPORT", "WK_RTL_EXPORT", "EXPORT")
HOST_KINDS = ("WH_EXPORT", "WK_RTL_EXPORT")


def table_names(paths, kinds, skip=()):
    """Names of every export table of the given kinds in the given files."""
    names = set()
    for path in paths:
        text = Path(path).read_text(encoding="ascii", errors="replace")
        for kind, table, body in TABLE.findall(text):
            if kind in kinds and table not in skip:
                names.update(ENTRY.findall(body))
    return names


# The portable files whose tables a backend links, each with the backends
# whose build links it (src/installer/build_msvc.py: group_vmm for
# WINWDM.386, group_host for WDMHOST.SYS); shared_links checks the two agree.
# Design record 0040 adds kernel/wdmcpu.c, wdmsd.c and devqueue.c as each
# comes in.
SHARED = {
    "kernel/usbd_legacy.c": ("vmm",),
    "kernel/wdmrtl.c": ("vmm", "host"),
    "kernel/wdmsd.c": ("vmm", "host"),
    "kernel/wdmsvc.c": ("vmm", "host"),
    "kernel/wdmext.c": ("vmm", "host"),
    "kernel/wdmrange.c": ("vmm", "host"),
    "kernel/wdm600.c": ("vmm",),
    "kernel/wdmcpu.c": ("vmm", "host"),
}
# The function of build_msvc.py that compiles each backend's objects.
BUILDERS = {"vmm": "group_vmm", "host": "group_host"}


def shared_files(backend, src=SRC, shared=None):
    shared = SHARED if shared is None else shared
    return [Path(src) / path for path, backends in sorted(shared.items()) if backend in backends]


# The approximations the VMM opt-in binds (record 0042, section 3.5): read
# only for the opted-in level, never for the default one, as the host's.
VMM_APPROXIMATE = ("WkApproximateExports", "WkMemoryApproximateExports")
# The stage-2 USBD.SYS fallback exports belong to that module (record 0073).
VMM_OTHER = ("WkUsbdExports",)
# The 6.00 tier is outside both binding sets of the 1.20 surface.
VMM_600 = ("Wk600Exports", "Wk95ReasonExports", "Wk95FileExports")
# The common level and historical audit span all VMM platforms. These
# resolver overrides are checked by the Windows 95 loader fixture.
VMM_95_ONLY = ("WkVxd95RangeExports", "WkVxd95AnsiExports")


def vmm_names(src=SRC, shared=None, opted=False):
    files = sorted((Path(src) / "kernel").glob("vxd_*.c"))
    skip = VMM_OTHER + VMM_600 + VMM_95_ONLY
    if not opted:
        skip += VMM_APPROXIMATE
    return table_names(files + shared_files("vmm", src, shared), VMM_KINDS, skip)


# The host's tables that are not resolution tables for ntoskrnl.exe or
# hal.dll: the class modules' exports, looked up by their own module names.
HOST_OTHER = ("WhPortClsExports", "WhKsExports", "WhUsbdExports")
# The approximations the opt-in binds (design record 0040, section 5.2):
# read only for the opted-in level, never for the host's default one.
HOST_APPROXIMATE = ("WhApproximateExports",)
# Wrappers resolved ahead of the kernel's own export on NT 3.1 and 3.50 only
# (record 0077, section 6): they add no name to the host's level surface,
# the kernel supplies them everywhere; host_resolve.py models the precedence.
# The early-NT timer family is separately qualified and does not promote
# a reported WDM level. Its ordinary handle partners already have providers.
HOST_WRAP = ("WhEarlyContiguousOverride", "WhTimerExports")


def host_level_guards(src):
    """Names whose absence lowers the runtime claim, and the minimum level
    at which the loader requires each one (design record 0097)."""
    path = Path(src) / "host" / "hload.c"
    if not path.is_file():
        return {}
    source = path.read_text(encoding="ascii")
    guards = {}
    for table, level in (("Floor", 0x100), ("110", 0x110), ("120", 0x120)):
        guard = re.search(r"whLevel" + table + r"Imports\[\] = \{(.*?)\};", source, re.S)
        use = "levelImportsPresent(whLevel%sImports)" % table
        if guard and use in source:
            guards.update((name, level) for name in re.findall(r'"(\w+)"', guard[1]))
    return guards


def host_names(src=SRC, shared=None, opted=False):
    files = sorted((Path(src) / "host").glob("*.c"))
    # This surface reads the default and 1.20 modes.
    skip = HOST_OTHER + HOST_WRAP + ("WhWdm600Exports",)
    if not opted:
        skip += HOST_APPROXIMATE
    resolver = Path(src) / "host" / "hexport.c"
    conditional = set()
    if resolver.is_file():
        text = resolver.read_text(encoding="ascii")
        conditional.update(re.findall(r'sameImport\(name, "(\w+)"\) && \(p = WhNt3RegionOverride', text))
        conditional.update(re.findall(r'sameImport\(name, "(\w+)"\)\)\s+return WhNt31\w+Routine\(\);', text))
        conditional.update(re.findall(r'sameImport\(name, "(\w+)"\)\)\s+return WhLegacyTimerInitializer', text))
        conditional.update(re.findall(
            r'!WhStrICmp\(name, "(\w+)"\)\) return (?:WhXpPulseEvent|WhFlushQueuedDpcsRoutine)\(\);',
            text))
    timers = Path(src) / "host" / "hkernel.c"
    if timers.is_file():
        conditional.update(re.findall(r'!WhStrICmp\(name, "(KeCancelTimer|KeSetTimer)"\)',
                                      timers.read_text(encoding="ascii")))
    security = Path(src) / "host" / "hsecurity.c"
    if security.is_file():
        conditional.update(re.findall(r'!WhStrICmp\(name, "(\w+)"\)', security.read_text(encoding="ascii")))
    names = table_names(files + shared_files("host", src, shared), HOST_KINDS, skip) | conditional
    names.discard("KeRevertToUserAffinityThread")
    if not opted:
        names.discard("RtlGetVersion")
    return names


def build_links(src=SRC):
    """{backend: set of "kernel/NAME.c"} the backend's build compiles, read
    from build_msvc.py's text (it is not run): each "kernel/NAME.c" string in
    the backend's function or in a class list it names, and each NAME a
    comprehension of the function makes into "kernel/%s.c"."""
    tree = ast.parse((Path(src) / "installer" / "build_msvc.py").read_text(encoding="ascii"))
    lists, functions = {}, {}
    for cls in (n for n in ast.walk(tree) if isinstance(n, ast.ClassDef)):
        for item in cls.body:
            if isinstance(item, ast.Assign) and len(item.targets) == 1 and isinstance(item.targets[0], ast.Name):
                lists[item.targets[0].id] = item.value
            elif isinstance(item, ast.FunctionDef):
                functions[item.name] = item

    def listed(node):
        return lists[node.attr] if isinstance(node, ast.Attribute) and node.attr in lists else node

    def strings(node):
        return {c.value for c in ast.walk(node) if isinstance(c, ast.Constant) and isinstance(c.value, str)}

    result = {}
    for backend, function in BUILDERS.items():
        if function not in functions:
            raise ValueError("build_msvc.py has no %s" % function)
        # The function and every method of the class it calls as self.NAME(...), to any depth
        # (group_host hands its compile list to host(), which a second image shares).
        bodies, todo = [], [functions[function]]
        while todo:
            fn = todo.pop()
            if fn in bodies:
                continue
            bodies.append(fn)
            for call in (n for n in ast.walk(fn) if isinstance(n, ast.Call)):
                f = call.func
                if (isinstance(f, ast.Attribute) and isinstance(f.value, ast.Name) and f.value.id == "self"
                        and f.attr in functions and f.attr not in BUILDERS.values()):
                    todo.append(functions[f.attr])
        nodes = list(bodies) + [lists[a.attr] for fn in bodies for a in ast.walk(fn)
                                if isinstance(a, ast.Attribute) and a.attr in lists]
        files = {s for n in nodes for s in strings(n) if re.fullmatch(r"kernel/\w+\.c", s)}
        # [... 'kernel/%s.c' % n ... for n in NAMES]: each of NAMES, a literal or a class list.
        for comp in (n for fn in bodies for n in ast.walk(fn) if isinstance(n, (ast.ListComp, ast.GeneratorExp))):
            if "kernel/%s.c" in strings(comp.elt):
                for gen in comp.generators:
                    files |= {"kernel/%s.c" % s for s in strings(listed(gen.iter)) if re.fullmatch(r"\w+", s)}
        result[backend] = files
    return result


def shared_links(src=SRC, shared=None):
    """Where SHARED and the build disagree: a portable file named for a
    backend whose build does not link it, or one with export tables that a
    backend links and SHARED does not name for it."""
    shared = SHARED if shared is None else shared
    links = build_links(src)
    failures = []
    for path, backends in sorted(shared.items()):
        if not (Path(src) / path).is_file():
            failures.append("SHARED names %s, which does not exist" % path)
        for backend in backends:
            if backend not in BUILDERS:
                failures.append("SHARED names %s for %s, not a backend" % (path, backend))
            elif path not in links[backend]:
                failures.append("SHARED names %s for %s, whose build (%s) does not link it"
                                % (path, backend, BUILDERS[backend]))
    for file in sorted((Path(src) / "kernel").glob("*.c")):
        path = "kernel/" + file.name
        if file.name.startswith("vxd_"):
            continue
        text = file.read_text(encoding="ascii", errors="replace")
        for backend, kinds in (("vmm", VMM_KINDS), ("host", HOST_KINDS)):
            tables = [t for kind, t, _ in TABLE.findall(text) if kind in kinds]
            if tables and path in links[backend] and backend not in shared.get(path, ()):
                failures.append("the build links %s for %s, whose tables (%s) SHARED does not name for it"
                                % (path, backend, ", ".join(tables)))
    return failures


SURFACE_HEADER = ["Module", "Name", "In the 1.10 wdm.lib", "WINWDM.386 stage 2", "WDMHOST.SYS table",
                  "NT 3.1", "NT 3.5", "NT 3.51", "NT 4.0"]
NT_COLUMNS = SURFACE_HEADER[5:]
NT_SYSTEMS = dict(zip(NT_COLUMNS, ("nt31", "nt35", "nt351", "nt40")))
NT_VALUES = ("system", "host", "partial", "missing", "unread")
STATE_HEADER = ["Module", "Name", "VMM", "VMM record", "VMM approved", "Host", "Host record", "Host approved"]
STATES = ("exact", "partial", "missing")
QUESTION = re.compile(r"question \d+")


def read_csv(path):
    with open(path, newline="", encoding="ascii") as f:
        rows = list(csv.reader(f))
    if not rows:
        raise ValueError("%s is empty" % path)
    return rows[0], rows[1:]


def write_csv(path, header, rows):
    with open(path, "w", newline="", encoding="ascii") as f:
        w = csv.writer(f, lineterminator="\r\n")
        w.writerow(header)
        w.writerows(rows)


def cover(level, floor, out, src=SRC, shared=None):
    top = surface(level)
    base = {name for _, name in surface(floor)}
    vmm, host = vmm_names(src, shared), host_names(src, shared)
    carried = {}
    if Path(out).is_file():
        header, old = read_csv(out)
        at = [header.index(c) if c in header else None for c in NT_COLUMNS]
        for row in old:
            carried[(row[0].upper(), row[1])] = [row[i] if i is not None and i < len(row) else "unread" for i in at]
    rows = []
    for dll, name in sorted(top, key=lambda r: (r[1].lower(), r[0])):
        rows.append([dll, name, "yes" if name in base else "", "yes" if name in vmm else "",
                     "yes" if name in host else ""] + carried.get((dll, name), ["unread"] * len(NT_COLUMNS)))
    write_csv(out, SURFACE_HEADER, rows)
    n = len(rows)
    return ("names %d, in the floor %d, vmm %d, host table %d, NT columns carried %d, unread %d" % (
        n, sum(1 for r in rows if r[2]), sum(1 for r in rows if r[3]), sum(1 for r in rows if r[4]),
        sum(1 for r in rows if (r[0], r[1]) in carried), sum(1 for r in rows if (r[0], r[1]) not in carried)))


def resolve(exports, path, src=SRC, state=None):
    """Rewrite the four NT columns of the CSV at path by host_resolve.py's
    order over the systems' files in exports and the host's tables of src."""
    saved = host_resolve.HOST, host_resolve.KERNEL
    host_resolve.HOST, host_resolve.KERNEL = str(Path(src) / "host"), str(Path(src) / "kernel")
    try:
        header, rows = read_csv(path)
        if header != SURFACE_HEADER:
            raise SystemExit("%s: not the surface form (run cover first)" % path)
        full = ["%s!%s" % (row[0].lower(), row[1]) for row in rows]
        where = host_resolve.resolve(str(exports), full)
    finally:
        host_resolve.HOST, host_resolve.KERNEL = saved
    partial, optional = set(), set()
    if state is not None:
        partial = {(r[0], r[1]) for r in read_csv(state)[1] if r[5] == "partial"}
        optional = host_names(src, opted=True) - host_names(src)
    for row, name in zip(rows, full):
        values = [where[NT_SYSTEMS[c]][name] or "missing" for c in NT_COLUMNS]
        if tuple(row[:2]) in partial:
            values = ["partial" if v == "host" or (v == "missing" and row[1] in optional) else v for v in values]
        row[5:9] = values
    write_csv(path, SURFACE_HEADER, rows)
    lines = []
    for c in NT_COLUMNS:
        values = [row[SURFACE_HEADER.index(c)] for row in rows]
        lines.append("%-7s system %d, host %d, partial %d, missing %d" %
                     (c, *(values.count(v) for v in ("system", "host", "partial", "missing"))))
    return "\n".join(lines)


DEFINE = re.compile(r"^[ \t]*#[ \t]*define[ \t]+(\w+)[ \t]+([^\r\n]*)$", re.M)


def header_level(path, name, default=None):
    """The value of a #define of a header: a number (0x10u, 16) or another
    macro of the same header; default where it is not defined."""
    defines = {}
    for macro, value in DEFINE.findall(Path(path).read_text(encoding="ascii", errors="replace")):
        defines.setdefault(macro, re.sub(r"/\*.*?\*/|//.*", "", value).strip())
    seen = []
    while name in defines:
        if name in seen:
            raise ValueError("%s: %s is defined in a loop" % (path, name))
        seen.append(name)
        value = defines[name].strip("()").strip()
        number = re.fullmatch(r"(0[xX][0-9a-fA-F]+|\d+)[uUlL]*", value)
        if number:
            return int(number.group(1), 0)
        if not re.fullmatch(r"\w+", value):
            raise ValueError("%s: %s is %r, which the check does not read" % (path, name, value))
        name = value
    if seen:
        raise ValueError("%s: %s names %s, which it does not define" % (path, seen[0], name))
    if default is None:
        raise ValueError("%s: %s is not defined" % (path, name))
    return default


def level_text(level):
    minor = level & 0xFF
    return "%d.%x" % (level >> 8, minor) if minor in (0, 0x10, 0x20, 0x30) else "%#x" % level


def levelcheck(src=SRC, surface_csv=SURFACE_CSV, state_csv=STATE_CSV, floor10_csv=FLOOR10_CSV,
               rows_expected=LEVEL_ROWS, shared=None):
    """The failures of the surface check and the readiness gate (design
    record 0040, section 5), and a line saying what was checked."""
    failures = []
    src = Path(src)
    sl, tl, fl = Path(surface_csv).name, Path(state_csv).name, Path(floor10_csv).name
    header, surface_rows = read_csv(surface_csv)
    if header != SURFACE_HEADER:
        return ["%s: header %s, not %s" % (sl, header, SURFACE_HEADER)], ""
    keys = [(r[0].upper(), r[1]) for r in surface_rows]
    if len(surface_rows) != rows_expected:
        failures.append("%s: %d rows, not %d" % (sl, len(surface_rows), rows_expected))
    if len(set(keys)) != len(keys) or len({k[1] for k in keys}) != len(keys):
        failures.append("%s: a name twice" % sl)
    vmm = vmm_names(src, shared)
    vmm_opted = vmm_names(src, shared, opted=True)
    host = host_names(src, shared)
    opted = host_names(src, shared, opted=True)
    failures += shared_links(src, shared)
    guards = host_level_guards(src)
    row_of = {}
    for row in surface_rows:
        if len(row) != len(SURFACE_HEADER):
            failures.append("%s: row %s has %d columns" % (sl, row[:2], len(row)))
            continue
        row_of[(row[0].upper(), row[1])] = row
        name = row[1]
        if row[2] not in ("yes", ""):
            failures.append("%s: %s: %r in %s" % (sl, name, row[2], SURFACE_HEADER[2]))
        for col, tables in ((3, vmm), (4, host)):
            if (row[col] == "yes") != (name in tables):
                failures.append("%s: %s: %s says %r, the tables %s (run cover)"
                                % (sl, name, SURFACE_HEADER[col], row[col],
                                   "have it" if name in tables else "do not"))
        for col in range(5, 9):
            if row[col] not in NT_VALUES:
                failures.append("%s: %s: %r in %s" % (sl, name, row[col], SURFACE_HEADER[col]))

    def on_vmm(row):
        return row[1] in vmm

    def on_host(row, names=host):
        if row[1] in guards:
            return any(v == "system" or (v in ("host", "partial") and row[1] in names) for v in row[5:9])
        return row[1] in names or all(v == "system" for v in row[5:9])

    floor10 = {(r[0].upper(), r[1]) for r in read_csv(floor10_csv)[1]}
    for key in sorted(floor10 - set(row_of)):
        failures.append("%s: %s!%s is not a row of %s" % (fl, key[0], key[1], sl))
    level_rows = {0x100: [row_of[k] for k in sorted(floor10 & set(row_of))],
                  0x110: [r for r in row_of.values() if r[2] == "yes"],
                  0x120: list(row_of.values())}

    for name, level in guards.items():
        if not any(row[1] == name for row in level_rows[level]):
            failures.append("%s: runtime guard for %s does not cover its WDM level" % (sl, name))
    for name in ("KeEnterCriticalRegion", "KeLeaveCriticalRegion", "DbgBreakPoint", "ExVerifySuite"):
        if ("NTOSKRNL.EXE", name) in row_of and name not in guards:
            failures.append("%s: missing runtime level guard for %s" % (sl, name))

    header, state_rows = read_csv(state_csv)
    if header != STATE_HEADER:
        return failures + ["%s: header %s, not %s" % (tl, header, STATE_HEADER)], ""
    state_of = {}
    for row in state_rows:
        if len(row) != len(STATE_HEADER):
            failures.append("%s: row %s has %d columns" % (tl, row[:2], len(row)))
            continue
        key = (row[0].upper(), row[1])
        if key in state_of:
            failures.append("%s: %s twice" % (tl, row[1]))
        state_of[key] = row
    for key in sorted(set(row_of) - set(state_of)):
        failures.append("%s: no row for %s" % (tl, key[1]))
    for key in sorted(set(state_of) - set(row_of)):
        failures.append("%s: %s is not a name of %s" % (tl, key[1], sl))
    for key, row in sorted(state_of.items()):
        name, vstate, vrecord, vapproved, hstate, hrecord, happroved = row[1:]
        for side, state, record, approved in (("VMM", vstate, vrecord, vapproved), ("Host", hstate, hrecord, happroved)):
            if state not in STATES:
                failures.append("%s: %s: %s state %r" % (tl, name, side, state))
            if not record:
                failures.append("%s: %s: no %s record" % (tl, name, side))
            if approved and not QUESTION.fullmatch(approved) and approved != "option":
                failures.append("%s: %s: %s approved %r" % (tl, name, side, approved))
        if hstate == "partial" and happroved != "option":
            failures.append("%s: %s: a partial host row without option (design record 0040, section 5.2)"
                            % (tl, name))
        if key not in row_of:
            continue
        surface_row = row_of[key]
        # A partial option row describes the opted-in implementation. Its
        # name can remain absent from the default table; only the opted-in
        # level's gate may count it, and the default gate still needs exact.
        host_present = on_host(surface_row, opted) if hstate == "partial" and happroved == "option" else on_host(surface_row)
        for side, state, present in (("VMM", vstate, on_vmm(surface_row)), ("Host", hstate, host_present)):
            if state in STATES and (state != "missing") != present:
                failures.append("%s: %s: %s %s, but the surface check finds it %s"
                                % (tl, name, side, state, "there" if present else "missing"))

    hash_key = ("NTOSKRNL.EXE", "RtlHashUnicodeString")
    if hash_key in state_of:
        receipt = Path(state_csv).with_name("xp-step3-gate-capabilities.csv")
        with receipt.open(encoding="ascii", newline="") as stream:
            hash_rows = [r for r in csv.DictReader(stream)
                         if (r["module"].upper(), r["name"]) == hash_key]
        row = state_of[hash_key]
        if len(hash_rows) != 1 or any(
                hash_rows[0][profile] != state
                for profiles, state in (
                    (("95 retail", "95 OSR2"), "legacy-partial" if row[2] == "partial" else row[2]),
                    (("NT 3.1", "NT 3.50", "NT 3.51", "NT 4.0"), row[5]),
                ) for profile in profiles):
            failures.append("%s: %s: readiness differs from %s" % (tl, hash_key[1], receipt.name))

    def held(constant, level, has, ready):
        if level not in level_rows:
            failures.append("%s states %#x, not a level the check knows (1.0, 1.10, 1.20)" % (constant, level))
            return
        missing = sorted(r[1] for r in level_rows[level] if not has(r))
        if missing:
            failures.append("%s states %s, whose names are not all there: %s"
                            % (constant, level_text(level), " ".join(missing)))
        if level >= 0x120:
            blocked = sorted(r[1] for k, r in state_of.items() if not ready(r))
            if blocked:
                failures.append("%s states %s, with rows not ready: %s"
                                % (constant, level_text(level), " ".join(blocked)))

    vxd_host, htree = src / "kernel" / "vxd_host.h", src / "host" / "htree.h"
    try:
        vlevel = header_level(vxd_host, "WK_WDM_IMPLEMENTED")
        vlevel_opted = header_level(vxd_host, "WK_WDM_IMPLEMENTED_OPTED", 0x100)
        major = header_level(htree, "WH_WDM_MAJOR")
        hlevel = major << 8 | header_level(htree, "WH_WDM_MINOR")
        olevel = major << 8 | header_level(htree, "WH_WDM_MINOR_OPTED", 0x10)
    except ValueError as e:
        return failures + [str(e)], ""
    held("WK_WDM_IMPLEMENTED", vlevel, on_vmm, lambda r: r[2] == "exact")
    held("WK_WDM_IMPLEMENTED_OPTED", vlevel_opted, lambda r: r[1] in vmm_opted,
         lambda r: r[2] == "exact" or r[4] == "option")
    held("WH_WDM_MINOR", hlevel, on_host, lambda r: r[5] == "exact")
    held("WH_WDM_MINOR_OPTED", olevel, lambda r: on_host(r, opted),
         lambda r: r[5] == "exact" or r[7] == "option")
    count = lambda i, s: sum(1 for r in state_of.values() if r[i] == s)
    summary = ("VMM %s, VMM opted in %s, host %s, host opted in %s; %d names; "
               "VMM exact %d, partial %d, missing %d, option %d; "
               "host exact %d, partial %d, missing %d, option %d"
               % (level_text(vlevel), level_text(vlevel_opted), level_text(hlevel), level_text(olevel), len(row_of),
                  count(2, "exact"), count(2, "partial"), count(2, "missing"), count(4, "option"),
                  count(5, "exact"), count(5, "partial"), count(5, "missing"), count(7, "option")))
    if guards:
        summary += "; NT claims capped by runtime import checks"
    return failures, summary


def names(level, prefix, only=None):
    rows = sorted((r for r in surface(level) if only is None or r[1] in only), key=lambda r: (r[1].lower(), r[0]))
    head = "Written by qa/wdm_level_surface.py: the names of a wdm.lib, see wdm110_test.c."
    notice = ["Copyright (c) 2026 Retro Driver Consortium.", "SPDX-License-Identifier: GPL-2.0-or-later"]

    def write(path, lines):
        Path(path).write_text("\n".join(lines) + "\n", encoding="ascii", newline="\r\n")

    write(prefix + "_names.h", ["/* %s" % head] + [" * " + n for n in notice] + [" */"] +
          ["NAME(%s)" % name for _, name in rows])
    for dll, stem in (("NTOSKRNL.EXE", "ntoskrnl"), ("HAL.DLL", "hal")):
        write("%s_%s.def" % (prefix, stem), ["; " + n for n in [head] + notice] +
              ["LIBRARY %s" % dll.lower(), "EXPORTS"] + ["    " + name for d, name in rows if d == dll])


# ---------------------------------------------------------------- selftest

def _short_import(symbol, dll, kind=3):
    names = symbol.encode() + b"\0" + dll.encode() + b"\0"
    return struct.pack("<HHHHIIHH", 0, 0xFFFF, 0, 0x14C, 0, len(names), 0, kind << 2) + names


def _member(name, body):
    return ("%-16s%-12s%-6s%-6s%-8s%-10d`\n" % (name, 0, 0, 0, 644, len(body))).encode() + body + b"\n" * (len(body) & 1)


def _library(path, imports):
    """A wdm.lib of short import objects, stdcall names: [(dll, name)]."""
    data = b"!<arch>\n" + _member("/", b"x")
    for dll, name in imports:
        data += _member(dll + "/", _short_import("_%s@4" % name, dll))
    Path(path).write_bytes(data)


def _pe_exports(path, names):
    """A PE image whose export directory names the given names, in the form
    host_resolve.pe_exports reads."""
    pe, optional, raw, rva = 0x40, 0xE0, 0x200, 0x1000
    strings, offsets = b"", []
    table = 40 + 4 * len(names)
    for n in sorted(names):
        offsets.append(rva + table + len(strings))
        strings += n.encode() + b"\0"
    body = struct.pack("<IIHHIIIIIII", 0, 0, 0, 0, 0, 1, len(names), len(names), 0, rva + 40, 0)
    body += b"".join(struct.pack("<I", o) for o in offsets) + strings
    head = bytearray(raw)
    struct.pack_into("<I", head, 0x3C, pe)
    head[pe:pe + 4] = b"PE\0\0"
    struct.pack_into("<HHIIIHH", head, pe + 4, 0x14C, 1, 0, 0, 0, optional, 0x102)
    struct.pack_into("<II", head, pe + 24 + 96, rva, len(body))
    section = pe + 24 + optional
    head[section:section + 8] = b".edata\0\0"
    struct.pack_into("<IIII", head, section + 8, len(body), rva, len(body), raw)
    Path(path).write_bytes(bytes(head) + body)


def _table(kind, name, entries):
    return "const %s %s[] = {\n%s    { NULL, NULL }\n};\n" % (
        kind, name, "".join('    { "%s", (PVOID)0 },\n' % e for e in entries))


HOST_RESOLVE_TABLES = ("WhMdlOverride", "WkSdExports", "WhIo120Override", "WhSecurityFallback", "WhKernelOverride", "halBusData", "WhExactInterlocked", "WhNt3Formats", "WhNt3IrpOverride", "WhNt3PowerOverride",
                       "WhSehSet", "WhKernelFallback", "WhKernelFallback2", "WhKernelFallback3", "WhKernelFallback4",
                       "WhKernelFallback5", "WhHalFallback", "WhRegistryOverride", "WhFileFallback", "WhPsCreateOverride", "WhFsdOverride",
                       "WhEarlyContiguousOverride", "WhKernelFallbackWdf")


class _Tree:
    """A synthetic tree: tables, headers, a build script, libraries, system
    exports and the tracked lists, in a folder of its own."""

    LEVEL = [("NTOSKRNL.EXE", "KeOne"), ("NTOSKRNL.EXE", "KeTwo"), ("NTOSKRNL.EXE", "IoThree"),
             ("NTOSKRNL.EXE", "IoFour"), ("HAL.DLL", "HalFive")]
    FLOOR = ["KeOne", "KeTwo", "HalFive"]           # WDM 1.10
    FLOOR10 = [("NTOSKRNL.EXE", "KeOne")]           # WDM 1.0
    SHARED = {"kernel/wdmsyn.c": ("vmm", "host")}

    def __init__(self):
        self.root = Path(tempfile.mkdtemp(prefix="wdm_level_surface."))
        self.src = self.root / "src"
        for d in ("kernel", "host", "installer"):
            (self.src / d).mkdir(parents=True)
        self.vmm = ["KeOne", "KeTwo", "IoThree"]
        self.vmm_approx = ["IoFour"]          # WkApproximateExports: missing by default
        self.shared = ["HalFive"]
        self.host = ["KeOne", "IoThree"]
        self.approximate = ["IoFour"]
        self.levels = {"WK_WDM_IMPLEMENTED": "0x100u", "WK_WDM_IMPLEMENTED_OPTED": "0x120u",
                       "WH_WDM_MAJOR": "1u", "WH_WDM_MINOR": "0x10u"}
        self.builder_host = "('wdmsyn', 'bitmap')"
        self.write_tree()
        self.level, self.floor = self.root / "level.lib", self.root / "floor.lib"
        _library(self.level, self.LEVEL)
        _library(self.floor, [(d, n) for d, n in self.LEVEL if n in self.FLOOR])
        # KeTwo the systems' own on every release, IoFour on NT 3.5 and later only.
        for system in NT_SYSTEMS.values():
            (self.root / "exports" / system).mkdir(parents=True)
            own = ["KeTwo", "Unrelated"] + (["IoFour"] if system != "nt31" else [])
            _pe_exports(self.root / "exports" / system / "NTOSKRNL.EXE", own)
            _pe_exports(self.root / "exports" / system / "HAL.DLL", ["HalOther"])
        self.surface = self.root / "surface.csv"
        self.state = self.root / "state.csv"
        self.floor10 = self.root / "coverage.csv"
        write_csv(self.floor10, ["Module", "Name"], [list(k) for k in self.FLOOR10])

    def write_tree(self):
        k, h = self.src / "kernel", self.src / "host"
        (k / "vxd_syn.c").write_text(_table("WK_EXPORT", "WkSynExports", self.vmm))
        (k / "vxd_approx.c").write_text(_table("WK_EXPORT", "WkApproximateExports", self.vmm_approx))
        (k / "wdmsyn.c").write_text(_table("WK_RTL_EXPORT", "WkSvcExports", self.shared) +
                                    _table("WK_RTL_EXPORT", "WkRtlExports", []) +
                                    _table("WK_RTL_EXPORT", "WkExtExports", []) +
                                    _table("WK_RTL_EXPORT", "WkRangeExports", []))
        tables = [_table("WH_EXPORT", t, self.host if t == "WhKernelFallback" else []) for t in HOST_RESOLVE_TABLES]
        (h / "hsyn.c").write_text("".join(tables) + _table("WH_EXPORT", "WhApproximateExports", self.approximate) +
                                  _table("WH_EXPORT", "WhUsbdExports", ["IoThreeOther"]))
        (k / "vxd_host.h").write_text("#define WK_WDM_IMPLEMENTED %s\n#define WK_WDM_IMPLEMENTED_OPTED %s\n"
                                      % (self.levels["WK_WDM_IMPLEMENTED"], self.levels["WK_WDM_IMPLEMENTED_OPTED"]))
        (h / "htree.h").write_text("".join("#define %s %s /* a note */\n" % (n, v) for n, v in self.levels.items()
                                           if n.startswith("WH_")))
        (self.src / "installer" / "build_msvc.py").write_text(
            "class Build:\n"
            "    VMM1 = [('vxd_syn', 'kernel/vxd_syn.c'), ('vxd_wdmsyn', 'kernel/wdmsyn.c')]\n"
            "    def group_vmm(self):\n"
            "        return [self.cc(n, s) for n, s in self.VMM1]\n"
            "    def group_host(self):\n"
            "        return self.host('WDMHOST.SYS')\n"
            "    def host(self, image):\n"
            "        return [self.cc('host/k_' + n, 'kernel/%%s.c' %% n) for n in %s]\n" % self.builder_host)

    def state_rows(self, **change):
        """Rows as the records would class them; change gives a name's row."""
        base = {"KeOne": ["exact", "0005", "", "exact", "0005", ""],
                "KeTwo": ["exact", "0005", "", "exact", "the systems'", ""],
                "IoThree": ["exact", "0040", "", "exact", "0040", ""],
                "IoFour": ["missing", "0042, 3.4", "option", "missing", "0040, 5.2", "option"],
                "HalFive": ["exact", "0005", "", "exact", "0005", ""]}
        base.update(change)
        rows = [[d, n] + base[n] for d, n in sorted(self.LEVEL, key=lambda r: (r[1].lower(), r[0]))]
        write_csv(self.state, STATE_HEADER, rows)

    def check(self):
        return levelcheck(self.src, self.surface, self.state, self.floor10, len(self.LEVEL), self.SHARED)[0]

    def edit_surface(self, name, column, value):
        header, rows = read_csv(self.surface)
        for row in rows:
            if row[1] == name:
                row[header.index(column)] = value
        write_csv(self.surface, header, rows)

    def close(self):
        shutil.rmtree(str(self.root), ignore_errors=True)


def _expect(failures, *parts):
    """The failures include one line holding every part; returns them."""
    hits = [f for f in failures if all(p in f for p in parts)]
    assert hits, "expected a failure with %s, got %s" % (parts, failures)
    return failures


def check_wdm600_call_sites():
    def body(path, name):
        source = (SRC / path).read_text(encoding="ascii")
        function = re.search(r"^[^\n]*\b" + name + r"\([^;]*?\)\n\{\n(.*?)^\}",
                             source, re.M | re.S)
        assert function, (path, name)
        return function[1]

    def ordered(text, *steps):
        pos = 0
        for step in steps:
            found = text.find(step, pos)
            assert found >= pos, (step, text)
            pos = found + len(step)

    resolver = body("host/hexport.c", "resolveImport")
    ordered(resolver, "if (level600 && WhStrICmp", "WhLookupApproximate(name)",
            'if ((p = real("ntoskrnl.exe", name, usbdTable))) return p;',
            'if ((p = real("hal.dll", name, usbdTable))) return p;',
            "if ((p = lookup(WhKernelFallback3, name))) return p;")
    ordered(body("host/hexport.c", "resolveHostedBase"),
            'return resolveImport("ntoskrnl.exe", name, TRUE, FALSE);')

    version = body("host/hkernel2.c", "WhRtlGetVersion600")
    ordered(version, "if (WhNtVersion < 0x0500) return whRtlGetVersion(version);",
            'WhSystemRoutine("PsGetVersion")', "WkXpNtGetVersion(get,",
            "KeGetCurrentIrql() == PASSIVE_LEVEL", "WhRunInSystem(version600RegistryInSystem, &facts)")
    assert body("host/hkernel2.c", "version600RegistryInSystem").count("NT_SUCCESS(WhOpenKey(") == 2

    ordered(body("host/hmain.c", "loadGeneration"),
            "WhLoadFreshImage(&image, name, &driver->Image,", "driver->KmdfLibrary)")
    ordered(body("host/hload.c", "WhLoadImage"),
            "loadImage(path, name, out, FALSE, FALSE, FALSE, NULL, FALSE)")
    ordered(body("host/hload.c", "WhLoadFreshImage"),
            "loadImage(path, name, out, TRUE, kmdfLibrary, FALSE, NULL, FALSE)")
    ordered(body("host/hload.c", "loadDependency"),
            "WhKmdfBootRoute == WK_WDF_MICROSOFT",
            '!WhStrICmp(dll, "wdfldr.sys")',
            "status = loadMicrosoftKmdfLoader(")
    loader = "loadImage(&u, dll, module, TRUE, FALSE, FALSE, &missing, TRUE)"
    ms_loader = body("host/hload.c", "loadMicrosoftKmdfLoader")
    ordered(ms_loader, "Services", "readKmdfPath(", loader)
    metadata = body("host/hload.c", "readMicrosoftKmdfImage")
    ordered(metadata, "WKWDFX_NT_ENTRY_NAME", "WKWDFX_NT_SIZE_NAME", "WKWDFX_NT_HASH_NAME",
            "WKWDFX_NT_LIB_ENTRY_NAME", "WKWDFX_NT_LIB_SIZE_NAME", "WKWDFX_NT_LIB_HASH_NAME",
            "WKWDFX_NT_KEY_W", "WKWDFX_PENDING_NAME", "WkWdfImageMetadataValid(")
    assert "Software" not in ms_loader and "Software" not in metadata
    ordered(body("host/hload.c", "loadImage"), "WhReadFile(path, &file, &size, absent)",
            "readMicrosoftKmdfImage(", "WkSha256(file, size, hash)", "kmdfImage.EntryRva !=",
            "kmdfImage.Size != imageSize", "image = WhAlloc(NonPagedPool, imageSize)",
            "WhCopy(image, file, headersSize)", "link(module, mapped, path, kmdfLibrary, ownLoader)")
    ordered(body("host/hload.c", "loadDependency"),
            "WhKmdfOwnPath(FALSE, beside,", "loadImage(&u, dll, &m, TRUE, FALSE, TRUE, NULL, FALSE)")
    ordered(body("host/hload.c", "loadImage"),
            "checkKmdfImagePath(path, name, kmdfLibrary, ownLoader)",
            "WhKmdfBootRoute == WK_WDF_OWN && (kmdfLibrary || ownLoader)",
            "WhKmdfOwnVerify(kmdfLibrary, file, size)", "link(module, mapped, path, kmdfLibrary, ownLoader)")
    link = body("host/hload.c", "link")
    ordered(link, "WhKmdfOwnLoaderNeedsRegion(WhNtVersion, ownLoader)",
            "if (loaderRegion && !kmdfLoaderRegion())", "return STATUS_NOT_SUPPORTED;",
            "hostedImport(dll, name, usbdTable)")
    # NT 3.1's mutex for every hosted driver, the own KMDF loader included
    # (record 0200): bound before the kernel's own routines are looked at.
    ordered(body("host/hexport.c", "resolveImport"), "if (WhNtVersion < 0x0400) {",
            "if ((p = WhMutexRoutine(name))) return p;", "WkXpDataSize(name, sameImport)",
            'real("ntoskrnl.exe", name, usbdTable)')
    ordered(body("host/hio120.c", "mutexInit"), "if (WhNtVersion != 0x0310) return;",
            'WhSystemRoutine("KeInitializeMutant")', 'WhSystemRoutine("KeReleaseMutant")',
            "WhNt3RegionOverride(TRUE)", "approximate ? approximateCriticalRegion : (WH_MUTEX_REGION)apcLeave")
    ordered(body("host/hio120.c", "WhMutexRoutine"), "if (!mutexReady) return NULL;",
            "(PVOID)mutexInitialize;", "(PVOID)mutexRelease;", '"KeWaitForSingleObject"',
            '"KeWaitForMutexObject"', "(PVOID)mutexWaitOne;", '"KeWaitForMultipleObjects"',
            "(PVOID)mutexWaitMany;")
    ordered(body("host/hio120.c", "WhIo120Init"), "create(&thread", "mutexInit();")
    for path in (SRC / "host").rglob("*.c"):
        # A native level 0 mutex of the host's own stops NT 3.1 at its first wait.
        if path.name != "hio120.c":
            assert not re.search(r"\bKe(?:InitializeMutex|ReleaseMutex)\s*\(", path.read_text(encoding="ascii")), path
    ordered(body("host/hload.c", "readDiskFile"), "ZwQueryInformationFile(", "info.EndOfFile.HighPart",
            "info.EndOfFile.LowPart > 64 * 1024 * 1024", "STATUS_FILE_TOO_LARGE",
            "WhAlloc(PagedPool, info.EndOfFile.LowPart)", "ZwReadFile(")
    ordered(body("host/hload.c", "bootImage"), "request.Size > 64 * 1024 * 1024",
            "WhAlloc(PagedPool, request.Size)")
    ordered(body("host/hmain.c", "kmdfImagePath"), "WhKmdfLiteralPath(value)",
            "unsupported variable", "return STATUS_INVALID_PARAMETER;", "WhWcsCopy(path")
    win = "qa/wkwdfx/wkwdfx_win.c"
    ordered(body(win, "pending_key"), "nt_registry()", "WKWDFX_NT_KEY", "WKWDFX_PENDING_KEY")
    ordered(body(win, "install_io"), "WkwdfxRegistry(context->entries", "nt_registry()", "io->entries")
    ordered(body(win, "io_save_pending"), "entries[WKWDFX_MARKER].key",
            "RegCreateKeyExA(HKEY_LOCAL_MACHINE, entry.key")
    ordered(body(win, "recover"), "WKWDFX_PENDING_KEY", "RegQueryValueExA(legacy",
            "rc != ERROR_FILE_NOT_FOUND", "return 0;", "entry.key = pending_key()",
            "WkwdfxPendingDecode(", "pending.version !=", "WKWDFX_PENDING_NT_VERSION",
            "WkwdfxRecover(")
    ordered(body(win, "WkwdfxWinRemove"), "destination(target, expected_dir, 0)",
            "query(&entries[WKWDFX_MARKER]", "if (!marker.present)", "if (nt)",
            "query(&entries[WKWDFX_SERVICE_IMAGE]",
            "error == ERROR_MORE_DATA || (error == ERROR_SUCCESS && image_path.present)",
            "return WKWDFX_REPAIR;", "WkwdfxReadLedger(&marker",
            "known_image[i] = !nt && recorded_image(paths[i], record.installed[i]",
            "WkwdfxRemoveRegistry(", "WkwdfxRemoveRun(")
    ordered(body("qa/wkwdfx/wkwdfx.c", "main"),
            'WkwdfxEqual(argv[2], "/SOURCE=own")', "return rc;", "remove_pair = 1;",
            "WkwdfxWinRemove(", "rc == WKWDFX_REPAIR", "repair a matching registration",
            "rc == WKWDFX_WRITE")
    setup_kmdf = (SRC / "installer/setup_kmdf.nsh").read_text(encoding="ascii")
    ordered(setup_kmdf[setup_kmdf.index("Function ${prefix}KmdfRemove"):],
            'remove /SOURCE=own', 'StrCmp $R5 "own" drop_record', "remove /OWNER=",
            "KMDF_REPAIR_CODE", "repair a matching registration", "Goto done", "clean_files:", "done:")
    ordered(body("host/hload.c", "link"), "hostedImport(dll, name, usbdTable)",
            "if (!address && !target) address = WhKmdfImportFallback(dll, name, kmdfLibrary);")
    ordered(body("host/hload.c", "hostedImport"), 'if (!WhStrICmp(dll, "ntoskrnl.exe"))',
            "address = hcKernelRoutine(name);", "if (address) return address;",
            "return WhResolveImportForLink(dll, name, usbdTable);")
    ordered(body("host/hload.c", "moduleExportChain"), "usbdImport(dot + 1, usbdTable, FALSE)",
            "hostedImport(dll, dot + 1, usbdTable)")
    ordered(body("host/hload.c", "hostedRuntimeRoutine"), "hcKernelRoutine(name)", "WhResolveHostedRoutine(name)")
    ordered(body("host/hload.c", "hcKernelRoutine"), "hcKernelRoutines", "return entry->Address;")
    hc = (SRC / "host/hload.c").read_text(encoding="ascii")
    for name in ("IoAttachDeviceToDeviceStack", "IoDetachDevice", "IoDeleteDevice"):
        assert '{ "%s", (PVOID)WhUsbHc' % name in hc, name
    ordered(body("host/hload.c", "hostedSystemRoutine"), "if (!name || !name->Buffer) return NULL;",
            "WhMsiHostedLookup(name->Buffer, name->Length, hostedRuntimeRoutine)")
    ordered(body("host/hwdmwdf.c", "WhKmdfImportFallback"),
            'if (WhStrICmp(module, "ntoskrnl.exe")) return NULL;',
            'if (!WhStrICmp(name, "RtlCaptureStackBackTrace"))',
            "return verified ? (PVOID)rtlCaptureStackBackTrace : NULL;",
            'WhActiveProcessorMask(NULL)',
            "Wh600KmdfImportAllowed(verified, targetsDpc, active, 0)")
    ordered(body("host/hwdmwdf.c", "rtlCaptureStackBackTrace"), "(void)frames;",
            "return WhKmdfEmptyStackCapture(hash);")
    ordered(body("host/hkmdfroute.c", "WhKmdfRouteStart"),
            "if (WhNtVersion < 0x0310 || WhNtVersion > 0x0400) return;",
            "if (WhNtVersion < 0x0400)", "WkWdfOpenKey(NULL, WK_WDFLDR_ROOT, KEY_READ, &root)",
            "if (status == STATUS_OBJECT_NAME_NOT_FOUND || status == STATUS_OBJECT_PATH_NOT_FOUND)",
            "return;", "if (NT_SUCCESS(status)) ZwClose(root);", "WkWdfPublishBoot(NULL)",
            "WkWdfReadBoot(&boot)", "status = captureOwn(&boot);", "WhKmdfCapturedRoute(",
            'WhLog("host: KMDF boot route refused', "routeStatus = status;", "captureRan = TRUE;")
    assert "publishDecision" not in body("host/hkmdfroute.c", "WhKmdfRouteStart")
    # The host's decision: one value of a volatile key of its own, written whole.
    ordered(body("host/hkmdfroute.c", "publishDecision"), "WhKmdfStateText(decision, (ULONG)code, text)",
            'WkWdfCreateKey(NULL, WK_WDFLDR_ROOT L"\\\\Host", REG_OPTION_VOLATILE,',
            'RtlInitUnicodeString(&name, L"State")', "REG_SZ, text, chars * sizeof(WCHAR)",
            "not published", "if (rewrite)", "ZwDeleteValueKey(host, &name)", "not removed",
            "ZwClose(host)")
    ordered(body("host/hkmdfroute.c", "WhKmdfRouteRefused"),
            "publishDecision(WH_KMDF_HOST_FAILED, status, TRUE)")
    # State follows the publisher's end: WkWdfPublishBoot returns after it made
    # Boot\Ready, waited for another's, or failed, and the capture's read waits
    # for Ready too; the host writes State only from the later publication.
    publisher = (SRC / "kmdf/wkwdfboot.c").read_text(encoding="ascii")
    publish_body = publisher[publisher.index("static NTSTATUS publish(HANDLE root, HANDLE boot, PCWSTR *step)"):]
    publish_body = publish_body[:publish_body.index("\n}\n")]
    assert publish_body.rstrip().endswith("return status;") and \
        publish_body.index('WkWdfCreateKey(boot, L"Ready", REG_OPTION_VOLATILE') > \
        publish_body.index('WkWdfSetRoute(boot, L"Route", capture.Route)')
    ordered(body("kmdf/wkwdfboot.c", "WkWdfPublishBoot"), "status = publish(root, boot, &step);",
            "status = WkWdfWaitReady(boot);")
    ordered(body("kmdf/wkwdfboot.c", "WkWdfReadBoot"), 'waitForKey(NULL, WK_WDF_BOOT_KEY L"\\\\Ready")')
    ordered(body("host/hkmdfroute.c", "WhKmdfRouteStart"), "WkWdfPublishBoot(NULL)",
            "WkWdfReadBoot(&boot)", "captureRan = TRUE;")
    ordered(body("host/hkmdfroute.c", "WhKmdfRoutePublish"), "if (!captureRan) return;",
            "if (WhKmdfBootRoute == WK_WDF_OWN)", "WhKmdfOwnCapability(WhKmdfDpcCapable(),",
            "WhKmdfOwnLoaderRegionReady()", "WhKmdfBootRoute = WK_WDF_INVALID;",
            "KeSetTargetProcessorDpc and KeFlushQueuedDpcs", "WhKmdfBootRoute = WK_WDF_INVALID;",
            "publishDecision(", "statePublished = TRUE;")
    ordered(body("host/hload.c", "loadDependency"), "ownLoaderPath = TRUE;",
            "WhDepInitStatus(status, init != NULL, initStatus)",
            "giveOwnHostTable(m)", "ownLoaderPath && !NT_SUCCESS(status)", "WhKmdfRouteRefused(status);")
    ordered(body("host/hmain.c", "WhKmdfOwnLoadImage"), "kmdfDriverService(service, FALSE, TRUE)",
            "WhKmdfBootRoute == WK_WDF_OWN", "WhKmdfRouteRefused(status);")
    ordered(body("host/hload.c", "kmdfLibrarySystemRoutine"),
            'targetDpc[] = L"KeSetTargetProcessorDpc"', "return kmdfTargetDpcRoutine();",
            "address = hostedSystemRoutine(name);")
    ordered(body("host/hload.c", "kmdfTargetDpcRoutine"), 'WhSystemRoutine("KeSetTargetProcessorDpc")',
            "Wh600KmdfTargetAnswer(native != NULL, WhActiveProcessorMask(NULL))",
            "case WH600_TARGET_NATIVE: return native;",
            'WhKmdfImportFallback("ntoskrnl.exe", "KeSetTargetProcessorDpc", TRUE)', "return NULL;")
    ordered(body("host/hload.c", "link"), "if (loaderRegion && !kmdfLoaderRegion())",
            "return STATUS_NOT_SUPPORTED;", "validImports(base, size, rva, bytes)")
    # After every start step that can fail and the DPC and APC capabilities,
    # before any hosted driver links.
    ordered(body("host/hmain.c", "hostStart"), "WhKmdfRouteStart();", "WhWdm600Init();", "WhWdmInit();",
            "WhCreateBusDriver(hostDispatch);", "WhCreateBusDriver(hostDispatch);",
            "if (!NT_SUCCESS(status)) { WhMsiDelete();", "Nothing below fails the host's load.",
            "WhKmdfRoutePublish();", "hostDriver(drivers, service)")
    ordered(body("host/hkmdfroute.c", "captureOwn"),
            'legacyDos[] = L"\\\\DosDevices\\\\"', "WkWdfReadKitRoot(",
            "if (WhNtVersion < 0x0400 &&", "RtlCompareMemory(kitRoot, dos,",
            "prefix = legacyDos;", "prefixChars = (ULONG)WhWcsLen(prefix)",
            "pathChars = (ULONG)WhWcsLen(path)",
            "sizeof(libraryLeaf) / sizeof(libraryLeaf[0]) > WH_KMDF_PATH_CAPACITY",
            "status = STATUS_NAME_TOO_LONG;", "WhWcsCopy(folder, prefix,", "WhWcsAppend(folder, path,")
    ordered(body("host/hkmdfroute.c", "WhKmdfOwnPath"),
            "library ? libraryLeaf", "WhWcsLen(folder) + WhWcsLen(leaf) >= capacity")

    apc_source = (SRC / "host/hio120.c").read_text(encoding="ascii")
    assert ("apcIds[] = {\n"
            "    { 0x2c51c0e8, 0x000c967a, 0x194, 4 },\n"
            "    { 0x2c921d20, 0x000c519c, 0x194, 4 },\n") in apc_source
    ordered(body("host/hio120.c", "WhNt31ApcOffset"),
            "WhApcIdentity(apcIds, 3, stamp, checksum)", "return id ? id->Offset : 0;")
    ordered(body("host/hio120.c", "WhApcRoutine"),
            "if (apcReady) return (PVOID)WhAreApcsDisabled;",
            "WhApproximate600 && WhSystemLevel == WH_LEVEL_600",
            "return (PVOID)approximateApcsDisabled;", "return NULL;")
    wdm = "host/hwdm600.c"
    ordered(body(wdm, "enterRegistryRegion"), "criticalEnter()", "Wh600EnterApcCount(*count)")
    ordered(body(wdm, "leaveRegistryRegion"), "mode != WH600_APC_UNAVAILABLE", "criticalLeave()")
    ordered(body(wdm, "lock600"), "KeRaiseIrql(APC_LEVEL, old)", "enterRegistryRegion(mode)",
            "WhWaitForSingleObject(lock,")
    ordered(body(wdm, "unlock600"), "KeReleaseSemaphore(lock,", "KeLowerIrql(old)",
            "leaveRegistryRegion(mode)")
    ordered(body("host/hmain.c", "hostStart"), "WhAffinityInit();", "WhWdm600Init();", "WhWdmInit();")
    ordered(body(wdm, "WhWdm600Init"), 'WhSystemRoutine("KeEnterCriticalRegion")',
            'WhSystemRoutine("KeLeaveCriticalRegion")', "WhNt31ApcOffset(", "Wh600LockApcMode(TRUE,")
    ordered(body("host/hwdm.c", "WhWdmInit"), "WhInterfaceLockInit();", "status = create(")
    ordered(body(wdm, "WhInterfaceLockInit"), "KeInitializeEvent(&WhInterfaceLock, SynchronizationEvent, TRUE)")
    acquire = body(wdm, "WhInterfaceLockAcquire")
    release = body(wdm, "WhInterfaceLockRelease")
    ordered(acquire, "if (irql > APC_LEVEL) return STATUS_INVALID_DEVICE_STATE",
            "WhInterfaceAcquireMode(registryApcMode, interfaceOwner, thread)",
            "mode == WH_INTERFACE_REENTER", "WhInterlockedAdd(&interfaceReentryLogged",
            "return STATUS_INVALID_DEVICE_STATE", "enterRegistryRegion(mode)",
            "KeRaiseIrql(APC_LEVEL, &old)", "WhWaitForSingleObject(&WhInterfaceLock",
            "interfaceOwner = thread", "KeLowerIrql(old)")
    ordered(release, "KeRaiseIrql(APC_LEVEL, &old)", "interfaceOwner = NULL",
            "KeSetEvent(&WhInterfaceLock", "KeLowerIrql(old)", "leaveRegistryRegion(registryApcMode)")
    for path in (SRC / "host").rglob("*.c"):
        code = path.read_text(encoding="ascii")
        if path == SRC / wdm:
            code = code.replace(acquire, "", 1).replace(release, "", 1)
        assert not re.search(r"(?:(?:Ke|Wh)WaitForSingleObject|KeSetEvent)\s*\(\s*&\s*WhInterfaceLock\b",
                             code), path
    for routine, lock_name in (("getProperty", "propertyLock"),
                               ("setProperty", "propertyLock"),
                               ("etwActivityIdControl", "activityLock")):
        code = body(wdm, routine)
        ordered(code, "lock600(&" + lock_name, "unlock600(&" + lock_name)
    assert not re.search(r"(?:Ke|Wh)WaitForSingleObject\s*\(\s*&\s*(propertyLock|activityLock)",
                         (SRC / wdm).read_text(encoding="ascii"))

    completion = "host/hkernel2.c"
    assert 'E("IoSetCompletionRoutineEx", ioSetCompletionRoutineEx)' in (
        SRC / completion).read_text(encoding="ascii")
    assert "E(IoSetCompletionRoutineEx, ioSetCompletionRoutineEx)" in (
        SRC / "host/h600pure.h").read_text(encoding="ascii")
    ordered(body(completion, "ioSetCompletionRoutineEx"), "WhHoldDriverObjectWork(",
            'WhSystemRoutine("IoSetCompletionRoutineEx")', "WhAlloc(NonPagedPool,",
            "ObReferenceObjectByPointer(device", "IoSetCompletionRoutine(irp, completionExThunk")

    notify = "kernel/wdmnotify.c"
    ordered(body(notify, "WkNotifyRemoveEx"), "entry->Removed = TRUE",
            "Wh600NotifyRemoval(entry->Active, thread) == WH600_NOTIFY_WAIT",
            "++entry->Holds", "entry->Drained = &drained", "entry->DrainThread = thread",
            "WhWaitForSingleObject(&drained", "--entry->Holds", "settle(entry, old)")
    ordered(body(notify, "invoke"), "WhHostOutsideBegin()", "entry->Call(", "WhHostOutsideEnd(")
    ordered(body(notify, "callHeld"), "Wh600NotifyMayEnter(entry->Removed)",
            "WkSvcUnlock(old)", "token = WkSvcCallEnter(entry->Driver)", "old = WkSvcLock()",
            "if (!token || !Wh600NotifyMayEnter(entry->Removed))",
            "entry->Active = &call", "invoke(entry, structure)", "*link = call.Next",
            "Wh600NotifyOthersRemain(entry->Active, entry->DrainThread)",
            "KeSetEvent(entry->Drained", "--entry->Holds", "settle(entry, old)",
            "WkSvcCallLeave(token)")
    ordered(body(notify, "settle"), "Wh600NotifyCanReclaim(entry->Removed, entry->Holds, entry->Active)",
            "WkSvcFree(entry)")

    for hook, helper, counter in (
            ("WkSvcHoldDriver", "WhHoldDriverRegistration", "++driver->Registrations"),
            ("WkSvcReleaseDriver", "WhDropDriverRegistration", "--driver->Registrations")):
        assert helper + "(driver)" in body("host/hwdm.c", hook)
        ordered(body("host/hdriver.c", helper), "KeAcquireSpinLock(&WhGlobalLock",
                "WhDriverFromObject(object)", counter, "KeReleaseSpinLock(&WhGlobalLock")
    ordered(body("host/hdriver.c", "WhDropDriverRegistration"),
            "if (driver && driver->Registrations)", "--driver->Registrations",
            "driver->Ready && driver->Unload.Removed && !driver->Unload.Devices",
            "!driver->Rundown.Work", "KeReleaseSpinLock(&WhGlobalLock", "if (check) WhRequestUnload()")
    ordered(body("host/hbus.c", "claimUnload"), "KeAcquireSpinLock(&WhGlobalLock",
            "b.Registrations = d->Registrations != 0", "WhUnloadClaim(", "image->Retiring = TRUE")
    ordered(body("host/hdriver.c", "WhHoldDriverRegistration"),
            "KeAcquireSpinLock(&WhGlobalLock", "WhDriverFromObject(object)",
            "WhRegistrationAdmit(driver->Image && driver->Image->Retiring,",
            "driver->Image == NULL", "if (admitted) ++driver->Registrations",
            "KeReleaseSpinLock(&WhGlobalLock")
    ordered(body("host/hbus.c", "freeDriverImage"), "unloadLock(c);", "d->Registrations",
            "d->Image = NULL", "unloadUnlock(c);", "WhDestroyDriver(d)")
    ordered(body(notify, "WkNotifyAdd"), "if (!WkSvcHoldDriver(driver))",
            "WkSvcFree(entry)", "return STATUS_DELETE_PENDING", "old = WkSvcLock()", "*tail = entry")

    affinity_host = "host/hkernel2.c"
    bind = body(affinity_host, "bindAffinity")
    ordered(bind, "KIRQL irql = bind->Irql", "nativeSetAffinity(affinity)",
            "Wh600AffinitySetter(setThreadAffinity != NULL,",
            "irql <= DISPATCH_LEVEL", "IoGetCurrentProcess() == PsInitialSystemProcess",
            "currentProcessId() == systemProcessId", "(affinity & keQueryActiveProcessors()) == affinity",
            "setThreadAffinity(KeGetCurrentThread(), affinity)", "if (previous) *previous = oldMask",
            "bind->ArrivalMask = affinity")
    assert "setInfoThread" not in bind and "WhAffinityArrive" not in bind
    ordered(bind, "NT 3.1 through 4.0 lack the native pair", "nativeRevertAffinity()",
            "nativeSetAffinity(affinity)")
    ordered(body(affinity_host, "finishAffinityBind"), "KeLowerIrql(outer)",
            "if (bind->Irql == PASSIVE_LEVEL && bind->ArrivalMask)", "WhAffinityArrive(")
    affinity = body(affinity_host, "WhAffinityChange")
    ordered(affinity, "bind.Irql = KeGetCurrentIrql()", "if (bind.Irql > DISPATCH_LEVEL)",
            "KeRaiseIrql(DISPATCH_LEVEL, &outer)", "KeAcquireSpinLock(&WhGlobalLock",
            "WhAffinitySlot(saved, thread, exited)", "ObReferenceObjectByPointer(thread,",
            "record->Thread = thread", "KeReleaseSpinLock(&WhGlobalLock",
            "saved = WhAffinitySet(", "bindAffinity, &bind)", "no affinity record, set refused",
            "finishAffinityBind(&bind, outer)", "Only callers already at DISPATCH_LEVEL",
            "The slot held a thread reference", "ObDereferenceObject(release[i])")
    assert "keSetSystemAffinityThread" not in affinity
    ordered(body(affinity_host, "WhAffinityRestore"),
            "bind.Irql = KeGetCurrentIrql()", "if (bind.Irql > DISPATCH_LEVEL) return;",
            "KeRaiseIrql(DISPATCH_LEVEL, &outer)", "KeAcquireSpinLock(&WhGlobalLock",
            "record = &affinityRecords[i]", "KeReleaseSpinLock(&WhGlobalLock",
            "WhAffinityRevert(&record->State, affinity, bindAffinity, &bind)",
            "KeAcquireSpinLock(&WhGlobalLock", "record->Thread = NULL;",
            "KeReleaseSpinLock(&WhGlobalLock", "finishAffinityBind(&bind, outer)",
            "ObDereferenceObject(thread);")

    probe = "qa/wkw600t.c"
    ordered(body(probe, "probeSystemAffinity"), "version.Platform != 2 || version.Major != 4 || version.Minor != 0",
            "Wh600ProcessorCount(mask) < 2", 'FIND("KeSetAffinityThread")',
            'FIND("KeGetCurrentThread")', "getProcess() == *system",
            "original = setThread(thread, mask)", "setThread(thread, original)",
            "original != mask", "alternatives = mask & ~Wh600ProcessorBit(cpu)",
            "previous = CALL(KeSetSystemAffinityThreadEx", "bound = CALL(KeGetCurrentProcessorNumberEx",
            "CALL(KeRevertToUserAffinityThreadEx", "restored = setThread(thread, mask)",
            "setThread(thread, restored)", "original %x other %x previous %x restored %x",
            "Wh600ProcessorBit(bound) == other", "previous == 0", "restored == original")
    ordered(body(probe, "DriverEntry"), "#ifdef WK_AFFPROBE", "if (!probeSystemAffinity())",
            "return STATUS_UNSUCCESSFUL;", "probeDevice(driver)", "#endif")

    ordered(body("host/hkernel.c", "mmGetSystemRoutineAddress"), "WhMsiHostedRoutine(name)")
    ordered(body("host/hmsihlpr.c", "WhMsiHostedRoutine"),
            "WhMsiHostedLookup(name->Buffer, name->Length, WhResolveHostedRoutine)")
    ordered(body("host/hexport.c", "WhResolveHostedRoutine"),
            "Wh600RuntimeLookup(name, WhApproximate600 && WhSystemLevel == WH_LEVEL_600,",
            "resolveHostedBase, resolveHosted600")
    ordered(body("host/hexport.c", "resolveHostedBase"),
            'resolveImport("ntoskrnl.exe", name, TRUE, FALSE)')
    ordered(body("host/hexport.c", "WhResolveImport"),
            "resolveImport(module, name, FALSE, FALSE)")
    ordered(body("host/hexport.c", "resolveImport"),
            'if ((p = real("ntoskrnl.exe", name, usbdTable))) return p;',
            'if (!WhStrICmp(name, "RtlGetVersion"))',
            'Wh600VersionFallback(level600, approximate != NULL)',
            'if (provider == WH600_VERSION_XP) return WhXpVersionFallback();',
            'if (provider == WH600_VERSION_NONE) return NULL;',
            'if ((p = WhLegacySecurityRoutine(name))) return p;',
            'if (!runtime && (p = lookup(WhKernelFallbackWdf, name))',
            'lookup(WhKernelFallback, name)')

    pnp = "host/hpnp.c"
    interface = body(pnp, "registerInterfaceOf")
    wait = "WhInterfaceLockAcquire()"
    unlock = "WhInterfaceLockRelease()"
    for path, routine in ((pnp, "WhIoRegisterDeviceInterface"), (pnp, "WhIoGetDeviceInterfaces"),
                          (pnp, "WhIoGetDeviceInterfaceAlias"), (pnp, "WhIoSetDeviceInterfaceState"),
                          (affinity_host, "ioRegisterPlugPlayNotification"),
                          ("host/hbus.c", "WhNodeStart")):
        code = body(path, routine)
        assert code.count(wait) == code.count(unlock) == 1, routine
        ordered(code, wait, "if (!NT_SUCCESS(status))", "return status;", unlock)
        start = code.index("return status;", code.index(wait)) + len("return status;")
        assert "return " not in code[start:code.index(unlock)], routine
    ordered(body(pnp, "WhDisableDeviceInterfaces"), wait, "openInterfaceList()",
            "setInterfaceState(target, &link, FALSE)", "ZwClose(list)", unlock)
    ordered(body(pnp, "WhIoSetDeviceInterfaceState"), wait,
            "enable ? WhRunWithStack(enableAction, link, WH_INTERFACE_STACK) : disableInterface(link)", unlock)
    ordered(body("host/hbus.c", "WhNodeStart"), wait, "n->InterfacesReady = TRUE",
            "WkNoticeStarted(n)", unlock)
    # Registration runs under the caller's hold (WhIoRegisterDeviceInterface):
    # an instance keeps its index (record 0090), and a new entry is published
    # by its Identity last; under 6.00 CategoryGuid follows the AddReg tree.
    assert wait not in interface and unlock not in interface
    ordered(body(pnp, "WhIoRegisterDeviceInterface"), wait,
            "WhRunWithStack(registerAction, &request, WH_INTERFACE_STACK)", unlock, "return status;")
    ordered(body(pnp, "registerAction"), "WhAlloc(PagedPool, sizeof(*work))", "if (!work) return STATUS_INSUFFICIENT_RESOURCES;",
            "registerInterfaceOf(work, r->Node, r->Category, r->Reference, r->Link)", "WhFree(work)", "return status;")
    ordered(body(pnp, "enableAction"), "WhAlloc(PagedPool,", "setInterfaceState(target, context, TRUE)", "WhFree(target)")
    for routine in ("registerAction", "enableAction"):
        assert "WhInterfaceLock" not in body(pnp, routine), routine
    ordered(interface, "status = findInterface(list, id, &work->Old, &index, &entry);",
            'status = WhSetValue(entry, L"Category",',
            "if (NT_SUCCESS(status) && !level600)", 'status = WhSetValue(entry, L"CategoryGuid",',
            'if (NT_SUCCESS(status)) status = WhSetValue(entry, L"Path",',
            "if (NT_SUCCESS(status) && n->Function)", 'status = WhSetValue(entry, L"Driver",',
            "if (NT_SUCCESS(status) && (id->Reference[0] || level600))", 'status = WhSetValue(entry, L"Reference",',
            "if (NT_SUCCESS(status) && level600)", 'status = WhSetValue(entry, L"PropertyInstance",',
            "if (NT_SUCCESS(status)) {\n            if (level600) status = interfaceAddReg(n, id->Reference, entry, TRUE);\n"
            "            else if (id->Reference[0]) interfaceAddReg(n, id->Reference, entry, FALSE);\n        }",
            "if (NT_SUCCESS(status) && level600)", 'status = WhSetValue(entry, L"CategoryGuid",',
            "if (!NT_SUCCESS(status)) goto rollback;",
            'status = WhSetValue(entry, L"Enabled",', "if (!NT_SUCCESS(status)) goto rollback;",
            'status = WhSetValue(entry, L"Target", REG_SZ, target, (ULONG)(WhWcsLen(target) + 1) * 2);\n'
            "        if (!NT_SUCCESS(status)) {",
            'status = WhSetValue(entry, L"Identity",', "if (!NT_SUCCESS(status)) goto rollback;",
            "interfaceCount = index + 1;",
            "rollback:\n    if (!exists) {\n        WhLog(\"host: interface %u registration failed (%x)\\n\", index, status);\n"
            "        rollbackInterface(entry, index);\n    }\ndone:")
    ordered(body(pnp, "WhIoGetDeviceInterfaces"), wait, "WhListInterfaces(", unlock)
    ordered(body(pnp, "WhIoGetDeviceInterfaceAlias"), wait, "openInterfaceList()",
            "interfaceIdentityAt(", "ZwClose(list)", unlock, "return status;")
    assert "WhInterfaceLock" not in body(pnp, "WhListInterfaces")
    ordered(body(affinity_host, "ioRegisterPlugPlayNotification"), wait, "WhListInterfaces(",
            unlock, "WkNotifyExisting(")
    ordered(body(pnp, "deleteInterfaceChildren"), "enumerateCopyKey(entry, index",
            "WhOpenKey(&child", "deleteInterfaceChildren(child, buffer, size, depth + 1, limit)",
            "ZwDeleteKey(child)", "ZwClose(child)", "if (!NT_SUCCESS(status)) ++index")
    ordered(body(pnp, "deleteInterfaceKey"), "WhDeleteInterfaceChildren(key)", "ZwDeleteKey(key)")
    ordered(body(pnp, "WhDeleteInterfaceChildren"), "deleteInterfaceTreeChildren(entry, ~0UL)")
    ordered(body(pnp, "deleteInterfaceTreeChildren"), "WhAlloc(PagedPool, size)",
            "deleteInterfaceChildren(entry, &buffer, &size, 0, limit)", "WhFree(buffer)")
    ordered(body(pnp, "rollbackInterface"), 'L"CategoryGuid", L"Target", L"Category", L"Path"',
            "deleteInterfaceTreeChildren(entry, WH_ADDREG_CHILD_DEPTH)", "status = ZwDeleteKey(entry)",
            "if (NT_SUCCESS(status)) return;", "ZwDeleteValueKey(entry, &name)",
            "rollback left a registry key")
    ordered(body(pnp, "growCopyBuffer"), "required > WH_COPY_BUFFER_MAX - extra",
            "required + extra <= *size", "WhAlloc(PagedPool, required + extra)",
            "WhFree(*buffer)", "*buffer = grown", "*size = required + extra")
    ordered(body(pnp, "enumerateCopyKey"), "do {", "ZwEnumerateKey(key, index",
            "STATUS_BUFFER_OVERFLOW && status != STATUS_BUFFER_TOO_SMALL",
            "growCopyBuffer(buffer, size, got, sizeof(WCHAR), STATUS_NAME_TOO_LONG)",
            "while (NT_SUCCESS(status))")
    ordered(body(pnp, "copyTree"), "WhAlloc(PagedPool, WH_COPY_BUFFER)",
            "if (!buffer) {", "return STATUS_INSUFFICIENT_RESOURCES;", "for (;;)",
            "status = ZwEnumerateValueKey(from, index",
            "if (status != STATUS_BUFFER_OVERFLOW && status != STATUS_BUFFER_TOO_SMALL) break;",
            "growCopyBuffer(&buffer, &bytes, got, 0, STATUS_BUFFER_OVERFLOW)",
            "if (NT_SUCCESS(status)) continue;", "if (level600) goto done;", "skipped = TRUE;", "break;", "if (skipped) continue;",
            "v = (KEY_VALUE_FULL_INFORMATION *)buffer",
            "if (level600 && WhInterfaceReservedValue(name.Buffer, name.Length / sizeof(WCHAR),",
            "depth, foldInterfaceValueChar)) continue", "status = WhSetValueKey",
            "if (level600 && !NT_SUCCESS(status)) goto done;",
            "if (level600 && status != STATUS_NO_MORE_ENTRIES) goto done;",
            "status = level600 ? enumerateCopyKey(from, index, &buffer, &bytes)",
            "WH_COPY_BUFFER - 162", "WH_COPY_BUFFER - 160", "if (n > 63) n = 63",
            "status = WhOpenKey(&a", "status = WhOpenKey(&b",
            "status = copyTree(a, b, depth + 1, level600, marked, kept)", "ZwClose(b)", "ZwClose(a)",
            "if (level600 && !NT_SUCCESS(status)) goto done;", "WhFree(buffer)", "return status")
    ordered(body("host/hpnp.c", "setInterfaceState"),
            "ULONG bytes = interfaceReadBytes(WH_INTERFACE_TARGET_LEGACY * sizeof(WCHAR));",
            "readInterfaceTarget(entry, target, bytes)")
    state = body("host/hpnp.c", "setInterfaceState")
    first = state.index("ULONG bytes = interfaceReadBytes(")
    between = state[first:state.index("readInterfaceTarget(entry, target, bytes)")]
    assert not re.search(r"\bbytes\s*=[^=]", between.split(";", 1)[1]), between
    ordered(body("host/hpnp.c", "interfaceEntry"),
            "t = interfaceReadBytes(WH_INTERFACE_TARGET_LEGACY * sizeof(WCHAR))",
            "readInterfaceTarget(entry, target, t)")
    # NT 3.x: the provenance wrapper gives its routine back before the host's
    # PoCallDriver wraps the slot (hirp.c, WhNt3UnwrapSlot).
    ordered(body("host/hkernel.c", "WhPoCallDriver"), "slot = IoGetNextIrpStackLocation(irp);",
            "if (WhNtVersion < 0x0400) WhNt3UnwrapSlot(irp, slot);", "send->Completion = slot->CompletionRoutine;")
    # WhPnpRun's callers hold the PnP lock: its asynchronous report drain
    # must not take it again (the lock is not recursive).
    run = body("host/hbus.c", "WhPnpRun")
    assert "WhPnpLock" not in run and "pnpLockWait" not in run
    ordered(run, "enumerate(n);", "if (asyncFirst) drainCustom(TRUE);", "--pnpRunning;")
    # The interrupt thunk runs on a single-processor 386 too: no lock xadd
    # or lock cmpxchg in its paths, only the CPU-selected interlock.
    irq = (SRC / "host/hiopure.h").read_text(encoding="ascii")
    for form in ("WK_FETCH_ADD", "WK_ADD_FETCH", "WK_CMPXCHG", "WK_CMPXCHG_PTR"):
        assert form not in irq, form
    ordered(body("host/hio120.c", "irqFetchAdd"), "WhInterlockedFetchAdd(p, v)")
    ordered(body("host/hio120.c", "irqCompareExchange"), "WhInterlockedCompareExchange(p, v, c)")
    ordered(body("host/hio120.c", "ioConnectInterrupt"), "if (!WhInterlockedSupported()) return STATUS_NOT_SUPPORTED;",
            "WhIrqConnect(&interrupts, &irqOps,")
    ordered(body("host/hkernel.c", "WhInterlockedFetchAdd"), "WkX86FetchAdd(interlockMode, v, x)")
    # Every removal disables the node's interfaces, the node kept or not, and
    # a surprise removal at once; the shutdown coordinator has one deadline.
    ordered(body("host/hbus.c", "finalRemove"), "status = WhSendRemove(n->Pdo, &completed, &pending);",
            "WhDisableDeviceInterfaces(n->Name);", "if (completed) WhRequestUnload();")
    ordered(body("host/hbus.c", "surpriseAll"), "IRP_MN_SURPRISE_REMOVAL", "tellGone(n);",
            "WhDisableDeviceInterfaces(n->Name);")
    ordered(body("host/hwdm.c", "shutdownThread"),
            "WkShutdownDrain(&shutdownState, &shutdownOps, (ULONGLONG)3 * 10000000);")
    shutdown = (SRC / "host/hwdm.c").read_text(encoding="ascii")
    assert "shutdownSignal, shutdownWait, shutdownEnded, shutdownLog" in shutdown
    ordered(body("host/hwdm.c", "shutdownEnded"), "zero.QuadPart = 0;",
            "KeWaitForSingleObject(thread, Executive, KernelMode, FALSE, &zero) == STATUS_SUCCESS;")
    assert "WhLog(" in body("host/hwdm.c", "shutdownLog")
    # The barrier's callers share one deadline, set at the first call, for
    # the publication and the drain alike: no wait without a bound.
    # A notification timer armed once is waited on with each event, so no
    # time spent between the waits is counted again.
    barrier = body("host/hwdm.c", "WhShutdownEvents")
    ordered(barrier, "if (!begun) {", "KeSetTimer(&shutdownBarrierTimer, due, NULL);", "begun = TRUE;",
            "KeSetEvent(&shutdownWake, IO_NO_INCREMENT, FALSE);",
            "objects[1] = &shutdownBarrierTimer;", "objects[0] = &shutdownPublished;",
            "KeWaitForMultipleObjects(2, objects, WaitAny,", "== STATUS_WAIT_0",
            "objects[0] = &shutdownDrained;", "KeWaitForMultipleObjects(2, objects, WaitAny,", "== STATUS_WAIT_0")
    assert barrier.count("KeSetTimer(") == 1 and barrier.count("3) * 10000000") == 1
    assert "KeWaitForSingleObject" not in barrier
    # Relative (negative) 3 s, the timer initialized with the events and
    # cancelled at the image's exit.
    assert "due.QuadPart = -WK_S64C(3) * 10000000;" in barrier
    assert barrier.count("FALSE, NULL, NULL) == STATUS_WAIT_0") == 2
    ordered(body("host/hwdm.c", "WhWdmInit"), "KeInitializeEvent(&shutdownDrained, NotificationEvent, FALSE);",
            "KeInitializeTimer(&shutdownBarrierTimer);")
    assert "KeCancelTimer(&shutdownBarrierTimer);" in body("host/hwdm.c", "WhWdmExit")
    quiet = body("host/hbus.c", "WhNodesMade")
    assert "customRunning[FALSE] || customRunning[TRUE]" in quiet
    ordered(body("host/hbus.c", "drainCustom"), "KeAcquireSpinLock(&treeLock, &old);",
            "customRunning[async] = (BOOLEAN)(c != NULL);", "KeReleaseSpinLock(&treeLock, old);")
    # A held deletion with no table room: the start record, else a host PDO's
    # own WH_PDO (the PCI and USB PDOs have no start record).
    ordered(body("host/hio120.c", "WhMarkDeletePending"), "record->DeletePending = TRUE;",
            "pdo = WhPdoFromDevice(device);", "pdo->DeletePending = TRUE;")
    ordered(body("host/hio120.c", "WhTakeDeletePending"), "WhPdoFromDevice(device)",
            "pdo->DeletePending = FALSE;")
    # A removed node's interfaces are disabled, its transient ones retired.
    ordered(body("host/hbus.c", "nodeDelete"), "n->Gone = TRUE;", "WhDisableDeviceInterfaces(n->Name);",
            "WhRetireTransientInterfaces(n);", "WhNodeRelease(n);")
    ordered(body("host/hpnp.c", "readInterfaceTarget"), "ULONG bytes = capacity",
            'WhQueryValue(entry, L"Target", &type, target, &bytes)')
    ordered(body("host/hpnp.c", "interfaceAddReg"),
            'L"Interfaces", &interfaces', "WhOpenKey(&source, interfaces, reference, FALSE)",
            "status = copyTree(source, entry, 0, level600, NULL, NULL)", "ZwClose(source)", "return status;")
    # One KMDF ledger: the intent journal for interrupted commands, with the
    # safety rules (a changed key keeps its record and reports an error, only
    # repair drops a record, unregister goes on past one key's error).
    register = body("qa/hostctl.c", "kmdfRegisterKey")
    ordered(register, "kmdfOpenOrCreate(ledger, key, &handle)", "kmdfOwnership(ledger, key, &record)",
            "if (error == ERROR_SUCCESS && !kmdfSameWrite(&record.Prior, &written))",
            "error = kmdfStale(key);", "HcKmdfWriteValue(",
            "kmdfChange(ledger, key, handle, record.Prior, HC_KMDF_SET, i, 0)")
    assert "kmdfCheckpoint(" not in register and "Flags = 0" not in register
    unregister = body("qa/hostctl.c", "kmdfUnregisterKey")
    ordered(unregister, "kmdfNeedsTimestamp(key) && !kmdfSameWrite(&record.Prior, &written)",
            "error = kmdfStale(key);", "HC_KMDF_DELETE, i, 0)", "error = kmdfStale(key);",
            "HcKmdfRemoveKey(record.Prior.Flags, subkeys, values)", "HC_KMDF_DROP, 0, 0)",
            "HcKmdfKeepCreated(record.Prior.Flags, !kmdfNeedsTimestamp(key))",
            "kmdfCheckpoint(ledger, key, record.Prior)")
    trace = body("qa/hostctl.c", "kmdfSetTrace")
    assert "Flags = 0" not in trace and "kmdfCheckpoint(" not in trace
    assert "= HC_KMDF_DISOWNED;" not in body("qa/hostctl.c", "kmdfReconcile")
    repair = body("qa/hostctl.c", "kmdfRepairKey")
    ordered(repair, "kmdfObserve(key, &record, &written, &applied)", "kmdfReconcile(ledger, key, 0)",
            "HcKmdfRepairAction(", "HC_KMDF_REPAIR_KEEP", "HC_KMDF_REPAIR_REPORT_AND_DROP", "kmdfRead(",
            "RegCloseKey(handle)", "kmdfCheckpoint(ledger, key, record.Prior)")
    assert "RegDeleteKey(" not in repair and "RegSetValue" not in repair and "kmdfPut(" not in repair
    ordered(body("qa/hostctl.c", "kmdfCommand"), "blocked & (1UL << i)", "deferred & (1UL << i)",
            "kmdfRepairKey(ledger, &kmdfKeys[i], &reconciled)", "kmdfUnregisterKey(ledger, &kmdfKeys[i])",
            "deferred |= kmdfAncestors(i);", "if (error == ERROR_SUCCESS) error = each;")
    ordered(body("host/hkernel.c", "queueWorkItem"), "WhHoldIoObjectWork", "ExQueueWorkItem")
    ordered(body("host/hdriver.c", "holdDriverObjectWork"),
            "Wh600CanHoldObjectOwner(driver->Image != NULL,",
            "driver->Image && driver->Image->Retiring, unloadWork)",
            "WhUnloadHold(&driver->Rundown.Work, &driver->Rundown.WorkUnknown)")
    ordered(body("host/hdriver.c", "WhHoldIoObjectWork"),
            "IO_TYPE_DEVICE", "Wh600WorkDriverObject", "->DriverObject",
            "holdDriverObjectWork(driver, TRUE, owner)")
    ordered(body("host/hkernel.c", "workItemThunk"),
            "routineEx(object, argument, w)", "ObDereferenceObject(object)",
            "WhDropDriverWork(objectOwner)")


def selftest():
    check_wdm600_call_sites()
    probe = "apcIds[] = { { 0x10, 0x20, 0x30, 1 }\n};"
    assert host_resolve.apc_identity(probe, 0x10, 0x20)
    assert not host_resolve.apc_identity(probe, 0x10, 0x21)
    assert not host_resolve.apc_identity(probe, 0x11, 0x20)
    assert not host_resolve.apc_identity("", 0x10, 0x20)
    # The library readers.
    short = _short_import("_KeFoo@8", "NTOSKRNL.EXE")
    assert import_of(short) == ("NTOSKRNL.EXE", "KeFoo"), import_of(short)
    short = _short_import("@KfBar@4", "HAL.DLL", 2)
    assert import_of(short) == ("HAL.DLL", "KfBar@4"), import_of(short)
    # A long-form member: one section .idata$6 holding hint 0 and "IoBaz".
    raw = b"\0\0IoBaz\0"
    head = struct.pack("<HHIIIHH", 0x14C, 1, 0, 0, 0, 0, 0)
    sect = b".idata$6" + struct.pack("<IIIIIIHHI", 0, 0, len(raw), 60, 0, 0, 0, 0, 0)
    assert import_of(head + sect + raw) == (None, "IoBaz")
    arch = b"!<arch>\n" + _member("/", b"x") + _member("NTOSKRNL.EXE/", head + sect + raw)
    assert [n for n, _ in ar_members(arch)] == ["NTOSKRNL.EXE/"]

    t = _Tree()
    try:
        # The table readers, and the approximations read only for the opted-in set.
        assert table_names([t.src / "kernel" / "vxd_syn.c"], ("WK_EXPORT",)) == set(t.vmm)
        assert table_names([t.src / "kernel" / "vxd_syn.c"], ("WH_EXPORT",)) == set()
        assert vmm_names(t.src, t.SHARED) == {"KeOne", "KeTwo", "IoThree", "HalFive"}
        assert vmm_names(t.src, t.SHARED, opted=True) == {"KeOne", "KeTwo", "IoThree", "IoFour", "HalFive"}
        assert host_names(t.src, t.SHARED) == {"KeOne", "IoThree", "HalFive"}
        assert host_names(t.src, t.SHARED, opted=True) == {"KeOne", "IoThree", "HalFive", "IoFour"}
        assert "HalFive" not in host_names(t.src, {"kernel/wdmsyn.c": ("vmm",)})
        assert "HalFive" in vmm_names(t.src, {"kernel/wdmsyn.c": ("vmm",)})
        assert "HalFive" not in vmm_names(t.src, {"kernel/wdmsyn.c": ("host",)})
        # The headers' levels: a number, a macro naming another, one not defined.
        assert header_level(t.src / "host" / "htree.h", "WH_WDM_MINOR") == 0x10
        assert header_level(t.src / "host" / "htree.h", "WH_WDM_MINOR_OPTED", 0x10) == 0x10
        p = t.root / "levels.h"
        p.write_text("#define A (B)\n#define B 0x20u // note\n#define C A + 1\n")
        assert header_level(p, "A") == 0x20
        for bad in ("C", "D"):
            try:
                header_level(p, bad)
            except ValueError:
                pass
            else:
                raise AssertionError("header_level read %s" % bad)

        # The cycle: cover with no earlier CSV, every NT column unread.
        cover(t.level, t.floor, t.surface, t.src, t.SHARED)
        header, rows = read_csv(t.surface)
        assert header == SURFACE_HEADER and len(rows) == 5
        assert all(r[5:9] == ["unread"] * 4 for r in rows)
        assert [r[1] for r in rows] == ["HalFive", "IoFour", "IoThree", "KeOne", "KeTwo"]
        assert [r[2] for r in rows] == ["yes", "", "", "yes", "yes"]
        # Unread is missing on the host where no host table has the name:
        # KeTwo, a 1.10 name, holds the host below the 1.10 it states.
        t.state_rows(KeTwo=["exact", "0005", "", "missing", "unread", ""])
        failures = t.check()
        _expect(failures, "WH_WDM_MINOR states 1.10, whose names are not all there: KeTwo")
        assert len(failures) == 2, failures      # and the opted-in level, the same 1.10
        # resolve gives the four columns: KeTwo the systems', IoFour missing on NT 3.1 only.
        resolve(t.root / "exports", t.surface, t.src)
        header, rows = read_csv(t.surface)
        got = {r[1]: r[5:9] for r in rows}
        assert got["KeTwo"] == ["system"] * 4, got
        assert got["IoFour"] == ["missing", "system", "system", "system"], got
        assert got["KeOne"] == ["host"] * 4 and got["HalFive"] == ["host"] * 4, got
        t.state_rows()
        assert t.check() == [], t.check()
        failures, summary = levelcheck(t.src, t.surface, t.state, t.floor10, 5, t.SHARED)
        assert "VMM 1.0, VMM opted in 1.20, host 1.10, host opted in 1.10" in summary, summary
        # A second cover carries the columns over by name; a new name gets unread.
        _library(t.level, t.LEVEL + [("NTOSKRNL.EXE", "ZwSix")])
        cover(t.level, t.floor, t.surface, t.src, t.SHARED)
        header, rows = read_csv(t.surface)
        again = {r[1]: r[5:9] for r in rows}
        assert all(again[n] == got[n] for n in got), again
        assert again["ZwSix"] == ["unread"] * 4
        _expect(t.check(), "rows, not 5")
        _expect(t.check(), "no row for ZwSix")
        _expect(t.check(), "WK_WDM_IMPLEMENTED_OPTED states 1.20", "ZwSix")
        _library(t.level, t.LEVEL)
        cover(t.level, t.floor, t.surface, t.src, t.SHARED)
        assert t.check() == [], t.check()

        # The opted VMM surface (record 0042, section 3.5): a name taken from
        # the tables fails the opted 1.20, as the CSV and the list show.
        t.vmm.remove("IoThree")
        t.write_tree()
        failures = t.check()
        _expect(failures, "WK_WDM_IMPLEMENTED_OPTED states 1.20, whose names are not all there: IoThree")
        _expect(failures, "IoThree: WINWDM.386 stage 2 says 'yes', the tables do not")
        _expect(failures, "IoThree: VMM exact, but the surface check finds it missing")
        t.vmm.append("IoThree")
        t.write_tree()
        cover(t.level, t.floor, t.surface, t.src, t.SHARED)
        t.state_rows()
        assert t.check() == [], t.check()
        # An approximation taken out of the table: the opted set loses IoFour.
        t.vmm_approx[:] = []
        t.write_tree()
        cover(t.level, t.floor, t.surface, t.src, t.SHARED)
        t.state_rows()
        _expect(t.check(), "WK_WDM_IMPLEMENTED_OPTED states 1.20, whose names are not all there: IoFour")
        t.vmm_approx[:] = ["IoFour"]
        t.write_tree()
        cover(t.level, t.floor, t.surface, t.src, t.SHARED)
        t.state_rows()
        assert t.check() == [], t.check()
        # The default 1.0 is held to the floor alone: with the opted level at
        # 1.0 too, a 1.10 name taken away changes nothing.
        t.levels["WK_WDM_IMPLEMENTED_OPTED"] = "0x100u"
        t.write_tree()
        t.vmm.remove("KeTwo")
        t.write_tree()
        cover(t.level, t.floor, t.surface, t.src, t.SHARED)
        t.state_rows(KeTwo=["missing", "0040", "", "exact", "the systems'", ""])
        assert t.check() == [], t.check()
        # A floor name taken: the default 1.0 fails.
        t.vmm.remove("KeOne")
        t.write_tree()
        cover(t.level, t.floor, t.surface, t.src, t.SHARED)
        t.state_rows(KeTwo=["missing", "0040", "", "exact", "the systems'", ""],
                     KeOne=["missing", "0040", "", "exact", "0005", ""])
        _expect(t.check(), "WK_WDM_IMPLEMENTED states 1.0, whose names are not all there: KeOne")
        t.vmm[:] = ["KeOne", "KeTwo", "IoThree"]
        t.levels["WK_WDM_IMPLEMENTED_OPTED"] = "0x120u"
        t.write_tree()
        cover(t.level, t.floor, t.surface, t.src, t.SHARED)
        t.state_rows()
        assert t.check() == [], t.check()
        # A level the check does not know.
        t.levels["WK_WDM_IMPLEMENTED"] = "0x105u"
        t.write_tree()
        _expect(t.check(), "WK_WDM_IMPLEMENTED states 0x105, not a level the check knows")
        t.levels["WK_WDM_IMPLEMENTED"] = "0x100u"
        t.write_tree()

        # A host constant raised with a name missing: IoFour is missing on NT 3.1.
        t.levels["WH_WDM_MINOR"] = "0x20u"
        t.write_tree()
        failures = t.check()
        _expect(failures, "WH_WDM_MINOR states 1.20, whose names are not all there: IoFour")
        _expect(failures, "WH_WDM_MINOR states 1.20, with rows not ready: IoFour")
        t.levels["WH_WDM_MINOR"] = "0x10u"
        # The opted-in level: absent is 1.10; at 1.20 the approximation and the
        # option row let it pass; without the approximation it fails.
        t.levels["WH_WDM_MINOR_OPTED"] = "0x20u"
        t.write_tree()
        assert t.check() == [], t.check()
        t.state_rows(IoFour=["missing", "0042, 3.4", "option", "partial", "0040, 5.2", "option"])
        assert t.check() == [], t.check()
        t.levels["WH_WDM_MINOR"] = "0x20u"
        t.write_tree()
        _expect(t.check(), "WH_WDM_MINOR states 1.20, with rows not ready: IoFour")
        t.levels["WH_WDM_MINOR"] = "0x10u"
        t.approximate[:] = []
        t.write_tree()
        _expect(t.check(), "WH_WDM_MINOR_OPTED states 1.20, whose names are not all there: IoFour")
        _expect(t.check(), "IoFour: Host partial, but the surface check finds it missing")
        t.approximate[:] = ["IoFour"]
        t.write_tree()
        t.state_rows(IoFour=["missing", "0042, 3.4", "option", "missing", "0040, 5.2", ""])
        _expect(t.check(), "WH_WDM_MINOR_OPTED states 1.20, with rows not ready: IoFour")
        # The opted level as a macro naming the default one.
        t.levels["WH_WDM_MINOR_OPTED"] = "WH_WDM_MINOR"
        t.write_tree()
        assert t.check() == [], t.check()
        del t.levels["WH_WDM_MINOR_OPTED"]
        t.write_tree()
        t.state_rows()

        # The readiness gate: a VMM row not exact blocks the opted 1.20, and
        # carrying option lets it pass.
        t.state_rows(IoThree=["partial", "0040", "", "exact", "0040", ""])
        _expect(t.check(), "WK_WDM_IMPLEMENTED_OPTED states 1.20, with rows not ready: IoThree")
        t.state_rows(IoThree=["partial", "0040", "question 1", "exact", "0040", ""])
        _expect(t.check(), "WK_WDM_IMPLEMENTED_OPTED states 1.20, with rows not ready: IoThree")
        t.state_rows(IoThree=["partial", "0040", "option", "exact", "0040", ""])
        assert t.check() == [], t.check()
        # The default constant at 1.20 is held to exact rows alone: an option
        # row does not let it pass.
        t.levels["WK_WDM_IMPLEMENTED"] = "0x120u"
        t.write_tree()
        _expect(t.check(), "WK_WDM_IMPLEMENTED states 1.20", "IoThree")
        t.levels["WK_WDM_IMPLEMENTED"] = "0x100u"
        t.write_tree()
        t.state_rows()
        # An exact host name the systems supply and no host table has passes;
        # one release's evidence taken away fails.
        t.state_rows()
        assert t.check() == []
        t.edit_surface("KeTwo", "NT 3.5", "host")
        _expect(t.check(), "KeTwo: Host exact, but the surface check finds it missing")
        t.edit_surface("KeTwo", "NT 3.5", "missing")
        _expect(t.check(), "KeTwo: Host exact, but the surface check finds it missing")
        t.edit_surface("KeTwo", "NT 3.5", "system")
        # The list's own rules.
        t.state_rows(KeOne=["exact", "0005", "approximate", "exact", "0005", ""])
        _expect(t.check(), "KeOne: VMM approved 'approximate'")
        t.state_rows(IoThree=["exact", "0040", "", "partial", "0040", ""])
        _expect(t.check(), "IoThree: a partial host row without option")
        t.state_rows(IoThree=["exact", "0040", "", "partial", "0040", "option"])
        assert t.check() == [], t.check()
        t.state_rows(IoThree=["exact", "0040", "", "approximate", "0040", ""])
        _expect(t.check(), "IoThree: Host state 'approximate'")
        t.state_rows(KeOne=["exact", "", "", "exact", "0005", ""])
        _expect(t.check(), "KeOne: no VMM record")
        t.state_rows(IoFour=["exact", "0040", "", "exact", "0040", ""])
        _expect(t.check(), "IoFour: Host exact, but the surface check finds it missing")
        t.state_rows(KeOne=["missing", "0005", "", "exact", "0005", ""])
        _expect(t.check(), "KeOne: VMM missing, but the surface check finds it there")
        t.state_rows()
        header, rows = read_csv(t.state)
        write_csv(t.state, header, rows + [rows[0]])
        _expect(t.check(), rows[0][1] + " twice")
        write_csv(t.state, header, rows[1:])
        _expect(t.check(), "no row for " + rows[0][1])
        t.state_rows()
        # The surface CSV's own rules.
        header, rows = read_csv(t.surface)
        write_csv(t.surface, header, rows + [rows[0]])
        _expect(t.check(), "a name twice")
        write_csv(t.surface, header, rows)
        t.edit_surface("KeOne", "NT 4.0", "maybe")
        _expect(t.check(), "KeOne: 'maybe' in NT 4.0")
        t.edit_surface("KeOne", "NT 4.0", "host")
        t.edit_surface("KeOne", "WDMHOST.SYS table", "")
        _expect(t.check(), "KeOne: WDMHOST.SYS table says '', the tables have it")
        cover(t.level, t.floor, t.surface, t.src, t.SHARED)
        assert t.check() == [], t.check()

        # SHARED against the build: a portable file a backend does not link.
        t.builder_host = "('bitmap',)"
        t.write_tree()
        _expect(shared_links(t.src, t.SHARED), "SHARED names kernel/wdmsyn.c for host, whose build (group_host) does not link it")
        _expect(t.check(), "SHARED names kernel/wdmsyn.c for host")
        t.builder_host = "('wdmsyn', 'bitmap')"
        t.write_tree()
        failures = shared_links(t.src, {"kernel/wdmsyn.c": ("vmm",)})
        _expect(failures, "the build links kernel/wdmsyn.c for host, whose tables (WkSvcExports, WkRtlExports, WkExtExports, WkRangeExports)")
        _expect(shared_links(t.src, dict(t.SHARED, **{"kernel/nothere.c": ("vmm",)})), "kernel/nothere.c, which does not exist")
        assert shared_links(t.src, t.SHARED) == []
        assert build_links(t.src) == {"vmm": {"kernel/vxd_syn.c", "kernel/wdmsyn.c"},
                                      "host": {"kernel/wdmsyn.c", "kernel/bitmap.c"}}, build_links(t.src)

        # The early allocator uses the reserve on two kernels. The free
        # wrapper handles the SpecifyCache allocation on all four.
        contiguous = ["MmAllocateContiguousMemory", "MmFreeContiguousMemory"]
        full_names = [module + "!" + name for module in ("NTOSKRNL.EXE", "hal.dll")
                      for name in contiguous]
        for system in host_resolve.SYSTEMS:
            _pe_exports(t.root / "exports" / system / "NTOSKRNL.EXE", contiguous)
            _pe_exports(t.root / "exports" / system / "HAL.DLL", [])
        where = host_resolve.resolve(t.root / "exports", full_names)
        for system in host_resolve.SYSTEMS:
            for name in contiguous:
                expected = "host" if system in ("nt31", "nt35") or name == contiguous[1] else "system"
                assert where[system]["NTOSKRNL.EXE!" + name] == expected, where[system]
                assert where[system]["hal.dll!" + name] == "system", where[system]

        # Complete native pairs take precedence; an unknown partial pair
        # gets two no-ops so a native leave cannot unbalance the counter.
        audited = ("DbgBreakPoint", "DbgBreakPointWithStatus", "KeLeaveCriticalRegion",
                   "KeEnterCriticalRegion", "ExInterlockedExtendZone",
                   "KeInitializeTimerEx", "KePulseEvent", "KeRaiseIrqlToSynchLevel")
        audit_imports = [module + "!" + name for module in ("ntoskrnl.exe", "hal.dll") for name in audited]
        audit_imports.append("ntoskrnl.exe!KeAreApcsDisabled")
        for system in host_resolve.SYSTEMS:
            folder = t.root / "exports" / system
            names = ["DbgBreakPoint", "KeLeaveCriticalRegion", "KeGetCurrentThread", "ExExtendZone"]
            if system != "nt31":
                names.append("KeEnterCriticalRegion")
            if system in ("nt351", "nt40"):
                names.append("KePulseEvent")
            if system == "nt40":
                names += ["DbgBreakPointWithStatus", "KeInitializeTimerEx"]
            _pe_exports(folder / "NTOSKRNL.EXE", names)
            _pe_exports(folder / "HAL.DLL", ["KeRaiseIrqlToSynchLevel"] if system == "nt40" else [])
        where = host_resolve.resolve(t.root / "exports", audit_imports)
        for system, imports in where.items():
            for module in ("ntoskrnl.exe", "hal.dll"):
                region = "host" if system == "nt31" else "system"
                expected = ["system", "system" if system == "nt40" else "host", region, region,
                            "host" if system == "nt31" and module == "ntoskrnl.exe" else None,
                            "system" if system == "nt40" else ("host" if module == "ntoskrnl.exe" else None),
                            "system" if system in ("nt351", "nt40") else (
                                "host" if module == "ntoskrnl.exe" else None),
                            "system" if system == "nt40" else None]
                assert [imports[module + "!" + name] for name in audited] == expected, (system, imports)
            assert imports["ntoskrnl.exe!KeAreApcsDisabled"] is None
        sample = t.root / "exports" / "nt31" / "NTOSKRNL.EXE"
        for stamp, checksum in ((0x2c51c0e8, 0x000c967a), (0x2c921d20, 0x000c519c), (0x2c51c08a, 0x000ca3d3)):
            kernel_image = bytearray(sample.read_bytes())
            struct.pack_into("<I", kernel_image, 0x40 + 8, stamp)
            struct.pack_into("<I", kernel_image, 0x40 + 24 + 64, checksum)
            sample.write_bytes(kernel_image)
            where = host_resolve.resolve(t.root / "exports", audit_imports)["nt31"]
            assert where["ntoskrnl.exe!KeEnterCriticalRegion"] == "host"
            assert where["ntoskrnl.exe!KeLeaveCriticalRegion"] == "system"
            assert where["ntoskrnl.exe!KeAreApcsDisabled"] == "host"

        # The base driver-service bindings use the kernel and remain unresolved
        # when its exports are absent.
        exports = t.root / "exports"
        for service in ("ZwLoadDriver", "ZwUnloadDriver"):
            full = "ntoskrnl.exe!" + service
            checks = 0
            for names, expected in (([service], "system"), ([], None)):
                for system in host_resolve.SYSTEMS:
                    _pe_exports(exports / system / "NTOSKRNL.EXE", names)
                    _pe_exports(exports / system / "HAL.DLL", [])
                where = host_resolve.resolve(exports, [full])
                for system in host_resolve.SYSTEMS:
                    assert where[system][full] == expected, (system, where[system])
                    checks += 1
            assert service not in host_names(opted=True)
            print("%s: %d base hosted import surface checks passed" % (service, checks + 1))
        assert "ZwLoadDriver" in vmm_names()

        # The batch B resource names retain their pre-6.00 host fallback
        # on every NT host, after the kernel's and HAL's own exports.
        resource_names = {"RtlCmEncodeMemIoResource", "RtlCmDecodeMemIoResource",
                          "RtlIoEncodeMemIoResource", "RtlIoDecodeMemIoResource"}
        assert resource_names <= host_resolve.host_table("WhKernelFallback3")
        resource_imports = ["ntoskrnl.exe!" + name for name in sorted(resource_names)]
        for provider in (None, "NTOSKRNL.EXE", "HAL.DLL"):
            for system in host_resolve.SYSTEMS:
                for image in ("NTOSKRNL.EXE", "HAL.DLL"):
                    _pe_exports(exports / system / image, sorted(resource_names) if image == provider else [])
            expected = "host" if provider is None else "system"
            for option in (0, 1):
                where = host_resolve.resolve(exports, resource_imports, approximate=option)
                for system, imports in where.items():
                    assert imports == dict.fromkeys(resource_imports, expected), (system, option, imports)
        print("Resource descriptor imports: base and WDM 1.20 fallback and native bindings passed")

        wdf_names = host_resolve.host_table("WhKernelFallbackWdf")
        assert "ZwUnloadDriver" not in wdf_names
        private_wdf = {"KeSetTargetProcessorDpc", "IoRegisterLastChanceShutdownNotification"}
        assert not private_wdf & wdf_names
        version_names = {"RtlGetVersion", "RtlVerifyVersionInfo", "VerSetConditionMask"}
        wdf_imports = ["ntoskrnl.exe!" + name for name in sorted(wdf_names | private_wdf | version_names)]
        for system in host_resolve.SYSTEMS:
            own_wdf = wdf_names | private_wdf | (version_names - {"RtlVerifyVersionInfo"}) if system == "nt40" else set()
            _pe_exports(exports / system / "NTOSKRNL.EXE", own_wdf)
        for option in (0, 1, 2):
            where = host_resolve.resolve(exports, wdf_imports, approximate=option)
            for system in host_resolve.SYSTEMS:
                for full in wdf_imports:
                    name = full.split("!", 1)[1]
                    offered = name in (wdf_names | version_names)
                    if name in {"RtlGetVersion", "RtlVerifyVersionInfo"}:
                        offered = option != 0
                    if name == "KeRevertToUserAffinityThread":
                        offered = option == 2
                    if name == "KeSetTargetProcessorDpc":
                        offered = system in ("nt31", "nt35")     # with one processor (record 0194)
                    expected = ("system" if system == "nt40" and name != "RtlVerifyVersionInfo"
                                else "host" if offered else None)
                    assert where[system][full] == expected, (system, full, option)
        assert {"PoGetSystemWake", "RtlGetVersion", "KiBugCheckData"} <= wdf_names
        assert "RtlGetVersion" not in host_names()
        assert "RtlGetVersion" in host_names(opted=True)
        assert "KeRevertToUserAffinityThread" not in host_names(opted=True)
        print("WDF fallback imports: %d general and native binding checks passed" %
              (len(wdf_imports) * len(host_resolve.SYSTEMS)))

        runtime = ["NTOSKRNL.EXE", "KeQueryRuntimeThread"]
        write_csv(t.surface, SURFACE_HEADER, [runtime + [""] * 7])
        write_csv(t.state, STATE_HEADER, [runtime + ["missing", "", "", "partial", "", "option"]])
        _pe_exports(exports / "nt351" / "NTOSKRNL.EXE", [runtime[1]])
        resolve(exports, t.surface, state=t.state)
        assert read_csv(t.surface)[1][0][5:] == ["missing", "missing", "system", "missing"]
        sample = exports / "nt35" / "NTOSKRNL.EXE"
        kernel_image = bytearray(sample.read_bytes())
        struct.pack_into("<I", kernel_image, 0x40 + 8, 0x2e6a07f7)
        struct.pack_into("<I", kernel_image, 0x40 + 24 + 64, 0x000bcfce)
        sample.write_bytes(kernel_image)
        _pe_exports(exports / "nt40" / "NTOSKRNL.EXE", [runtime[1]])
        resolve(exports, t.surface, state=t.state)
        assert read_csv(t.surface)[1][0][5:] == ["missing", "partial", "system", "system"]
    finally:
        t.close()
    # The tree's own SHARED agrees with its build.
    assert shared_links() == [], shared_links()
    print("wdm_level_surface selftest passed")


def main(argv):
    if argv[1:2] == ["selftest"]:
        selftest()
    elif argv[1:2] == ["levelcheck"] and len(argv) == 2:
        failures, summary = levelcheck()
        sys.path.insert(0, str(SRC / "qa"))
        try:
            import native_surface
            if header_level(SRC / "kernel" / "vxd_host.h", "WK_WDM_IMPLEMENTED_600") != 0x600:
                failures.append("WK_WDM_IMPLEMENTED_600 must equal 0x600")
            count, gates = native_surface.verify600(native_surface.NATIVE)
            summary += "; %d WDM 6.00 supplement names, complete on %s" % (
                count, ", ".join(system for system, _, complete in gates if complete))
        except (ValueError, native_surface.TableError) as error:
            failures.append(str(error))
        finally:
            sys.path.pop(0)
        for f in failures:
            print("levelcheck: FAIL %s" % f)
        if failures:
            return 1
        print("levelcheck passed: %s" % summary)
    elif argv[1:2] == ["surface"]:
        for path in argv[2:]:
            for dll, name in sorted(surface(path), key=lambda r: (r[0], r[1].lower())):
                print("%s!%s" % (dll, name))
    elif argv[1:2] == ["names"] and (len(argv) == 4 or argv[4:] == ["vmm"]):
        names(argv[2], argv[3], vmm_names() if len(argv) == 5 else None)
    elif argv[1:2] == ["cover"] and len(argv) == 5:
        print(cover(argv[2], argv[3], argv[4]))
    elif argv[1:2] == ["resolve"] and len(argv) == 4:
        print(resolve(argv[2], argv[3], state=STATE_CSV))
    else:
        print(__doc__)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
