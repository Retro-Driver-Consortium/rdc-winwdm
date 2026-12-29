"""The WDM 1.20 pairs each system with a WDM of its own lacks (design record 0039, section 2),
and the per-name native table of design record 0041.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later

A read-only comparison. The 466 (module, name) pairs of the XP DDK's wdm.lib
(docs/testing/wdm-120-surface/wdm120-surface.csv, columns Module and Name)
are set beside:

  --catalog9x FILE  rdc-usb-windows' docs/gap-analysis/wdm9x.csv: columns
                    module, name and one per system, each cell the VxD that
                    registers the pair there or "missing"; the systems read
                    are 98 FE, 98 SE and ME
  --catalog2k DIR   a folder of Windows 2000 export lists, one subfolder per
                    build (w2k-rtm, w2k-sp1, w2k-sp3, w2k-sp4), each holding
                    <module>.exp files of one exported name a line: ntoskrnl.exp
                    for NTOSKRNL.EXE, hal.exp for HAL.DLL

The module is compared case-insensitively, by its name without the
extension for the 2000 lists. For each system it prints the number of the
surface's pairs that system lacks.

The operation "table" also reads src/qa/native_kinds.csv, the tracked
analysis of record 0041: for each pair at least one system lacks, its kind
(portable, system-object, hard), the system names it is written over
("Over", ntoskrnl.exe unless written hal:Name), the tree file whose code
serves it ("Tree") and the state planned on each of 98 FE, 98 SE, ME and
2000 (exact, partial, none, or "-" where that system has the name; for
2000, "-" only where all four builds have it), with a line of why. It
checks that the kinds cover exactly the absent pairs, that each "-" stands
where the system has the name and only there, that a row supplies nothing
exactly when its Tree is "-", and that every Over name is a pair all seven
systems have (the supplement's import set, record 0041, section 3), then
writes docs/testing/wdm-120-surface/native.csv and prints the counts by
kind and state for each system. The operation "verify", which needs no
catalog, checks that the tracked native.csv agrees with the kinds table.

Usage, from src/:
  python3 qa/native_surface.py --catalog9x WDM9X.CSV --catalog2k DIR [--surface CSV]
  python3 qa/native_surface.py table --catalog9x WDM9X.CSV --catalog2k DIR [--surface CSV] [--kinds CSV] [--out CSV]
  python3 qa/native_surface.py verify [--kinds CSV] [--native CSV]
  python3 qa/native_surface.py common --catalog9x WDM9X.CSV --catalog2k DIR [--common FILE]
  python3 qa/native_surface.py verifycommon [--common FILE]
  python3 qa/native_surface.py selftest      (or --self-test)

The operation "common" writes the module-qualified pairs all seven systems
have (the supplement's import set, record 0041, section 3), ascending, one
"ntoskrnl.exe Name" or "hal.dll Name" a line, to src/kernel/wkw120.common.
The operation "verifycommon", which needs no catalog, checks that the
tracked file's lines are of that form, ascending, without a repeat, and
that it holds 364 ntoskrnl.exe and 37 hal.dll pairs.
"""
import argparse
import csv
import io
import os
import sys

SYSTEMS_9X = ("98 FE", "98 SE", "ME")
BUILDS_2K = ("w2k-rtm", "w2k-sp1", "w2k-sp3", "w2k-sp4")
COLUMNS_2K = ("2000 RTM", "2000 SP1", "2000 SP3", "2000 SP4")
FAMILIES = ("98 FE", "98 SE", "ME", "2000")
KINDS = ("portable", "system-object", "hard")
STATES = ("exact", "partial", "none")
APPROX_FILE = "kernel/wkw120opt.c"
# Question 503's split remove-lock name has no approximation on SE and Me.
SPLIT = ("IoReleaseRemoveLockAndWaitEx",)
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "installer"))
try:
    from wkw120list import REFUSED_98
finally:
    sys.path.pop(0)
SURFACE_DIR = os.path.join(HERE, "..", "..", "docs", "testing", "wdm-120-surface")
SURFACE = os.path.join(SURFACE_DIR, "wdm120-surface.csv")
NATIVE = os.path.join(SURFACE_DIR, "native.csv")
KINDS_CSV = os.path.join(HERE, "native_kinds.csv")
COMMON = os.path.join(HERE, "..", "kernel", "wkw120.common")
COMMON_MODULES = ("ntoskrnl.exe", "hal.dll")
COMMON_COUNTS = {"ntoskrnl.exe": 364, "hal.dll": 37}
KIND_COLUMNS = ["Module", "Name", "Kind", "Over", "Tree"] + list(FAMILIES) + ["Why", "Approx"]
NATIVE_COLUMNS = (["Module", "Name"] + list(SYSTEMS_9X) + list(COLUMNS_2K) + ["Kind", "Over", "Tree"]
                  + ["State " + f for f in FAMILIES] + ["Why", "Approx"])


