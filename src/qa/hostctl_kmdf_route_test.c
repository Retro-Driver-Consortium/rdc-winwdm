/* HOSTCTL KMDF route outcomes and registry wire grammar (record 0101).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "hostctl_kmdf_route.h"

typedef struct {
    long CaptureError, VerifyError, WriteError;
    int Invalid, Selected, Writes, Calls;
    const char *Pending;
    int LevelMissing, LevelCalls, NoLevel;
    int Processors, ProcessorCalls, Mode, RepairCalls, NoNt3;  /* Mode: 1 refuse, 2 repair */
} FIXTURE;

static long begin(void *context)
{
    FIXTURE *f = context;
    assert(f->Calls++ == 0);
    return f->CaptureError;
}

static long verify(void *context, int route, int *invalid)
{
    FIXTURE *f = context;
    assert(f->Calls++ == 1);
    assert(route == f->Selected);
    *invalid = f->Invalid;
    return f->VerifyError;
}

static int cleared(const FIXTURE *f)
{
    return f->Mode == 2 && f->Selected == WK_WDF_MICROSOFT;
}

static long writePending(void *context, const char *pending)
{
    FIXTURE *f = context;
    assert(f->Calls++ == (cleared(f) ? 1 : 2));
    ++f->Writes;
    if (!f->WriteError) f->Pending = pending;
    return f->WriteError;
}

static int levelMissing(void *context, int route)
{
    FIXTURE *f = context;
    assert(f->Calls == 2 && route == f->Selected);
    ++f->LevelCalls;
    return f->LevelMissing;
}

static int processorLimit(void *context)
{
    FIXTURE *f = context;
    assert(f->Calls == 1 && f->Selected == WK_WDF_OWN);
    ++f->ProcessorCalls;
    return f->Processors;
}

static int repairable(void *context, int route)
{
    FIXTURE *f = context;
    assert(f->Calls == 1 && route == f->Selected);
    ++f->RepairCalls;
    return f->Mode == 1 ? HC_KMDF_ROUTE_REFUSE : f->Mode == 2 ? HC_KMDF_ROUTE_REPAIR : HC_KMDF_ROUTE_NORMAL;
}

static void expect(FIXTURE f, int argc, const char *argument, int exitCode,
                   const char *expected, int calls, int writes, const char *pending)
{
    char *argv[] = {"HOSTCTL", "kmdf", "route", (char *)argument, "Wdf01000"};
    HC_KMDF_ROUTE_OPS ops = { &f, begin, verify, writePending, levelMissing, processorLimit,
                              repairable };
    char line[256];
    if (f.NoLevel) ops.LevelMissing = NULL;
    if (f.NoNt3) ops.ProcessorLimit = NULL, ops.Repairable = NULL;
    f.Pending = "unchanged";
    assert(HcKmdfRouteCommand(argc, argv, &ops, line) == exitCode);
    assert(strlen(line) < sizeof(line));
    assert(f.LevelCalls == (calls >= 2 && !f.VerifyError && !f.Invalid && !f.NoLevel && !cleared(&f)));
    assert(strcmp(line, expected) == 0);
    assert(f.Calls == calls && f.Writes == writes && strcmp(f.Pending, pending) == 0);
    assert(f.ProcessorCalls == (!f.NoNt3 && calls >= 1 && !f.CaptureError && f.Selected == WK_WDF_OWN));
    assert(f.RepairCalls == (!f.NoNt3 && calls >= 1 && !f.CaptureError &&
                             !(f.Processors && f.Selected == WK_WDF_OWN)));
}

static int missingAnswer, missingCalls;

static int ownMissing(void *context)
{
    assert(context == &missingAnswer);
    ++missingCalls;
    return missingAnswer;
}

/* The repair decision; missingCalls counts the build checks it asked. */
static int repairMode(int pending, int routeOwn)
{
    missingCalls = 0;
    return HcKmdfRepairMode(pending, routeOwn, ownMissing, &missingAnswer);
}

/* Record 0101, amendment for NT 3.1 to 3.51: the version gate, the processor
 * limit and the repair without a snapshot. */
