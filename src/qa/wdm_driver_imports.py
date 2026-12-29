"""Which third-party drivers import a function that WINWDM supplies narrower
than its reference, or has not compared: the lists of docs/testing/wdm-driver-imports.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later

The driver files are not this project's and are not tracked.  What is tracked
is what their import tables say: drivers.csv names each image by its package
path and SHA-256, imports.csv lists what each imports, and table.csv
(the names a surface table holds narrower or not compared that a driver
imports) and outside.csv (imports on neither surface) are written from
imports.csv and the tables of docs/testing/wdm-full-surface.

Usage, from src/:
  python3 qa/wdm_driver_imports.py scan NAME=FOLDER...   reads the drivers
  python3 qa/wdm_driver_imports.py write                 writes table.csv and outside.csv
  python3 qa/wdm_driver_imports.py check                 both are current
  python3 qa/wdm_driver_imports.py selftest

scan takes every *.sys below each folder and keeps the x86 kernel images that
import ntoskrnl.exe or wdm.sys and no ndis.sys, one per SHA-256.  An import
names what a driver can call, not what it does call.
"""
import csv
import hashlib
import importlib.util
import io
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TESTING = ROOT / "docs" / "testing"
FOLDER = TESTING / "wdm-driver-imports"
SURFACE = TESTING / "wdm-full-surface"
SYSTEMS = ("95 RTM", "95 OSR2", "NT 3.1", "NT 3.5", "NT 3.51", "NT 4.0")
OPEN = ("narrower", "notcompared")
KERNEL = ("ntoskrnl.exe", "wdm.sys")


