/* WKW120's NTKERN wrapper policy over fake VMM services (record 0090).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include <stdio.h>
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>

#ifndef WK_SEH_SOURCE
#define WK_SEH_SOURCE "wkw120vxd_seh.c"
#endif
#include WK_SEH_SOURCE

#define CHECK(e) do { if (!(e)) { fprintf(stderr, "%s\n", #e); exit(1); } } while (0)

static WK_CONTROL volatile controlSlot;
static unsigned thread, masks, lookups, driverHooks, enumHooks, lines;
static int missing, changed, failDriverHook;
static char logText[512];
static unsigned liveFlags, expectedIf, enabled, chainCalls, resolves, publications;
static int faultDispatch, failResolve, failPublish, transfer;
static WK_SEH_HANDLER published;
static WK_SEH_CONTEXT fault;
static unsigned exceptionRecord[2], frame, dispatcher;
static jmp_buf exceptBlock;

static void original(void) {}
static void replacement(void) {}
void WK_CDECL WkW120SehControl(void) {}
WK_CONTROL volatile *WK_CDECL WkW120SehControlSlot(void)
{
    ++lookups;
    return missing ? NULL : &controlSlot;
}
unsigned WK_CDECL WkW120SehThread(void) { return thread; }
unsigned WK_CDECL WkW120SehMask(void)
{
    if (faultDispatch) {
        unsigned flags = liveFlags;
        liveFlags &= ~0x200U;
        return flags;
    }
    CHECK(!masks++);
    if (changed) controlSlot = replacement;
    return 0x202;
}
void WK_CDECL WkW120SehRestore(unsigned flags)
{
    CHECK(masks-- == 1 && flags == 0x202);
}
int WK_CDECL WkW120SehHookDriver(void)
{
    CHECK(controlSlot == WkW120SehControl);
    ++driverHooks;
    return !failDriverHook;
}
int WK_CDECL WkW120SehHookEnumerator(void)
{
    CHECK(controlSlot == WkW120SehControl);
    ++enumHooks;
    return 1;
}
void WK_CDECL WkW120Debug(const char *text)
{
    CHECK(!masks && strlen(logText) + strlen(text) < sizeof(logText));
    ++lines;
    strcat(logText, text);
}

unsigned WK_CDECL WkW120SehEnable(void)
{
    unsigned flags = liveFlags;
    ++enabled;
    liveFlags |= 0x200U;
    return flags;
}

static int nativeHandler(void *record, void *registration, const WK_SEH_CONTEXT *context,
                         void *dispatch)
{
    CHECK(record == exceptionRecord && registration == &frame &&
          context == &fault && dispatch == &dispatcher);
    CHECK((liveFlags & 0x200U) == expectedIf);
    ++chainCalls;
    if (transfer) longjmp(exceptBlock, 1);
    return 1;
}

void *WK_CDECL WkW120SehNativeHandler(void)
{
    ++resolves;
    return failResolve ? NULL : (void *)nativeHandler;
}

long WK_CDECL WkW120PeldrAddExportTable(unsigned long *table, const char *module,
    unsigned long functions, unsigned long names, unsigned long ordinalBase,
    const char **nameList, const unsigned short *ordinals, void **addresses, unsigned long list)
{
    CHECK(table && !strcmp(module, "ntoskrnl.exe") && functions == 1 && names == 1 &&
          ordinalBase == 0x1000 && !strcmp(nameList[0], "_except_handler3") &&
          ordinals[0] == 0 && !list);
    CHECK(wkSehNative == nativeHandler);
    ++publications;
    if (failPublish) return -1;
    published = (WK_SEH_HANDLER)addresses[0];
    return 0;
}

#define HANDLER(n) static unsigned WK_CDECL h##n(unsigned a, unsigned b, \
    unsigned c, unsigned d, unsigned e) { return a+b+c+d+e+n; }
HANDLER(0) HANDLER(1) HANDLER(2) HANDLER(3) HANDLER(4) HANDLER(5)
HANDLER(6) HANDLER(7) HANDLER(8) HANDLER(9) HANDLER(10) HANDLER(11)
HANDLER(12) HANDLER(13) HANDLER(14) HANDLER(15) HANDLER(16) HANDLER(17)

WK_CM_HANDLER const WkW120SehThunks[WK_SEH_SLOTS] = { h0, h1, h2, h3, h4, h5, h6, h7 };
static WK_CM_HANDLER const targets[] = { h8, h9, h10, h11, h12, h13, h14, h15, h16, h17 };

static void reset(void)
{
    wkSehInstallAttempted = wkSehMismatchReported = wkSehFullReported = 0;
    wkSehActive = NULL;
    WkW120SehOriginal = NULL;
    memset(WkW120SehTargets, 0, sizeof(WkW120SehTargets));
    controlSlot = original;
    thread = 1;
    masks = lookups = driverHooks = enumHooks = lines = 0;
    missing = changed = failDriverHook = 0;
    logText[0] = '\0';
    wkSehHandlerAttempted = 0;
    wkSehNative = published = NULL;
    liveFlags = expectedIf = enabled = chainCalls = resolves = publications = 0;
    faultDispatch = failResolve = failPublish = transfer = 0;
    fault.ContextFlags = 0x10017;
    fault.SegCs = 0x28;
    fault.EFlags = 0x202;
    exceptionRecord[1] = 0;
}

static void installOnce(void)
{
    WkW120SehInstall();
    CHECK(controlSlot == WkW120SehControl && WkW120SehOriginal == original);
    WkW120SehInstall();
    CHECK(lookups == 1 && driverHooks == 1 && enumHooks == 1 && lines == 1);
    CHECK(strstr(logText, "control wrapper installed"));
}

static void missingDdb(void)
{
    missing = 1;
    WkW120SehInstall();
    WkW120SehInstall();
    CHECK(controlSlot == original && !WkW120SehOriginal && !driverHooks && !enumHooks);
    CHECK(lookups == 1 && lines == 1 && strstr(logText, "unavailable"));
}

static void missingControl(void)
{
    controlSlot = NULL;
    WkW120SehInstall();
    CHECK(!controlSlot && !driverHooks && !enumHooks && lines == 1);
}

static void changedSlot(void)
{
    changed = 1;
    WkW120SehInstall();
    CHECK(controlSlot == replacement && !WkW120SehOriginal);
    CHECK(!driverHooks && !enumHooks && lines == 1 && strstr(logText, "changed"));
}

static void failedHook(void)
{
    failDriverHook = 1;
    WkW120SehInstall();
    CHECK(driverHooks == 1 && enumHooks == 1 && lines == 2);
    CHECK(strstr(logText, "CONFIGMG service hook unavailable"));
}

static void unrelated(void)
{
    WK_SEH_SCOPE scope;
    CHECK(WkW120SehSelect(h8) == h8 && !WkW120SehTargets[0]);
    WkW120SehEnter(&scope, 0x78, 0x78);
    thread = 2;
    CHECK(WkW120SehSelect(h8) == h8 && !WkW120SehTargets[0]);
    thread = 1;
    WkW120SehLeave(&scope);
}

static void nested(void)
{
    WK_SEH_SCOPE outer, inner, other;
    WkW120SehEnter(&outer, 0x78, 0x78);
    WkW120SehEnter(&inner, 0x78, 0x78);
    CHECK(WkW120SehSelect(h8) == h0);
    WkW120SehLeave(&inner);
    thread = 2;
    WkW120SehEnter(&other, 0x78, 0x78);
    thread = 1;
    CHECK(WkW120SehSelect(h9) == h1);
    WkW120SehLeave(&outer);
    CHECK(WkW120SehSelect(h10) == h10);
    thread = 2;
    CHECK(WkW120SehSelect(h10) == h2);
    WkW120SehLeave(&other);
    CHECK(!wkSehActive);
}

static void stableThunk(void)
{
    WK_SEH_SCOPE scope;
    WkW120SehEnter(&scope, 0x78, 0x78);
    CHECK(WkW120SehSelect(h8) == h0 && WkW120SehSelect(h8) == h0);
    CHECK(WkW120SehSelect(h0) == h0 && !WkW120SehTargets[1]);
    WkW120SehLeave(&scope);
    CHECK(WkW120SehSelect(h8) == h0);
}

static void nullHandler(void)
{
    WK_SEH_SCOPE scope;
    CHECK(!WkW120SehSelect(NULL));
    WkW120SehEnter(&scope, 0x78, 0x78);
    CHECK(!WkW120SehSelect(NULL) && !WkW120SehTargets[0]);
    WkW120SehLeave(&scope);
}

static void fullTable(void)
{
    WK_SEH_SCOPE scope;
    unsigned i;
    WkW120SehEnter(&scope, 0x78, 0x78);
    for (i = 0; i < WK_SEH_SLOTS; ++i)
        CHECK(WkW120SehSelect(targets[i]) == WkW120SehThunks[i]);
    CHECK(WkW120SehSelect(h16) == h16);
    CHECK(WkW120SehSelect(h17) == h17 && lines == 1 && strstr(logText, "table full"));
    CHECK(WkW120SehSelect(h15) == h7);
    WkW120SehLeave(&scope);
}

static void logOnce(void)
{
    WK_SEH_SCOPE outer, inner;
    WkW120SehEnter(&outer, 0x78, 0x78);
    CHECK(!lines);
    WkW120SehEnter(&inner, 0x30, 0x78);
    WkW120SehLeave(&inner);
    WkW120SehEnter(&inner, 0x6666, 0xABCD);
    WkW120SehLeave(&inner);
    WkW120SehLeave(&outer);
    CHECK(lines == 1 && strstr(logText, "FS 0030h; thread selector 0078h loaded"));
}

static void publishOnce(void)
{
    WkW120SehInstallHandler();
    WkW120SehInstallHandler();
    CHECK(resolves == 1 && publications == 1 && published && !lines);
}

static void noNativeHandler(void)
{
    failResolve = 1;
    WkW120SehInstallHandler();
    WkW120SehInstallHandler();
    CHECK(resolves == 1 && !publications && !published && lines == 1);
}

static void publicationFailure(void)
{
    failPublish = 1;
    WkW120SehInstallHandler();
    WkW120SehInstallHandler();
    CHECK(resolves == 1 && publications == 1 && !published && lines == 1);
    CHECK(strstr(logText, "exception handler wrapper unavailable"));
}

static void dispatch(unsigned wanted, unsigned changes)
{
    unsigned before = liveFlags;
    faultDispatch = 1;
    expectedIf = wanted;
    WkW120SehInstallHandler();
    CHECK(published(exceptionRecord, &frame, &fault, &dispatcher) == 1);
    CHECK(chainCalls == 1 && enabled == changes && liveFlags == before);
}

static void hardwareIfSet(void) { dispatch(0x200, 1); }
static void hardwareIfClear(void) { fault.EFlags = 2; dispatch(0, 0); }
static void hardwareAlreadyEnabled(void) { liveFlags = 0x202; dispatch(0x200, 1); }
static void protectedUser(void) { fault.SegCs = 0x2b; dispatch(0, 0); }
static void v86(void) { fault.EFlags |= 0x20000; dispatch(0, 0); }
static void softwareRaise(void) { fault.ContextFlags = 0x10007; dispatch(0, 0); }
static void unwind(void) { exceptionRecord[1] = 2; dispatch(0, 0); }

static void enterExceptBlock(void)
{
    faultDispatch = transfer = 1;
    expectedIf = 0x200;
    WkW120SehInstallHandler();
    if (!setjmp(exceptBlock)) {
        published(exceptionRecord, &frame, &fault, &dispatcher);
        CHECK(0);
    }
    CHECK(chainCalls == 1 && enabled == 1 && (liveFlags & 0x200));
}

int main(void)
{
    static void (*const cases[])(void) = {
        installOnce, missingDdb, missingControl, changedSlot, failedHook,
        unrelated, nested, stableThunk, nullHandler, fullTable, logOnce,
        publishOnce, noNativeHandler, publicationFailure, hardwareIfSet, hardwareIfClear,
        hardwareAlreadyEnabled, protectedUser, v86, softwareRaise, unwind, enterExceptBlock
    };
    unsigned i;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        reset();
        cases[i]();
    }
    printf("wkw120seh_test: %u cases passed\n", i);
    return 0;
}
