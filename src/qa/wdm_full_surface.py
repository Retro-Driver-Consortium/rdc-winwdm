"""The WDM 1.0 and 1.10 surfaces name by name, as read against their
references: the tables of docs/testing/wdm-full-surface and the counts of
docs/testing/wdm-full-surface.md.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later

marks.csv and behaviour.csv are kept by hand: what a reading of the code found.
From them and the two surface lists this writes wdm-95.csv (Windows 95, the
1.10 names with the 1.0 ones marked) and wdm-nt.csv (the driver host on NT 3.1
to 4.0), with the line each named routine is at, and the counts.

Usage, from src/:
  python3 qa/wdm_full_surface.py write
  python3 qa/wdm_full_surface.py check
  python3 qa/wdm_full_surface.py selftest

check fails when a name of a surface has no mark or two on a system, when a
row's code is not there, or when a table or a count is not what write gives.
Line numbers are left out of that comparison, so that an edit above a routine
does not fail it.  On NT a name the release's own kernel gives has a row too,
marked own: nothing is filled in by default.
"""
import csv
import io
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TESTING = ROOT / "docs" / "testing"
FOLDER = TESTING / "wdm-full-surface"
RECORD = TESTING / "wdm-full-surface.md"
SURFACE = TESTING / "wdm-120-surface" / "wdm120-surface.csv"
FLOOR = TESTING / "wdm-10-surface" / "coverage.csv"

VMM = ("95rtm", "95osr2")
HOST = ("nt31", "nt35", "nt351", "nt40")
TITLES = {"95rtm": "95 RTM", "95osr2": "95 OSR2", "nt31": "NT 3.1", "nt35": "NT 3.5",
          "nt351": "NT 3.51", "nt40": "NT 4.0"}
MARKS = ("exact", "narrower", "notcompared", "own")
LINE = "\x01"         # stands round each line number until the table is written
BEGIN, END = "<!-- counts: written by src/qa/wdm_full_surface.py -->", "<!-- end of counts -->"


def read_csv(path):
    """The rows of a list.  The byte that marks a line number is refused, so
    that no field of a hand-kept list can pass for one."""
    with open(path, newline="") as f:
        text = f.read()
    if LINE in text:
        raise ValueError("%s: the byte reserved for line numbers" % path.name)
    return list(csv.DictReader(io.StringIO(text, newline="")))


def surfaces():
    """The 1.10 names with their NT columns, and the set of the 1.0 floor."""
    floor = {(r["Module"], r["Name"]) for r in read_csv(FLOOR)}
    names = [((r["Module"], r["Name"]), {s: r[TITLES[s]] for s in HOST})
             for r in read_csv(SURFACE) if r["In the 1.10 wdm.lib"] == "yes"]
    return names, floor


def line_of(path, symbol, cache={}):
    """The line a routine is defined at: its definition if one is found, else
    the first line that names it. None when the file does not name it."""
    if path not in cache:
        file = ROOT / path
        cache[path] = file.read_text(encoding="latin-1").splitlines() if file.is_file() else []
    word = re.compile(r"\b%s\b" % re.escape(symbol))
    first = None
    lines = cache[path]
    for number, line in enumerate(lines, 1):
        if not word.search(line):
            continue
        if re.match(r"[A-Za-z_]", line) and re.search(r"\b%s\s*\(" % re.escape(symbol), line) \
                and defines(lines, number - 1):
            return number
        first = first or number
    return first


def defines(lines, at):
    """Whether the statement starting at that line has a body, not a declaration's end."""
    for line in lines[at:at + 12]:
        brace, semicolon = line.find("{"), line.find(";")
        if brace >= 0 or semicolon >= 0:
            return brace >= 0 and (semicolon < 0 or brace < semicolon)
    return False


def located(code, errors, name):
    parts = []
    for one in (c.strip() for c in code.split(";")):
        match = re.fullmatch(r"(src/[^:]+):(\w+)", one)
        if not match:
            if one.startswith("src/"):
                errors.append("%s: code %r is not path:symbol" % (name, one))
            parts.append(one)
            continue
        number = line_of(match.group(1), match.group(2))
        if number is None:
            errors.append("%s: %s is not in %s" % (name, match.group(2), match.group(1)))
        parts.append("%s:%s (%s%s%s)" % (match.group(1), match.group(2), LINE, number, LINE))
    return "; ".join(parts)


