/* RTTEST.EXE - test of the run time in src/rt (design record 0023): the
 * string and conversion functions, the formatter, the console start-up's
 * argument splitting, the compiler's 64-bit and floating-point helpers, the
 * streams and the folder functions. Built twice: as a Win32 console program
 * linked with the run time alone (mk/gui.mk, build/RTTEST.EXE), and for
 * make check with the host's compiler (WK_RT_HOST, build/rt_test), the run
 * time's portable files under renamed names (qa/rt_host) and POSIX files in
 * place of KERNEL32's, without the folder functions and with the host's
 * arithmetic. Its files are made in the current folder and removed. Prints
 * one line per failure and a count; exits with the number of failures.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_RT_HOST
#include <windows.h>
#else
#include <ctype.h>
#endif
#include <math.h>
#include "wkrt.h"

static int checks, failures;

static void check(int ok, const char *what, int line)
{
    ++checks;
    if (!ok) { ++failures; printf("FAIL line %d: %s\n", line, what); }
}
#define CHECK(x) check((x) != 0, #x, __LINE__)

static int formats(const char *want, const char *format, ...)
{
    char got[256];
    va_list a;
    int n;
    va_start(a, format);
    n = vsprintf(got, format, a);
    va_end(a);
    if (strcmp(got, want) || n != (int)strlen(want)) {
        printf("  format \"%s\": got \"%s\" (%d), want \"%s\"\n", format, got, n, want);
        return 0;
    }
    return 1;
}

static void strings(void)
{
    char b[64], *end;
    CHECK(strlen("") == 0 && strlen("abc") == 3);
    CHECK(!strcmp(strcpy(b, "abc"), "abc") && !strcmp(strcat(b, "de"), "abcde"));
    CHECK(strcmp("abc", "abd") < 0 && strcmp("abd", "abc") > 0 && strcmp("ab", "abc") < 0);
    CHECK(strcmp("\x80", "a") > 0);
    CHECK(strncmp("abcx", "abcy", 3) == 0 && strncmp("abcx", "abcy", 4) < 0 && strncmp("a", "a", 9) == 0);
    CHECK(stricmp("SetUp.EXE", "setup.exe") == 0 && stricmp("a", "B") < 0 && stricmp("[386ENH]", "[386Enh]") == 0);
    CHECK(strnicmp("WDMHOSTx", "wdmhosty", 7) == 0 && strnicmp("ab", "AC", 2) < 0);
    strcpy(b, "a.b.c");
    CHECK(strchr(b, '.') == b + 1 && strrchr(b, '.') == b + 3 && strchr(b, 'z') == NULL && strrchr(b, 'z') == NULL);
    CHECK(strchr(b, 0) == b + 5 && strrchr(b, 0) == b + 5);
    CHECK(strstr(b, "b.c") == b + 2 && strstr(b, "x") == NULL && strstr(b, "") == b);
    memset(b, 'x', 10); b[10] = 0;
    CHECK(!strcmp(b, "xxxxxxxxxx"));
    strcpy(b, "0123456789");
    memmove(b + 2, b, 5);
    CHECK(!memcmp(b, "0101234789", 10));
    strcpy(b, "0123456789");
    memmove(b, b + 2, 5);
    CHECK(!memcmp(b, "2345656789", 10));
    CHECK(memcmp("ab", "ac", 2) < 0 && memcmp("ab", "ab", 2) == 0 && memchr("abc", 'c', 3) != NULL && memchr("abc", 'c', 2) == NULL);
    CHECK(toupper('a') == 'A' && toupper('Z') == 'Z' && toupper('1') == '1');
    CHECK(strtoul("0x1F", NULL, 0) == 31 && strtoul("017", NULL, 0) == 15 && strtoul("17", NULL, 0) == 17);
    CHECK(strtoul("ff", NULL, 16) == 255 && strtoul("  42z", &end, 10) == 42 && *end == 'z');
    CHECK(strtoul("4294967295", NULL, 10) == 0xFFFFFFFFUL && strtoul("4294967296", NULL, 10) == 0xFFFFFFFFUL);
    CHECK(strtoul("zz", &end, 10) == 0 && !strcmp(end, "zz"));
    CHECK(atoi("-12") == -12 && atol(" 48000") == 48000L && abs(-5) == 5 && abs(5) == 5);
}

static void formatter(void)
{
    char b[64];
    CHECK(formats("7 -7 4294967295 ff FF", "%d %d %lu %x %X", 7, -7, 0xFFFFFFFFUL, 255, 255));
    CHECK(formats("0000beef 0000BEEF 00ab", "%08lx %08lX %04x", 0xBEEFUL, 0xBEEFUL, 0xAB));
    CHECK(formats("-2147483648 2147483647", "%ld %ld", (long)0x80000000UL, 0x7FFFFFFFL));
    CHECK(formats("[  ab][ab  ][  -3][-003][ 5][+5]", "[%4s][%-4s][%4d][%04d][% d][%+d]", "ab", "ab", -3, -3, 5, 5));
    CHECK(formats("[abc][  x][7]", "[%.3s][%*c][%c]", "abcdef", 3, 'x', '7'));
    CHECK(formats("100% 0 (null)", "100%% %u %s", 0, (char *)NULL));
    CHECK(formats("0012ABCD", "%p", (void *)0x12ABCDUL));
    CHECK(sprintf(b, "%s%s\r\n", "", "device=X") == 10 && !strcmp(b, "device=X\r\n"));
}

static void helpers(void)
{
    volatile unsigned long long a = 0x123456789ABCDEF0ULL, b = 0x100000003ULL, c = 1000, d = 0xFEDCBA987ULL;
    volatile long long s = -1000000000000LL, t = 7;
    volatile unsigned shift = 36;
    volatile double x = 2.9, y = -2.9, z = 0.5;
    int i;
    CHECK(a / c == 0x123456789ABCDEF0ULL / 1000 && a % c == 0x123456789ABCDEF0ULL % 1000);
    CHECK(a / d == 0x123456789ABCDEF0ULL / 0xFEDCBA987ULL && a % d == 0x123456789ABCDEF0ULL % 0xFEDCBA987ULL);
    CHECK(a / b == 0x123456789ABCDEF0ULL / 0x100000003ULL && a % b == 0x123456789ABCDEF0ULL % 0x100000003ULL);
    CHECK(a / 0xFFFFFFFFFFFFFFFFULL == 0 && 0xFFFFFFFFFFFFFFFFULL / b == 0xFFFFFFFFFFFFFFFFULL / 0x100000003ULL);
    CHECK(a * c == 0x123456789ABCDEF0ULL * 1000 && a * b == 0x123456789ABCDEF0ULL * 0x100000003ULL);
    CHECK((a << shift) == (0x123456789ABCDEF0ULL << 36) && (c << shift) == (1000ULL << 36) && (c << (shift - 30)) == 64000);
    CHECK(s / t == -1000000000000LL / 7 && s % t == -1000000000000LL % 7);
    CHECK(s / -t == -1000000000000LL / -7 && (-s) % (-t) == 1000000000000LL % -7);
    i = (int)x; CHECK(i == 2);
    i = (int)y; CHECK(i == -2);
    i = (int)(8000.0 * sin(z)); CHECK(i == 3835);
    i = (int)(8000.0 * sin(-z)); CHECK(i == -3835);
}

static int splits(const char *line, int count, const char *joined)
{
    char *argv[8], text[128], all[128];
    int n = WkSplitArgs(line, argv, text), i;
    all[0] = 0;
    for (i = 0; i < n && i < 8; ++i) { strcat(all, "["); strcat(all, argv[i]); strcat(all, "]"); }
    if (n != count || argv[n] != NULL || strcmp(all, joined)) {
        printf("  split <%s>: %d %s, want %d %s\n", line, n, all, count, joined);
        return 0;
    }
    return 1;
}

/* The rules of rtargs.c: argv[0] by its own rule, blanks, quotes, a doubled
 * quote inside quotes, and backslashes before and away from a quote. */