class TableError(Exception):
    pass


def stem(module):
    return os.path.splitext(module)[0].lower()


def read_surface(path):
    with open(path, newline="", encoding="ascii") as f:
        return [(r["Module"].lower(), r["Name"]) for r in csv.DictReader(f)]


def read_surface_named(path):
    """[(module as written, name)]"""
    with open(path, newline="", encoding="ascii") as f:
        return [(r["Module"], r["Name"]) for r in csv.DictReader(f)]


def read_9x(path):
    """{system: set of (module, name) present}"""
    have = {s: set() for s in SYSTEMS_9X}
    with open(path, newline="", encoding="ascii") as f:
        for r in csv.DictReader(f):
            for s in SYSTEMS_9X:
                if r[s].strip() and r[s].strip() != "missing":
                    have[s].add((r["module"].lower(), r["name"]))
    return have


def read_2k(folder):
    """{build: set of (module stem, name) exported}"""
    have = {}
    for b in BUILDS_2K:
        d = os.path.join(folder, b)
        if not os.path.isdir(d):
            raise SystemExit("native_surface: no %s" % d)
        names = set()
        for fn in sorted(os.listdir(d)):
            if fn.lower().endswith(".exp"):
                with open(os.path.join(d, fn), encoding="ascii") as f:
                    for line in f:
                        n = line.strip()
                        if n and not n.startswith("#"):
                            names.add((stem(fn), n))
        have[b] = names
    return have


def absent(surface, have, by_stem=False):
    key = (lambda m, n: (stem(m), n)) if by_stem else (lambda m, n: (m, n))
    return {s: sum(1 for m, n in surface if key(m, n) not in present) for s, present in have.items()}


def report(surface, have9x, have2k):
    lines = ["pairs %d" % len(surface)]
    a9 = absent(surface, have9x)
    a2 = absent(surface, have2k, by_stem=True)
    lines += ["%s absent %d" % (s, a9[s]) for s in SYSTEMS_9X]
    lines += ["%s absent %d" % (b, a2[b]) for b in BUILDS_2K]
    return lines


# ---------------------------------------------------------------------------
# The per-name native table (design record 0041)
# ---------------------------------------------------------------------------

def read_kinds(path):
    with open(path, newline="", encoding="ascii") as f:
        rd = csv.DictReader(f)
        if rd.fieldnames != KIND_COLUMNS:
            raise TableError("%s: columns %r, wanted %r" % (path, rd.fieldnames, KIND_COLUMNS))
        rows = {}
        for r in rd:
            key = (r["Module"].lower(), r["Name"])
            if None in r or None in r.values():
                raise TableError("kinds: %s %s has not one field per column (an unquoted comma?)" % key)
            if key in rows:
                raise TableError("kinds: %s %s twice" % key)
            rows[key] = r
    return rows


def over_pair(token):
    """An Over name as (module, name): hal:Name under hal.dll, else ntoskrnl.exe."""
    if token.startswith("hal:"):
        return ("hal.dll", token[4:])
    return ("ntoskrnl.exe", token)


def presence(surface, have9x, have2k):
    """{(module lower, name): {column: True if present}} for every surface pair."""
    out = {}
    for m, n in surface:
        p = {}
        for s in SYSTEMS_9X:
            p[s] = (m.lower(), n) in have9x[s]
        for b, c in zip(BUILDS_2K, COLUMNS_2K):
            p[c] = (stem(m), n) in have2k[b]
        out[(m.lower(), n)] = p
    return out


def family_present(p):
    """{family: True if the system has the name}; 2000 only where all four builds do."""
    f = {s: p[s] for s in SYSTEMS_9X}
    f["2000"] = all(p[c] for c in COLUMNS_2K)
    return f


