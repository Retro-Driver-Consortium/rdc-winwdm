/* Host test of the driver host's log formatter, src/host/hlog.c (WhLogV,
 * which DbgPrint and the host's own log lines go through): built 32-bit, as
 * the host is, so that long is the 32-bit ULONG of the targets and a 64-bit
 * argument takes two stack slots as it does there. host.h is
 * replaced by the few declarations hlog.c takes from it; the debug port and
 * interrupt mask are modeled, and the test reads back the ring.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _DEFAULT_SOURCE
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define WkCcOutByte wkMachineOutByte
#define WkCcSaveDisable wkMachineSaveDisable
#define WkCcRestore wkMachineRestore
#include "../kernel/wkcc.h"
#undef WkCcOutByte
#undef WkCcSaveDisable
#undef WkCcRestore

#define WINWDM_HOST_H
#define NTAPI
#define STATUS_SUCCESS 0
#define STATUS_INVALID_PARAMETER_1 ((NTSTATUS)0xc00000ef)
typedef long NTSTATUS;
typedef unsigned long ULONG;
typedef long LONG;
typedef short SHORT;
typedef unsigned short USHORT;
typedef unsigned long long ULONGLONG;
typedef long long LONGLONG;
typedef unsigned char BOOLEAN;
typedef char *PCHAR;
typedef void *PVOID;
typedef unsigned long ULONG_PTR;
typedef unsigned short WCHAR;
typedef WCHAR *PWSTR;
typedef const WCHAR *PCWSTR;
typedef struct { USHORT Length, MaximumLength; PWSTR Buffer; } UNICODE_STRING;
typedef const UNICODE_STRING *PCUNICODE_STRING;
typedef struct { ULONG Data1; USHORT Data2, Data3; unsigned char Data4[8]; } GUID;
#define TRUE 1
#define FALSE 0
#define NT_SUCCESS(status) ((status) >= 0)
#define PASSIVE_LEVEL 0
typedef ULONG *PULONG;
static int interruptsMasked, irql, nlsMissing;
static int KeGetCurrentIrql(void) { return irql; }
static NTSTATUS convertAnsi(PCHAR out, ULONG max, PULONG bytes, PCWSTR in, ULONG length)
{
    if (irql || interruptsMasked || max != 2 || length != 2) _exit(1);
    out[0] = (*in == 0xe9) ? '\xe9' : '\x81';
    *bytes = 1;
    if (*in == 0x3042) { out[1] = '\x40'; *bytes = 2; }
    return STATUS_SUCCESS;
}
static NTSTATUS convertWide(PWSTR out, ULONG max, PULONG bytes, const char *in, ULONG length)
{
    if (irql || interruptsMasked || max != sizeof(*out) || length != 1) _exit(1);
    *out = (unsigned char)*in == 0x80 ? 0x20ac : (unsigned char)*in;
    *bytes = sizeof(*out);
    return STATUS_SUCCESS;
}
static char debugger[600];
static int debuggerCalls;
static ULONG DbgPrint(const char *format, const char *text)
{
    if (interruptsMasked || strcmp(format, "%s")) _exit(1);
    ++debuggerCalls;
    snprintf(debugger, sizeof(debugger), "%s", text);
    return 0;
}
static PVOID WhSystemRoutine(const char *name)
{
    if (irql || interruptsMasked) _exit(1);
    if (!strcmp(name, "RtlMultiByteToUnicodeN")) return (PVOID)convertWide;
    if (strcmp(name, "RtlUnicodeToMultiByteN")) _exit(1);
    return nlsMissing ? NULL : (PVOID)convertAnsi;
}
static char *changeWhenMasked;
static void WkCcOutByte(unsigned short port, unsigned char v)
{
    (void)port;
    (void)v;
    if (!interruptsMasked) _exit(1);
}
static ULONG WkCcSaveDisable(void)
{
    interruptsMasked = 1;
    if (changeWhenMasked) *changeWhenMasked = '!';
    return 0;
}
static void WkCcRestore(ULONG flags) { (void)flags; interruptsMasked = 0; }
void WhLog(const char *format, ...);
void WhLogV(const char *format, va_list args);
void WhLogWide(const char *prefix, PCWSTR text, ULONG chars);
ULONG WhLogCopy(PCHAR buffer, ULONG capacity);

#include <stdlib.h>
#include <stddef.h>

typedef UNICODE_STRING *PUNICODE_STRING;
typedef void *HANDLE;
typedef struct { PUNICODE_STRING Name; } OBJECT_ATTRIBUTES;
typedef struct { ULONG TitleIndex, Type, DataLength; unsigned char Data[1]; } KEY_VALUE_PARTIAL_INFORMATION;
#define KEY_QUERY_VALUE 1
#define OBJ_CASE_INSENSITIVE 0x40
#define PagedPool 1
#define KeyValuePartialInformation 2
#define STATUS_BUFFER_TOO_SMALL ((NTSTATUS)0xc0000023)
#define STATUS_BUFFER_OVERFLOW ((NTSTATUS)0x80000005)
#define InitializeObjectAttributes(o,n,a,r,d) ((o)->Name = (n))

static int registryPresent, registryCloses, registryReads, registryOverflows;
static int equalsWide(PCWSTR w, const char *s)
{
    while (*w && *w == (unsigned char)*s) { ++w; ++s; }
    return !*w && !*s;
}
static NTSTATUS ZwOpenKey(HANDLE *out, ULONG access, OBJECT_ATTRIBUTES *attributes)
{
    if (irql != PASSIVE_LEVEL || access != KEY_QUERY_VALUE || !equalsWide(attributes->Name->Buffer,
        "\\Registry\\Machine\\System\\CurrentControlSet\\Control\\Session Manager\\Debug Print Filter"))
        _exit(1);
    if (!registryPresent) return -1;
    *out = (HANDLE)1;
    return 0;
}
static NTSTATUS ZwClose(HANDLE key)
{
    if (irql != PASSIVE_LEVEL || key != (HANDLE)1) _exit(1);
    ++registryCloses;
    return 0;
}
static NTSTATUS ZwQueryValueKey(HANDLE key, PUNICODE_STRING name, ULONG kind,
                                void *result, ULONG size, ULONG *used)
{
    static const unsigned char longMask[] = { 0x20, 0, 0, 0, 0xff, 0xff };
    static const unsigned char shortMask[] = { 8 };
    static const unsigned char globalMask[] = { 4, 0, 0, 0 };
    static const unsigned char defaultMask[] = { 0x10, 0, 0, 0 };
    KEY_VALUE_PARTIAL_INFORMATION *info = result;
    const unsigned char *data;
    ULONG count, type;
    if (irql != PASSIVE_LEVEL || key != (HANDLE)1 || kind != KeyValuePartialInformation) _exit(1);
    ++registryReads;
    if (equalsWide(name->Buffer, "IHVDRIVER")) {
        type = 3; count = sizeof(longMask); data = longMask;
    } else if (equalsWide(name->Buffer, "WIN2000")) {
        type = 4; count = sizeof(globalMask); data = globalMask;
    } else if (equalsWide(name->Buffer, "DEFAULT")) {
        type = 4; count = sizeof(defaultMask); data = defaultMask;
    } else if (equalsWide(name->Buffer, "SYSTEM")) {
        type = 4; count = sizeof(shortMask); data = shortMask;
    } else return -1;
    *used = offsetof(KEY_VALUE_PARTIAL_INFORMATION, Data) + count;
    if (size < *used) {
        /* The warning supplies the required length. The header is incomplete. */
        info->Type = type;
        ++registryOverflows;
        return STATUS_BUFFER_OVERFLOW;
    }
    info->Type = type;
    info->DataLength = count;
    memcpy(info->Data, data, count);
    return 0;
}
static void *ExAllocatePool(ULONG type, size_t size)
{
    if (irql != PASSIVE_LEVEL || type != PagedPool) _exit(1);
    return malloc(size);
}
static void ExFreePool(void *p) { free(p); }