def reader():
    """The import reader of scripts/check-imports.py."""
    spec = importlib.util.spec_from_file_location("check_imports", str(ROOT / "scripts" / "check-imports.py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def why_left_out(machine, subsystem, modules):
    """None when the image is a driver to count, else the reason it is not."""
    if machine != 0x14C:
        return "not x86"
    if subsystem == 3:
        return "a console program"
    if "ndis.sys" in modules:
        return "network driver"
    if not set(modules) & set(KERNEL):
        return "imports no kernel"
    return None


def scan(sources):
    check_imports = reader()
    found, left = {}, []
    for source in sources:
        label, _, folder = source.partition("=")
        base = Path(folder)
        if not folder or not base.is_dir():
            raise SystemExit("not NAME=FOLDER with a folder: " + source)
        for path in sorted(base.rglob("*"), key=lambda p: p.as_posix().lower()):
            if path.suffix.lower() != ".sys" or not path.is_file():
                continue
            data = path.read_bytes()
            digest = hashlib.sha256(data).hexdigest()
            name = path.relative_to(base).as_posix()
            if name.startswith("non-free/"):
                name = name[len("non-free/"):]
            try:
                pe = struct.unpack_from("<I", data, 0x3C)[0]
                machine = struct.unpack_from("<H", data, pe + 4)[0]
                subsystem = struct.unpack_from("<H", data, pe + 24 + 68)[0]
                imported = check_imports.imports(data) if machine == 0x14C else set()
            except Exception as error:
                left.append((label, name, "unreadable: %s" % error))
                continue
            reason = why_left_out(machine, subsystem, {m for m, _ in imported})
            if reason:
                left.append((label, name, reason))
            elif digest not in found:
                found[digest] = (label, name, sorted((m, n) for m, n in imported if n))
    return found, left


def family(name):
    """The product a package path stands for: its first two folders."""
    return "/".join(name.split("/")[:-1][:2])


def text_of(rows):
    buffer = io.StringIO()
    csv.writer(buffer, lineterminator="\r\n").writerows(rows)
    return buffer.getvalue()


def read_csv(path):
    with open(path, newline="") as f:
        return list(csv.DictReader(f))


def table(drivers, imports, marks):
    """drivers: rows of drivers.csv.  imports: rows of imports.csv.
    marks: (module, name) to (level, {system: mark}), from the surface tables."""
    ids = {d["Id"]: family(d["Path"]) for d in drivers}
    users = {}
    for row in imports:
        users.setdefault((row["Module"], row["Name"]), set()).add(row["Id"])
    out = []
    for (module, name), (level, by_system) in marks.items():
        cells = [by_system[s] if by_system[s] in OPEN else "" for s in SYSTEMS]
        by = users.get((module.lower(), name), set())
        if not by or not any(cells):
            continue
        out.append([module, name, level] + cells +
                   [len(by), len({ids[i] for i in by}), " ".join(sorted(by))])
    out.sort(key=lambda r: (-r[-2], -r[-3], r[0], r[1]))
    return [["Module", "Name", "Level"] + list(SYSTEMS) + ["Images", "Products", "Imported by"]] + out


def outside(drivers, imports, marks):
    """The imports that are on neither surface: what the two tables do not judge."""
    ids = {d["Id"]: family(d["Path"]) for d in drivers}
    on = {(module.lower(), name) for module, name in marks}
    users = {}
    for row in imports:
        if (row["Module"], row["Name"]) not in on:
            users.setdefault((row["Module"], row["Name"]), set()).add(row["Id"])
    out = [[m, n, len(by), len({ids[i] for i in by}), " ".join(sorted(by))] for (m, n), by in users.items()]
    out.sort(key=lambda r: (-r[3], -r[2], r[0], r[1]))
    return [["Module", "Name", "Images", "Products", "Imported by"]] + out


def faults(drivers, imports):
    """What would make a table count wrong."""
    ids = [d["Id"] for d in drivers]
    out = ["two drivers with the id " + i for i in sorted(set(ids)) if ids.count(i) > 1]
    out += ["an import of no listed driver: " + i for i in sorted({r["Id"] for r in imports} - set(ids))]
    return out


def commit_of(folder):
    done = subprocess.run(["git", "-C", folder, "rev-parse", "HEAD"], stdout=subprocess.PIPE, universal_newlines=True)
    return done.stdout.strip() if done.returncode == 0 else ""


def surface_marks():
    marks = {}
    for row in read_csv(SURFACE / "wdm-95.csv"):
        marks[row["Module"], row["Name"]] = (row["Level"], {s: row[s] for s in SYSTEMS[:2]})
    for row in read_csv(SURFACE / "wdm-nt.csv"):
        marks[row["Module"], row["Name"]][1].update({s: row[s] for s in SYSTEMS[2:]})
    return marks


def made():
    drivers, imports = read_csv(FOLDER / "drivers.csv"), read_csv(FOLDER / "imports.csv")
    if faults(drivers, imports):
        raise SystemExit("wdm_driver_imports: " + "; ".join(faults(drivers, imports)))
    marks = surface_marks()
    return {name: text_of(make(drivers, imports, marks)).encode("ascii")
            for name, make in (("table.csv", table), ("outside.csv", outside))}


def selftest():
    cases = [(0x14C, 1, {"ntoskrnl.exe", "hal.dll"}, None), (0x14C, 2, {"wdm.sys"}, None),
             (0x14C, 3, {"ntoskrnl.exe"}, "a console program"), (0x8664, 1, {"ntoskrnl.exe"}, "not x86"),
             (0x14C, 1, {"ntoskrnl.exe", "ndis.sys"}, "network driver"),
             (0x14C, 1, {"scsiport.sys"}, "imports no kernel")]
    for machine, subsystem, modules, expected in cases:
        assert why_left_out(machine, subsystem, modules) == expected
    assert faults([{"Id": "a"}, {"Id": "a"}], [{"Id": "b"}]) == ["two drivers with the id a",
                                                                 "an import of no listed driver: b"]
    assert family("serial/ch341/w98se-xp/WIN 1X/a.sys") == "serial/ch341"
    drivers = [{"Id": "a", "Path": "x/one/os/a.sys"}, {"Id": "b", "Path": "x/one/os2/b.sys"}]
    imports = [{"Id": i, "Module": "ntoskrnl.exe", "Name": n} for i in "ab" for n in ("Open", "Done")]
    exact = dict.fromkeys(SYSTEMS, "exact")
    marks = {("NTOSKRNL.EXE", "Done"): ("1.0", exact),
             ("NTOSKRNL.EXE", "Unused"): ("1.0", dict(exact, **{"NT 3.1": "narrower"})),
             ("NTOSKRNL.EXE", "Open"): ("1.0", dict(exact, **{"95 RTM": "narrower", "NT 4.0": "notcompared",
                                                              "NT 3.1": "own"}))}
    rows = table(drivers, imports, marks)
    assert rows[1:] == [["NTOSKRNL.EXE", "Open", "1.0", "narrower", "", "", "", "", "notcompared", 2, 1, "a b"]]
    assert outside(drivers, imports + [{"Id": "b", "Module": "hal.dll", "Name": "Legacy"}], marks)[1:] == [
        ["hal.dll", "Legacy", 1, 1, "b"]]
    print("wdm_driver_imports selftest: ok")


def main(argv):
    if argv[:1] == ["selftest"]:
        selftest()
    elif argv[:1] == ["scan"] and len(argv) > 1:
        found, left = scan(argv[1:])
        FOLDER.mkdir(exist_ok=True)
        commits = {s.partition("=")[0]: commit_of(s.partition("=")[2]) for s in argv[1:]}
        drivers, imports = [["Id", "Repository", "Commit", "Path", "SHA-256"]], [["Id", "Module", "Name"]]
        for digest, (label, name, names) in sorted(found.items(), key=lambda i: i[1][1].lower()):
            drivers.append([digest[:8], label, commits[label], name, digest])
            imports += [[digest[:8], m, n] for m, n in names]
        (FOLDER / "drivers.csv").write_bytes(text_of(drivers).encode("ascii"))
        (FOLDER / "imports.csv").write_bytes(text_of(imports).encode("ascii"))
        print("%d drivers, %d imports" % (len(drivers) - 1, len(imports) - 1))
        for row in left:
            print("left out: %s %s: %s" % row)
    elif argv == ["write"]:
        for name, data in made().items():
            (FOLDER / name).write_bytes(data)
    elif argv == ["check"]:
        stale = [name for name, data in made().items()
                 if (FOLDER / name).read_bytes().replace(b"\r\n", b"\n") != data.replace(b"\r\n", b"\n")]
        if stale:
            print("wdm_driver_imports: not what write gives: " + ", ".join(stale))
            return 1
        print("wdm_driver_imports check: ok")
    else:
        print(__doc__)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