def check_row(key, k, fam):
    """The rules each kinds row is held to, given which families have the name."""
    where = "%s %s" % key
    if k["Kind"] not in KINDS:
        raise TableError("%s: kind %r" % (where, k["Kind"]))
    supplied = False
    for f in FAMILIES:
        v = k[f]
        if fam[f]:
            if v != "-":
                raise TableError("%s: %s has the name, state %r should be -" % (where, f, v))
        else:
            if v not in STATES:
                raise TableError("%s: %s lacks the name, state %r" % (where, f, v))
            supplied = supplied or v != "none"
    if supplied == (k["Tree"] == "-"):
        raise TableError("%s: Tree %r with %s" % (where, k["Tree"], "a name supplied" if supplied else "nothing supplied"))
    if not k["Why"].strip():
        raise TableError("%s: no why" % where)
    # Approx names a body supplied on at least one family. A refusal on
    # the 98 family can coexist with the Windows 2000 option.
    none_any = any(k[f] == "none" for f in FAMILIES)
    # The XP debugger names have a 98-family VMM sink only.
    none_in_scope = any(k[f] == "none" for f in (
        FAMILIES[:-1] if k["Name"] in ("DbgPrintEx", "vDbgPrintEx", "vDbgPrintExWithPrefix",
                                        "DbgQueryDebugFilterState", "DbgSetDebugFilterState") else FAMILIES
    ))
    se_only = ("kernel/controller.c", "kernel/halbeep.c", "kernel/wkw120mem.c")
    approximated = (none_in_scope and k["Name"] not in SPLIT and k["Tree"] not in se_only and
        k["Name"] not in {"PsGetVersion", "RtlGetCallersAddress"} and (
        k["2000"] == "none" or (none_any and k["Name"] not in REFUSED_98)))
    if k["Approx"] not in (APPROX_FILE, "-"):
        raise TableError("%s: Approx %r" % (where, k["Approx"]))
    if (k["Approx"] == APPROX_FILE) != approximated:
        raise TableError("%s: Approx %r with %s" % (where, k["Approx"],
            "a name recorded none" if none_any else "no name recorded none"))


def build_table(surface_named, have9x, have2k, kinds):
    """The rows of native.csv, and the counts {family: {(kind, state): n}}."""
    surface = [(m.lower(), n) for m, n in surface_named]
    pres = presence(surface, have9x, have2k)
    common = set()
    for m, n in set(pres) | set(over_pair(t) for k in kinds.values() for t in k["Over"].split() if t != "-"):
        p9 = all((m, n) in have9x[s] for s in SYSTEMS_9X)
        p2 = all((stem(m), n) in have2k[b] for b in BUILDS_2K)
        if p9 and p2:
            common.add((m, n))
    rows, seen = [], set()
    counts = {f: {} for f in FAMILIES}
    for m, n in surface_named:
        key = (m.lower(), n)
        p = pres[key]
        if all(p.values()):
            continue
        if key not in kinds:
            raise TableError("kinds: no row for %s %s, which a system lacks" % key)
        k = kinds[key]
        seen.add(key)
        fam = family_present(p)
        check_row(key, k, fam)
        for t in k["Over"].split():
            if t == "-":
                continue
            if over_pair(t) not in common:
                raise TableError("%s %s: Over name %s is not a pair all seven systems have" % (key + (t,)))
        for f in FAMILIES:
            if not fam[f]:
                c = counts[f]
                c[(k["Kind"], k[f])] = c.get((k["Kind"], k[f]), 0) + 1
        rows.append([m, n] + ["present" if p[s] else "absent" for s in SYSTEMS_9X]
                    + ["present" if p[c] else "absent" for c in COLUMNS_2K]
                    + [k["Kind"], k["Over"], k["Tree"]] + [k[f] for f in FAMILIES] + [k["Why"], k["Approx"]])
    extra = sorted(set(kinds) - seen)
    if extra:
        raise TableError("kinds: rows for pairs every system has or not in the surface: %s" % ", ".join("%s %s" % e for e in extra))
    return rows, counts


def write_csv(path, header, rows):
    buf = io.StringIO()
    w = csv.writer(buf, lineterminator="\r\n")
    w.writerow(header)
    w.writerows(rows)
    with open(path, "w", newline="", encoding="ascii") as f:
        f.write(buf.getvalue())


def count_lines(rows, counts):
    lines = ["rows %d" % len(rows)]
    for f in FAMILIES:
        c = counts[f]
        lines.append("%s absent %d: " % (f, sum(c.values())) + ", ".join(
            "%s %s %d" % (kd, st, c[(kd, st)]) for kd in KINDS for st in STATES if c.get((kd, st))))
    return lines


