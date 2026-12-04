"""The name list of WKW120.VXD (design records 0039, section 3.5, and 0041,
section 7), generated from docs/testing/wdm-120-surface/native.csv.

    python3 installer/wkw120list.py OUT.c
    python3 installer/wkw120list.py selftest

The list holds every pair of native.csv whose state on at least one of 98
first edition, 98 Second Edition and Millennium Edition is exact or partial
(74 under ntoskrnl.exe and 1, KeFlushWriteBuffer, under hal.dll), then every
pair recorded none on a 98-family system with an approximation (0042,
section 4.3), flagged option. The names are grouped by module, ntoskrnl.exe
first, each group in ascending name order, and numbered from 1 across the
whole list: a name's number is its detector image, WKDnnnnn.SYS (0041,
section 6), which installer/mkdetect.py writes from this same list, so that
the two cannot disagree. The option names follow the default 75, so those
keep their numbers. At the end of the list is the one level name,
IoIsWdmVersionAvailable, its own entry with no detector (0042, sections 4.2
and 4.6).

Each name carries beside it the facts of records 0041, section 7, and 0042,
section 4.3: a held flag that permits detection and suppresses registration,
the option flag, and, for the one split
name IoReleaseRemoveLockAndWaitEx, the name whose detection distinguishes
the systems (IoAcquireRemoveLockEx must be detected absent, which is true
of 98 first edition alone).

Further entries (record 0039, section 3.5: record 0044's ndis.sys entry,
for one) come from files installer/wkw120list-*.txt, one name per line,
'module library initializer name' separated by spaces, the initializer '-'
for none, '#' starting a comment; their names follow this record's in the
list, numbered on, so that each has its detector. A name of such a file
carries no flag. The level name follows them.

OUT.c is a C source of the const tables, included in WKW120.VXD's link. It is
a build artifact, never tracked. The cross-check that the library
WKW120.SYS exports every listed name (0041, section 7) belongs to the
supplement's step and is not made here.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import csv
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
EXTRA_GLOB = "wkw120list-"
NATIVE = os.path.join(HERE, "..", "..", "docs", "testing", "wdm-120-surface", "native.csv")

MODULES = ("ntoskrnl.exe", "hal.dll")
SUPPLIED = ("exact", "partial")

# The Flags bits of a listed name (wkw120vxd.h).
W120_HELD = 1
W120_OPTION = 2
W120_LEVEL = 4
W120_XP_EXTRA = 8
W120_CX8 = 16
# The approximation's file (0042, section 4.6): a row recorded none on a
# 98-family system with it joins the list as an option name.
APPROX_FILE = "kernel/wkw120opt.c"

# The guest reading gates of question 502 (0041, section 4.2).
# A name is detected while its flag is set and registered once it clears.
# No name is held now.
WAIT_READING = set()
# The one split name (0041, section 7): supplied on 98 first edition alone,
# told apart by the absence of its partner, never by a version number.
REQUIRES_ABSENT = {
    "IoReleaseRemoveLockAndWaitEx": "IoAcquireRemoveLockEx",
}


def module_of(cell):
    """native.csv's Module, as the registered module name."""
    return {"NTOSKRNL.EXE": "ntoskrnl.exe", "HAL.DLL": "hal.dll"}[cell]


def extra(folder=HERE):
    """The further entries' names: [(module, library, initializer, name)]."""
    out = []
    for f in sorted(os.listdir(folder)):
        if not (f.startswith(EXTRA_GLOB) and f.endswith(".txt")):
            continue
        with open(os.path.join(folder, f), encoding="ascii") as fh:
            for line in fh:
                line = line.split("#", 1)[0].strip()
                if not line:
                    continue
                parts = line.split()
                if len(parts) != 4:
                    raise SystemExit("%s: %r is not 'module library initializer name'" % (f, line))
                out.append((parts[0], parts[1], None if parts[2] == "-" else parts[2], parts[3]))
    return out


XP_CASE_OPTION = frozenset((
    "RtlCompareString", "RtlEqualString", "RtlPrefixUnicodeString",
    "RtlUpcaseUnicodeChar", "RtlUpcaseUnicodeString", "RtlUpperChar", "RtlUpperString",
))

XP_OPTION = XP_CASE_OPTION | {"RtlCheckRegistryKey", "RtlCreateRegistryKey"}