def index(rows, names, errors):
    """(module, name, system) to its row."""
    result = {}
    pairs = {pair for pair, _ in names}
    for r in rows:
        if r["Backend"] not in ("vmm", "host"):
            errors.append("%s: backend %r" % (r["Name"], r["Backend"]))
        allowed = VMM if r["Backend"] == "vmm" else HOST
        if (r["Module"], r["Name"]) not in pairs:
            errors.append("%s: not on a surface" % r["Name"])
        if r["Mark"] not in MARKS or (r["Mark"] == "own" and r["Backend"] == "vmm") or not r["Code"]:
            errors.append("%s: mark %r" % (r["Name"], r["Mark"]))
        if (r["Mark"] == "exact") != (not r["Difference"]):
            errors.append("%s: an exact row has no difference, every other row says it" % r["Name"])
        for system in r["Systems"].split(";"):
            if system not in allowed:
                errors.append("%s: system %r for %s" % (r["Name"], system, r["Backend"]))
            if (r["Module"], r["Name"], system) in result:
                errors.append("%s: two rows for %s" % (r["Name"], system))
            result[r["Module"], r["Name"], system] = r
    return result


def table(names, floor, rows, systems, level, errors):
    out = [["Module", "Name"] + (["Level"] if level else []) + [TITLES[s] for s in systems] +
           ["Code", "Difference", "Use", "Fix"]]
    counts = {}
    for (module, name), columns in names:
        of_floor = (module, name) in floor
        cells, used = [], []
        for system in systems:
            row = rows.get((module, name, system))
            if row is None:
                errors.append("%s: no row for %s" % (name, system))
                row = dict.fromkeys(("Mark", "Code", "Difference", "Use", "Fix"), "")
                row["Mark"] = "notcompared"
            cells.append(row["Mark"])
            entry = tuple(row[k] for k in ("Code", "Difference", "Use", "Fix"))
            for u in used:
                if u[0] == entry:
                    u[1].append(system)
                    break
            else:
                used.append((entry, [system]))
            for key in ((system, "1.10"),) + (((system, "1.0"),) if of_floor else ()):
                counts.setdefault(key, dict.fromkeys(MARKS, 0))[row["Mark"]] += 1
        joined = []
        for column in range(4):
            values = []
            for entry, at in used:
                value = entry[column]
                if column == 0:
                    value = located(value, errors, name)
                if value:
                    prefix = "" if len(used) == 1 else ",".join(TITLES[s] for s in at) + ": "
                    values.append(prefix + value)
            joined.append(" | ".join(values))
        out.append([module, name] + ([("1.0" if of_floor else "1.10")] if level else []) + cells + joined)
    return out, counts


def text_of(rows):
    buffer = io.StringIO()
    csv.writer(buffer, lineterminator="\r\n").writerows(rows)
    return buffer.getvalue()


def count_text(counts, behaviour):
    lines = [BEGIN, "", "| System | Surface | Names | Exact | Narrower | Not compared | Windows' own routine |",
             "|---|---|---|---|---|---|---|"]
    for system, level in [(s, l) for s in VMM for l in ("1.0", "1.10")] + [(s, "1.10") for s in HOST]:
        c = counts[system, level]
        lines.append("| %s | %s | %d | %d | %d | %d | %d |" % ((TITLES[system], level, sum(c.values())) +
                     tuple(c[m] for m in MARKS)))
    lines += ["", "Behaviour that is no function (`behaviour.csv`):", "",
              "| System | Items | Exact | Narrower | Not compared | Windows' own |", "|---|---|---|---|---|---|"]
    for system in VMM + HOST:
        marks = [r["Mark"] for r in behaviour if system in r["Systems"].split(";")]
        lines.append("| %s | %d | %d | %d | %d | %d |" % ((TITLES[system], len(marks)) +
                     tuple(marks.count(m) for m in MARKS)))
    lines += ["", END]
    return "\r\n".join(lines)


def build():
    errors = []
    names, floor = surfaces()
    rows = index(read_csv(FOLDER / "marks.csv"), names, errors)
    behaviour = read_csv(FOLDER / "behaviour.csv")
    for r in behaviour:
        if r["Mark"] not in MARKS or (r["Mark"] == "own" and set(r["Systems"].split(";")) & set(VMM)) or not set(r["Systems"].split(";")) <= set(VMM + HOST):
            errors.append("behaviour %s: mark or system" % r["Item"])
        for one in re.findall(r"src/[\w./-]*\w", r["Code"]):
            if not (ROOT / one).exists():
                errors.append("behaviour %s: no file %s" % (r["Item"], one))
    if errors:
        return {}, "", errors           # nothing is made from wrong rows
    nine, counts = table(names, floor, rows, VMM, True, errors)
    nt, more = table(names, floor, rows, HOST, False, errors)
    counts.update(more)
    return {"wdm-95.csv": text_of(nine), "wdm-nt.csv": text_of(nt)}, count_text(counts, behaviour), errors


