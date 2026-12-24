/* The NT 3.1 to 3.51 own KMDF route in WDMHOST.SYS, with controllable
 * kernel primitives: the host's decision (Host\State), the unconfigured
 * marker of a start without the route key, the own route's processor
 * eligibility, the library's lookup of KeSetTargetProcessorDpc and what NT
 * 3.1 needs for the loader's mutex (record 0101, amendment "the own route on NT 3.1 to
 * 3.51"). kmdf_nt3_host_test.py extracts the host's bodies into
 * kmdf_nt3_host_under_test.h and copies host/h600pure.h into
 * h600pure_under_test.h, so either can be altered.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "h600pure_under_test.h"

typedef unsigned char BOOLEAN, UCHAR;
typedef signed char CCHAR, KPROCESSOR_MODE;
typedef unsigned short USHORT, WCHAR;
typedef unsigned long ULONG, ULONG_PTR, KAFFINITY, ACCESS_MASK, *PULONG;
typedef long LONG, NTSTATUS;
typedef void VOID, *PVOID, *HANDLE, **PHANDLE;
typedef const WCHAR *PCWSTR;
typedef struct { USHORT Length, MaximumLength; const WCHAR *Buffer; } UNICODE_STRING, *PUNICODE_STRING;
typedef struct { long long QuadPart; } LARGE_INTEGER, *PLARGE_INTEGER;
typedef struct _KDPC { int Queued; } KDPC, *PKDPC;
typedef VOID (*SETTARGET)(PKDPC, CCHAR);

#define NTAPI
#define TRUE 1
#define FALSE 0
#define NT_SUCCESS(s) ((NTSTATUS)(s) >= 0)
#define STATUS_SUCCESS 0L
#define STATUS_TIMEOUT 0x102L
#define STATUS_NOT_IMPLEMENTED ((NTSTATUS)0xC0000002L)
#define STATUS_ACCESS_DENIED ((NTSTATUS)0xC0000022L)
#define STATUS_OBJECT_NAME_NOT_FOUND ((NTSTATUS)0xC0000034L)
#define STATUS_OBJECT_PATH_NOT_FOUND ((NTSTATUS)0xC000003AL)
#define STATUS_IO_TIMEOUT ((NTSTATUS)0xC00000B5L)
#define STATUS_NOT_SUPPORTED ((NTSTATUS)0xC00000BBL)
#define STATUS_INVALID_IMAGE_HASH ((NTSTATUS)0xC0000428L)
#define KEY_READ 0x20019UL
#define REG_SZ 1UL
#define REG_OPTION_VOLATILE 1UL
#define WK_WDFLDR_ROOT L"\\Registry\\Machine\\Test\\WkWdfLdr"

typedef struct { int Route; WCHAR Build[40]; } WK_WDF_BOOT;

static int failures;
static const char *current;
#define CHECK(c) do { if (!(c)) { printf("%s: line %d: %s\n", current, __LINE__, #c); ++failures; } } while (0)

static int wideEqual(const WCHAR *a, const WCHAR *b)
{
    while (*a && *a == *b) ++a, ++b;
    return *a == *b;
}

static int wideIs(const WCHAR *a, const char *b)
{
    while (*a && *a == (WCHAR)(unsigned char)*b) ++a, ++b;
    return *a == (WCHAR)(unsigned char)*b;
}

static char logText[2048];
static int logLines;
static void WhLog(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vsprintf(logText, format, args);
    va_end(args);
    ++logLines;
}

static void RtlInitUnicodeString(PUNICODE_STRING string, PCWSTR text)
{
    USHORT n = 0;
    while (text[n]) ++n;
    string->Buffer = text;
    string->Length = (USHORT)(n * sizeof(WCHAR));
    string->MaximumLength = (USHORT)(string->Length + sizeof(WCHAR));
}

/* ------------------------------------------------------------ registry */

