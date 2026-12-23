"""What the guest drivers and the broadcast program of design record 0185 say
of a run that did not go as promised: WKGPROF.SYS's judgement of CONFIGMG's
answers and of the order of the events, WKGBCAST.EXE's broadcasts coming
through WINWDM's own rules (kernel/wdmnotify.c); WKGRAISE.SYS's of the records
its filters see; WKGRDPC.SYS's of a DPC that is not run; WKGVIEW.SYS's of the
count of free pages (qa/wkgaps_test.c); and WKGBCAST.EXE's exit status
(qa/wkgaps_client.c). Each is taken from the source, with the drivers' own
number() and check(), whose lines are read whole; with altered copies.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
from pathlib import Path
import re
import shlex
import subprocess
import tempfile

SRC = Path(__file__).resolve().parents[1]
TYPES = r"""
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define VOID void
#define NTAPI
#define __cdecl
#define TRUE 1
#define FALSE 0
#define NAME "test"
#define STATUS_SUCCESS 0
#define STATUS_UNSUCCESSFUL ((NTSTATUS)0xc0000001)
typedef unsigned char UCHAR, BOOLEAN;
typedef unsigned short USHORT;
typedef unsigned long ULONG;
typedef size_t ULONG_PTR;
typedef long LONG, NTSTATUS;
typedef void *PVOID;
typedef const char *PCSTR;
typedef struct { ULONG Data1; USHORT Data2, Data3; UCHAR Data4[8]; } GUID;
#define EXPECT(c) do { if (!(c)) { printf("line %d, %s: %s\n", __LINE__, scene, #c); exit(1); } } while (0)
static const char *scene = "";
static char wrong[600], last[200];
static VOID (*afterLine)(VOID);          /* what comes between this line and the next step */
/* One call, one line of the image's, whole; the names of the failed. */
static ULONG DbgPrint(PCSTR format, ...)
{
    size_t length;
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(last, sizeof(last), format, arguments);
    va_end(arguments);
    length = strlen(last);
    EXPECT(!strncmp(last, NAME ": ", 6) && strchr(last, '\n') == last + length - 1);
    if (length > 14 && !strcmp(last + length - 8, " FAILED\n")) strcat(strncat(wrong, last + 6, length - 14), ";");
    if (afterLine) {
        VOID (*what)(VOID) = afterLine;
        afterLine = NULL;
        what();
    }
    return 0;
}
#include "print_under_test.h"
static VOID printed(VOID)
{
    scene = "a line";
    number("checks", 0);
    EXPECT(!strcmp(last, "test: checks 00000000\n"));
    number("told, number", 0xe0000001);
    EXPECT(!strcmp(last, "test: told, number e0000001\n"));
    check(1, "it");
    EXPECT(!strcmp(last, "test: it ok\n") && !wrong[0]);
    check(0, "it");
    EXPECT(!strcmp(last, "test: it FAILED\n") && !strcmp(wrong, "it;") && checks == 2 && failed == 1);
    finish();
    EXPECT(!strcmp(last, "test: failed 00000001\n"));
    checks = failed = 0;
    wrong[0] = 0;
}
"""
PROFILE = TYPES + r"""
static ULONG profileInfo(ULONG index, ULONG information, ULONG flags);
static ULONG broadcastChange(ULONG change, ULONG data, ULONG flags);
static ULONG setProfile(ULONG a, ULONG b, ULONG c);
static ULONG callAtAppyTime(ULONG routine, ULONG reference, ULONG flags);
static VOID pause(ULONG ms);
/* The port: a line of its own is written with interrupts off throughout. */
static int masked, open_;
static ULONG WkCcSaveDisable(VOID) { EXPECT(!masked); masked = 1; return 7; }
static VOID WkCcRestore(ULONG flags) { EXPECT(masked && flags == 7 && !open_); masked = 0; }
static VOID WkCcOutByte(unsigned at, UCHAR c) { EXPECT(masked && at == 0xe9); open_ = c != '\n'; }
#include "profile_under_test.h"
static struct { ULONG Info, Query, Fail, Set, Appy; const char *First, *Second, *Bridge; int Late; } r;
static ULONG profileInfo(ULONG index, ULONG information, ULONG flags) { (void)information; EXPECT(index == ~0u && !flags); return r.Info; }
#ifdef WK_GAPS_PROFILE_CONTROL
static ULONG broadcasts;
static ULONG broadcastChange(ULONG change, ULONG data, ULONG flags)
{
    EXPECT(!data && change == (broadcasts ? 0x19u : 0x17u) && flags == !broadcasts);
    return broadcasts++ ? r.Fail : r.Query;
}
static ULONG setProfile(ULONG a, ULONG b, ULONG c) { (void)a; (void)b; (void)c; return r.Set; }
static ULONG callAtAppyTime(ULONG routine, ULONG reference, ULONG flags)
{ (void)routine; (void)flags; if (r.Appy) return r.Appy; if (r.Late == 2) { EXPECT(reference == 1); results[0] = 0; } if (!r.Late) atAppyTime(reference); return 0; }
static VOID pause(ULONG ms) { (void)ms; }
static VOID scenario(const char *name, ULONG failures)
{
    scene = name;
    checks = failed = appyDone = broadcasts = 0;
    wrong[0] = 0;
    run();
    EXPECT(checks == 6 && failed == failures);
    memset(&r, 0, sizeof(r));
}
int main(void)
{
    scenario("as promised", 0);
    r.Query = 0x13; scenario("the query refused", 1);
    r.Info = 0x23; scenario("no current profile", 3);
    r.Late = 1; scenario("the step never made", 6);
    r.Late = 2; scenario("the step stopped after the lookup", 6);
    puts("wkgaps_judge_test: WKGPCTL's judgement passed");
    return 0;
}
#else
static NTSTATUS answer;
static VOID tell(char c)
{
    PROFILE_CHANGE change = { 1, sizeof(change), { 0xcb3a4000, 0x46f0, 0x11d0, { 0xb0, 0x8f, 0x00, 0x60, 0x97, 0x13, 0x05, 0x3f } } };
    change.Event.Data1 += c == 'Q' ? 1 : c == 'C' ? 2 : 3;
    if (c == 'x') change.Event.Data4[7] = 0;
    if (c == 'v') change.Version = 2;
    answer = profileChanged(&change, NULL);
    EXPECT(answer == (c == 'Q' && refuse ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS));
}
static VOID tellAll(const char *events_) { while (*events_) tell(*events_++); }
/* WINWDM's rules between a broadcast and what a registration is told. */
enum { WK_PROFILE_QUERY = QUERY, WK_PROFILE_CANCELLED = CANCELLED, WK_PROFILE_CHANGED = COMPLETE };
typedef void *WK_PROFILE_REFUSED;
static ULONG profileQuery;
static VOID tellProfile(ULONG event, ULONG askedIn, WK_PROFILE_REFUSED refused)
{
    (void)askedIn; (void)refused;
    if (event == WK_PROFILE_QUERY) ++profileQuery;
    tell(".QCK"[event]);
}
#include "rules_under_test.h"
static VOID broadcastAll(const char *events_)
{
    profileQuery = 0;
    while (*events_) WkNotifyProfile((ULONG)(strchr(".QCK", *events_++) - ".QCK"), NULL);
}
static ULONG broadcastChange(ULONG change, ULONG data, ULONG flags)
{
    EXPECT(!data && (change == 0x17 ? flags == 1 : change == 0x19 && !flags));
    if (change == 0x17) return r.Query;
    tellAll(r.First);
    return r.Fail;
}
/* The change is told some time after the call has returned. */
static const char *later;
static ULONG setProfile(ULONG a, ULONG b, ULONG c) { (void)a; (void)b; (void)c; EXPECT(!r.Info); later = r.Second; return r.Set; }
static ULONG callAtAppyTime(ULONG routine, ULONG reference, ULONG flags)
{
    (void)routine; (void)flags;
    if (r.Appy) return r.Appy;
    if (r.Late == 2) { EXPECT(reference == 1); results[0] = 0; }       /* stopped after the lookup */
    if (!r.Late || r.Late > 2) atAppyTime(reference);
    if (r.Late == (int)reference + 2) appyDone = 0;     /* stopped once all was told */
    return 0;
}
static VOID pause(ULONG ms)
{
    static int waits;
    if (ms == 100 && later && ++waits % 30 == 0) { const char *now = later; later = NULL; tellAll(now); }
    /* The program is run once the driver says that it is ready. */
    if (ms == 100 && r.Bridge && strstr(last, ": ready for WKGBCAST.EXE\n")) { EXPECT(!unfinished); broadcastAll(r.Bridge); r.Bridge = NULL; }
}
static VOID scenario(const char *name)
{
    scene = name;
    checks = failed = told = appyDone = 0;
    unfinished = FALSE;
    refuse = 0;
    later = NULL;
    wrong[0] = 0;
    run();
    EXPECT(checks == 9);               /* the same count whatever was not reached */
}
#define GOOD { 0, 0, 0, 0, 0, "QC", "K", PROGRAM, 0 }
#define CASE(name, change, count, what) do { static const __typeof__(r) good = GOOD; r = good; change; scenario(name); \
    EXPECT(failed == (count) && strstr(wrong, what)); } while (0)