def verify(kinds_path, native_path):
    """native.csv as the kinds table and its own presence columns make it."""
    kinds = read_kinds(kinds_path)
    with open(native_path, newline="", encoding="ascii") as f:
        rd = csv.DictReader(f)
        if rd.fieldnames != NATIVE_COLUMNS:
            raise TableError("%s: columns %r" % (native_path, rd.fieldnames))
        rows = list(rd)
    seen = set()
    for r in rows:
        key = (r["Module"].lower(), r["Name"])
        if None in r or None in r.values():
            raise TableError("native: %s %s has not one field per column" % key)
        if key in seen:
            raise TableError("native: %s %s twice" % key)
        seen.add(key)
        if key not in kinds:
            raise TableError("native: %s %s not in the kinds table" % key)
        k = kinds[key]
        for c in SYSTEMS_9X + COLUMNS_2K:
            if r[c] not in ("present", "absent"):
                raise TableError("native: %s %s %s %r" % (key + (c, r[c])))
        p = {c: r[c] == "present" for c in SYSTEMS_9X + COLUMNS_2K}
        if all(p.values()):
            raise TableError("native: %s %s is present everywhere" % key)
        check_row(key, k, family_present(p))
        for col, kc in (("Kind", "Kind"), ("Over", "Over"), ("Tree", "Tree"), ("Why", "Why"), ("Approx", "Approx")):
            if r[col] != k[kc]:
                raise TableError("native: %s %s %s differs from the kinds table: run table" % (key + (col,)))
        for f in FAMILIES:
            if r["State " + f] != k[f]:
                raise TableError("native: %s %s state on %s differs from the kinds table: run table" % (key + (f,)))
    missing = sorted(set(kinds) - seen)
    if missing:
        raise TableError("native: no row for %s: run table" % ", ".join("%s %s" % m for m in missing))
    return len(rows)


# ---------------------------------------------------------------------------
# The common import set (design record 0041, section 3)
# ---------------------------------------------------------------------------

def verify600(native_path):
    """Hold the generated 98-family gate to the native presence columns."""
    here = os.path.join(os.path.dirname(__file__), "..", "installer")
    sys.path.insert(0, here)
    try:
        import mkw120sys
        import wkw120list
    finally:
        sys.path.pop(0)
    rows = mkw120sys.read_native(native_path)
    tier = wkw120list.native600(rows, wkw120list.tier600())
    if len(tier) != 92 + len(wkw120list.TAIL_600):
        raise TableError("expected 89 services (IoRequestDeviceEjectEx and sscanf_s included), three additional version forms and the TAIL_600 names")
    base = mkw120sys.binding_sets(rows, mkw120sys.exports(rows))
    native = {(r["Module"].lower(), r["Name"]): r for r in rows}
    names = [r for r in wkw120list.names(native_path) if r["library"] == "WKW120.SYS" and r["detect"]]
    listed = {(r["module"], r["name"]): r for r in names}
    if len(listed) != len(names):
        raise TableError("the 98-family VxD list contains a duplicate export")
    for name in tier:
        if ("ntoskrnl.exe", name) not in listed:
            raise TableError("the 98-family VxD list lacks " + name)
    for name in wkw120list.VERSION_600:
        wanted = 0 if name == "PsGetVersion" else wkw120list.W120_OPTION
        if listed["ntoskrnl.exe", name]["flags"] != wanted:
            raise TableError(name + ": PsGetVersion must need no option and the Rtl version "
                             "forms must be available with either option")
    queues = {name for (_, name), entry in listed.items() if entry["flags"] & wkw120list.W120_WORK_QUEUE}
    if queues != {"IoQueueWorkItem", "IoFreeWorkItem"}:
        raise TableError("native bindings must preserve the legacy work-item queue and free routines")
    allocations = {name for (_, name), entry in listed.items() if entry["flags"] & wkw120list.W120_WORK_ALLOC}
    if allocations != {"IoAllocateWorkItem"}:
        raise TableError("the work-item allocation must be replaced with the matching queue and free routines")
    work_overrides = queues | allocations
    extended = {name for (_, name), entry in listed.items() if entry["flags"] & wkw120list.W120_WORK_EXTENDED}
    if extended != wkw120list.WORK_EXTENDED:
        raise TableError("the extended work-item forms must all require the compatible queue")

    outside_gate = {name for (_, name), entry in listed.items()
                    if entry["flags"] & wkw120list.W120_XP_EXTRA}
    counts, effective_sets = [], []
    for index, system in enumerate(wkw120list.SYSTEMS_98):
        kept = set()
        complete = True
        for (module, name), entry in listed.items():
            flag = entry["flags"]
            if flag & wkw120list.W120_XP_EXTRA:
                continue
            refused = wkw120list.W120_HELD | wkw120list.W120_REFUSED
            if flag & refused == refused:
                continue                # record 0109: refused, outside the gate
            if module == "ntoskrnl.exe" and name in tier:
                present = tier[name][index] == "present"
            elif (module, name) == ("ntoskrnl.exe", mkw120sys.DATA_EXPORT):
                # The data export is catalogued with the scoped overrides,
                # outside the 1.20 CSV. It has a form even when absent.
                present = False
            else:
                present = native[(module, name)][system] == "present"
            if flag & wkw120list.W120_REMOVE_LOCK and native[
                    (module, wkw120list.REMOVE_LOCK_WAIT)][system] == "absent":
                kept.add(name)
                continue
            if present and name not in work_overrides:
                continue
            requires = entry["requires"]
            if flag & wkw120list.W120_HELD or (requires and native[(module, requires)][system] == "present"):
                complete = False
            else:
                kept.add(name)
        # A 6.00 composite refused on the 98 family is never kept (record 0109).
        expected = {n for n, states in tier.items()
                    if states[index] == "absent" and n not in wkw120list.REFUSED_600_98}
        if (kept & set(tier) != expected or complete != base[system][3] or not complete or
                kept & wkw120list.REMOVE_LOCK != set(base[system][1]) & wkw120list.REMOVE_LOCK):
            raise TableError("%s: the VxD's 6.00 gate disagrees with the generated binding set" % system)
        expected_bindings = (set(base[system][1]) - outside_gate) | expected | work_overrides | {mkw120sys.DATA_EXPORT}
        if kept != expected_bindings:
            raise TableError("%s: the VxD binding set differs by %s" % (system, sorted(kept ^ expected_bindings)))
        effective = set(base[system][1]) | expected | work_overrides
        effective_sets.append(effective)
        counts.append((system, len(effective), complete))
    # FE and SE can have equal counts while binding different names.
    if (not counts[0][1] >= counts[1][1] > counts[2][1] or
            effective_sets[0] == effective_sets[1]):
        raise TableError("the 98-family binding sets lost their native presence differences")
    return len(tier), counts


