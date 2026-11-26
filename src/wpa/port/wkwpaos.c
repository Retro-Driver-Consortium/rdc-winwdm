/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkwpaint.h"
#include <wincrypt.h>
#include <limits.h>

void *os_malloc(size_t n) { return LocalAlloc(LMEM_FIXED, n ? n : 1); }
void *os_zalloc(size_t n) { return LocalAlloc(LMEM_FIXED | LMEM_ZEROINIT, n ? n : 1); }
void os_free(void *p) { if (p) LocalFree((HLOCAL) p); }
void *os_realloc(void *p, size_t n)
{
    if (!p)
        return os_malloc(n);
    if (!n) {
        os_free(p);
        return NULL;
    }
    return LocalReAlloc((HLOCAL) p, n, LMEM_MOVEABLE);
}
void *os_memcpy(void *d, const void *s, size_t n) { return memcpy(d, s, n); }
void *os_memmove(void *d, const void *s, size_t n) { return memmove(d, s, n); }
void *os_memset(void *d, int c, size_t n) { return memset(d, c, n); }
int os_memcmp(const void *a, const void *b, size_t n) { return memcmp(a, b, n); }
size_t os_strlen(const char *s) { return strlen(s); }
int os_strcmp(const char *a, const char *b) { return strcmp(a, b); }
int os_strncmp(const char *a, const char *b, size_t n) { return strncmp(a, b, n); }
char *os_strchr(const char *s, int c) { return strchr(s, c); }
char *os_strrchr(const char *s, int c) { return strrchr(s, c); }
char *os_strstr(const char *s, const char *t) { return strstr(s, t); }
void *os_memdup(const void *s, size_t n)
{
    void *p = os_malloc(n);
    if (p && n)
        memcpy(p, s, n);
    return p;
}
char *os_strdup(const char *s) { return s ? os_memdup(s, strlen(s) + 1) : NULL; }
size_t os_strlcpy(char *d, const char *s, size_t n)
{
    size_t len = strlen(s), count = len;
    if (n) {
        if (count >= n)
            count = n - 1;
        memcpy(d, s, count);
        d[count] = 0;
    }
    return len;
}
static unsigned char fold(unsigned char c)
{ return c >= 'A' && c <= 'Z' ? (unsigned char) (c + 'a' - 'A') : c; }
int os_strncasecmp(const char *a, const char *b, size_t n)
{
    unsigned char x, y;
    while (n--) {
        x = fold((unsigned char) *a++);
        y = fold((unsigned char) *b++);
        if (x != y || !x)
            return (int) x - y;
    }
    return 0;
}
int os_strcasecmp(const char *a, const char *b)
{ return os_strncasecmp(a, b, (size_t) -1); }
int os_memcmp_const(const void *a, const void *b, size_t n)
{
    const unsigned char *x = a, *y = b;
    unsigned char diff = 0;
    while (n--)
        diff |= *x++ ^ *y++;
    return diff;
}
int os_snprintf(char *buf, size_t n, const char *format, ...)
{
    va_list args;
    int result;
    va_start(args, format);
    result = vsnprintf(buf, n, format, args);
    va_end(args);
    if (n)
        buf[n - 1] = 0;
    return result;
}