static void arguments(void)
{
    CHECK(splits("A.EXE", 1, "[A.EXE]"));
    CHECK(splits("  \"C:\\X Y\\A.EXE\" one\ttwo  ", 3, "[C:\\X Y\\A.EXE][one][two]"));
    CHECK(splits("C:\\A\\\"B.EXE x", 1, "[C:\\A\\B.EXE x]"));
    CHECK(splits("\"C:\\Program Files\"\\HOSTCTL.EXE tree", 2, "[C:\\Program Files\\HOSTCTL.EXE][tree]"));
    CHECK(splits("C:\\\"X Y\"\\A.EXE\t\"\" z", 3, "[C:\\X Y\\A.EXE][][z]"));
    CHECK(splits("A \"a b\" \"\" c", 4, "[A][a b][][c]"));
    CHECK(splits("A \"a\"\"b\" x\"\"y", 3, "[A][a\"b][xy]"));
    CHECK(splits("A a\\\\\"b c\" d\\e", 3, "[A][a\\b c][d\\e]"));
    CHECK(splits("A a\\\\\\\"b", 2, "[A][a\\\"b]"));
    CHECK(splits("A a\\\"b\\\" c", 3, "[A][a\"b\"][c]"));
    CHECK(WkSplitArgs("", NULL, NULL) == 0 && WkSplitArgs("  ", NULL, NULL) == 0);
}