def common_pairs(have9x, have2k):
    """The (module, name) pairs every 98-family system and every 2000 build
    has, module in COMMON_MODULES, ascending."""
    all9 = set.intersection(*[have9x[s] for s in SYSTEMS_9X])
    all2 = set.intersection(*[have2k[b] for b in BUILDS_2K])
    all9_stem = set((stem(m), n) for m, n in all9)
    out = set()
    for m, n in all9_stem & all2:
        if m == "ntoskrnl":
            out.add(("ntoskrnl.exe", n))
        elif m == "hal":
            out.add(("hal.dll", n))
    return sorted(out)


def write_common(path, pairs):
    with open(path, "w", newline="", encoding="ascii") as f:
        for m, n in pairs:
            f.write("%s %s\r\n" % (m, n))


def read_common(path):
    """The rows of a common file, each (module, name), held to the form."""
    rows = []
    seen = set()
    with open(path, newline="", encoding="ascii") as f:
        for line in f:
            line = line.rstrip("\r\n")
            if not line or line != line.lstrip():
                raise TableError("%s: line %r is not one module and one name" % (path, line))
            parts = line.split()
            if len(parts) != 2 or parts[0] not in COMMON_MODULES or not parts[1]:
                raise TableError("%s: line %r is not module name" % (path, line))
            key = (parts[0], parts[1])
            if key in seen:
                raise TableError("%s: %s %s twice" % (path, key[0], key[1]))
            seen.add(key)
            rows.append(key)
    return rows


def verify_common(path, wanted=None):
    """The tracked common file: its form, its order and its counts (by
    default those of COMMON_COUNTS; the self-test gives its own)."""
    wanted = COMMON_COUNTS if wanted is None else wanted
    rows = read_common(path)
    if rows != sorted(rows):
        raise TableError("%s: not ascending" % path)
    counts = {m: sum(1 for r in rows if r[0] == m) for m in COMMON_MODULES}
    for m in COMMON_MODULES:
        if counts[m] != wanted[m]:
            raise TableError("%s: %d %s rows, wanted %d" % (path, counts[m], m, wanted[m]))
    return len(rows)