static unsigned WhNtVersion;
static int WhKmdfBootRoute = WK_WDF_MICROSOFT;
static int rootPresent, published;
static NTSTATUS publishStatus, readStatus, ownStatus, createStatus, setStatus;
static int bootRouteValue;
static WCHAR state[32];
static int stateWrites, hostCreates, stateDeletes;
static NTSTATUS deleteStatus;
static HANDLE rootKey = (HANDLE)0x10, hostKey = (HANDLE)0x30, markerKey = (HANDLE)0x50;
/* The unconfigured marker's key and value, and any create of the route key. */
static WCHAR markerState[32];
static int markerCreates, markerWrites, routeCreates;
static NTSTATUS markerCreateStatus, markerSetStatus;

static NTSTATUS WkWdfOpenKey(HANDLE parent, PCWSTR name, ACCESS_MASK access, PHANDLE key)
{
    (void)parent; (void)access;
    if (wideEqual(name, WK_WDFLDR_ROOT) && rootPresent) {
        *key = rootKey;
        return STATUS_SUCCESS;
    }
    return STATUS_OBJECT_NAME_NOT_FOUND;
}

static NTSTATUS WkWdfCreateKey(HANDLE parent, PCWSTR name, ULONG options, PHANDLE key, PULONG disposition)
{
    *disposition = 1;
    *key = NULL;
    if (!parent && wideEqual(name, WK_WDFLDR_ROOT)) {
        ++routeCreates;
        return STATUS_ACCESS_DENIED;
    }
    if (!parent && wideEqual(name, WH_KMDF_MARKER_ROOT)) {
        ++markerCreates;
        if (options != REG_OPTION_VOLATILE) return STATUS_ACCESS_DENIED;
        if (!NT_SUCCESS(markerCreateStatus)) return markerCreateStatus;
        *key = markerKey;
        return STATUS_SUCCESS;
    }
    ++hostCreates;
    if (parent || !wideEqual(name, WK_WDFLDR_ROOT L"\\Host") || options != REG_OPTION_VOLATILE)
        return STATUS_ACCESS_DENIED;
    if (!NT_SUCCESS(createStatus)) return createStatus;
    *key = hostKey;
    return STATUS_SUCCESS;
}

static NTSTATUS WkWdfPublishBoot(PCWSTR *step)
{
    (void)step;
    ++published;
    return publishStatus;
}

static NTSTATUS WkWdfReadBoot(WK_WDF_BOOT *boot)
{
    if (NT_SUCCESS(readStatus)) boot->Route = bootRouteValue;
    return readStatus;
}

static NTSTATUS captureOwn(const WK_WDF_BOOT *boot)
{
    (void)boot;
    return ownStatus;
}

static NTSTATUS ZwSetValueKey(HANDLE key, PUNICODE_STRING name, ULONG index, ULONG type,
                              const VOID *data, ULONG bytes)
{
    (void)index;
    if (key == markerKey) {
        if (!wideEqual(name->Buffer, L"State") || type != REG_SZ || bytes > sizeof(markerState) ||
            bytes % sizeof(WCHAR) || !bytes)
            return STATUS_ACCESS_DENIED;
        if (!NT_SUCCESS(markerSetStatus)) return markerSetStatus;
        memcpy(markerState, data, bytes);
        /* Written whole: the terminator is part of the one write. */
        CHECK(markerState[bytes / sizeof(WCHAR) - 1] == 0);
        ++markerWrites;
        return STATUS_SUCCESS;
    }
    if (key != hostKey || !wideEqual(name->Buffer, L"State") || type != REG_SZ ||
        bytes > sizeof(state) || bytes % sizeof(WCHAR) || !bytes)
        return STATUS_ACCESS_DENIED;
    if (!NT_SUCCESS(setStatus)) return setStatus;
    memcpy(state, data, bytes);
    /* Written whole: the terminator is part of the one write. */
    CHECK(state[bytes / sizeof(WCHAR) - 1] == 0);
    ++stateWrites;
    return STATUS_SUCCESS;
}

static NTSTATUS ZwDeleteValueKey(HANDLE key, PUNICODE_STRING name)
{
    if (key != hostKey || !wideEqual(name->Buffer, L"State")) return STATUS_ACCESS_DENIED;
    ++stateDeletes;
    if (!NT_SUCCESS(deleteStatus)) return deleteStatus;
    memset(state, 0, sizeof(state));
    return STATUS_SUCCESS;
}