def same(path_text, made):
    """Whether a tracked table is the made one but for the line numbers: only
    the places the made text marks as such may differ, each a number."""
    pattern = "".join(r"[1-9][0-9]*" if i % 2 else re.escape(part) for i, part in enumerate(made.split(LINE)))
    return re.fullmatch(pattern, path_text.replace("\r\n", "\n")) is not None


def main(argv):
    if argv == ["selftest"]:
        return selftest()
    if argv not in (["write"], ["check"]):
        sys.exit(__doc__)
    tables, counted, errors = build()
    if errors:
        for error in errors:
            print(error, file=sys.stderr)
        return 1
    record = RECORD.read_bytes().decode("ascii")
    head, rest = record.split(BEGIN, 1)
    updated = head + counted + rest.split(END, 1)[1]
    if argv == ["write"]:
        for name, text in tables.items():
            (FOLDER / name).write_bytes(text.replace(LINE, "").encode("ascii"))
        RECORD.write_bytes(updated.encode("ascii"))
    else:
        for name, text in tables.items():
            path = FOLDER / name
            if not path.is_file() or not same(path.read_bytes().decode("ascii"), text.replace("\r\n", "\n")):
                errors.append("%s is not what write gives" % name)
        if updated.replace("\r\n", "\n") != record.replace("\r\n", "\n"):
            errors.append("the counts of %s are not what write gives" % RECORD.name)
    for error in errors:
        print(error, file=sys.stderr)
    if not errors:
        print("wdm_full_surface %s passed" % argv[0])
    return 1 if errors else 0


def selftest():
    names = [(("NTOSKRNL.EXE", "IoA"), {s: "system" for s in HOST}),
             (("NTOSKRNL.EXE", "IoB"), dict({s: "system" for s in HOST}, nt31="host"))]
    floor = {("NTOSKRNL.EXE", "IoA")}
    row = {"Module": "NTOSKRNL.EXE", "Name": "IoA", "Backend": "vmm", "Systems": "95rtm;95osr2", "Mark": "exact", "Code": "x",
           "Difference": "", "Use": "", "Fix": ""}
    errors = []
    rows = index([row, dict(row, Name="IoB", Mark="narrower", Difference="less")], names, errors)
    out, counts = table(names, floor, rows, VMM, True, errors)
    assert not errors, errors
    assert out[1][2:5] == ["1.0", "exact", "exact"] and out[2][2:5] == ["1.10", "narrower", "narrower"]
    assert counts["95rtm", "1.0"]["exact"] == 1 and counts["95rtm", "1.10"]["narrower"] == 1
    # Every release needs a row, its own routine included.
    table(names, floor, rows, HOST, False, errors)
    assert len(errors) == 8 and "IoB: no row for nt31" in errors, errors
    errors = []
    index([row, row], names, errors)
    assert errors == ["IoA: two rows for 95rtm", "IoA: two rows for 95osr2"], errors
    errors = []
    located("src/qa/wdm_full_surface.py:noSuch" + "Routine", errors, "IoA")
    assert len(errors) == 1
    made = "Code,Difference\nsrc/a.c:b (\x0112\x01),limit (4)\n"
    assert same(made.replace(LINE, ""), made) and same("Code,Difference\r\nsrc/a.c:b (7),limit (4)\r\n", made)
    for other in ("src/a.c:b (0),limit (4)", "src/a.c:b (0012),limit (4)", "src/a.c:b,limit (4)", "src/a.c:b (None),limit (4)", "src/a.c:b (12),limit (5)", ""):
        assert not same("Code,Difference\n%s\n" % other, made), other
    import tempfile
    with tempfile.TemporaryDirectory() as folder:
        bad = Path(folder) / "marks.csv"
        bad.write_bytes(b"Difference\r\nlimit (\x0112\x01)\r\n")
        try:
            read_csv(bad)
        except ValueError:
            pass
        else:
            raise AssertionError("the reserved byte was read")
    assert line_of("src/qa/wdm_full_surface.py", "line_of") > 1
    print("wdm_full_surface selftest passed")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