def selftest_table(t):
    """The table and verify operations over a synthetic surface, catalogs and kinds."""
    sur = os.path.join(t, "s.csv")
    with open(sur, "w", newline="") as f:
        f.write("Module,Name\r\nNTOSKRNL.EXE,IoA\r\nNTOSKRNL.EXE,IoB\r\nHAL.DLL,KeF\r\nNTOSKRNL.EXE,IoC\r\n"
                "NTOSKRNL.EXE,IoReleaseRemoveLockAndWaitEx\r\n")
    c9 = os.path.join(t, "9x.csv")
    with open(c9, "w", newline="") as f:
        f.write("module,name,98 FE,98 SE,ME\r\n"
                "ntoskrnl.exe,IoA,ntkern.vxd,ntkern.vxd,ntkern.vxd\r\n"
                "ntoskrnl.exe,IoB,missing,ntkern.vxd,ntkern.vxd\r\n"
                "ntoskrnl.exe,IoC,ntkern.vxd,ntkern.vxd,ntkern.vxd\r\n"
                "ntoskrnl.exe,KeX,ntkern.vxd,ntkern.vxd,ntkern.vxd\r\n"
                "ntoskrnl.exe,KeY,missing,ntkern.vxd,ntkern.vxd\r\n"
                "ntoskrnl.exe,IoReleaseRemoveLockAndWaitEx,ntkern.vxd,missing,missing\r\n"
                "hal.dll,KfL,vmm.vxd,vmm.vxd,vmm.vxd\r\n"
                "hal.dll,KeF,missing,missing,missing\r\n")
    d2 = os.path.join(t, "2k")
    for b in BUILDS_2K:
        os.makedirs(os.path.join(d2, b))
        with open(os.path.join(d2, b, "ntoskrnl.exp"), "w") as f:
            f.write("IoA\nIoB\nKeX\nKeY\nIoReleaseRemoveLockAndWaitEx\n"
                    + ("IoC\n" if b in ("w2k-sp3", "w2k-sp4") else ""))
        with open(os.path.join(d2, b, "hal.exp"), "w") as f:
            f.write("KfL\nKeF\n")
    head = ",".join(KIND_COLUMNS) + "\r\n"
    good = (head + "NTOSKRNL.EXE,IoB,portable,KeX hal:KfL,kernel/a.c,exact,-,-,-,a reason,-\r\n"
            "HAL.DLL,KeF,portable,-,kernel/b.c,exact,partial,exact,-,\"a reason, with a comma\",-\r\n"
            "NTOSKRNL.EXE,IoC,system-object,-,-,-,-,-,none,another,kernel/wkw120opt.c\r\n"
            "NTOSKRNL.EXE,IoReleaseRemoveLockAndWaitEx,portable,-,-,-,none,none,-,split by design,-\r\n")
    kp = os.path.join(t, "k.csv")
    out = os.path.join(t, "native.csv")

    def run(kinds_text):
        with open(kp, "w", newline="") as f:
            f.write(kinds_text)
        rows, counts = build_table(read_surface_named(sur), read_9x(c9), read_2k(d2), read_kinds(kp))
        write_csv(out, NATIVE_COLUMNS, rows)
        return count_lines(rows, counts)

    got = run(good)
    want = ["rows 4",
            "98 FE absent 2: portable exact 2",
            "98 SE absent 2: portable partial 1, portable none 1",
            "ME absent 2: portable exact 1, portable none 1",
            "2000 absent 1: system-object none 1"]
    if got != want:
        return "table counts %r != %r" % (got, want)
    with open(out, newline="") as f:
        text = f.read()
    if "\r\n" not in text or "\n" in text.replace("\r\n", ""):
        return "native.csv not CRLF"
    if not text.startswith(",".join(NATIVE_COLUMNS) + "\r\nNTOSKRNL.EXE,IoB,absent,present,present,present,present,present,present,portable"):
        return "native.csv first row %r" % text[:200]
    if "NTOSKRNL.EXE,IoC,present,present,present,absent,absent,present,present,system-object,-,-,-,-,-,none,another,kernel/wkw120opt.c" not in text:
        return "native.csv IoC row"
    if "NTOSKRNL.EXE,IoReleaseRemoveLockAndWaitEx,present,absent,absent,present,present,present,present,portable,-,-,-,none,none,-,split by design,-" not in text:
        return "native.csv split row"
    if verify(kp, out) != 4:
        return "verify count"
    bad = {
        "a row missing": good.replace("NTOSKRNL.EXE,IoC,system-object,-,-,-,-,-,none,another,kernel/wkw120opt.c\r\n", ""),
        "a row too many": good + "NTOSKRNL.EXE,IoA,portable,-,kernel/a.c,exact,-,-,-,x,-\r\n",
        "- where absent": good.replace("IoB,portable,KeX hal:KfL,kernel/a.c,exact", "IoB,portable,KeX hal:KfL,kernel/a.c,-"),
        "a state where present": good.replace("kernel/a.c,exact,-,", "kernel/a.c,exact,exact,"),
        "an Over name not common": good.replace("KeX hal:KfL", "KeY"),
        "an Over name of no system": good.replace("KeX hal:KfL", "hal:KeZ"),
        "a Tree with nothing supplied": good.replace("system-object,-,-,", "system-object,-,kernel/c.c,"),
        "no Tree with a name supplied": good.replace("kernel/b.c", "-"),
        "a bad kind": good.replace("system-object", "systemobject"),
        "a bad state": good.replace("exact,partial", "exact,approximate"),
        "an unquoted comma in a why": good.replace("\"a reason, with a comma\"", "a reason, with a comma"),
        "a none row without Approx": good.replace(",none,another,kernel/wkw120opt.c", ",none,another,-"),
        "an Approx on a split row": good.replace(",split by design,-", ",split by design,kernel/wkw120opt.c"),
        "an Approx where nothing is none": good.replace(",a reason,-", ",a reason,kernel/wkw120opt.c"),
    }
    for what, text_k in bad.items():
        try:
            run(text_k)
        except TableError:
            continue
        return "table took %s" % what
    run(good)
    with open(out, newline="") as f:
        text = f.read()
    with open(out, "w", newline="") as f:
        f.write(text.replace(",none,another", ",partial,another"))
    try:
        verify(kp, out)
    except TableError:
        pass
    else:
        return "verify took a state that differs"
    with open(out, "w", newline="") as f:
        f.write(text.replace("NTOSKRNL.EXE,IoC,present,present,present,absent,absent,present,present,system-object,-,-,-,-,-,none,another,kernel/wkw120opt.c\r\n", ""))
    try:
        verify(kp, out)
    except TableError:
        pass
    else:
        return "verify took a row missing"
    return None