static int tail(const char *line, const char *want)
{
    char copy[128];
    char *got;
    strcpy(copy, line);
    got = WkCmdTail(copy);
    if (strcmp(got, want)) {
        printf("  tail <%s>: <%s>, want <%s>\n", line, got, want);
        return 0;
    }
    return 1;
}

/* The windowed start-up's tail (rtargs.c, WkCmdTail): the program's name
 * ends where WkSplitArgs ends argv[0], quoted parts anywhere in it; the
 * tail is given untouched, its own quotes and backslashes kept. */
static void tails(void)
{
    CHECK(tail("A.EXE", ""));
    CHECK(tail("A.EXE install", "install"));
    CHECK(tail("\"C:\\X Y\\NTSVC.EXE\"  install", "install"));
    CHECK(tail("\"kit folder\"\\NTSVC.EXE install", "install"));
    CHECK(tail("C:\\\"X Y\"\\A.EXE\t\"a b\" c\\\"d", "\"a b\" c\\\"d"));
    CHECK(tail("  A.EXE remove ", "remove "));
    CHECK(tail("\"C:\\X Y\\A.EXE", ""));
    CHECK(tail("", ""));
}

static void streams(void)
{
    FILE *f;
    char line[64], data[1200];
    int i;
    remove("RTTEST.TXT"); remove("RTTEST.BIN"); remove("RTTEST.BN2");
    f = fopen("RTTEST.TXT", "w");
    CHECK(f != NULL);
    if (!f) return;
    CHECK(fputs("one\ntwo\n", f) == 0 && fprintf(f, "%s=%lu\n", "three", 3UL) == 8);
    CHECK(fclose(f) == 0);
    f = fopen("RTTEST.TXT", "rb");
    CHECK(f && fread(data, 1, sizeof(data), f) == 19 && !memcmp(data, "one\r\ntwo\r\nthree=3\r\n", 19) && feof(f) && !ferror(f));
    if (f) fclose(f);
    f = fopen("RTTEST.TXT", "r");
    CHECK(f && fgets(line, sizeof(line), f) && !strcmp(line, "one\n"));
    CHECK(f && fgets(line, 4, f) && !strcmp(line, "two") && fgets(line, sizeof(line), f) && !strcmp(line, "\n"));
    CHECK(f && fgets(line, sizeof(line), f) && !strcmp(line, "three=3\n") && !fgets(line, sizeof(line), f));
    if (f) fclose(f);
    for (i = 0; i < (int)sizeof(data); ++i) data[i] = (char)(i * 7);
    f = fopen("RTTEST.BIN", "wb");
    CHECK(f && fwrite(data, 1, sizeof(data), f) == sizeof(data) && fclose(f) == 0);
    f = fopen("RTTEST.BIN", "rb");
    CHECK(f && fseek(f, 0, SEEK_END) == 0 && ftell(f) == (long)sizeof(data) && fseek(f, 0, SEEK_SET) == 0);
    memset(line, 0, sizeof(line));
    CHECK(f && fread(line, 1, 10, f) == 10 && ftell(f) == 10 && !memcmp(line, data, 10));
    CHECK(f && fseek(f, 5, SEEK_CUR) == 0 && fread(line, 1, 1, f) == 1 && line[0] == data[15]);
    CHECK(f && fread(data, 1, sizeof(data), f) == sizeof(data) - 16);
    if (f) fclose(f);
    CHECK(rename("RTTEST.BIN", "RTTEST.BN2") == 0 && fopen("RTTEST.BIN", "rb") == NULL);
    CHECK(fopen("RTTEST.X", "a") == NULL && fopen("RTTEST.X", "r+") == NULL);
    CHECK(remove("RTTEST.BN2") == 0 && remove("RTTEST.TXT") == 0 && remove("RTTEST.TXT") == -1);
}

