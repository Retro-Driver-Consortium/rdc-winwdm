"""Text checks of record 0183's glue: host/hnpxtimer.c, its place in the
resolver (hexport.c), the start (hwdm.c, hmain.c) and the shutdown.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path

SRC = Path(__file__).resolve().parents[1]
FILES = ("host/hnpxtimer.c", "host/hexport.c", "host/hmain.c", "host/hwdm.c")


def body(text, start):
    begin = text.index(start)
    return text[begin:text.index("\n}\n", begin)]


def at(text, part, rule):
    """The place of part in text, or the rule broken when it is not there."""
    place = text.find(part)
    assert place >= 0, rule
    return place


def check(texts):
    """Raise AssertionError naming the first broken rule."""
    glue, resolver, main, wdm = (texts[name] for name in FILES)
    save = body(glue, "static void npxFnsave(")
    rule = "no fwait before the save's fnsave"
    assert at(save, "fnsave [ecx]", rule) < at(save, "fwait", rule) and save.count("fwait") == 1, rule
    call = body(glue, "static ULONG NTAPI exSetTimerResolution(")
    assert "WhRunOnNewThread(timerWork, &call)" in call and "timerWork(&call)" not in call, \
        "the work always on a new System thread"
    assert "KeGetCurrentIrql() > APC_LEVEL" in call, "above APC_LEVEL nothing changes"
    for name in ("static long timerSet(", "static NTSTATUS timerWork(", "static NTSTATUS timerShutdownWork("):
        part = body(glue, name)
        assert "if (!timerContext())" in part, "System process at PASSIVE_LEVEL checked in " + name
    context = body(glue, "static BOOLEAN timerContext(")
    assert "IoGetCurrentProcess() == PsInitialSystemProcess" in context and "PASSIVE_LEVEL" in context, \
        "the call made in the System process"
    lookup = body(glue, "PVOID WhNpxTimerLookup(")
    assert lookup.count("npxVerified &&") == 2 and "timerPublished &&" in lookup, "the routines offered only when verified"
    init = body(glue, "VOID WhTimerResInit(")
    assert "if (!step && !systemReady) step = 6;" in init, "published only with the System call machinery"
    rule = "checks, then the query, then publication"
    assert at(init, "WhTimerResCheck(", rule) < at(init, "timerQuery(NULL", rule) < \
        at(init, "timerPublished = TRUE;", rule), rule
    shutdown = body(glue, "VOID WhTimerResShutdown(")
    rule = "admission closed before the bounded release"
    assert at(shutdown, "timer.Closed, 1)", rule) < at(shutdown, "WhRunOnNewThreadBounded(timerShutdownWork", rule), rule
    rule = "the kernel's own export first, the host's before the shared answer"
    native = at(resolver, 'if ((p = real("ntoskrnl.exe", name, usbdTable))) return p;', rule)
    ours = at(resolver, "if ((p = WhNpxTimerLookup(name))) return p;", rule)
    shared = at(resolver, "if ((p = lookup((const WH_EXPORT *)WkSvcExports, name))) return p;", rule)
    assert native < ours < shared, rule
    rule = "the timer checks after the factory, before any hosted driver"
    entry = main[at(main, "    systemFactoryInit();", rule):]
    assert at(entry, "WhTimerResInit(systemReady);", rule) < at(entry, "WhBusInit();", rule), rule
    rule = "the timer's shutdown step before either shutdown path"
    down = main[at(main, "WhClaimShutdownNotice(&shutdownClaimed)", rule):]
    assert at(down, "WhTimerResShutdown();", rule) < at(down, "early = runShutdownInSystem(join);", rule), rule
    rule = "the floating point checks at the start"
    start = body(wdm, "NTSTATUS WhWdmInit(VOID)")
    assert at(start, "WhNpxInit(nt);", rule) < at(start, "status = create(", rule), rule


def read():
    return {name: (SRC / name).read_text(encoding="ascii") for name in FILES}


def selftest():
    check(read())
    print("hnpxtimer_text: record 0183's glue rules hold")


if __name__ == "__main__":
    selftest()