static NTSTATUS ZwClose(HANDLE key)
{
    (void)key;
    return STATUS_SUCCESS;
}

/* ---------------------------------------------------------- processors */

static unsigned long activeMask;
static int regionReady;
/* The per-processor flush of a multiprocessor NT 3.1 or 3.50 (hwdm600.c). */
static BOOLEAN smpVerified;
static int smpStateValue;
static int WhSmpFlushState(ULONG *processor)
{
    if (processor) *processor = 1;
    return smpStateValue;
}
static KDPC nativeTargetMark, hostTargetMark;
static VOID nativeTarget(PKDPC dpc, CCHAR cpu) { (void)dpc; (void)cpu; }
static SETTARGET targetDpc;
static unsigned long WhActiveProcessorMask(BOOLEAN *verified)
{
    if (verified) *verified = activeMask != 0;
    return activeMask;
}
static BOOLEAN WhKmdfOwnLoaderRegionReady(void) { return (BOOLEAN)regionReady; }
static PVOID WhKmdfImportFallback(const char *module, const char *name, BOOLEAN verified)
{
    CHECK(!strcmp(module, "ntoskrnl.exe") && !strcmp(name, "KeSetTargetProcessorDpc") && verified);
    return &hostTargetMark;
}

/* ---------------------------------------------------------- the loader */

static PVOID mutexRoutine, regionLeave;
static int regionApproximate;
static VOID mockRoutine(VOID) { }

static BOOLEAN WhNt3RegionIsApproximate(void) { return (BOOLEAN)regionApproximate; }

static PVOID WhMutexRoutine(const char *name)
{
    CHECK(!strcmp(name, "KeInitializeMutex"));
    return mutexRoutine;
}

static PVOID WhSystemRoutine(const char *name)
{
    if (!strcmp(name, "KeLeaveCriticalRegion")) return regionLeave;
    if (!strcmp(name, "KeSetTargetProcessorDpc")) return targetDpc ? &nativeTargetMark : NULL;
    return NULL;
}

#include "kmdf_nt3_host_under_test.h"

/* --------------------------------------------------------------- cases */

static void routeReset(unsigned version)
{
    WhNtVersion = version;
    WhKmdfBootRoute = WK_WDF_MICROSOFT;
    captureRan = statePublished = FALSE;
    routeStatus = laterRefusal = STATUS_SUCCESS;
    rootPresent = 1;
    published = 0;
    publishStatus = readStatus = ownStatus = createStatus = setStatus = STATUS_SUCCESS;
    bootRouteValue = WK_WDF_OWN;
    memset(state, 0, sizeof(state));
    stateWrites = hostCreates = stateDeletes = 0;
    deleteStatus = STATUS_SUCCESS;
    memset(markerState, 0, sizeof(markerState));
    markerCreates = markerWrites = routeCreates = 0;
    markerCreateStatus = markerSetStatus = STATUS_SUCCESS;
    activeMask = 1;
    smpVerified = FALSE;
    smpStateValue = WH600_SMP_UNWANTED;
    targetDpc = version >= 0x0351 ? nativeTarget : NULL;
    regionReady = 1;
    logLines = 0;
}

/* The capture, then the publication at the end of the host's start. */
static void start(void)
{
    WhKmdfRouteStart();
    /* Nothing is written until the capabilities are known. */
    CHECK(stateWrites == 0 && hostCreates == 0);
    WhKmdfRoutePublish();
}