def selftest_common(t):
    """The common and verifycommon operations over synthetic catalogs."""
    os.makedirs(t, exist_ok=True)
    c9 = os.path.join(t, "9x.csv")
    with open(c9, "w", newline="") as f:
        f.write("module,name,98 FE,98 SE,ME\r\n"
                "ntoskrnl.exe,IoA,ntkern,ntkern,ntkern\r\n"
                "ntoskrnl.exe,IoB,ntkern,ntkern,missing\r\n"
                "ntoskrnl.exe,IoC,ntkern,ntkern,ntkern\r\n"
                "ntoskrnl.exe,KxOnly,ntkern,ntkern,ntkern\r\n"
                "hal.dll,KfA,vmm,vmm,vmm\r\n"
                "hal.dll,KfB,vmm,vmm,missing\r\n")
    d2 = os.path.join(t, "2k")
    for b in BUILDS_2K:
        os.makedirs(os.path.join(d2, b))
        with open(os.path.join(d2, b, "ntoskrnl.exp"), "w") as f:
            f.write("IoA\nIoC\nKyOnly\n")
        with open(os.path.join(d2, b, "hal.exp"), "w") as f:
            f.write("KfA\n")
    got = common_pairs(read_9x(c9), read_2k(d2))
    want = [("hal.dll", "KfA"), ("ntoskrnl.exe", "IoA"), ("ntoskrnl.exe", "IoC")]
    if got != want:
        return "common pairs %r != %r" % (got, want)
    out = os.path.join(t, "common.txt")
    write_common(out, want)
    with open(out, newline="") as f:
        text = f.read()
    if text != "hal.dll KfA\r\nntoskrnl.exe IoA\r\nntoskrnl.exe IoC\r\n":
        return "common file %r" % text
    if read_common(out) != want:
        return "read_common of the file it wrote"
    bad = {
        "a leading space": " ntoskrnl.exe IoA\r\nhal.dll KfA\r\n",
        "two names": "ntoskrnl.exe IoA IoB\r\nhal.dll KfA\r\n",
        "a bad module": "ntoskrnl.exe IoA\r\nkern.dll KfA\r\n",
        "a repeat": "ntoskrnl.exe IoA\r\nntoskrnl.exe IoA\r\n",
    }
    for what, content in bad.items():
        with open(out, "w", newline="") as f:
            f.write(content)
        try:
            read_common(out)
        except TableError:
            continue
        return "read_common took %s" % what
    with open(out, "w", newline="") as f:
        f.write("ntoskrnl.exe IoA\r\nhal.dll KfA\r\n")      # not ascending
    one_each = {"ntoskrnl.exe": 1, "hal.dll": 1}
    try:
        verify_common(out, one_each)
    except TableError:
        pass
    else:
        return "verifycommon took a file not ascending"
    with open(out, "w", newline="") as f:
        f.write("hal.dll KfA\r\nntoskrnl.exe IoA\r\n")      # ascending, wrong counts
    if verify_common(out, one_each) != 2:
        return "verifycommon refused an ascending file of the counts given"
    try:
        verify_common(out)
    except TableError:
        pass
    else:
        return "verifycommon took the wrong counts"
    return None