# Ordered to keep existing detector numbers as XP steps add rows.
XP_EXTRA = (
    ("hal.dll", "HalSetBusData"),
    ("hal.dll", "KeAcquireSpinLock"),
    ("hal.dll", "KeRaiseIrqlToDpcLevel"),
    ("hal.dll", "KeReleaseSpinLock"),
    ("ntoskrnl.exe", "ExfInterlockedCompareExchange64"),
    ("ntoskrnl.exe", "Exfi386InterlockedDecrementLong"),
    ("ntoskrnl.exe", "InterlockedExchangeAdd"),
    ("ntoskrnl.exe", "KeReadStateMutex"),
    ("ntoskrnl.exe", "MmIsThisAnNtAsSystem"),
    ("ntoskrnl.exe", "VerSetConditionMask"),
    ("ntoskrnl.exe", "RtlCharToInteger"),
    ("ntoskrnl.exe", "RtlCopyString"),
    ("ntoskrnl.exe", "RtlFindNextForwardRunClear"),
    ("ntoskrnl.exe", "RtlLargeIntegerNegate"),
    *(("ntoskrnl.exe", name) for name in sorted(XP_CASE_OPTION)),
    ("ntoskrnl.exe", "ExExtendZone"),
    ("ntoskrnl.exe", "ExInitializeZone"),
    ("ntoskrnl.exe", "RtlCheckRegistryKey"),
    ("ntoskrnl.exe", "RtlCreateRegistryKey"),
    ("ntoskrnl.exe", "SeValidSecurityDescriptor"),
    ("ntoskrnl.exe", "ZwOpenFile"),
    ("ntoskrnl.exe", "KeBugCheck"),
)


def names(native=NATIVE, folder=HERE):
    """The list in order, each name numbered by position (its detector)."""
    supplied = []
    option = []
    late = []
    with open(native, newline="", encoding="ascii") as f:
        for r in csv.DictReader(f):
            states = (r["State 98 FE"], r["State 98 SE"], r["State ME"])
            if any(s in SUPPLIED for s in states):
                entry = module_of(r["Module"]), r["Name"]
                # Append the XP detector after the existing extra entries.
                if entry in XP_EXTRA:
                    late.append(entry)
                else:
                    supplied.append(entry)
            elif any(s == "none" for s in states) and r["Approx"] == APPROX_FILE:
                entry = module_of(r["Module"]), r["Name"]
                if entry in XP_EXTRA:
                    late.append(entry)
                else:
                    option.append(entry)
    supplied.sort(key=lambda mn: (MODULES.index(mn[0]), mn[1]))
    option.sort(key=lambda mn: (MODULES.index(mn[0]), mn[1]))
    out = []
    for module, name in supplied:
        out.append({
            "module": module,
            "library": "WKW120.SYS",
            "init": "WkW120Initialize",
            "name": name,
            "detect": len(out) + 1,
            "flags": W120_HELD if name in WAIT_READING else 0,
            "requires": REQUIRES_ABSENT.get(name),
        })
    for module, name in option:
        out.append({
            "module": module,
            "library": "WKW120.SYS",
            "init": "WkW120Initialize",
            "name": name,
            "detect": len(out) + 1,
            "flags": W120_OPTION,
            "requires": None,
        })
    seen = set((r["module"], r["name"], r["library"]) for r in out)
    for module, library, init, name in sorted(extra(folder) if folder else [], key=lambda x: (x[1], x[0], x[3])):
        if (module, name, library) in seen:
            raise SystemExit("wkw120list: %s %s twice" % (module, name))
        seen.add((module, name, library))
        out.append({"module": module, "library": library, "init": init, "name": name,
                    "detect": len(out) + 1, "flags": 0, "requires": None})
    for module, name in XP_EXTRA:
        if (module, name) not in late:
            continue
        key = module, name, "WKW120.SYS"
        if key in seen:
            raise SystemExit("wkw120list: %s %s twice" % (module, name))
        seen.add(key)
        out.append({"module": module, "library": "WKW120.SYS", "init": "WkW120Initialize",
                    "name": name, "detect": len(out) + 1, "requires": None,
                    "flags": W120_XP_EXTRA | (W120_CX8 if name == "ExfInterlockedCompareExchange64" else 0)
            | (W120_OPTION if name in XP_OPTION else 0)})
    # The level name, its own entry at the end of the list (0042, sections
    # 4.2 and 4.6): no detector, registered only with the option and a
    # complete set.
    out.append({
        "module": "ntoskrnl.exe",
        "library": "WKW120.SYS",
        "init": "WkW120Initialize",
        "name": "IoIsWdmVersionAvailable",
        "detect": 0,
        "flags": W120_LEVEL,
        "requires": None,
        "separate": True,
    })
    return out


def requires_index(module_names, requires):
    """The index within a module's names of the required name."""
    if requires is None:
        return -1
    return module_names.index(requires)