/* Each successful capture writes the host's decision, once. */
static void decisionWritten(void)
{
    static const unsigned versions[] = { 0x0310, 0x0350, 0x0351, 0x0400 };
    unsigned i;
    for (i = 0; i < sizeof(versions) / sizeof(versions[0]); ++i) {
        routeReset(versions[i]);
        start();
        CHECK(WhKmdfBootRoute == WK_WDF_OWN && stateWrites == 1 && wideIs(state, "own"));
        routeReset(versions[i]);
        bootRouteValue = WK_WDF_MICROSOFT;
        start();
        CHECK(WhKmdfBootRoute == WK_WDF_MICROSOFT && wideIs(state, "microsoft"));
        routeReset(versions[i]);
        bootRouteValue = WK_WDF_OFF;
        start();
        /* NT 3.x keeps Microsoft's path for anything but the own route. */
        CHECK(versions[i] < 0x0400 ? wideIs(state, "microsoft") : wideIs(state, "off"));
        /* A failed write is logged and keeps the decision. */
        routeReset(versions[i]);
        setStatus = STATUS_ACCESS_DENIED;
        start();
        CHECK(WhKmdfBootRoute == WK_WDF_OWN && !stateWrites && logLines == 1 &&
              strstr(logText, "not published") != NULL);
        routeReset(versions[i]);
        createStatus = STATUS_ACCESS_DENIED;
        start();
        CHECK(WhKmdfBootRoute == WK_WDF_OWN && !stateWrites && logLines == 1);
    }
    routeReset(0x0500);
    start();
    CHECK(!published && !hostCreates);
}

/* A refused capture says refused with its status; nothing selects
 * Microsoft's pair after it. The key is the host's own, so a failed
 * publisher still leaves a decision. */
static void decisionRefused(void)
{
    static const unsigned versions[] = { 0x0310, 0x0350, 0x0351, 0x0400 };
    unsigned i;
    for (i = 0; i < sizeof(versions) / sizeof(versions[0]); ++i) {
        routeReset(versions[i]);
        ownStatus = STATUS_INVALID_IMAGE_HASH;
        start();
        CHECK(WhKmdfBootRoute == WK_WDF_INVALID && wideIs(state, "refused 0xc0000428"));
        routeReset(versions[i]);
        publishStatus = STATUS_ACCESS_DENIED;
        start();
        CHECK(WhKmdfBootRoute == WK_WDF_INVALID && wideIs(state, "refused 0xc0000022"));
        routeReset(versions[i]);
        readStatus = STATUS_IO_TIMEOUT;
        start();
        CHECK(WhKmdfBootRoute == WK_WDF_INVALID && wideIs(state, "refused 0xc00000b5"));
    }
}

/* NT 3.x with no route control key: capture skipped, no Host\State;
 * the host's own volatile marker key says "unconfigured", written whole in
 * one call, and the route key is never created. */
static void decisionSkipped(void)
{
    static const unsigned versions[] = { 0x0310, 0x0350, 0x0351 };
    unsigned i;
    for (i = 0; i < sizeof(versions) / sizeof(versions[0]); ++i) {
        routeReset(versions[i]);
        rootPresent = 0;
        start();
        CHECK(!published && !hostCreates && !stateWrites && WhKmdfBootRoute == WK_WDF_MICROSOFT);
        CHECK(markerCreates == 1 && markerWrites == 1 && wideIs(markerState, "unconfigured"));
        CHECK(!routeCreates && logLines == 0);
        WhKmdfRouteRefused(STATUS_INVALID_IMAGE_HASH);
        CHECK(!stateWrites && markerWrites == 1);
    }
}

/* A marker that cannot be written is logged and changes nothing else. */
static void unconfiguredLog(void)
{
    routeReset(0x0310);
    rootPresent = 0;
    markerSetStatus = STATUS_ACCESS_DENIED;
    start();
    CHECK(!markerWrites && logLines == 1 && strstr(logText, "unconfigured marker not written") != NULL);
    CHECK(!published && !stateWrites && !routeCreates && WhKmdfBootRoute == WK_WDF_MICROSOFT);
    routeReset(0x0350);
    rootPresent = 0;
    markerCreateStatus = STATUS_ACCESS_DENIED;
    start();
    CHECK(!markerWrites && logLines == 1 && strstr(logText, "unconfigured marker not written") != NULL);
}

