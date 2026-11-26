"""Generates WKW120.SYS's export and import tables (design record 0041,
sections 3 and 10; design record 0039, section 3.4; design record 0042,
section 4.9).

Reads docs/testing/wdm-120-surface/native.csv (the per-name native table:
each exported name, its State on the four families, its Over names and its
Tree) and src/kernel/wkw120.common (the common import set of 401 pairs), and
writes, into build/W120/:

  wkw120x.asm     one jump thunk _W120X_<Name> per exported name, each
                  'jmp dword [_W120Target + 4*i]', i its place in the
                  ascending list, so that a jump preserves every calling
                  convention
  wkw120.def      the export directory: each name as Name=W120X_<Name>, the
                  private exports WkW120Initialize, WkW120SetOptions,
                  WkW120SetRegistered and WkW120SetSystemLookup by their
                  decorated names
  wkw120tab.c     _W120Target, the table of (name, Form) that
                  WkW120Initialize fills _W120Target from (Form 1 a form of
                  wkw120.c, Form 0 a name looked up in the portable export
                  tables), and the count
  wkw120-exports.txt  one exported name a line, the list the VxD's list
                  generator checks against
  wkw120imp.asm   extern __imp__<Name> for every common pair and the table
                  of { name string, module index, the import slot } the
                  98-family lookup reads each bound address from
  ntoskrnl.def, hal.def   import-library .def files, LIBRARY and EXPORTS the
                  undecorated names, for build_msvc.py's lib_def

The names the 2000 override groups of design record 0041, section 4.4, give
on 2000 alone are not of this step and are refused if they would be exported.
Every Over name of an exported name must be in the common set.

The self-test runs over a synthetic native.csv and common set and checks the
written files, and each refusal.

Usage, from src/:
  python3 installer/mkw120sys.py [--native CSV] [--common FILE] [--out DIR]
  python3 installer/mkw120sys.py selftest      (or --self-test)

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import csv
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.dirname(HERE)
NATIVE = os.path.join(SRC, "..", "docs", "testing", "wdm-120-surface", "native.csv")
COMMON = os.path.join(SRC, "kernel", "wkw120.common")
OUT = os.path.join(SRC, "build", "W120")

STATES = ("State 98 FE", "State 98 SE", "State ME", "State 2000")
MODULES = ("ntoskrnl.exe", "hal.dll")

# The names of the 2000 override groups (design record 0041, section 4.4),
# supplied on 2000 alone by the stub, not exported in this step.
SECTION44 = frozenset(("IoFreeErrorLogEntry", "IoSetStartIoAttributes",
                       "KeAcquireInterruptSpinLock", "KeReleaseInterruptSpinLock", "MmAdvanceMdl"))

# The private exports, in the order they are written and exported.
PRIVATE = (("WkW120Initialize", 0), ("WkW120SetOptions", 4),
           ("WkW120SetRegistered", 8), ("WkW120SetSystemLookup", 4))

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
    """1 for a form of wkw120.c, 0 for a portable export-table lookup, None
    for a name not of this step (the section 4.4 groups)."""
    if name in SECTION44:
        return None
    if tree == "kernel/wdmrtl.c":
        if name in ("InterlockedPopEntrySList", "InterlockedPushEntrySList"):
            return 1
        return 0
    if tree in TABLE_TREES:
        return 0
    if tree in FORM_TREES:
        return 1
    raise GenError("native: %s has tree %r" % (name, tree))


def exports(rows):
    """The exported names, ascending: every row exact or partial on some
    family, under ntoskrnl.exe or hal.dll, that this step supplies."""
    names = []
    for r in rows:
        if r["Module"].lower() not in MODULES:
            continue
        if not any(r[s] in ("exact", "partial") for s in STATES):
            continue
        names.append(r["Name"])
    return sorted(names)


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
    common_set = set(common)
    # The names this step supplies: exact or partial on some family, under
    # ntoskrnl.exe or hal.dll, but not the 2000 override groups (section 4.4).
    pairs = [(name, r) for name, r in exported_rows(rows) if kind_of(name, r["Tree"]) is not None]
    names = [name for name, r in pairs]
    kinds = [kind_of(name, r["Tree"]) for name, r in pairs]
    for name, r in pairs:
        for t in r["Over"].split():
            if t == "-":
                continue
            if over_pair(t) not in common_set:
                raise GenError("%s: Over name %s is not in the common set" % (name, t))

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

    # The export directory: the thunks first, then the private exports, both
    # numbered in order. link adds the underscore to the plain thunk name and
    # reads the decorated private name as it stands.
    lines = ["EXPORTS"]
    ordinal = 0
    for name in names:
        ordinal += 1
        lines.append("    %s=W120X_%s @%d" % (name, name, ordinal))
    for name, bytes_args in PRIVATE:
        ordinal += 1
        lines.append("    %s=_%s@%d @%d" % (name, name, bytes_args, ordinal))
    write_file(os.path.join(out, "wkw120.def"), "\n".join(lines) + "\n")

    # The table WkW120Initialize fills _W120Target from; In2000 marks the names
    # the supplement answers on 2000 (their State 2000 exact or partial), read
    # by W120_MmGetSystemRoutineAddress on its 2000 path.
    lines = ["/* WKW120.SYS's export table, generated from native.csv by",
             " * src/installer/mkw120sys.py (design record 0041, section 10). Form 1",
             " * is a form of wkw120.c, Form 0 a name looked up in the portable",
             " * export tables by WkW120Initialize; In2000 marks a name supplied on",
             " * 2000.", " */",
             "#include <ntddk.h>", "",
             "typedef struct { const char *Name; ULONG Form; ULONG In2000; } WK_W120_TABENT;", "",
             "PVOID W120Target[%d];" % len(names), "",
             "WK_W120_TABENT WkW120Table[] = {"]
    for name, kind, r in zip(names, kinds, [r for n, r in pairs]):
        in2000 = 1 if r["State 2000"] in ("exact", "partial") else 0
        lines.append("    { \"%s\", %d, %d }," % (name, kind, in2000))
    lines.append("};")
    lines.append("const ULONG WkW120Count = %d;" % len(names))
    write_file(os.path.join(out, "wkw120tab.c"), "\n".join(lines) + "\n")

    # The plain export list the VxD's list generator checks against, named so
    # that LINK's own WKW120.exp (the -implib export object) never overwrites
    # it on a case-insensitive build host.
    write_file(os.path.join(out, "wkw120-exports.txt"), "".join(n + "\r\n" for n in names))

    # The import table over the common set.
    lines = ["; WKW120.SYS's common import set, generated from wkw120.common by",
             "; src/installer/mkw120sys.py (design record 0039, section 3.4): one",
             "; import slot per pair, so that every common name is in the image and",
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
        lines = ["LIBRARY %s" % module, "EXPORTS"] + ["    %s" % n for n in by_module[module]]
        stem = "ntoskrnl" if module == "ntoskrnl.exe" else "hal"
        write_file(os.path.join(out, stem + ".def"), "\n".join(lines) + "\n")

    return len(names), len(common)


# ---------------------------------------------------------------------------
# Self-test
# ---------------------------------------------------------------------------

def selftest():
    import tempfile
    with tempfile.TemporaryDirectory() as t:
        native = os.path.join(t, "native.csv")
        with open(native, "w", newline="") as f:
            f.write("Module,Name,98 FE,98 SE,ME,2000 RTM,2000 SP1,2000 SP3,2000 SP4,Kind,Over,Tree,State 98 FE,State 98 SE,State ME,State 2000,Why\r\n"
                    "NTOSKRNL.EXE,IoForm,absent,present,present,present,present,present,present,portable,KeX,kernel/wkw120.c,exact,-,-,-,a\r\n"
                    "NTOSKRNL.EXE,IoTable,absent,present,present,present,present,present,present,portable,KeX,kernel/wdmrtl.c,exact,-,-,-,b\r\n"
                    "HAL.DLL,HalForm,absent,present,present,present,present,present,present,portable,hal:KfX,kernel/wkw120.c,exact,-,-,-,c\r\n"
                    "NTOSKRNL.EXE,IoLock,absent,present,present,present,present,present,present,portable,KeX,kernel/remove_lock.c,exact,-,-,-,d\r\n"
                    "NTOSKRNL.EXE,IoAbsent,absent,absent,absent,absent,absent,absent,absent,system-object,-,-,none,none,none,none,g\r\n")
        common = os.path.join(t, "common.txt")
        with open(common, "w", newline="") as f:
            f.write("ntoskrnl.exe KeX\r\nhal.dll KfX\r\n")
        out = os.path.join(t, "out")
        os.makedirs(out)
        rows = read_native(native)
        common_rows = read_common(common)
        got = gen(rows, common_rows, out)
        if got != (4, 2):
            return "counts %r" % (got,)

        def text(name):
            with open(os.path.join(out, name), newline="") as f:
                return f.read()

        with open(os.path.join(out, "wkw120-exports.txt"), "rb") as f:
            exp = f.read()
        if exp != b"HalForm\r\nIoForm\r\nIoLock\r\nIoTable\r\n":
            return "export list %r" % exp
        if "HalForm=W120X_HalForm @1" not in text("wkw120.def") or \
           "IoTable=W120X_IoTable @4" not in text("wkw120.def") or \
           "WkW120Initialize=_WkW120Initialize@0 @5" not in text("wkw120.def"):
            return "def %r" % text("wkw120.def")
        if "jmp     dword [_W120Target + 4*0]" not in text("wkw120x.asm") or \
           "jmp     dword [_W120Target + 4*3]" not in text("wkw120x.asm"):
            return "thunks"
        if '    { "HalForm", 1, 0 },' not in text("wkw120tab.c") or \
           '    { "IoTable", 0, 0 },' not in text("wkw120tab.c") or \
           "PVOID W120Target[4];" not in text("wkw120tab.c"):
            return "table"
        if "__imp__KeX" not in text("wkw120imp.asm") or \
           "dd      1" not in text("wkw120imp.asm") or \
           "_WkW120Imports:" not in text("wkw120imp.asm"):
            return "imports"
        if "LIBRARY ntoskrnl.exe" not in text("ntoskrnl.def") or \
           "LIBRARY hal.dll" not in text("hal.def"):
            return "import defs"
        # The section 4.4 name is not of this step: an export set that would
        # hold it alone writes no export.
        with open(native, "w", newline="") as f:
            f.write("Module,Name,98 FE,98 SE,ME,2000 RTM,2000 SP1,2000 SP3,2000 SP4,Kind,Over,Tree,State 98 FE,State 98 SE,State ME,State 2000,Why\r\n"
                    "NTOSKRNL.EXE,IoFreeErrorLogEntry,absent,absent,absent,absent,absent,absent,absent,system-object,-,kernel/wkw120.c,exact,exact,exact,exact,e\r\n")
        if gen(read_native(native), common_rows, out) != (0, 2):
            return "exported a section 4.4 name"
        # The wdmcpu.c name is a form of wkw120.c and is exported.
        with open(native, "w", newline="") as f:
            f.write("Module,Name,98 FE,98 SE,ME,2000 RTM,2000 SP1,2000 SP3,2000 SP4,Kind,Over,Tree,State 98 FE,State 98 SE,State ME,State 2000,Why\r\n"
                    "NTOSKRNL.EXE,ExIsProcessorFeaturePresent,absent,absent,absent,present,present,present,present,portable,-,kernel/wdmcpu.c,exact,exact,exact,-,f\r\n")
        if gen(read_native(native), common_rows, out) != (1, 2):
            return "did not export a wdmcpu.c name"
        # An Over name outside the common set is refused.
        with open(native, "w", newline="") as f:
            f.write("Module,Name,98 FE,98 SE,ME,2000 RTM,2000 SP1,2000 SP3,2000 SP4,Kind,Over,Tree,State 98 FE,State 98 SE,State ME,State 2000,Why\r\n"
                    "NTOSKRNL.EXE,IoForm,absent,present,present,present,present,present,present,portable,KeMissing,kernel/wkw120.c,exact,-,-,-,a\r\n")
        try:
            gen(read_native(native), common_rows, out)
        except GenError:
            pass
        else:
            return "took an Over name outside the common set"
        # The tracked native.csv: the export set holds every name the VxD's
        # list generator (installer/wkw120list.py, read here without its
        # further entries) registers from WKW120.SYS on the 98 family, and the
        # whole set is the 76 of record 0042 (every exact or partial name on
        # some family less the five of section 4.4).
        tracked = read_native(NATIVE)
        tracked_common = read_common(COMMON)
        exported = [n for n, r in exported_rows(tracked) if kind_of(n, r["Tree"]) is not None]
        sys.path.insert(0, HERE)
        try:
            import wkw120list
        finally:
            sys.path.pop(0)
        # The default names; the option names and IoIsWdmVersionAvailable's
        # level entry are record 0042's step 2, not exported yet.
        names98 = [e["name"] for e in wkw120list.names(NATIVE, None)
                   if not e["flags"] & (wkw120list.W120_OPTION | wkw120list.W120_LEVEL)]
        if len(exported) != 76:
            return "the export set is %d names, not 76" % len(exported)
        if len(names98) != 75 or any(n not in exported for n in names98):
            return "the 98-family names are not all exported"
        gen(tracked, tracked_common, out)
    return None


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
    a = ap.parse_args(argv[1:])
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