typedef void WH_MODULE;
typedef struct { USHORT Length, MaximumLength; PCHAR Buffer; } STRING, *PSTRING;
typedef void VOID;
#include "../host/hcov2d.h"

#define WhInterlockedCompareExchange WK_CMPXCHG
#define WhInterlockedFetchAdd(value, add) __sync_fetch_and_add(value, add)
#include "../host/hlog.c"

static char callbackText[WK_DEBUG_BYTES];
static size_t callbackBytes;
static ULONG callbackComponent, callbackLevel, callbackCalls;
void WhCov2DebugPrint(PCHAR buffer, unsigned short length, ULONG component, ULONG level)
{
    if (interruptsMasked) _exit(1);
    memcpy(callbackText, buffer, length);
    callbackBytes = length;
    callbackComponent = component;
    callbackLevel = level;
    ++callbackCalls;
}

static int checks, failures;
static ULONG mark;

static void expectOutput(const char *want, const char *format)
{
    char got[WK_DEBUG_BYTES + 1];
    ULONG n = ringHead - mark;
    ULONG shown = n < sizeof(got) ? n : sizeof(got) - 1;
    memcpy(got, ring + mark, shown);
    got[shown] = 0;
    mark = ringHead;
    ++checks;
    if (n != strlen(want) || memcmp(got, want, shown)) {
        ++failures;
        printf("FAIL %-16s gave %lu bytes (\"%s\"), want %u (\"%s\")\n",
               format, n, got, (unsigned)strlen(want), want);
    }
}