/* With the route key present, or on NT 4.0, no marker is written. */
static void unconfiguredRoute(void)
{
    static const unsigned versions[] = { 0x0310, 0x0350, 0x0351, 0x0400 };
    unsigned i;
    for (i = 0; i < sizeof(versions) / sizeof(versions[0]); ++i) {
        routeReset(versions[i]);
        start();
        CHECK(!markerCreates && !markerWrites && wideIs(state, "own"));
        routeReset(versions[i]);
        bootRouteValue = WK_WDF_MICROSOFT;
        start();
        CHECK(!markerCreates && !markerWrites);
    }
    routeReset(0x0400);
    rootPresent = 0;
    start();
    CHECK(!markerCreates && !markerWrites);
}

/* NT 3.1 and 3.50: one processor of a read mask, or more with the
 * verified per-processor flush; NT 3.51: any count of a read mask; never
 * an unknown mask. The refusal names both routines and its cause. */
static void eligibility(void)
{
    static const unsigned versions[] = { 0x0310, 0x0350, 0x0351 };
    static const unsigned long masks[] = { 1, 3, 0 };
    unsigned i, j, v;
    for (i = 0; i < sizeof(versions) / sizeof(versions[0]); ++i)
        for (j = 0; j < sizeof(masks) / sizeof(masks[0]); ++j)
            for (v = 0; v < 2; ++v) {
                int eligible = masks[j] && (masks[j] == 1 || versions[i] == 0x0351 || v);
                routeReset(versions[i]);
                activeMask = masks[j];
                smpVerified = (BOOLEAN)v;
                smpStateValue = v ? WH600_SMP_VERIFIED : WH600_SMP_DUPLICATE;
                start();
                if (eligible) {
                    CHECK(WhKmdfBootRoute == WK_WDF_OWN && wideIs(state, "own"));
                } else {
                    CHECK(WhKmdfBootRoute == WK_WDF_INVALID && wideIs(state, "refused processors"));
                    CHECK(strstr(logText, "KeSetTargetProcessorDpc") && strstr(logText, "KeFlushQueuedDpcs"));
                    CHECK(strstr(logText, masks[j] ? "duplicate processor" : "mask is not readable") != NULL);
                }
            }
    /* Microsoft's route is not judged by the own route's limit. */
    routeReset(0x0350);
    activeMask = 3;
    bootRouteValue = WK_WDF_MICROSOFT;
    start();
    CHECK(WhKmdfBootRoute == WK_WDF_MICROSOFT && wideIs(state, "microsoft"));
    /* NT 4.0 keeps its route on any mask. */
    routeReset(0x0400);
    activeMask = 0;
    start();
    CHECK(wideIs(state, "own"));
}

/* NT 3.1 without the verified region: refused before any image binds. */
static void regionDecision(void)
{
    routeReset(0x0310);
    regionReady = 0;
    start();
    CHECK(WhKmdfBootRoute == WK_WDF_INVALID && wideIs(state, "refused region"));
    routeReset(0x0350);
    regionReady = 0;
    start();
    CHECK(WhKmdfBootRoute == WK_WDF_OWN && wideIs(state, "own"));
}

/* A later loader or library failure rewrites the decision as failed; one
 * before the publication is what it publishes. A refusal stays refused. */
static void laterFailure(void)
{
    routeReset(0x0351);
    start();
    CHECK(wideIs(state, "own"));
    WhKmdfRouteRefused(STATUS_INVALID_IMAGE_HASH);
    CHECK(stateWrites == 2 && wideIs(state, "failed 0xc0000428") && !stateDeletes);
    WhKmdfRouteRefused(STATUS_SUCCESS);
    CHECK(stateWrites == 2);
    routeReset(0x0310);
    WhKmdfRouteStart();
    WhKmdfRouteRefused(STATUS_NOT_SUPPORTED);
    CHECK(stateWrites == 0);
    WhKmdfRoutePublish();
    CHECK(stateWrites == 1 && wideIs(state, "failed 0xc00000bb"));
    routeReset(0x0350);
    activeMask = 3;
    start();
    CHECK(wideIs(state, "refused processors"));
    routeReset(0x0350);
    activeMask = 3;
    smpVerified = TRUE;
    start();
    CHECK(wideIs(state, "own"));
}