int main(void)
{
    char part[16];
    size_t i;
    printed();
    CASE("as promised", (void)0, 0, "");
    /* Each broadcast of the program's lost alone, the cancellation too. */
    for (i = 0; i < strlen(PROGRAM); ++i) {
        strcpy(part, PROGRAM);
        memmove(part + i, part + i + 1, strlen(part + i));
        CASE("a broadcast lost", r.Bridge = part, 1, "WKGBCAST");
    }
    CASE("the query made twice over", r.First = "QCQC", 0, "");
    CASE("the cancellation before the query", r.First = "CQ", 1, "QUERY_CHANGE, then CHANGE_CANCELLED");
    CASE("two queries, then two cancellations", r.First = "QQCC", 1, "QUERY_CHANGE, then");
    CASE("nothing told", r.First = "", 1, "QUERY_CHANGE, then");
    CASE("another event among them", r.First = "QxC", 1, "QUERY_CHANGE, then");
    CASE("a structure of another version", r.First = "Qv", 1, "QUERY_CHANGE, then");
    CASE("the refusal passed on", r.Query = 0x13, 1, "the query broadcast");
    CASE("the cancellation refused", r.Fail = 0x13, 1, "the cancellation broadcast");
    CASE("no current profile", r.Info = 0x23, 4, "Set_HW_Prof;CHANGE_COMPLETE");
    CASE("the profile not set", r.Set = 0x1d, 1, "Set_HW_Prof");
    CASE("the change not told", r.Second = "", 1, "CHANGE_COMPLETE");
    CASE("a query before the change", r.Second = "QK", 1, "CHANGE_COMPLETE");
    CASE("no appy time", r.Appy = 4, 8, "a change asked for");
    CASE("the step never made", r.Late = 1, 9, "a change asked for");
    CASE("the step stopped after the lookup", r.Late = 2, 9, "a change asked for");
    CASE("the first step told all and stopped", r.Late = 3, 9, "QUERY_CHANGE, then");
    CASE("the second step told all and stopped", r.Late = 4, 4, "CHANGE_COMPLETE");
    CASE("the program not run", r.Bridge = NULL, 1, "WKGBCAST");
    CASE("the program's change before its cancellation", r.Bridge = "QKCQK", 1, "WKGBCAST");
    CASE("one broadcast too many", r.Bridge = PROGRAM "K", 1, "WKGBCAST");
    puts("wkgaps_judge_test: WKGPROF's judgement passed");
    return 0;
}
#endif
"""
RAISE = TYPES + r"""
#define EXCEPTION_NONCONTINUABLE 1
#define EXCEPTION_EXECUTE_HANDLER 1
#define EXCEPTION_CONTINUE_SEARCH 0
#define EXCEPTION_CONTINUE_EXECUTION (-1)
#define RtlZeroMemory(p, n) memset(p, 0, n)
typedef struct EXCEPTION_RECORD {
    NTSTATUS ExceptionCode;
    ULONG ExceptionFlags;
    struct EXCEPTION_RECORD *ExceptionRecord;
    PVOID ExceptionAddress;
    ULONG NumberParameters;
    ULONG_PTR ExceptionInformation[15];
} EXCEPTION_RECORD, *PEXCEPTION_RECORD;
typedef struct { ULONG Eax, Esp; } CONTEXT;
typedef struct { PEXCEPTION_RECORD ExceptionRecord; CONTEXT *ContextRecord; } EXCEPTION_POINTERS, *PEXCEPTION_POINTERS;
static ULONG callSite = 0x1234;
#include "raise_under_test.h"
int main(void)
{
    EXCEPTION_RECORD record, bad;
    CONTEXT context = { 1, 100 };
    EXCEPTION_POINTERS info = { &record, &context };
    int i;
    printed();
    fill(&record, EXCEPTION_NONCONTINUABLE);
    record.ExceptionAddress = (PVOID)(ULONG_PTR)callSite;
    scene = "the record";
    EXPECT(recordFilter(&info) == EXCEPTION_EXECUTE_HANDLER && seen == 1);
    info.ExceptionRecord = &bad;
    for (i = 0; i < 6; ++i) {
        bad = record;
        if (i == 0) ++bad.ExceptionCode;
        if (i == 1) bad.ExceptionFlags = 0;
        if (i == 2) bad.NumberParameters = 0;
        if (i == 3) bad.ExceptionInformation[1] = 0;
        if (i == 4) bad.ExceptionAddress = (PVOID)(ULONG_PTR)(callSite + 1);
        if (i == 5) bad.ExceptionRecord = &record;
        recordFilter(&info);
        EXPECT(!seen);
    }
    scene = "continued";
    bad = record;
    bad.ExceptionFlags = 0;
    calls = seen = 0;
    EXPECT(continueFilter(&info) == EXCEPTION_CONTINUE_EXECUTION && seen == 1 && context.Eax == NEW_EAX && context.Esp == 104);
    EXPECT(continueFilter(&info) == EXCEPTION_EXECUTE_HANDLER && calls == 2);
    scene = "the replacement";
    for (i = 0; i < 4; ++i) {
        bad = record;
        calls = seen = 0;
        EXPECT(declineFilter(&info) == EXCEPTION_CONTINUE_SEARCH && seen == 1);
        if (i != 1) bad.NumberParameters = 0;
        if (i == 2) bad.ExceptionCode = (NTSTATUS)0xc0000025;
        if (i == 3) bad.ExceptionFlags = 0;
        EXPECT(declineFilter(&info) == EXCEPTION_EXECUTE_HANDLER && calls == 2);
        EXPECT(seen == (i ? 1u : 3u));
    }
    puts("wkgaps_judge_test: WKGRAISE's judgement of the records passed");
    return 0;
}
"""
DPC = TYPES + r"""
#define IO_NO_INCREMENT 0
#define NotificationEvent 0
#define Executive 0
#define KernelMode 0
#define WK_GAPS_RAISE_LEVEL 2
typedef int KEVENT;
typedef union { long long QuadPart; } LARGE_INTEGER;
typedef struct KDPC *PKDPC;
typedef struct KDPC { VOID (*Routine)(PKDPC, PVOID, PVOID, PVOID); } KDPC;
static ULONG seen, wait, outcome;
static int accepted, runs, late;
static PKDPC queued;
static VOID runLate(VOID) { queued->Routine(queued, NULL, NULL, NULL); }
static VOID (*raise)(PVOID);
static VOID RtlRaiseException(PVOID record) { (void)record; }
static VOID ordinary(PCSTR what) { check(1, what); }
static VOID raiseHere(VOID) { seen |= outcome; }
static VOID KeInitializeEvent(KEVENT *event, int type, int state) { (void)type; *event = state; }
static VOID KeSetEvent(KEVENT *event, int boost, int waits) { (void)boost; (void)waits; *event = 1; }
static VOID KeInitializeDpc(PKDPC dpc, VOID (*routine)(PKDPC, PVOID, PVOID, PVOID), PVOID context) { (void)context; dpc->Routine = routine; }
static BOOLEAN KeInsertQueueDpc(PKDPC dpc, PVOID a, PVOID b)
{
    char here;
    /* It may be run after the wait: not on the thread's stack. */
    EXPECT((size_t)(dpc > (PKDPC)&here ? (char *)dpc - &here : &here - (char *)dpc) > 0x100000);
    if (accepted) queued = dpc;
    if (accepted && runs) dpc->Routine(dpc, NULL, a, b);
    return (BOOLEAN)accepted;
}
static NTSTATUS KeWaitForSingleObject(KEVENT *event, int why, int mode, int alert, LARGE_INTEGER *due)
{
    (void)why; (void)mode; (void)alert;
    EXPECT(*event || (due && due->QuadPart < 0));        /* without a bound it would never end */
    ++wait;
    if (!*event && late) afterLine = runLate;            /* after the next line printed */
    return *event ? STATUS_SUCCESS : 0x102;
}
#include "dpc_under_test.h"
static VOID scenario(const char *name, int accept, int run_, ULONG how, ULONG failures)
{
    scene = name;
    checks = failed = wait = seen = 0;
    wrong[0] = 0;
    accepted = accept;
    runs = run_;
    outcome = how;
    run();
    EXPECT(checks == 3 && failed == failures && wait == (ULONG)accept);
}
int main(void)
{
    printed();
    scenario("back, handled", 1, 1, 5, 0);
    scenario("another record", 1, 1, 6, 1);
    scenario("not accepted", 0, 0, 5, 2);
    scenario("accepted and never run", 1, 0, 5, 2);
    EXPECT(strstr(wrong, "the DPC ran within 10 s;"));
    queued->Routine(queued, NULL, NULL, NULL);
    EXPECT(failed == 2);
    late = 1;
    scenario("run between the wait and the judgement", 1, 0, 5, 2);
    puts("wkgaps_judge_test: WKGRDPC's judgement passed");
    return 0;
}
"""
IDLE = TYPES + r"""
#define IO_NO_INCREMENT 0
#define NotificationEvent 0
#define Executive 0
#define KernelMode 0
#define STATUS_PENDING 0x103
#define IRP_MN_SET_POWER 2
enum { PowerDeviceD0 = 1, PowerDeviceD3 = 4 };
typedef int KEVENT, *PKEVENT;
typedef void *PDEVICE_OBJECT, *PIO_STATUS_BLOCK;
typedef union { int DeviceState; } POWER_STATE;
typedef union { long long QuadPart; } LARGE_INTEGER;
typedef VOID (NTAPI *COMPLETE)(PDEVICE_OBJECT, UCHAR, POWER_STATE, PVOID, PIO_STATUS_BLOCK);
static PDEVICE_OBJECT device;
static int state = PowerDeviceD3, requests, completes;
static VOID KeInitializeEvent(KEVENT *event, int type, int set) { (void)type; *event = set; }
static VOID KeSetEvent(KEVENT *event, int boost, int waits) { (void)boost; (void)waits; *event = 1; }
static NTSTATUS KeWaitForSingleObject(KEVENT *event, int why, int mode, int alert, LARGE_INTEGER *due)
{
    (void)why; (void)mode; (void)alert;
    EXPECT(*event || (due && due->QuadPart < 0));
    return *event ? STATUS_SUCCESS : 0x102;
}
static NTSTATUS PoRequestPowerIrp(PDEVICE_OBJECT d, UCHAR minor, POWER_STATE to, COMPLETE complete, PVOID context, PVOID irp)
{
    (void)irp;
    ++requests;
    if (completes) { state = to.DeviceState; complete(d, minor, to, context, NULL); }
    return STATUS_PENDING;
}
#include "idle_under_test.h"
int main(void)
{
    printed();
    checks = failed = 0;
    scene = "D0 reached";
    completes = 1;
    up();
    EXPECT(requests == 1 && checks == 2 && !failed);
    scene = "a request that does not end";
    completes = 0;
    up();
    EXPECT(requests == 2 && checks == 4 && failed == 1);
    completes = 1;                     /* no other then: the first one's end could pass for it */
    up();
    EXPECT(requests == 2 && checks == 6 && failed == 3);
    puts("wkgaps_judge_test: WKGIDLE's judgement of D0 passed");
    return 0;
}
"""
VIEW = TYPES + r"""
#include "view_under_test.h"
int main(void)
{
    printed();
    scene = "the count";
    EXPECT(noneTaken(0x1234, 0x1234) && !noneTaken(0x1234, 0x1233));
    EXPECT(!noneTaken(0, 0) && !noneTaken(0xffffffff, 0xffffffff));
    puts("wkgaps_judge_test: WKGVIEW's judgement of the count passed");
    return 0;
}
"""
CLIENT = r"""
#include <stdio.h>
#include <string.h>
#define WINAPI
typedef unsigned int DWORD, UINT;
typedef DWORD *LPDWORD;
typedef unsigned long WPARAM;
typedef long LPARAM;
typedef void *HANDLE, *HMODULE;
#define STD_OUTPUT_HANDLE 0
static const char *answers;
static int made;
static HANDLE GetStdHandle(int which) { (void)which; return NULL; }
static int lstrlenA(const char *s) { return (int)strlen(s); }
static void WriteFile(HANDLE out, const char *text, int bytes, DWORD *written, void *o)
{ (void)out; (void)o; *written = (DWORD)bytes; fwrite(text, 1, (size_t)bytes, stdout); }
static DWORD GetLastError(void) { return 5; }
static void Sleep(DWORD ms) { (void)ms; }
static HMODULE LoadLibraryA(const char *name) { (void)name; return &made; }
static long broadcastStandIn(DWORD flags, LPDWORD recipients, UINT message, WPARAM change, LPARAM l)
{
    static const WPARAM order[5] = { 0x17, 0x19, 0x18, 0x17, 0x18 };
    char c = answers[made];
    (void)l;
    if (*recipients != 1 || message != 0x219 || change != order[made] || flags != (change == 0x17)) return -1;
    ++made;
    return c == '+' ? 1 : c == '0' ? 0 : -1;
}
static void *GetProcAddress(HMODULE m, const char *name) { (void)m; (void)name; return *answers == '!' ? NULL : (void *)broadcastStandIn; }
#define main program
#include "client_under_test.h"
#undef main
int main(int count, char **values) { (void)count; answers = values[1]; return program(); }
"""
CASES = (
    ("profile", "what a step told before it stopped taken", "check(!unfinished && toldSince(from, givenUp", "check(toldSince(from, givenUp",
     "the first step told all and stopped"),
    ("profile", "the program asked for beside a running step", "if (unfinished) DbgPrint", "if (0) DbgPrint", "!unfinished"),
    ("profile", "an unfinished step's answers taken", "got[i] = ended ? results[i] : NO_ANSWER", "got[i] = results[i]", "the step stopped after the lookup"),
    ("dpc", "a late DPC's outcome taken", "check(outcome == 5, ", "check(seen == 5, ", "run between the wait and the judgement"),
    ("idle", "a second request over one that has not ended", "if (outstanding) {", "if (outstanding && 0) {", "a request that does not end"),
    ("profile", "equal counts taken for the order", "if (events[i] != sequence[(i - from) % length]) return FALSE;", "(void)sequence;",
     "the cancellation before the query"),
    ("profile", "CONFIGMG's answers printed alone", "    check(result == 0, name);", "    check(1, name);", "the refusal passed on"),
    ("profile", "the second step left out in silence", "    ended = (BOOLEAN)(profile && step(2));", "    if (!profile) return;\n    ended = step(2);",
     "no current profile"),
    ("profile", "the second query straight after the cancellation", "{ QUERY, CANCELLED, COMPLETE, QUERY, COMPLETE }",
     "{ QUERY, CANCELLED, QUERY, COMPLETE }", "a broadcast lost"),
    ("profile", "the change judged as the call returns", "waited < 60000 && told == from; waited", "waited < 60000 && told == from + 99; waited",
     "as promised"),
    ("control", "the control's answers printed alone", "    check(result == 0, name);", "    check(1, name);", "the query refused"),
    ("profile", "a line to the port with interrupts on", "    ULONG flags = WkCcSaveDisable();\n", "    ULONG flags = 7;\n", "masked"),
    ("print", "a number's line in two", 'DbgPrint(NAME ": %s %08lx\\n", name, value);',
     'DbgPrint(NAME ": %s ", name);\n    DbgPrint("%08lx\\n", value);', "strchr(last"),
    ("dpc", "the wait without a bound", "KernelMode, FALSE, &due)", "KernelMode, FALSE, due.QuadPart ? NULL : &due)", "accepted and never run"),
    ("dpc", "the DPC on the thread's stack", "    static KDPC dpc;", "    KDPC dpc;", "0x100000"),
    ("dpc", "a DPC that did not run passed over", "    check(ran, ", "    if (ran) check(ran, ", "checks == 3"),
    ("view", "a count of nothing taken", "before != 0 && ", "", "!noneTaken(0, 0)"),
    ("raise", "the flags not looked at", " && r->ExceptionFlags == flags", " && (flags || 1)", "the record"),
    ("raise", "any second code taken", "    if (replacement(info->ExceptionRecord)) seen |= 2;", "    seen |= 2;", "the replacement"),
)


def span(text, start, end):
    return text[text.index(start):text.index(end, text.index(start))]


def main():
    driver = (SRC / "qa/wkgaps_test.c").read_text(encoding="ascii")
    client = (SRC / "qa/wkgaps_client.c").read_text(encoding="ascii")
    profile = span(driver, "#define QUERY_CHANGE_CONFIG", "#ifdef WK_GAPS_PROFILE_CONTROL\nstatic NTSTATUS prepare")
    raises = span(driver, "#define CODE_A ", "/* Exported by every NT kernel")
    raises += span(driver, "static VOID fill(PEXCEPTION_RECORD", "static VOID ordinary(")
    raises += span(driver, "static int continueFilter(", "/* An exception inside the filter")
    # Each raise that may end the system is an image of its own, closed before it.
    level = span(driver, "#ifdef WK_GAPS_RAISE_LEVEL\nstatic int levelFilter", "/* ---- below it: WKGRAISE */")
    level = level[level.index("static VOID run(VOID)"):]
    assert level.index("finish();") < level.index("KeInsertQueueDpc(") and level.index("finish();") < level.index("KeRaiseIrql(")
    assert "DISPATCH_LEVEL, &old" not in span(driver, "/* ---- below it: WKGRAISE */", "#elif defined(WK_GAPS_PROFILE)")
    printing = span(driver, "static ULONG checks, failed;", "#if !defined(WK_GAPS_RAISE)")
    printing += span(driver, "static VOID finish(VOID)", "/* ----")
    assert driver.count("WkCcOutByte(") == 1                 # port()'s alone
    assert driver.count(" IoCreateDevice(driver") == driver.count("device->Flags &= ~DO_DEVICE_INITIALIZING;") == 3
    dpc = span(driver, "#if WK_GAPS_RAISE_LEVEL == 2\nstatic KEVENT dpcDone;", "static NTSTATUS prepare(PDRIVER_OBJECT driver) { (void)driver;")
    idle = span(driver, "static VOID NTAPI poweredUp(", "/* The registration's answer;")
    counts = span(driver, "static int noneTaken(", "static PUCHAR view(")
    program = client[client.index("static void text("):]
    notify = (SRC / "kernel/wdmnotify.c").read_text(encoding="ascii")
    rules = span(notify, "VOID WkNotifyProfile(", "#endif")
    sent = re.search(r"static const WPARAM changes\[5\] = \{ ([^}]*) \};", client)[1].split(", ")
    sent = "".join({"0x17": "Q", "0x19": "C", "0x18": "K"}[change] for change in sent)
    profile = profile.replace("static const UCHAR bridge[5]", "static const UCHAR bridge[]").replace(
        "toldSince(from, bridge, 5, FALSE)", "toldSince(from, bridge, sizeof(bridge), FALSE)")
    cc = shlex.split(os.environ.get("CC", "cc"))
    with tempfile.TemporaryDirectory(prefix="wkgaps-") as temporary:
        temporary = Path(temporary)
        binary = temporary / "test"

        for name, text in (("print", printing), ("rules", rules)):
            (temporary / (name + "_under_test.h")).write_text(text, encoding="ascii")

        def run(base, part, text, *arguments):
            (temporary / (part + "_under_test.h")).write_text(text, encoding="ascii")
            (temporary / "test.c").write_text(base, encoding="ascii")
            subprocess.run([*cc, "-m32", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function", "-O2", "-I", str(temporary), str(temporary / "test.c"),
                            "-o", str(binary)], check=True, timeout=120)
            return [subprocess.run([str(binary), *a], capture_output=True, text=True, timeout=30) for a in arguments or ((),)]

        PROGRAM = '#define PROGRAM "%s"\n'
        parts = {"profile": (PROGRAM % sent + PROFILE, profile), "raise": (RAISE, raises),
                 "control": ("#define WK_GAPS_PROFILE_CONTROL\n" + PROFILE.replace("profile_under", "control_under"), profile), "dpc": (DPC, dpc), "idle": (IDLE, idle), "view": (VIEW, counts)}
        for part, (base, text) in parts.items():
            result = run(base, part, text)[0]
            print(result.stdout, end="")
            assert result.returncode == 0, result
        parts["print"] = (RAISE, printing)
        for part, name, before, after, diagnostic in CASES:
            base, text = parts[part]
            if "straight after" in name:       # the program's own broadcasts in that order
                base = base.replace(PROGRAM % sent, PROGRAM % "QCQK")
            assert text.count(before) == 1, name
            result = run(base, part, text.replace(before, after))[0]
            assert result.returncode == 1 and diagnostic in result.stdout, (name, result)
            (temporary / "print_under_test.h").write_text(printing, encoding="ascii")
        good, denied, broken, none = run(CLIENT, "client", program, ("+++++",), ("+++0+",), ("++++-",), ("!",))
        assert good.returncode == 0 and good.stdout.endswith("WKGBCAST: checks 6\nWKGBCAST: failed 0\n"), good
        for result in (denied, broken, none):
            assert result.returncode == 1 and result.stdout.endswith("WKGBCAST: failed 1\n"), result
        # The exit status of a program that never fails.
        before = "    return failed ? 1 : 0;"
        assert program.count(before) == 1
        assert run(CLIENT, "client", program.replace(before, "    return 0;"), ("++++-",))[0].returncode == 0
        print("wkgaps_judge_test: WKGBCAST's exit status passed")
    print("wkgaps_judge_test: %d altered copies caught" % (len(CASES) + 1))


if __name__ == "__main__":
    main()
