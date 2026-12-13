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

static long writePending(void *context, const char *pending)
{
    FIXTURE *f = context;
    assert(f->Calls++ == 2);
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

static void expect(FIXTURE f, int argc, const char *argument, int exitCode,
                   const char *expected, int calls, int writes, const char *pending)
{
    char *argv[] = {"HOSTCTL", "kmdf", "route", (char *)argument, "Wdf01000"};
    HC_KMDF_ROUTE_OPS ops = { &f, begin, verify, writePending, levelMissing };
    char line[160];
    if (f.NoLevel) ops.LevelMissing = NULL;
    f.Pending = "unchanged";
    assert(HcKmdfRouteCommand(argc, argv, &ops, line) == exitCode);
    assert(strlen(line) < sizeof(line));
    assert(f.LevelCalls == (calls >= 2 && !f.VerifyError && !f.Invalid && !f.NoLevel));
    assert(strcmp(line, expected) == 0);
    assert(f.Calls == calls && f.Writes == writes && strcmp(f.Pending, pending) == 0);
}

int main(void)
{
    static const unsigned char wideOwn[] = {'O', 0, 'w', 0, 'N', 0, 0, 0};
    static const unsigned char wideBad[] = {'o', 1, 'w', 0, 'n', 0, 0, 0};
    char path[16] = "C:\\x\\a";
    FIXTURE own = {0, 0, 0, 0, WK_WDF_OWN, 0, 0, NULL, 0, 0, 0};
    FIXTURE ms = {0, 0, 0, 0, WK_WDF_MICROSOFT, 0, 0, NULL, 0, 0, 0};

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
    puts("HOSTCTL KMDF route tests passed");
    return 0;
}