#ifndef WK_RT_HOST
static void folders(void)
{
    FILE *f;
    struct find_t item;
    unsigned attr, result;
    int i, found;
    rmdir("RTTEST.DIR");
    CHECK(mkdir("RTTEST.DIR") == 0);
    CHECK(mkdir("RTTEST.DIR") == -1);
    CHECK(_dos_getfileattr("RTTEST.DIR", &attr) == 0 && (attr & _A_SUBDIR));
    CHECK(_dos_getfileattr("RTTEST.DIR\\NONE", &attr) == 2);
    result = _dos_findfirst("RTTEST.DIR\\*.*", _A_RDONLY | _A_HIDDEN | _A_SYSTEM | _A_SUBDIR | _A_ARCH, &item);
    for (found = 0; !result; result = _dos_findnext(&item))
        if (strcmp(item.name, ".") && strcmp(item.name, "..")) ++found;
    _dos_findclose(&item);
    CHECK(found == 0 && result == 18);
    CHECK(access("RTTEST.DIR\\T.TXT", 0) == -1);
    f = fopen("RTTEST.DIR\\T.TXT", "wb");
    CHECK(f && fclose(f) == 0 && access("RTTEST.DIR\\T.TXT", 0) == 0);
    result = _dos_findfirst("RTTEST.DIR\\*.*", _A_RDONLY | _A_HIDDEN | _A_SYSTEM | _A_SUBDIR | _A_ARCH, &item);
    for (found = 0; !result; result = _dos_findnext(&item))
        if (!strcmp(item.name, "T.TXT")) ++found;
    _dos_findclose(&item);
    CHECK(found == 1 && result == 18);
    /* A folder entry is found only when the search asks for folders. */
    CHECK(mkdir("RTTEST.DIR\\SUB") == 0);
    for (i = 0; i < 2; ++i) {
        result = _dos_findfirst("RTTEST.DIR\\*.*", i ? _A_SUBDIR : _A_NORMAL, &item);
        for (found = 0; !result; result = _dos_findnext(&item))
            if (!strcmp(item.name, "SUB")) ++found;
        _dos_findclose(&item);
        CHECK(found == i && result == 18);
    }
    /* A search whose every entry is filtered out fails and keeps no handle. */
    result = _dos_findfirst("RTTEST.DIR\\SUB\\*.*", _A_NORMAL, &item);
    CHECK(result == 18 && item.handle == NULL);
    CHECK(rmdir("RTTEST.DIR\\SUB") == 0);
    CHECK(rename("RTTEST.DIR\\T.TXT", "RTTEST.DIR\\U.TXT") == 0 && access("RTTEST.DIR\\T.TXT", 0) == -1);
    CHECK(rmdir("RTTEST.DIR") == -1);
    CHECK(remove("RTTEST.DIR\\U.TXT") == 0 && remove("RTTEST.DIR\\U.TXT") == -1);
    CHECK(chdir("RTTEST.DIR") == 0 && chdir("..") == 0);
    CHECK(rmdir("RTTEST.DIR") == 0 && access("RTTEST.DIR", 0) == -1);
}
#endif

int main(int argc, char **argv)
{
    strings();
    formatter();
    arguments();
    tails();
    helpers();
    streams();
#ifndef WK_RT_HOST
    folders();
    CHECK(argc >= 1 && argv[argc] == NULL && strstr(argv[0], "RTTEST") != NULL);
#else
    CHECK(argc >= 1 && argv[argc] == NULL);
#endif
    if (argc > 1) {
        int i;
        for (i = 1; i < argc; ++i) printf("argv[%d]=[%s]\n", i, argv[i]);
    }
    fprintf(stderr, "rt_test: %d checks, %d failures\n", checks, failures);
    printf("rt_test: %d checks, %d failures\n", checks, failures);
    return failures;
}