def emit(rows, out):
    """Write the C source of the tables to the file out."""
    by_key = {}
    order = []
    separate = 0
    for row in rows:
        if row.get("separate"):
            separate += 1
            key = ("separate", separate)
        else:
            key = (row["module"], row["library"], row["init"])
        if key not in by_key:
            by_key[key] = []
            order.append(key)
        by_key[key].append(row)
    lines = [
        "/* Generated from docs/testing/wdm-120-surface/native.csv by",
        " * src/installer/wkw120list.py (design records 0041, section 7, and",
        " * 0042, sections 4.2 and 4.3).",
        " * Do not edit. */",
        '#include "wkw120vxd.h"',
        "",
    ]
    entries = []
    for number, key in enumerate(order):
        group = by_key[key]
        module = group[0]["module"]
        library = group[0]["library"]
        init = group[0]["init"]
        var = "wkNames%d" % number
        lines.append("static const WKW120_NAME %s[] = {" % var)
        # A group's names in ascending order (record 0039, section 3.5), the
        # option names among the default ones; each keeps its detector.
        group = sorted(group, key=lambda g: g["name"])
        mod_names = [g["name"] for g in group]
        for g in group:
            req = requires_index(mod_names, g["requires"])
            lines.append('    { "%s", %d, %d, %d },' % (g["name"], g["detect"], g["flags"], req))
        lines.append("};")
        lines.append("")
        entries.append((module, library, init, var, len(group)))
    lines.append("const WKW120_ENTRY WkW120Entries[] = {")
    for module, library, init, var, count in entries:
        lines.append('    { "%s", "%s", %s, %s, %d },' % (module, library, '"%s"' % init if init else "0", var, count))
    lines.append("};")
    lines.append("const unsigned short WkW120EntryCount = %d;" % len(entries))
    lines.append("")
    text = "".join(line + "\r\n" for line in lines)
    with open(out, "w", encoding="ascii", newline="") as f:
        f.write(text)


def main(argv):
    if argv[1:] == ["selftest"]:
        return selftest()
    if len(argv) != 2:
        print(__doc__.split("\n\n")[1])
        return 1
    emit(names(), argv[1])
    return 0