static void nt3Policy(void)
{
    static const unsigned long nt31 = 0x0A03, nt350 = 0x3203, nt351 = 0x3303, nt40 = 0x0004;
    static const unsigned long refused[] = { 0x0A03 | 0x80000000UL, 0x0003, 0x3303 | 0x80000000UL,
                                             0x0104, 0x0A04, 0x0007 };
    unsigned i;

    assert(HcKmdfRouteNt3(nt31) && HcKmdfRouteNt3(nt350) && HcKmdfRouteNt3(nt351));
    assert(!HcKmdfRouteNt3(nt40) && HcKmdfRouteHosted(nt40) && !HcKmdfRouteHosted(0x0105));
    assert(HcKmdfRouteSupported(nt31) && HcKmdfRouteSupported(nt350) && HcKmdfRouteSupported(nt351));
    assert(HcKmdfRouteSupported(nt40) && HcKmdfRouteSupported(0x0005) && HcKmdfRouteSupported(0x0105));
    assert(HcKmdfRouteSupported(0x0205) && HcKmdfRouteSupported(0x0006));
    for (i = 0; i < sizeof(refused) / sizeof(refused[0]); ++i)
        assert(!HcKmdfRouteSupported(refused[i]));
    assert(!HcKmdfRouteSupported(0x0106) && !HcKmdfRouteHosted(0x0006));

    /* No count of HOSTCTL's own: any NT 3.x, any number of processors. */
    assert(!HcKmdfProcessorLimit(nt31, NULL) && !HcKmdfProcessorLimit(nt350, "own"));
    assert(!HcKmdfProcessorLimit(nt351, NULL) && !HcKmdfProcessorLimit(nt351, "own"));
    assert(!HcKmdfProcessorLimit(nt40, NULL));
    /* The host's processor refusal on any NT 3.x. */
    assert(HcKmdfProcessorLimit(nt351, "refused processors"));
    assert(HcKmdfProcessorLimit(nt351, "Refused Processors"));
    assert(HcKmdfProcessorLimit(nt31, "refused processors") && HcKmdfProcessorLimit(nt350, "refused processors"));
    assert(!HcKmdfProcessorLimit(nt351, "refused region"));
    assert(!HcKmdfProcessorLimit(nt351, "refused 0xc00000bb"));
    assert(!HcKmdfProcessorLimit(nt351, "refused processors "));
    assert(!HcKmdfProcessorLimit(nt40, "refused processors"));

    /* Without a snapshot: a State other than own writes online, no State
     * offline under the service lock, own nothing. */
    assert(HcKmdfNoSnapshotWrite(NULL) == HC_KMDF_WRITE_OFFLINE);
    assert(HcKmdfNoSnapshotWrite("own") == HC_KMDF_WRITE_REFUSED);
    assert(HcKmdfNoSnapshotWrite("OWN") == HC_KMDF_WRITE_REFUSED);
    assert(HcKmdfNoSnapshotWrite("refused 0xc0000034") == HC_KMDF_WRITE_ONLINE);
    assert(HcKmdfNoSnapshotWrite("failed 0xc0000428") == HC_KMDF_WRITE_ONLINE);
    assert(HcKmdfNoSnapshotWrite("refused processors") == HC_KMDF_WRITE_ONLINE);
    assert(HcKmdfNoSnapshotWrite("refused region") == HC_KMDF_WRITE_ONLINE);
    assert(HcKmdfNoSnapshotWrite("microsoft") == HC_KMDF_WRITE_ONLINE);
    /* Offline only under the lock and with WDMHOST exactly stopped. */
    assert(HcKmdfOfflineAllowed(1, 1, 1) && HcKmdfOfflineAllowed(1, 0, 0));
    assert(!HcKmdfOfflineAllowed(0, 1, 1) && !HcKmdfOfflineAllowed(0, 0, 0) && !HcKmdfOfflineAllowed(1, 1, 0));
    assert(!HcKmdfOfflineAllowed(1, 1, 2) && !HcKmdfOfflineAllowed(1, 1, 3) && !HcKmdfOfflineAllowed(1, 1, 4));
    /* Without a snapshot a healthy selection is switched only offline, with
     * every normal check, whatever State says; a repair online after a
     * State other than own, offline without one, never with own. */
    assert(HcKmdfNoSnapshotPlan(HC_KMDF_ROUTE_NORMAL, HC_KMDF_WRITE_ONLINE) == HC_KMDF_WRITE_OFFLINE);
    assert(HcKmdfNoSnapshotPlan(HC_KMDF_ROUTE_NORMAL, HC_KMDF_WRITE_REFUSED) == HC_KMDF_WRITE_OFFLINE);
    assert(HcKmdfNoSnapshotPlan(HC_KMDF_ROUTE_NORMAL, HC_KMDF_WRITE_OFFLINE) == HC_KMDF_WRITE_OFFLINE);
    assert(HcKmdfNoSnapshotPlan(HC_KMDF_ROUTE_REPAIR, HC_KMDF_WRITE_ONLINE) == HC_KMDF_WRITE_ONLINE);
    assert(HcKmdfNoSnapshotPlan(HC_KMDF_ROUTE_REPAIR, HC_KMDF_WRITE_OFFLINE) == HC_KMDF_WRITE_OFFLINE);
    assert(HcKmdfNoSnapshotPlan(HC_KMDF_ROUTE_REPAIR, HC_KMDF_WRITE_REFUSED) == HC_KMDF_WRITE_REFUSED);
    assert(HcKmdfNoSnapshotPlan(HC_KMDF_ROUTE_REFUSE, HC_KMDF_WRITE_ONLINE) == HC_KMDF_WRITE_REFUSED);
    /* A repair needs a broken selection; a missing snapshot alone is not. */
    assert(HcKmdfSelectionBroken(HC_KMDF_PENDING_MALFORMED, 0, 0));
    assert(HcKmdfSelectionBroken(HC_KMDF_PENDING_OWN, 0, 1));
    assert(HcKmdfSelectionBroken(HC_KMDF_PENDING_NONE, 1, 1));
    assert(!HcKmdfSelectionBroken(HC_KMDF_PENDING_OWN, 0, 0));
    assert(!HcKmdfSelectionBroken(HC_KMDF_PENDING_NONE, 1, 0));
    assert(!HcKmdfSelectionBroken(HC_KMDF_PENDING_NONE, 0, 1));
    assert(!HcKmdfSelectionBroken(HC_KMDF_PENDING_MICROSOFT, 1, 1));
    assert(!HcKmdfSelectionBroken(HC_KMDF_PENDING_NONE, 0, 0));
    /* The effective selection: a valid PendingRoute, else Route. A stale
     * Route of own under a valid PendingRoute of microsoft is healthy and
     * its build is not asked about; an unreadable PendingRoute refuses. */
    assert(HcKmdfEffectiveOwn(HC_KMDF_PENDING_OWN, 0) && HcKmdfEffectiveOwn(HC_KMDF_PENDING_NONE, 1));
    assert(!HcKmdfEffectiveOwn(HC_KMDF_PENDING_MICROSOFT, 1) && !HcKmdfEffectiveOwn(HC_KMDF_PENDING_NONE, 0));
    assert(!HcKmdfEffectiveOwn(HC_KMDF_PENDING_MALFORMED, 1));
    missingAnswer = 1;
    assert(repairMode(HC_KMDF_PENDING_MICROSOFT, 1) == HC_KMDF_ROUTE_NORMAL && !missingCalls);
    assert(repairMode(HC_KMDF_PENDING_NONE, 0) == HC_KMDF_ROUTE_NORMAL && !missingCalls);
    assert(repairMode(HC_KMDF_PENDING_MALFORMED, 0) == HC_KMDF_ROUTE_REPAIR);
    assert(repairMode(HC_KMDF_PENDING_OWN, 0) == HC_KMDF_ROUTE_REPAIR && missingCalls == 1);
    assert(repairMode(HC_KMDF_PENDING_NONE, 1) == HC_KMDF_ROUTE_REPAIR && missingCalls == 1);
    assert(repairMode(-1, 1) == HC_KMDF_ROUTE_REFUSE);
    missingAnswer = 0;
    assert(repairMode(HC_KMDF_PENDING_OWN, 1) == HC_KMDF_ROUTE_NORMAL && missingCalls == 1);
    assert(repairMode(HC_KMDF_PENDING_NONE, 1) == HC_KMDF_ROUTE_NORMAL && missingCalls == 1);
    /* Only the host's refusal refuses: State own is no refusal. */
    assert(!HcKmdfProcessorLimit(nt31, "own") && !HcKmdfProcessorLimit(nt350, "own"));
}

