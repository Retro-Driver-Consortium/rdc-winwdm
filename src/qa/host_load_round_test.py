"""Exercise the WDMHOST load-round gate with a hosted bus child.

Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
import re
import shlex
import subprocess
import sys
from pathlib import Path
from tempfile import TemporaryDirectory


SRC = Path(__file__).resolve().parents[1]


def routine(source, name):
    start = re.search(r"^.*\b" + name + r"\([^;{}]*\)\s*\{", source, re.M)
    assert start, name
    end = source.index("\n}", start.end()) + 2
    return source[start.start():end]


TYPES = r"""
#include <assert.h>
#include <stddef.h>
typedef int BOOLEAN, NTSTATUS, KIRQL, ULONG, WCHAR;
typedef void VOID;
#define TRUE 1
#define FALSE 0
#define WH_NODE_NODRIVER 6
#define WH_MAX_FILTERS 2
typedef struct { void *AddDevice; } EXT;
typedef struct { EXT *DriverExtension; } OBJ;
typedef struct driver {
    struct driver *Next;
    OBJ *Object;
    int Ready, PendingReady, CanAdd;
} WH_DRIVER;
typedef struct node {
    struct node *NextAll;
    int Number, State, LoadWait, ReloadWait, Wait, Attached;
    WH_DRIVER *Function, *Lower[2], *Upper[2];
    int LowerCount, UpperCount;
} WH_NODE;
static EXT extension = {&extension};
static OBJ object = {&extension};
static WH_DRIVER generic = {NULL, &object, 1, 0, 1};
static WH_DRIVER exact = {&generic, &object, 0, 1, 1};
static WH_DRIVER filter = {&exact, &object, 0, 1, 0};
static WH_DRIVER newExact = {&filter, &object, 0, 1, 0};
static WH_DRIVER *WhDrivers = &newExact;
static WH_NODE reloaded, child, removed, waiting;
static WH_NODE *allNodes = &reloaded;
static int loadRound = 1, flushed, matches, starts, addReg;
static int treeLock, WhGlobalLock;
static void KeAcquireSpinLock(int *lock, KIRQL *old) { assert(!(*lock)++); *old = 0; }
static void KeReleaseSpinLock(int *lock, KIRQL old) { assert(*lock == 1 && !old); --*lock; }
static int driverLoadsPending(void) { return loadRound; }
static int hasStack(WH_NODE *n) { return n->Attached; }
static WH_DRIVER *functionFor(WH_NODE *n, WCHAR *id, int len)
{
    assert(!loadRound && len == 96);
    *id = 1;
    ++matches;
    if (n != &child) return &exact;  /* CanAdd is retained through reload */
    return newExact.CanAdd ? &newExact : &generic;
}
static int firstId(WH_DRIVER *d, WH_NODE *n, WCHAR *id, int len)
{
    assert(len == 96);
    *id = 1;
    return n == &child && d == &filter;
}
static int WhDriverIsFunction(WH_DRIVER *d, WCHAR *id) { return *id && d != &filter; }
static void WhApplyAddReg(WH_DRIVER *d, WH_NODE *n, WCHAR *id)
{
    assert(d->Ready && *id);
    if (d == &filter && n == &child) ++addReg;
}
static int readFilters(WH_NODE *n, const void *value, WH_DRIVER **out, int len)
{
    assert(len == 2);
    if (n != &child || !filter.Ready || !filter.CanAdd || value == NULL) return 0;
    out[0] = &filter;
    return 1;
}
static void WhXpFlushReinit(void)
{
    assert(loadRound && !filter.Ready && !exact.Ready && !newExact.CanAdd);
    ++flushed;
}
static void WhPnpEndDriverLoads(void)
{
    assert(flushed == 1 && exact.Ready && filter.Ready && filter.CanAdd && !WhGlobalLock);
    assert(newExact.Ready && newExact.CanAdd);
    loadRound = 0;
}
static int rematchNode(WH_NODE *n);
"""

TEST = r"""
static int rematchNode(WH_NODE *n)
{
    WhNodeChooseDrivers(n);
    assert(!deferStackStart(n) && n->Function->Ready);
    if (n == &child) {
        assert(n->Function == &newExact);
        assert(n->LowerCount == 1 && n->Lower[0] == &filter && addReg == 1);
    } else assert(n->Function == &exact);
    ++starts;
    return 0;
}
int main(void)
{
    reloaded.NextAll = &child;
    child.NextAll = &removed;
    removed.NextAll = &waiting;
    child.Number = 1;
    removed.Number = 2;
    removed.LoadWait = 1;
    waiting.Number = 3;
    waiting.State = WH_NODE_NODRIVER;
    waiting.ReloadWait = 1;
    child.Function = &generic;
    WhNodeChooseDrivers(&reloaded);
    WhNodeChooseDrivers(&child);
    assert(!matches && !addReg && !starts);
    assert(deferStackStart(&reloaded) && reloaded.State == WH_NODE_NODRIVER);
    finishDriverLoads();
    /* Publication between choose and start must still force a fresh match. */
    assert(deferStackStart(&child) && child.State == WH_NODE_NODRIVER);
    retryReloadNodes(FALSE);
    assert(matches == 2 && starts == 2 && !removed.LoadWait && waiting.ReloadWait);
    assert(!reloaded.LoadWait && !child.LoadWait && !filter.PendingReady && !exact.PendingReady);
    retryReloadNodes(FALSE);
    assert(starts == 2);
    retryReloadNodes(TRUE);
    assert(starts == 3 && !waiting.ReloadWait);
    return 0;
}
"""


def check():
    bus = (SRC / "host/hbus.c").read_text()
    main = (SRC / "host/hmain.c").read_text()
    host_new = routine(main, "hostNew")
    assert host_new.index("WhPnpBeginDriverLoads(") < host_new.index("hostDriver(")
    assert host_new.index("hostDriver(") < host_new.index("->PendingReady) ++*loaded") < host_new.index("finishDriverLoads();")
    start = routine(bus, "WhNodeStart")
    assert start.index("deferStackStart(n)") < start.index("buildStack(n)")
    worker = routine(bus, "WhPnpRun")
    assert worker.index("if (!loadRound)") < worker.index("retryReloadNodes(retryAdd)")
    functions = [routine(bus, name) for name in ("WhNodeChooseDrivers", "deferStackStart", "retryReloadNodes")]
    functions.append(routine(main, "finishDriverLoads"))
    with TemporaryDirectory() as tmp:
        path = Path(tmp)
        source, executable = path / "load_round.c", path / "load_round"
        source.write_text("\n".join([TYPES, *functions, TEST]), encoding="ascii")
        subprocess.run([*shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall", "-Wextra", "-Werror",
                        str(source), "-o", str(executable)], check=True)
        subprocess.run([str(executable)], check=True)


if __name__ == "__main__":
    assert sys.argv[1:] == ["selftest"]
    check()
    print("host_load_round_test: reload, child ranking and filter, and completion retry passed")