def selftest():
    import tempfile
    with tempfile.TemporaryDirectory() as t:
        sur = os.path.join(t, "s.csv")
        with open(sur, "w", newline="") as f:
            f.write("Module,Name\r\nNTOSKRNL.EXE,IoA\r\nNTOSKRNL.EXE,IoB\r\nHAL.DLL,KeF\r\n")
        c9 = os.path.join(t, "9x.csv")
        with open(c9, "w", newline="") as f:
            f.write("module,name,98 FE,98 SE,ME\r\n"
                    "ntoskrnl.exe,IoA,ntkern.vxd,ntkern.vxd,ntkern.vxd\r\n"
                    "ntoskrnl.exe,IoB,missing,ntkern.vxd,ntkern.vxd\r\n"
                    "ntoskrnl.exe,KeF,ntkern.vxd,ntkern.vxd,ntkern.vxd\r\n"
                    "hal.dll,KeF,missing,missing,vtd.vxd\r\n")
        for b, names in (("w2k-rtm", {"ntoskrnl": "IoA", "hal": ""}), ("w2k-sp1", {"ntoskrnl": "IoA\nIoB", "hal": "KeF"}),
                         ("w2k-sp3", {"ntoskrnl": "IoB\n# a comment", "hal": "KeF"}), ("w2k-sp4", {"NTOSKRNL": "IoA\nIoB\nKeF"})):
            os.makedirs(os.path.join(t, b))
            for m, text in names.items():
                with open(os.path.join(t, b, m + ".exp"), "w") as f:
                    f.write(text + "\n")
        got = report(read_surface(sur), read_9x(c9), read_2k(t))
        os.makedirs(os.path.join(t, "table"))
        failed = selftest_table(os.path.join(t, "table"))
        common = selftest_common(os.path.join(t, "common"))
    want = ["pairs 3", "98 FE absent 2", "98 SE absent 1", "ME absent 0",
            "w2k-rtm absent 2", "w2k-sp1 absent 0", "w2k-sp3 absent 1", "w2k-sp4 absent 1"]
    if got != want:
        print("native_surface selftest FAILED: %r != %r" % (got, want))
        sys.exit(1)
    if failed:
        print("native_surface selftest FAILED: %s" % failed)
        sys.exit(1)
    if common:
        print("native_surface selftest FAILED: %s" % common)
        sys.exit(1)
    print("native_surface selftest passed")


def main(argv):
    if argv[1:] in (["selftest"], ["--self-test"]):
        selftest()
        return 0
    op = None
    if len(argv) > 1 and argv[1] in ("table", "verify", "common", "verifycommon"):
        op = argv[1]
        argv = argv[:1] + argv[2:]
    ap = argparse.ArgumentParser(description="WDM 1.20 pairs absent on each system")
    ap.add_argument("--catalog9x", required=op not in ("verify", "verifycommon"))
    ap.add_argument("--catalog2k", required=op not in ("verify", "verifycommon"))
    ap.add_argument("--surface", default=SURFACE)
    ap.add_argument("--kinds", default=KINDS_CSV)
    ap.add_argument("--out", default=NATIVE)
    ap.add_argument("--native", default=NATIVE)
    ap.add_argument("--common", default=COMMON)
    a = ap.parse_args(argv[1:])
    try:
        if op == "verify":
            print("native_surface verify: %d rows agree with the kinds table" % verify(a.kinds, a.native))
            count, gates = verify600(a.native)
            print("native_surface verify: %d WDM 6.00 names; %s" % (
                count, ", ".join("%s %d bindings (complete=%d)" % entry for entry in gates)))
            return 0
        if op == "table":
            rows, counts = build_table(read_surface_named(a.surface), read_9x(a.catalog9x), read_2k(a.catalog2k),
                                       read_kinds(a.kinds))
            write_csv(a.out, NATIVE_COLUMNS, rows)
            for line in count_lines(rows, counts):
                print(line)
            return 0
        if op == "common":
            pairs = common_pairs(read_9x(a.catalog9x), read_2k(a.catalog2k))
            write_common(a.common, pairs)
            print("native_surface common: %d pairs to %s" % (len(pairs), a.common))
            return 0
        if op == "verifycommon":
            print("native_surface verifycommon: %d pairs" % verify_common(a.common))
            return 0
    except (TableError, ValueError) as e:
        print("native_surface %s FAILED: %s" % (op, e))
        return 1
    for line in report(read_surface(a.surface), read_9x(a.catalog9x), read_2k(a.catalog2k)):
        print(line)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
