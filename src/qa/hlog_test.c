/* Host test of the driver host's log formatter, src/host/hlog.c (WhLogV,
 * which DbgPrint and the host's own log lines go through): built 32-bit, as
 * the host is, so that long is the 32-bit ULONG of the targets and a 64-bit
 * argument takes two stack slots as it does there. host.h is
 * replaced by the few declarations hlog.c takes from it; the debug port and
 * the interrupt mask are no-ops, and the ring is read back with WhLogCopy.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define WINWDM_HOST_H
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
static void WkCcOutByte(unsigned short port, unsigned char v) { (void)port; (void)v; }
static ULONG WkCcSaveDisable(void) { return 0; }
static void WkCcRestore(ULONG flags) { (void)flags; }
void WhLog(const char *format, ...);
void WhLogV(const char *format, va_list args);
void WhLogWide(const char *prefix, PCWSTR text, ULONG chars);
ULONG WhLogCopy(PCHAR buffer, ULONG capacity);

#include "../host/hlog.c"

static int checks, failures;
static ULONG mark;

static void expect(const char *want, const char *format, ...)
{
    char got[256];
    ULONG n;
    va_list args;
    va_start(args, format);
    WhLogV(format, args);
    va_end(args);
    n = ringHead - mark;
    if (n >= sizeof(got)) n = sizeof(got) - 1;
    memcpy(got, ring + mark, n);
    got[n] = 0;
    mark = ringHead;
    ++checks;
    if (strcmp(got, want)) { ++failures; printf("FAIL %-16s gave \"%s\", want \"%s\"\n", format, got, want); }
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
    expect("5 9", "%llu %u", 5ULL, 9UL);
    expect("18446744073709551615", "%llu", 18446744073709551615ULL);
    expect("-9223372036854775808", "%lld", -9223372036854775807LL - 1);
    expect("-3 9", "%I64d %u", -3LL, 9UL);
    expect("123456789ABCDEF0 9", "%I64X %u", 0x123456789ABCDEF0ULL, 9UL);
    expect("0000000100000000", "%016llx", 0x100000000ULL);
    expect("4294967296 x", "%llu %c", 4294967296ULL, 'x');
    expect("x=%", "x=%%");
    expect("?", "%q");
    expect("end?", "end%");
    expect("end?", "end%l");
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
    expect("\r\n", "\n");
    printf("hlog_test: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
