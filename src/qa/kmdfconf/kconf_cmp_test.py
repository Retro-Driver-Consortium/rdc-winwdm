"""Host test of kconf_cmp.py: identical logs, a changed line, an extra line (a shift), a five-digit sequence
number, a malformed line, two lines run together, a load line with another number, a byte that is not
printable ASCII, a last line without its line feed, a number too long, a sequence gap, a restart that is
not a driver load, a new driver load, an unreadable log, an empty log, a log of malformed lines only, and
the command's exit codes.

  python kconf_cmp_test.py [path to the kconf_cmp.py under test]

Copyright (c) 2026 Retro Driver Consortium.
Contributors: ages2001 and yeokm1.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import contextlib
import importlib.util
import io
import os
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("kconf_cmp", sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "kconf_cmp.py"))
k = importlib.util.module_from_spec(spec)
spec.loader.exec_module(k)

BASE = ["KC 0001 DriverEntry built=1.9 i=0", "KC 0002 WdfDriverCreate st=00000000 i=0", "KC 0003 CB.EvtTimer i=2",
        "KC 0004 WdfTimerStop was-queued=0 i=0"]


def renumber(texts, start=1):
    return ["KC %04u %s" % (start + i, t) for i, t in enumerate(texts)]


def run(a, b):
    out = []
    n = k.compare_logs(k.parse(a), k.parse(b), ("x", "y"), out.append)
    return n, out


def check(cond, out):
    if not cond:
        raise AssertionError("\n".join(str(x) for x in out))


def faults(lines):
    return k.parse(lines)[1]


# identical
n, out = run(BASE, BASE)
check(n == 0 and "0 differing blocks" in out[-1], out)

# one changed status
changed = list(BASE)
changed[1] = "KC 0002 WdfDriverCreate st=c000000d i=0"
n, out = run(BASE, changed)
check(n == 1 and any("- x WdfDriverCreate st=00000000" in l for l in out)
      and any("+ y WdfDriverCreate st=c000000d" in l for l in out), out)

# one line more shifts nothing after it
texts = [l[8:] for l in BASE]
extra = renumber(texts[:2] + ["CB.Extra i=0"] + texts[2:])
n, out = run(BASE, extra)
check(n == 1 and sum(1 for l in out if l.startswith("  + ")) == 1, out)

# a five-digit number is a record like any other: an extra failing line at 10002 is a difference
long_a = renumber(["DriverEntry built=1.9 i=0"] + ["Probe n=%d i=0" % i for i in range(1, 10001)])
long_b = long_a + ["KC 10002 WdfDriverCreate st=c0000001 i=0"]
recs, fs = k.parse(long_b)
check(not fs and recs[-1] == (10002, "WdfDriverCreate st=c0000001 i=0"), fs)
n, out = run(long_a, long_b)
check(n == 1 and any("+ y WdfDriverCreate st=c0000001" in l for l in out), out[-5:])

# a malformed line (cut short, no IRQL) is a fault, not skipped
cut = BASE[:2] + ["KC 0003 CB.EvtTim"] + BASE[3:]
n, out = run(BASE, cut)
check(n >= 1 and any(l.startswith("fault y: line 3 malformed") for l in out), out)

# any other text inside the log is a fault
junk = BASE[:2] + ["garbage from the port"] + BASE[2:]
n, out = run(BASE, junk)
check(n >= 1 and any("line 3 malformed" in l for l in out), out)

# two lines run together are a fault, not one line
joined = BASE[:2] + ["KC 0003 CB.EvtTimer i=2KC 0004 WdfTimerStop was-queued=0 i=0"]
check(faults(joined) == ["line 3 malformed: %r" % joined[2]], faults(joined))
joined2 = BASE[:2] + ["KC 0003 CB.EvtTimer KC 0004 WdfTimerStop i=0"]
check(len(faults(joined2)) == 1, faults(joined2))

# a driver load numbered other than 1 is a fault
check(faults(BASE + ["KC 0005 DriverEntry built=1.9 i=0"]) == ["line 5 driver load numbered 5, not 1"],
      faults(BASE + ["KC 0005 DriverEntry built=1.9 i=0"]))

# a byte that is not printable ASCII (0x85 is a line break to str.splitlines) is a fault, and the line is not split
odd = BASE[:2] + ["KC 0003 CB.EvtTimer" + chr(0x85) + "KC 0004 WdfTimerStop i=2"]
lines, tail = k.split_lines("\n".join(odd) + "\n")
check(len(lines) == 3 and tail is None and len(k.parse(lines, tail)[1]) == 1, lines)

# a last line without its line feed (the capture cut) is a fault
lines, tail = k.split_lines("\r\n".join(BASE))
check(len(lines) == 3 and k.parse(lines, tail)[1] == ["line 4 not ended by a line feed: %r" % BASE[3]], [tail])

# a number longer than ten digits, or above a ULONG, is a fault (and raises nothing)
check(len(faults(BASE + ["KC " + "9" * 5000 + " X i=0"])) == 1, ["long"])
check(len(faults(BASE + ["KC 4294967296 X i=0"])) == 1, ["ulong"])

# a gap in the numbers (a line lost) is a fault even when the texts align
gap = BASE[:2] + BASE[3:]
check(faults(gap) == ["line 3 sequence 4 after 2"], faults(gap))
n, out = run(BASE, gap)
check(n >= 2, out)

# a restart at 1 that is not a driver load is a fault; a new driver load is not
reset = BASE + ["KC 0001 CB.EvtTimer i=2"]
check(faults(reset) == ["line 5 sequence 1 after 4"], faults(reset))
reload_ = BASE + ["KC 0001 DriverEntry built=1.9 i=0", "KC 0002 WdfDriverCreate st=00000000 i=0"]
check(faults(reload_) == [], faults(reload_))
bind = ["KC 0001 KcEntry built=1.9 class=RdcNoSuchClass i=0", "KC 0002 FxDriverEntry unregistered-class st=c000009a i=0"]
check(faults(bind) == [], faults(bind))
late = ["KC 0005 WdfDriverCreate st=00000000 i=0"]
check(faults(late) == ["line 1 starts at 5, not at 1 on a driver load"], faults(late))

# the command: identical 0, different 1, a fault alone 1, unreadable 2, empty 2, malformed lines only 1
with tempfile.TemporaryDirectory() as d:
    def write(name, lines):
        p = os.path.join(d, name)
        with open(p, "w", newline="\n") as f:
            f.write("\n".join(lines) + ("\n" if lines else ""))
        return p

    pa, pb, pg, pe = write("a.log", BASE), write("b.log", changed), write("g.log", BASE + ["KC 0006 Late i=0"]), write("e.log", [])
    pm = write("m.log", ["not a client line", "KC 12 cut"])
    recs, fs = k.load(pa)
    check(len(recs) == 4 and not fs, fs)
    sink = io.StringIO()
    with contextlib.redirect_stdout(sink):
        rc = [k.main([pa, pa]), k.main([pa, pb]), k.main([pg, pg]), k.main([pa, os.path.join(d, "missing.log")]),
              k.main([pa, d]), k.main([pe, pa]), k.main([pa, pm])]
    check(rc == [0, 1, 1, 2, 2, 2, 1], [str(rc), sink.getvalue()])
    check("cannot read a log" in sink.getvalue() and "the reference log holds nothing" in sink.getvalue()
          and "fault other: line 1 malformed" in sink.getvalue(), [sink.getvalue()])
print("kconf_cmp_test: ok")