/* A failed rewrite removes the earlier "own", and a failed removal is
 * logged; a failed first write deletes nothing. */
static void rewriteDelete(void)
{
    routeReset(0x0351);
    start();
    CHECK(wideIs(state, "own"));
    setStatus = STATUS_ACCESS_DENIED;
    logLines = 0;
    WhKmdfRouteRefused(STATUS_INVALID_IMAGE_HASH);
    CHECK(stateDeletes == 1 && !state[0] && logLines == 1);
    routeReset(0x0351);
    setStatus = STATUS_ACCESS_DENIED;
    start();
    CHECK(!stateDeletes && logLines == 1);
}

static void rewriteDeleteLog(void)
{
    routeReset(0x0351);
    start();
    setStatus = STATUS_ACCESS_DENIED;
    deleteStatus = STATUS_ACCESS_DENIED;
    logLines = 0;
    WhKmdfRouteRefused(STATUS_INVALID_IMAGE_HASH);
    CHECK(stateDeletes == 1 && logLines == 2 && strstr(logText, "not removed") != NULL);
}

/* The library's lookup: the kernel's export first, the host's no-op only
 * on one processor of a read mask, else none: on a multiprocessor NT 3.1
 * or 3.50 none with the per-processor flush verified too. */
static void targetLookup(void)
{
    static const unsigned long masks[] = { 1, 2, 3, 0, 0x80000000UL, 0xffffffffUL };
    unsigned i, v;
    for (v = 0; v < 2; ++v)
        for (i = 0; i < sizeof(masks) / sizeof(masks[0]); ++i) {
            int single = masks[i] && !(masks[i] & (masks[i] - 1));
            activeMask = masks[i];
            smpVerified = (BOOLEAN)v;
            targetDpc = nativeTarget;
            CHECK(kmdfTargetDpcRoutine() == &nativeTargetMark);
            targetDpc = NULL;
            CHECK(kmdfTargetDpcRoutine() == (single ? (PVOID)&hostTargetMark : NULL));
        }
    smpVerified = FALSE;
}

/* No own loader on NT 3.1 without the host's mutex, a verified region and
 * the kernel's leave. */
static void regionRefusal(void)
{
    WhNtVersion = 0x0310;
    mutexRoutine = regionLeave = (PVOID)mockRoutine;
    regionApproximate = 0;
    CHECK(kmdfLoaderRegion());
    regionApproximate = 1;
    CHECK(!kmdfLoaderRegion());
    regionApproximate = 0;
    mutexRoutine = NULL;
    CHECK(!kmdfLoaderRegion());
    mutexRoutine = (PVOID)mockRoutine;
    regionLeave = NULL;
    CHECK(!kmdfLoaderRegion());
}

static const struct { const char *Name; void (*Run)(void); } cases[] = {
    { "decision-unwritten", decisionWritten },
    { "decision-status", decisionRefused },
    { "decision-skip", decisionSkipped },
    { "unconfigured-log", unconfiguredLog },
    { "unconfigured-route", unconfiguredRoute },
    { "decision-order", decisionWritten },
    { "eligibility", eligibility },
    { "region-decision", regionDecision },
    { "later-failure", laterFailure },
    { "target-lookup", targetLookup },
    { "rewrite-delete", rewriteDelete },
    { "rewrite-delete-log", rewriteDeleteLog },
    { "region-refusal", regionRefusal },
};

int main(int argc, char **argv)
{
    unsigned i;
    /* An altered copy may drop the only use of a primitive. */
    (void)WhNt3RegionIsApproximate;
    (void)WhMutexRoutine;
    (void)WhKmdfOwnLoaderRegionReady;
    (void)ZwDeleteValueKey;
    (void)publishUnconfigured;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        if (argc > 1 && strcmp(argv[1], cases[i].Name)) continue;
        current = cases[i].Name;
        cases[i].Run();
    }
    if (failures) return 1;
    if (argc == 1) printf("kmdf_nt3_host_test: %u cases passed\n", (unsigned)(sizeof(cases) / sizeof(cases[0])));
    return 0;
}
