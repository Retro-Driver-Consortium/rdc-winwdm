"""The name list of WKW120.VXD (design records 0039, section 3.5, and 0041,
section 7), generated from docs/testing/wdm-120-surface/native.csv.

    python3 installer/wkw120list.py OUT.c
    python3 installer/wkw120list.py selftest

The list holds every pair of native.csv whose state on at least one of 98
first edition, 98 Second Edition and Millennium Edition is exact or partial
(74 under ntoskrnl.exe and 1, KeFlushWriteBuffer, under hal.dll). The names
are grouped by module, ntoskrnl.exe first, each group in ascending name
order, and numbered from 1 across the whole list: a name's number is its
detector image, WKDnnnnn.SYS (0041, section 6), which installer/mkdetect.py
writes from this same list, so that the two cannot disagree.

Each name carries beside it the facts of record 0041, section 7: the Wait
flag of question 502 (detected, but not registered while the reading is not
recorded) and, for the one split name IoReleaseRemoveLockAndWaitEx, the name
whose detection distinguishes the systems (IoAcquireRemoveLockEx must be
detected absent, which is true of 98 first edition alone).

Further entries (record 0039, section 3.5: record 0044's ndis.sys entry,
for one) come from files installer/wkw120list-*.txt, one name per line,
'module library initializer name' separated by spaces, the initializer '-'
for none, '#' starting a comment; their names follow this record's in the
list, numbered on, so that each has its detector. A name of such a file
carries no flag.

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

# The names of question 502 (0041, section 4.2): over a field the kit
# declares, registered only once a guest reading records that the system
# keeps the field. Detected while the flag is set, never registered.
WAIT_READING = {
    "KeReadStateEvent",
    "KeRemoveByKeyDeviceQueueIfBusy",
    "IoReuseIrp",
    "IoCreateNotificationEvent",
    "IoCreateSynchronizationEvent",
    "ZwDeleteValueKey",
}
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


def names(native=NATIVE, folder=HERE):
    """The list in order, each name numbered by position (its detector)."""
    rows = []
    with open(native, newline="", encoding="ascii") as f:
        for r in csv.DictReader(f):
            states = (r["State 98 FE"], r["State 98 SE"], r["State ME"])
            if not any(s in SUPPLIED for s in states):
                continue
            rows.append((module_of(r["Module"]), r["Name"]))
    rows.sort(key=lambda mn: (MODULES.index(mn[0]), mn[1]))
    out = []
    for module, name in rows:
        out.append({
            "module": module,
            "library": "WKW120.SYS",
            "init": "WkW120Initialize",
            "name": name,
            "detect": len(out) + 1,
            "wait": name in WAIT_READING,
            "requires": REQUIRES_ABSENT.get(name),
        })
    seen = set((r["module"], r["name"], r["library"]) for r in out)
    for module, library, init, name in sorted(extra(folder) if folder else [], key=lambda x: (x[1], x[0], x[3])):
        if (module, name, library) in seen:
            raise SystemExit("wkw120list: %s %s twice" % (module, name))
        seen.add((module, name, library))
        out.append({"module": module, "library": library, "init": init, "name": name,
                    "detect": len(out) + 1, "wait": False, "requires": None})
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
    for row in rows:
        key = (row["module"], row["library"], row["init"])
        if key not in by_key:
            by_key[key] = []
            order.append(key)
        by_key[key].append(row)
    lines = [
        "/* Generated from docs/testing/wdm-120-surface/native.csv by",
        " * src/installer/wkw120list.py (design record 0041, section 7).",
        " * Do not edit. */",
        '#include "wkw120vxd.h"',
        "",
    ]
    entries = []
    for number, key in enumerate(order):
        module, library, init = key
        group = by_key[key]
        var = "wkNames%d" % number
        lines.append("static const WKW120_NAME %s[] = {" % var)
        mod_names = [g["name"] for g in group]
        for g in group:
            req = requires_index(mod_names, g["requires"])
            lines.append('    { "%s", %d, %d, %d },' % (g["name"], g["detect"], 1 if g["wait"] else 0, req))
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
    with tempfile.TemporaryDirectory() as t:
        n = os.path.join(t, "native.csv")
        with open(n, "w", newline="") as f:
            f.write("Module,Name,98 FE,98 SE,ME,2000 RTM,2000 SP1,2000 SP3,2000 SP4,"
                    "Kind,Over,Tree,State 98 FE,State 98 SE,State ME,State 2000,Why\r\n"
                    "NTOSKRNL.EXE,KeReadStateEvent,absent,absent,absent,present,present,present,present,"
                    "system-object,-,kernel/c.c,exact,exact,exact,-,why\r\n"
                    "NTOSKRNL.EXE,IoReleaseRemoveLockAndWaitEx,absent,absent,absent,present,present,present,present,"
                    "portable,-,kernel/d.c,exact,none,none,-,why\r\n"
                    "NTOSKRNL.EXE,IoAcquireRemoveLockEx,absent,present,present,present,present,present,present,"
                    "portable,-,kernel/d.c,exact,-,-,-,why\r\n"
                    "HAL.DLL,KeFlushWriteBuffer,absent,absent,absent,present,present,present,present,"
                    "portable,-,kernel/b.c,exact,exact,exact,-,why\r\n"
                    "NTOSKRNL.EXE,KeNone,absent,absent,absent,absent,absent,absent,absent,"
                    "system-object,-,-,none,none,none,none,why\r\n")
        got = names(n, None)
        want = [
            ("ntoskrnl.exe", "IoAcquireRemoveLockEx", 1, False, None),
            ("ntoskrnl.exe", "IoReleaseRemoveLockAndWaitEx", 2, False, "IoAcquireRemoveLockEx"),
            ("ntoskrnl.exe", "KeReadStateEvent", 3, True, None),
            ("hal.dll", "KeFlushWriteBuffer", 4, False, None),
        ]
        if [(g["module"], g["name"], g["detect"], g["wait"], g["requires"]) for g in got] != want:
            return "synthetic names %r != %r" % (
                [(g["module"], g["name"], g["detect"], g["wait"], g["requires"]) for g in got], want)
        out = os.path.join(t, "out.c")
        emit(got, out)
        with open(out, newline="", encoding="ascii") as f:
            text = f.read()
        if "\r\n" not in text or "\n" in text.replace("\r\n", ""):
            return "the emitted C is not CRLF"
        if '    { "IoReleaseRemoveLockAndWaitEx", 2, 0, 0 },' not in text:
            return "the split name's Requires index is missing"
        if 'const unsigned short WkW120EntryCount = 2;' not in text:
            return "entry count missing"
        # A further entry from a list file: numbered on, its own library, no
        # initializer.
        with open(os.path.join(t, "wkw120list-ndis.txt"), "w") as f:
            f.write("# record 0044\nndis.sys WKN51L.SYS - NdisFoo\n")
        got = names(n, t)
        if [(g["module"], g["library"], g["init"], g["detect"]) for g in got][-1] != ("ndis.sys", "WKN51L.SYS", None, 5):
            return "the further entry %r" % (got[-1],)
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
    # The tracked native.csv: 74 ntoskrnl.exe names and 1 hal.dll name, the
    # six question-502 names flagged, and the one split name requiring its
    # partner (0041, section 7).
    real = names(NATIVE, None)
    nt = [g for g in real if g["module"] == "ntoskrnl.exe"]
    hal = [g for g in real if g["module"] == "hal.dll"]
    if len(nt) != 74 or len(hal) != 1 or hal[0]["name"] != "KeFlushWriteBuffer":
        return "the tracked list is %d ntoskrnl and %d hal, not 74 and 1" % (len(nt), len(hal))
    if len(real) != 75 or [g["detect"] for g in real] != list(range(1, 76)):
        return "the detectors are not numbered 1 to 75"
    wait = sorted(g["name"] for g in real if g["wait"])
    if wait != sorted(WAIT_READING):
        return "the Wait flags are %r" % wait
    split = [g for g in real if g["requires"] is not None]
    if [(g["name"], g["requires"]) for g in split] != [("IoReleaseRemoveLockAndWaitEx", "IoAcquireRemoveLockEx")]:
        return "the split names are %r" % [(g["name"], g["requires"]) for g in split]
    print("wkw120list selftest passed")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