int main(void)
{
    static const unsigned char wideOwn[] = {'O', 0, 'w', 0, 'N', 0, 0, 0};
    static const unsigned char wideBad[] = {'o', 1, 'w', 0, 'n', 0, 0, 0};
    char path[16] = "C:\\x\\a";
    FIXTURE own = {0, 0, 0, 0, WK_WDF_OWN, 0, 0, NULL, 0, 0, 0, 0, 0, 0, 0, 0};
    FIXTURE ms = {0, 0, 0, 0, WK_WDF_MICROSOFT, 0, 0, NULL, 0, 0, 0, 0, 0, 0, 0, 0};

    nt3Policy();

    assert(WkWdfRouteParse(wideOwn, 4, 2, 0) == WK_WDF_OWN);
    assert(WkWdfRouteParse(wideBad, 4, 2, 0) == WK_WDF_INVALID);
    assert(WkWdfRouteParse("own\0other", 10, 1, 0) == WK_WDF_INVALID);
    assert(WkWdfRouteParse("own", 3, 1, 0) == WK_WDF_INVALID);
    assert(WkWdfRouteParse("off", 4, 1, 1) == WK_WDF_OFF);
    assert(WkWdfRouteParse("off", 4, 1, 0) == WK_WDF_INVALID);
    assert(WkWdfBuildValid("x86-123", 8, 1));
    assert(WkWdfX86BuildSequence("X86-123", sizeof("X86-123"), 1) == 123);
    assert(WkWdfX86BuildSequence("amd64-123", sizeof("amd64-123"), 1) == 0);
    assert(WkWdfBuildSequence("AMD64-123", sizeof("AMD64-123"), 1, "amd64-") == 123);
    assert(WkWdfBuildSequence("amd64-01", sizeof("amd64-01"), 1, "amd64-") == 0);
    assert(WkWdfBuildSequence("amd64-4294967295", sizeof("amd64-4294967295"), 1, "amd64-") == 4294967295UL);
    assert(WkWdfBuildSequence("amd64-4294967296", sizeof("amd64-4294967296"), 1, "amd64-") == 0);
    assert(WkWdfBuildSequence("x86-123", sizeof("x86-123"), 1, "amd64-") == 0);
    assert(WkWdfX86BuildSequence("x86-01", sizeof("x86-01"), 1) == 0);
    assert(WkWdfX86BuildSequence("x86-4294967295", sizeof("x86-4294967295"), 1) == 4294967295UL);
    assert(WkWdfX86BuildSequence("x86-4294967296", sizeof("x86-4294967296"), 1) == 0);
    assert(WkWdfX86BuildSequence("x86-1", 5, 1) == 0);
    assert(WkWdfX86BuildSequence("x", 2, 1) == 0);
    assert(WkWdfX86BuildSequence("x86-1/2", sizeof("x86-1/2"), 1) == 0);
    assert(HcKmdfReplaceLeaf(path, sizeof(path), 5, "wdfldr.sys"));
    assert(!strcmp(path, "C:\\x\\wdfldr.sys"));
    assert(!HcKmdfReplaceLeaf(path, sizeof(path), 6, "wdfldr.sys"));
    assert(!HcKmdfReplaceLeaf(path, sizeof(path), sizeof(path), ""));
    assert(!strcmp(path, "C:\\x\\wdfldr.sys"));
    assert(WkWdfBuildValid("x86.a_B-9", 10, 1));
    assert(!WkWdfBuildValid("x86.", 5, 1));
    assert(!WkWdfBuildValid("..", 3, 1));
    assert(!WkWdfBuildValid("a\\b", 4, 1));
    assert(!WkWdfBuildValid("a/b", 4, 1));
    assert(!WkWdfBuildValid("012345678901234567890123456789012", 34, 1));

    expect(own, 4, "OWN", 0, "KMDF route set to own for the next Windows start.", 3, 1, "own");
    expect(ms, 4, "microsoft", 0, "KMDF route set to microsoft for the next Windows start.",
           3, 1, "microsoft");
    expect(own, 5, "own", 2, "Usage: HOSTCTL kmdf route own|microsoft", 0, 0, "unchanged");
    expect(own, 3, NULL, 2, "Usage: HOSTCTL kmdf route own|microsoft", 0, 0, "unchanged");
    expect(own, 4, "off", 2, "Usage: HOSTCTL kmdf route own|microsoft", 0, 0, "unchanged");
    /* Record 0086: Microsoft's route below the host's WDM 6.00 on NT 4.0
     * and earlier is refused before anything is written. */
    ms.LevelMissing = 1;
    expect(ms, 4, "microsoft", 1, HC_KMDF_ROUTE_LEVEL, 2, 0, "unchanged");
    ms.NoLevel = 1;
    expect(ms, 4, "microsoft", 0, "KMDF route set to microsoft for the next Windows start.",
           3, 1, "microsoft");
    ms.NoLevel = ms.LevelMissing = 0;
    own.Invalid = ms.Invalid = 1;
    own.VerifyError = ms.VerifyError = 2;
    expect(own, 4, "own", 1,
           "KMDF route unchanged. Install or repair the RDC pair in Setup's KMDF component.",
           2, 0, "unchanged");
    expect(ms, 4, "microsoft", 1,
           "KMDF route unchanged. Install Microsoft's framework files using Setup's KMDF component.",
           2, 0, "unchanged");
    own.Invalid = 0;
    own.VerifyError = 5;
    expect(own, 4, "own", 1, "KMDF route unchanged. Cannot set the pending route (error 5).",
           2, 0, "unchanged");
    own.CaptureError = 13;
    expect(own, 4, "own", 1, "KMDF route unchanged. Cannot set the pending route (error 13).",
           1, 0, "unchanged");
    own.CaptureError = own.VerifyError = 0;
    own.WriteError = 19;
    expect(own, 4, "own", 1, "KMDF route unchanged. Cannot set the pending route (error 19).",
           3, 1, "unchanged");
    own.WriteError = 0;
    ms.Invalid = ms.VerifyError = 0;

    /* The processor limit refuses the own route before anything is read
     * or written; Microsoft's route does not ask it. */
    own.Processors = ms.Processors = 1;
    expect(own, 4, "own", 1, HC_KMDF_ROUTE_PROCESSORS, 1, 0, "unchanged");
    expect(ms, 4, "microsoft", 0, "KMDF route set to microsoft for the next Windows start.",
           3, 1, "microsoft");
    own.Processors = ms.Processors = 0;
    /* Without a snapshot and no time to write: nothing is checked or written. */
    own.Mode = ms.Mode = 1;
    expect(own, 4, "own", 1, "Restart Windows with WDMHOST registered, then retry.", 1, 0, "unchanged");
    expect(ms, 4, "microsoft", 1, "Restart Windows with WDMHOST registered, then retry.",
           1, 0, "unchanged");
    /* A repair: the own route keeps Verify's build checks; Microsoft's
     * needs neither its pair nor the WDM level and says what it cleared. */
    own.Mode = ms.Mode = 2;
    ms.Invalid = 1;
    ms.LevelMissing = 1;
    expect(ms, 4, "microsoft", 0, HC_KMDF_ROUTE_CLEARED, 2, 1, "microsoft");
    ms.Invalid = ms.LevelMissing = 0;
    own.Invalid = 1;
    own.VerifyError = 2;
    expect(own, 4, "own", 1, HC_KMDF_ROUTE_OWN, 2, 0, "unchanged");
    own.Invalid = own.VerifyError = 0;
    expect(own, 4, "own", 0, "KMDF route set to own for the next Windows start.", 3, 1, "own");
    /* A healthy selection keeps every normal check. */
    ms.Mode = 0;
    ms.LevelMissing = 1;
    expect(ms, 4, "microsoft", 1, HC_KMDF_ROUTE_LEVEL, 2, 0, "unchanged");
    ms.LevelMissing = 0;
    /* Microsoft's pair is checked for a healthy switch, offline included. */
    ms.Invalid = 1;
    expect(ms, 4, "microsoft", 1, HC_KMDF_ROUTE_MICROSOFT, 2, 0, "unchanged");
    ms.Invalid = 0;
    /* The offline write that found WDMHOST not stopped writes nothing. */
    own.Mode = 0;
    own.WriteError = HC_KMDF_ROUTE_NOT_OFFLINE;
    expect(own, 4, "own", 1, "Restart Windows with WDMHOST registered, then retry.", 3, 1, "unchanged");
    own.WriteError = 0;
    /* The systems with no limit or repair rule keep the earlier order. */
    own.NoNt3 = 1;
    expect(own, 4, "own", 0, "KMDF route set to own for the next Windows start.", 3, 1, "own");
    puts("HOSTCTL KMDF route on NT 3.x: version gate, processor limit and repair passed");
    puts("HOSTCTL KMDF route tests passed");
    return 0;
}