def selftest():
    import tempfile
    from unittest.mock import patch
    with tempfile.TemporaryDirectory() as t:
        n = os.path.join(t, "native.csv")
        with open(n, "w", newline="") as f:
            f.write("Module,Name,98 FE,98 SE,ME,2000 RTM,2000 SP1,2000 SP3,2000 SP4,"
                    "Kind,Over,Tree,State 98 FE,State 98 SE,State ME,State 2000,Why,Approx\r\n"
                    "NTOSKRNL.EXE,KeTestHeld,absent,absent,absent,present,present,present,present,"
                    "system-object,-,kernel/c.c,exact,exact,exact,-,why,-\r\n"
                    "NTOSKRNL.EXE,IoReleaseRemoveLockAndWaitEx,absent,absent,absent,present,present,present,present,"
                    "portable,-,kernel/d.c,exact,none,none,-,why,-\r\n"
                    "NTOSKRNL.EXE,IoAcquireRemoveLockEx,absent,present,present,present,present,present,present,"
                    "portable,-,kernel/d.c,exact,-,-,-,why,-\r\n"
                    "HAL.DLL,KeFlushWriteBuffer,absent,absent,absent,present,present,present,present,"
                    "portable,-,kernel/b.c,exact,exact,exact,-,why,-\r\n"
                    "NTOSKRNL.EXE,KeNone,absent,absent,absent,absent,absent,absent,absent,"
                    "system-object,-,-,none,none,none,none,why,kernel/wkw120opt.c\r\n")
        with patch.dict(globals(), WAIT_READING={"KeTestHeld"}):
            got = names(n, None)
        want = [
            ("ntoskrnl.exe", "IoAcquireRemoveLockEx", 1, 0, None),
            ("ntoskrnl.exe", "IoReleaseRemoveLockAndWaitEx", 2, 0, "IoAcquireRemoveLockEx"),
            ("ntoskrnl.exe", "KeTestHeld", 3, W120_HELD, None),
            ("hal.dll", "KeFlushWriteBuffer", 4, 0, None),
            ("ntoskrnl.exe", "KeNone", 5, W120_OPTION, None),
            ("ntoskrnl.exe", "IoIsWdmVersionAvailable", 0, W120_LEVEL, None),
        ]
        if [(g["module"], g["name"], g["detect"], g["flags"], g["requires"]) for g in got] != want:
            return "synthetic names %r != %r" % (
                [(g["module"], g["name"], g["detect"], g["flags"], g["requires"]) for g in got], want)
        out = os.path.join(t, "out.c")
        emit(got, out)
        with open(out, newline="", encoding="ascii") as f:
            text = f.read()
        if "\r\n" not in text or "\n" in text.replace("\r\n", ""):
            return "the emitted C is not CRLF"
        if '    { "IoReleaseRemoveLockAndWaitEx", 2, 0, 0 },' not in text:
            return "the split name's Requires index is missing"
        if text.index('{ "KeNone", 5') > text.index('{ "KeTestHeld", 3'):
            return "the option name is not in ascending order among the default names"
        if '    { "KeTestHeld", 3, 1, -1 },' not in text:
            return "the synthetic held name's flag is missing"
        if '    { "KeNone", 5, 2, -1 },' not in text:
            return "the option name's flag is missing"
        if '    { "IoIsWdmVersionAvailable", 0, 4, -1 },' not in text:
            return "the level entry's name"
        if 'const unsigned short WkW120EntryCount = 3;' not in text:
            return "entry count missing"
        # A further entry from a list file: numbered on, its own library, no
        # initializer; the level entry stays last.
        with open(os.path.join(t, "wkw120list-ndis.txt"), "w") as f:
            f.write("# record 0044\nndis.sys WKN51L.SYS - NdisFoo\n")
        got = names(n, t)
        ndis = [g for g in got if g["library"] == "WKN51L.SYS"]
        if [(g["module"], g["library"], g["init"], g["detect"]) for g in ndis] != [("ndis.sys", "WKN51L.SYS", None, 6)]:
            return "the further entry %r" % ndis
        if got[-1]["name"] != "IoIsWdmVersionAvailable":
            return "the level entry is not last"
        emit(got, out)
        with open(out, newline="", encoding="ascii") as f:
            text = f.read()
        if '    { "ndis.sys", "WKN51L.SYS", 0, wkNames2, 1 },' not in text:
            return "the further entry's table"
        with open(os.path.join(t, "wkw120list-bad.txt"), "w") as f:
            f.write("ndis.sys WKN51L.SYS\n")
        try:
            names(n, t)
        except SystemExit:
            pass
        else:
            return "a short line taken"
    # The tracked native.csv: the default 75 unchanged (74 under ntoskrnl.exe
    # and KeFlushWriteBuffer under hal.dll, with one split name requiring
    # its partner), then the option names,
    # then the level entry (0041, section 7; 0042, sections 4.2 and 4.3).
    real = names(NATIVE, None)
    xp = [g for g in names() if g["name"] == "HalSetBusData"]
    if len(xp) != 1 or (xp[0]["module"], xp[0]["flags"], xp[0]["detect"]) != ("hal.dll", W120_XP_EXTRA, 127):
        return "the XP HAL detector is missing or changed"
    defaults = [g for g in real if 0 < g["detect"] <= 75 and not (g["flags"] & W120_OPTION)]
    nt = [g for g in defaults if g["module"] == "ntoskrnl.exe"]
    hal = [g for g in defaults if g["module"] == "hal.dll"]
    if len(nt) != 74 or len(hal) != 1 or hal[0]["name"] != "KeFlushWriteBuffer":
        return "the default list is %d ntoskrnl and %d hal, not 74 and 1" % (len(nt), len(hal))
    if [g["detect"] for g in defaults] != list(range(1, 76)):
        return "the default detectors are not numbered 1 to 75"
    held = sorted(g["name"] for g in names() if g["flags"] & W120_HELD)
    if held or WAIT_READING:
        return "no name should be held: list flags %r, reading gates %r" % (held, sorted(WAIT_READING))
    split = [g for g in defaults if g["requires"] is not None]
    if [(g["name"], g["requires"]) for g in split] != [("IoReleaseRemoveLockAndWaitEx", "IoAcquireRemoveLockEx")]:
        return "the split names are %r" % [(g["name"], g["requires"]) for g in split]
    option = [g for g in real if g["flags"] & W120_OPTION and not g["flags"] & W120_XP_EXTRA]
    if [g["detect"] for g in option] != list(range(76, 76 + len(option))):
        return "the option detectors are not numbered on from 76"
    if len(option) != 50:
        return "the option names are %d, not 50" % len(option)
    level = real[-1]
    if (level["module"], level["name"], level["detect"], level["flags"]) != ("ntoskrnl.exe", "IoIsWdmVersionAvailable", 0, W120_LEVEL):
        return "the level entry %r" % level
    # Every emitted group of the tracked list strictly ascending, the option
    # names among the default ones.
    with tempfile.TemporaryDirectory() as t:
        out = os.path.join(t, "out.c")
        emit(real, out)
        with open(out, newline="", encoding="ascii") as f:
            text = f.read()
    for block in text.split("static const WKW120_NAME ")[1:]:
        got = [line.split('"')[1] for line in block.split("};")[0].splitlines() if line.startswith('    { "')]
        if any(a >= b for a, b in zip(got, got[1:])):
            return "an emitted group is not strictly ascending"
    print("wkw120list selftest passed")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