void os_sleep(os_time_t sec, os_time_t usec)
{
    unsigned long long ms;
    if (sec < 0 || usec < 0)
        return;
    ms = (unsigned long long) sec * 1000 + (unsigned long) usec / 1000;
    while (ms >= 0xfffffffeUL) {
        Sleep(0xfffffffeUL);
        ms -= 0xfffffffeUL;
    }
    Sleep((DWORD) ms);
}
int os_get_time(struct os_time *t)
{
    SYSTEMTIME st;
    FILETIME ft;
    long long ticks;
    GetSystemTime(&st);
    if (!SystemTimeToFileTime(&st, &ft))
        return -1;
    ticks = ((long long) ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    ticks -= 116444736000000000LL;
    if (ticks / 10000000 > LONG_MAX || ticks / 10000000 < LONG_MIN)
        return -1;
    t->sec = (os_time_t) (ticks / 10000000);
    t->usec = (os_time_t) ((ticks % 10000000) / 10);
    if (t->usec < 0) {
        if (t->sec == LONG_MIN)
            return -1;
        --t->sec;
        t->usec += 1000000;
    }
    return 0;
}
int os_get_reltime(struct os_reltime *t)
{
    static LONG lock;
    static DWORD previous;
    static unsigned long long high;
    DWORD now;
    unsigned long long ms;
    while (InterlockedExchange(&lock, 1))
        Sleep(0);
    now = GetTickCount();
    if (now < previous)
        high += 0x100000000ULL;
    previous = now;
    ms = high + now;
    t->sec = (os_time_t) (ms / 1000);
    t->usec = (os_time_t) ((ms % 1000) * 1000);
    InterlockedExchange(&lock, 0);
    return 0;
}
static int leap(int y) { return y % 4 == 0 && (y % 100 != 0 || y % 400 == 0); }
static int month_days(int y, int m)
{
    static const unsigned char days[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    return days[m - 1] + (m == 2 && leap(y));
}
int os_mktime(int y, int m, int d, int h, int min, int sec, os_time_t *t)
{
    long long days = 0, value;
    int i;
    if (!t || y < 1901 || y > 2038 || m < 1 || m > 12 || d < 1 ||
        d > month_days(y, m) || h < 0 || h > 23 || min < 0 || min > 59 ||
        sec < 0 || sec > 60)
        return -1;
    if (y >= 1970) {
        for (i = 1970; i < y; ++i)
            days += 365 + leap(i);
    } else {
        for (i = y; i < 1970; ++i)
            days -= 365 + leap(i);
    }
    for (i = 1; i < m; ++i)
        days += month_days(y, i);
    value = ((days + d - 1) * 24 + h) * 3600 + min * 60 + sec;
    if (value > LONG_MAX || value < LONG_MIN)
        return -1;
    *t = (os_time_t) value;
    return 0;
}
int os_gmtime(os_time_t t, struct os_tm *tm)
{
    long days, remainder;
    int n;
    if (!tm)
        return -1;
    days = t / 86400;
    remainder = t % 86400;
    if (remainder < 0) {
        --days;
        remainder += 86400;
    }
    tm->sec = (int) (remainder % 60);
    tm->min = (int) ((remainder / 60) % 60);
    tm->hour = (int) (remainder / 3600);
    tm->year = 1970;
    while (days < 0) {
        --tm->year;
        days += 365 + leap(tm->year);
    }
    while (days >= (n = 365 + leap(tm->year))) {
        days -= n;
        ++tm->year;
    }
    tm->month = 1;
    while (days >= (n = month_days(tm->year, tm->month))) {
        days -= n;
        ++tm->month;
    }
    tm->day = (int) days + 1;
    return 0;
}

/* Runtime binding keeps systems without CryptoAPI loadable. No alternate
 * entropy source is used for keys. The provider lives for this process. */
int os_get_random(unsigned char *buf, size_t len)
{
    typedef BOOL (WINAPI *acquire_fn)(HCRYPTPROV *, LPCSTR, LPCSTR, DWORD, DWORD);
    typedef BOOL (WINAPI *random_fn)(HCRYPTPROV, DWORD, BYTE *);
    typedef BOOL (WINAPI *release_fn)(HCRYPTPROV, DWORD);
    static LONG lock;
    static int tried;
    static HCRYPTPROV provider;
    static random_fn generate;
    static release_fn release;
    static HMODULE module;
    acquire_fn acquire;
    int result = -1;
    while (InterlockedExchange(&lock, 1))
        Sleep(0);
    if (!tried) {
        tried = 1;
        module = LoadLibraryA("ADVAPI32.DLL");
        if (module) {
            /* FARPROC and these Win32 function pointers have the same ABI. */
            FARPROC proc = GetProcAddress(module, "CryptAcquireContextA");
            memcpy(&acquire, &proc, sizeof(acquire));
            proc = GetProcAddress(module, "CryptGenRandom");
            memcpy(&generate, &proc, sizeof(generate));
            proc = GetProcAddress(module, "CryptReleaseContext");
            memcpy(&release, &proc, sizeof(release));
            if (!acquire || !generate || !release ||
                !acquire(&provider, NULL, NULL, PROV_RSA_FULL, CRYPT_VERIFYCONTEXT)) {
                provider = 0;
                FreeLibrary(module);
                module = NULL;
            }
        }
    }
    if (provider && generate(provider, (DWORD) len, buf)) {
        result = 0;
        WkWpaPortInfo(0, WKWPA_INFO_NO_RANDOM);
    } else {
        if (provider) {
            release(provider, 0);
            provider = 0;
        }
        if (module) {
            FreeLibrary(module);
            module = NULL;
        }
        tried = 0;                      /* asked afresh at the next call; never another source */
        WkWpaPortInfo(WKWPA_INFO_NO_RANDOM, 0);
    }
    InterlockedExchange(&lock, 0);
    return result;
}
unsigned long os_random(void)
{
    unsigned long value;
    /* Scheduling jitter only; upstream never uses os_random for key material. */
    if (os_get_random((unsigned char *) &value, sizeof(value)))
        value = GetTickCount();
    return value;
}
int os_program_init(void) { return 0; }
void os_program_deinit(void) { }
int os_daemonize(const char *file) { (void) file; return -1; }
void os_daemonize_terminate(const char *file) { (void) file; }
char *os_rel2abs_path(const char *path) { return os_strdup(path); }
int os_setenv(const char *name, const char *value, int overwrite)
{ (void) name; (void) value; (void) overwrite; return -1; }
int os_unsetenv(const char *name) { (void) name; return -1; }
int os_exec(const char *program, const char *arg, int wait)
{ (void) program; (void) arg; (void) wait; return -1; }
int os_fdatasync(FILE *stream) { return fflush(stream); }
int os_file_exists(const char *path)
{
    DWORD attr = GetFileAttributesA(path);
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}
char *os_readfile(const char *path, size_t *length)
{
    HANDLE file;
    DWORD size, high, done, pos = 0;
    char *buf = NULL;
    if (!length)
        return NULL;
    *length = 0;
    file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (file == INVALID_HANDLE_VALUE)
        return NULL;
    size = GetFileSize(file, &high);
    if (size != INVALID_FILE_SIZE && !high) {
        buf = os_malloc((size_t) size + 1);
        if (buf) {
            while (pos < size) {
                if (!ReadFile(file, buf + pos, size - pos, &done, NULL) || !done)
                    break;
                pos += done;
            }
            if (pos != size) {
                os_free(buf);
                buf = NULL;
            } else {
                buf[size] = 0;
                *length = size;
            }
        }
    }
    CloseHandle(file);
    return buf;
}