static void expect(const char *want, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    WhLogV(format, args);
    va_end(args);
    expectOutput(want, format);
}

static void expectEx(ULONG expected, const char *want, const char *prefix, ULONG component,
                     ULONG level, const char *format, ...)
{
    ULONG status;
    va_list args;
    va_start(args, format);
    status = WhLogExV(prefix, component, level, format, args);
    va_end(args);
    expectOutput(want, format);
    ++checks;
    if (status != expected) {
        printf("FAIL: component %lu level %lu returned %lu, expected %lu\n",
               component, level, status, expected);
        ++failures;
    }
}

static void testPrecision(void)
{
    long page = sysconf(_SC_PAGESIZE);
    char *base;
    WCHAR *wide;
    if (page <= 0) { ++failures; return; }
    base = mmap(NULL, (size_t)page * 2, PROT_READ | PROT_WRITE,
                MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (base == MAP_FAILED) { ++failures; return; }
    if (mprotect(base + page, (size_t)page, PROT_NONE) != 0) {
        ++failures;
        munmap(base, (size_t)page * 2);
        return;
    }
    memcpy(base + page - 3, "xyz", 3);
    expect("xyz", "%.3s", base + page - 3);
    expect("xy tail", "%.*s %s", 2, base + page - 3, "tail");
    expect("", "%.0s", base + page);
    wide = (WCHAR *)(base + page) - 3;
    wide[0] = 'u'; wide[1] = 'v'; wide[2] = 'w';
    expect("uvw", "%.3ls", wide);
    expectEx(1, "prefix: uv tail", "prefix: ", WK_DP_IHVDRIVER, 0, "%.*ls %s", 2, wide, "tail");
    expectEx(0, "", base + page, WK_DP_IHVDRIVER, 3, "%s", base + page);
    munmap(base, (size_t)page * 2);
}

int main(void)
{
    ULONG big = 4000000000UL;
    if (sizeof(ULONG) != 4) { printf("FAIL: not built 32-bit\n"); return 1; }
    expect("7", "%u", 7UL);
    expect("4000000000", "%lu", big);
    expect("-5", "%ld", -5L);
    expect("2147483647", "%ld", 2147483647L);
    expect("-2147483648", "%ld", -2147483647L - 1);
    expect("-12", "%li", -12L);
    expect("-12", "%i", -12L);
    expect("ee6b2800", "%lx", big);
    expect("EE6B2800", "%lX", big);
    expect("00ABCDEF", "%08lX", 0xABCDEFUL);
    expect("00abcdef", "%08lx", 0xABCDEFUL);
    expect("   42", "%5lu", 42UL);
    expect("BEEF", "%X", 0xBEEFUL);
    expect("ejects 3 of 4000000000, 0x1F", "ejects %u of %lu, 0x%lX", 3UL, big, 0x1FUL);
    expect("a=1 b=2 c=3", "a=%lu b=%u c=%ld", 1UL, 2UL, 3L);
    expect("-1 65535", "%hd %hu", 0xFFFFUL, 0xFFFFFFFFUL);
    expect("5 9", "%I64u %u", 5ULL, 9UL);
    expect("18446744073709551615", "%I64u", 18446744073709551615ULL);
    expect("-9223372036854775808", "%I64d", -9223372036854775807LL - 1);
    expect("-3 9", "%I64d %u", -3LL, 9UL);
    expect("123456789ABCDEF0 9", "%I64X %u", 0x123456789ABCDEF0ULL, 9UL);
    expect("0000000100000000", "%016I64x", 0x100000000ULL);
    expect("4294967296 x", "%I64u %c", 4294967296ULL, 'x');
    expect("x=%", "x=%%");
    expect("q", "%q");
    expect("end", "end%");
    expect("end", "end%l");
    {
        static const WCHAR wab[] = { 'A', 'B', 0 };
        expect("s=ab", "s=%s", "ab");
        expect("AB", "%S", wab);
        expect("AB", "%ls", wab);
        expect("AB", "%ws", wab);
        expect("AB", "%lS", wab);
        expect("ab", "%hs", "ab");
        expect("ab 7", "%hS %u", "ab", 7UL);
        expect("(null) 7", "%ls %u", (PCWSTR)0, 7UL);
    }
    testPrecision();
    {
        /* A driver's text reaches a kernel debugger where there is one; the
         * host's own lines do not. */
        static BOOLEAN enabled;
        ++checks;
        if (debuggerCalls) { ++failures; printf("FAIL: a debugger call before the flag is known\n"); }
        WhLogKernelDebugger(&enabled);
        expect("off 1", "off %u", 1UL);
        ++checks;
        if (debuggerCalls) { ++failures; printf("FAIL: a debugger call without a debugger\n"); }
        enabled = TRUE;
        expect("on 100%s", "on %u%%s", 100UL);
        WhLog("host line");
        expectOutput("host line", "WhLog");
        ++checks;
        if (debuggerCalls != 1 || strcmp(debugger, "on 100%s")) {
            ++failures;
            printf("FAIL: %d debugger calls, last \"%s\"\n", debuggerCalls, debugger);
        }
        WhLogKernelDebugger(NULL);
    }
    {
        char callerText[] = "before mask";
        changeWhenMasked = callerText;
        expect("before mask", "%s", callerText);
        changeWhenMasked = NULL;
    }
    expect("42   |", "%-5d|", 42);
    expect("+42  42", "%+d % d", 42, 42);
    expect("0x2a 052 0", "%#x %#o %#.0o", 42U, 42U, 0U);
    expect("[]", "[%.0d]", 0);
    expect("000ab?", "%05.2s?", "abcd");
    expect("00052", "%#05o", 42U);
    expect("abc  |", "%*.*s|", -5, -1, "abc");
    expect("123 456 tail", "%I32d %Id %s", 123, 456, "tail");
    expect("QRS", "%lc%wc%C", 'Q', 'R', 'S');
    expect(": tail", "%f:%G %s", 1.25, 2.5, "tail");
    expect("leftn 9 n", "left%n %d %hn", 9);
    expectEx(1, "prefix: leftn 9", "prefix: ", WK_DP_IHVDRIVER, 0, "left%n %d", 9);
    {
        static WCHAR wide[] = { 0xe9, 0x3042, 0 };
        WK_FMT_WIDE unicode = { 4, 6, wide };
        nlsMissing = 1;
        expect("??", "%ws", wide);
        nlsMissing = 0;
        expect("\xe9|\xe9\x81\x40|\xe9|\x81\x40", "%.1ws|%wZ|%C|%wc", wide, &unicode, 0xe9, 0x3042);
        expect("\xe9\x81\x40", "%S", wide);
        irql = 1;
        expect("??|??|?", "%ws|%wZ|%C", wide, &unicode, 0xe9);
        irql = 0;
    }
    {
        static WCHAR wide[] = { 'W', 'X', 'Y', 'Z' };
        WK_FMT_ANSI ansi = { 2, 4, (const unsigned char *)"abcd" };
        WK_FMT_WIDE unicode = { 6, 8, wide };
        expect("ab WXY WXY", "%Z %wZ %.1wZ", &ansi, &unicode, &unicode);
        ansi.Length = 3;
        ansi.Buffer = (const unsigned char *)"a\0b";
        WhLog("%Z", &ansi);
        ++checks;
        if (ringHead - mark != 3 || memcmp(ring + mark, "a\0b", 3)) ++failures;
        mark = ringHead;
        WhLogWide("wide: ", wide, 2);
        expectOutput("wide: WX\r\n", "WhLogWide");
    }
    {
        char longText[600], wanted[WK_DEBUG_BYTES + 1];
        memset(longText, 'a', sizeof(longText) - 1);
        longText[sizeof(longText) - 1] = 0;
        memset(wanted, 'a', sizeof(wanted) - 1);
        wanted[sizeof(wanted) - 1] = 0;
        wanted[sizeof(wanted) - 2] = '\n';
        expect(wanted, "%s", longText);
        longText[WK_DEBUG_BYTES] = 0;
        wanted[WK_DEBUG_BYTES - 1] = 'a';
        expect(wanted, "%s", longText);
        longText[WK_DEBUG_BYTES] = 'a';
        wanted[WK_DEBUG_BYTES - 1] = '\n';
        memcpy(wanted, "1234", 4);
        expectEx(1, wanted, "1234", WK_DP_IHVDRIVER, 0, "%s", longText);
    }
    expect("\n", "\n");
    expectEx(1, "error", NULL, WK_DP_IHVDRIVER, 0, "%s", "error");
    expectEx(0, "", NULL, WK_DP_IHVDRIVER, 3, "%s", "info");
    expectEx(0, "", NULL, WK_DP_IHVDRIVER, 32, "%s", "mask");
    expectEx(1, "mask", NULL, WK_DP_IHVDRIVER, 33, "%s", "mask");
    expectEx(1, "legacy 7", NULL, 77, 0, "legacy %u", 7U);
    expectEx(0, "", NULL, 77, 1, "filtered %u", 9U);
    expectEx(1, "error 2a", NULL, 77, 33, "error %x", 42U);
    expectEx(1, "unknown", NULL, WK_DP_END, 0, "%s", "unknown");
    expectEx(1, "unknown", NULL, WK_DP_END, 1, "unknown");
    expectEx(1, "mask", NULL, WK_DP_END, 33, "mask");
    if (WhDbgQueryDebugFilterState(WK_DP_END, 0) != STATUS_INVALID_PARAMETER_1) ++failures;
    if (WhDbgSetDebugFilterState(WK_DP_IHVDRIVER, 40, TRUE) != STATUS_SUCCESS ||
        !WhDbgQueryDebugFilterState(WK_DP_IHVDRIVER, 3)) ++failures;
    expectEx(1, "info", NULL, WK_DP_IHVDRIVER, 3, "%.*s", 4, "information");
    expectEx(0, "", NULL, WK_DP_IHVVIDEO, 3, "%s", "other component");
    if (WhDbgSetDebugFilterState(WK_DP_IHVDRIVER, 3, FALSE) != STATUS_SUCCESS ||
        WhDbgQueryDebugFilterState(WK_DP_IHVDRIVER, 3)) ++failures;
    expectEx(0, "", NULL, WK_DP_IHVDRIVER, 3, "%s", "filtered again");
    if (WhDbgSetDebugFilterState(WK_DP_WIN2000, 0, FALSE) != STATUS_SUCCESS) ++failures;
    expectEx(1, "global cleared", NULL, WK_DP_END, 0, "global cleared");
    expectEx(1, "bypass", NULL, WK_DP_WIN2000, 3, "%s", "bypass");
    expectEx(1, "prefix: bypass", "prefix: ", WK_DP_WIN2000, 0, "%s", "bypass");
    if (WhDbgQueryDebugFilterState(WK_DP_WIN2000, 0)) ++failures;
    expect("unfiltered", "%s", "unfiltered");
    if (WhDbgSetDebugFilterState(WK_DP_WIN2000, 0, TRUE) != STATUS_SUCCESS) ++failures;
    if (WkFormatWideChar(0x80) != 0x20ac) ++failures;
    WhLogInit();
    if (registryReads || registryCloses) ++failures;
    registryPresent = 1;
    WhLogInit();
    if (registryCloses != 1 || registryReads != 96 || registryOverflows != 1 ||
        WhDbgQueryDebugFilterState(WK_DP_WIN2000, 0) ||
        !WhDbgQueryDebugFilterState(WK_DP_WIN2000, 2) ||
        WhDbgQueryDebugFilterState(WK_DP_WIN2000, 4) ||
        WhDbgQueryDebugFilterState(WK_DP_WIN2000, 5) ||
        !WhDbgQueryDebugFilterState(WK_DP_IHVDRIVER, 5) ||
        WhDbgQueryDebugFilterState(WK_DP_IHVDRIVER, 6) ||
        !WhDbgQueryDebugFilterState(WK_DP_SYSTEM, 3) ||
        WhDbgQueryDebugFilterState(WK_DP_SMSS, 3)) ++failures;
    {
        ULONG delivered = callbackCalls;
        expect("callback 7", "callback %u", 7U);
        ++checks;
        if (callbackCalls != ++delivered || callbackComponent != 101 || callbackLevel != 3 ||
            callbackBytes != 10 || memcmp(callbackText, "callback 7", 10)) ++failures;
        if (WhDbgSetDebugFilterState(WK_DP_IHVDRIVER, 0, TRUE) != STATUS_SUCCESS) ++failures;
        expectEx(1, "prefix: error", "prefix: ", WK_DP_IHVDRIVER, 0, "%s", "error");
        ++checks;
        if (callbackCalls != ++delivered || callbackComponent != WK_DP_IHVDRIVER ||
            callbackLevel != 0 || callbackBytes != 13 ||
            memcmp(callbackText, "prefix: error", 13)) ++failures;
        expectEx(0, "", NULL, WK_DP_IHVDRIVER, 6, "%s", "filtered");
        WhLog("internal");
        expectOutput("internal", "WhLog");
        ++checks;
        if (callbackCalls != delivered) ++failures;
    }
    printf("hlog_test: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
