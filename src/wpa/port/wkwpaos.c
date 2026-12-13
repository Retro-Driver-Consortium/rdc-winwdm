/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkwpaint.h"
#include <wincrypt.h>
#include <limits.h>
#include "crypto/sha256.h"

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

#define RANDOM_SAMPLES 512
#define RANDOM_DISTINCT 4

typedef BOOL (WINAPI *counter_fn)(LARGE_INTEGER *);
typedef BOOL (WINAPI *acquire_fn)(HCRYPTPROV *, LPCSTR, LPCSTR, DWORD, DWORD);
typedef BOOL (WINAPI *random_fn)(HCRYPTPROV, DWORD, BYTE *);
typedef BOOL (WINAPI *release_fn)(HCRYPTPROV, DWORD);

static LONG random_lock;
static HMODULE crypto_module;
static HCRYPTPROV provider;
static random_fn generate;
static release_fn release;
static int crypto_absent;
static struct {
    int seeded;
    unsigned char key[SHA256_MAC_LEN], value[SHA256_MAC_LEN];
} drbg;

static void close_provider(void)
{
    if (provider)
        release(provider, 0);
    if (crypto_module)
        FreeLibrary(crypto_module);
    provider = 0;
    crypto_module = NULL;
    generate = NULL;
    release = NULL;
}

/* Keep the optional entry points out of the Win32 import tables. FARPROC
 * and these Win32 function pointers have the same ABI. */
static int open_provider(void)
{
    acquire_fn acquire;
    FARPROC proc;

    crypto_module = LoadLibraryA("ADVAPI32.DLL");
    if (!crypto_module)
        return -1;
    proc = GetProcAddress(crypto_module, "CryptAcquireContextA");
    memcpy(&acquire, &proc, sizeof(acquire));
    proc = GetProcAddress(crypto_module, "CryptGenRandom");
    memcpy(&generate, &proc, sizeof(generate));
    proc = GetProcAddress(crypto_module, "CryptReleaseContext");
    memcpy(&release, &proc, sizeof(release));
    if (!generate && !acquire && !release) {
        crypto_absent = 1;
        close_provider();
        return 0;
    }
    if (!generate || !acquire || !release ||
        !acquire(&provider, NULL, NULL, PROV_RSA_FULL, CRYPT_VERIFYCONTEXT)) {
        provider = 0;
        close_provider();
        return -1;
    }
    return 0;
}

/* FIPS 180-4 sections 4.1.2, 4.2.2 and 6.2. Keep compression scratch
 * in one object so it can be erased along with the hash and HMAC state. */
struct legacy_sha256 {
    u32 state[8];
    unsigned char block[64];
    u64 bytes;
    unsigned used;
};

static u32 legacy_ror(u32 word, unsigned shift)
{
    return (word >> shift) | (word << (32 - shift));
}

static void legacy_sha256_block(struct legacy_sha256 *hash)
{
    static const u32 constants[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5,
        0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
        0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
        0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7,
        0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
        0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
        0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5,
        0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
        0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
    };
    struct {
        u32 schedule[64], work[8], x, y, t1, t2;
    } scratch;
    u32 *w = scratch.schedule, *v = scratch.work;
    const unsigned char *p = hash->block;
    unsigned i;

    for (i = 0; i < 16; ++i, p += 4)
        w[i] = ((u32) p[0] << 24) | ((u32) p[1] << 16) | ((u32) p[2] << 8) | p[3];
    for (; i < 64; ++i) {
        scratch.x = w[i - 15];
        scratch.y = w[i - 2];
        w[i] = w[i - 16] + w[i - 7] +
               (legacy_ror(scratch.x, 7) ^ legacy_ror(scratch.x, 18) ^ (scratch.x >> 3)) +
               (legacy_ror(scratch.y, 17) ^ legacy_ror(scratch.y, 19) ^ (scratch.y >> 10));
    }
    memcpy(v, hash->state, sizeof(scratch.work));
    for (i = 0; i < 64; ++i) {
        scratch.x = v[0];
        scratch.y = v[4];
        scratch.t1 = v[7] + constants[i] + w[i] +
                     (legacy_ror(scratch.y, 6) ^ legacy_ror(scratch.y, 11) ^ legacy_ror(scratch.y, 25)) +
                     ((scratch.y & v[5]) ^ (~scratch.y & v[6]));
        scratch.t2 = (legacy_ror(scratch.x, 2) ^ legacy_ror(scratch.x, 13) ^ legacy_ror(scratch.x, 22)) +
                     ((scratch.x & v[1]) ^ (scratch.x & v[2]) ^ (v[1] & v[2]));
        v[7] = v[6]; v[6] = v[5]; v[5] = v[4];
        v[4] = v[3] + scratch.t1;
        v[3] = v[2]; v[2] = v[1]; v[1] = v[0];
        v[0] = scratch.t1 + scratch.t2;
    }
    for (i = 0; i < 8; ++i)
        hash->state[i] += v[i];
    forced_memzero(&scratch, sizeof(scratch));
}

static void legacy_sha256_init(struct legacy_sha256 *hash)
{
    static const u32 initial[8] = {
        0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
        0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19
    };

    memcpy(hash->state, initial, sizeof(initial));
    hash->bytes = 0;
    hash->used = 0;
}

static int legacy_sha256_add(struct legacy_sha256 *hash, const void *data, size_t size)
{
    const unsigned char *bytes = data;

    if (hash->used >= sizeof(hash->block))
        return -1;
    hash->bytes += size;
    while (size) {
        size_t n = sizeof(hash->block) - hash->used;
        if (n > size)
            n = size;
        memcpy(hash->block + hash->used, bytes, n);
        hash->used += n;
        if (hash->used == sizeof(hash->block)) {
            legacy_sha256_block(hash);
            hash->used = 0;
        }
        bytes += n;
        size -= n;
    }
    return 0;
}

static void legacy_put_be32(unsigned char *out, u32 word)
{
    out[0] = (unsigned char) (word >> 24);
    out[1] = (unsigned char) (word >> 16);
    out[2] = (unsigned char) (word >> 8);
    out[3] = (unsigned char) word;
}

static int legacy_sha256_finish(struct legacy_sha256 *hash, unsigned char *out)
{
    unsigned i;

    if (hash->used >= sizeof(hash->block))
        return -1;
    hash->block[hash->used++] = 0x80;
    if (hash->used > 56) {
        memset(hash->block + hash->used, 0, sizeof(hash->block) - hash->used);
        legacy_sha256_block(hash);
        hash->used = 0;
    }
    memset(hash->block + hash->used, 0, 56 - hash->used);
    legacy_put_be32(hash->block + 56, (u32) (hash->bytes >> 29));
    legacy_put_be32(hash->block + 60, (u32) (hash->bytes << 3));
    legacy_sha256_block(hash);
    for (i = 0; i < 8; ++i)
        legacy_put_be32(out + i * 4, hash->state[i]);
    return 0;
}

static int is_win95_rtm(HMODULE kernel)
{
    typedef BOOL (WINAPI *version_fn)(OSVERSIONINFOA *);
    FARPROC proc = GetProcAddress(kernel, "GetVersionExA");
    version_fn query;
    OSVERSIONINFOA version;
    const char *suffix;

    memcpy(&query, &proc, sizeof(query));
    if (!query)
        return 0;
    memset(&version, 0, sizeof(version));
    version.dwOSVersionInfoSize = sizeof(version);
    if (!query(&version) || version.dwPlatformId != VER_PLATFORM_WIN32_WINDOWS ||
        version.dwMajorVersion != 4 || version.dwMinorVersion != 0 ||
        LOWORD(version.dwBuildNumber) != 950)
        return 0;
    /* A CSD suffix can distinguish a later edition with the same build. */
    suffix = version.szCSDVersion;
    while (*suffix == ' ')
        ++suffix;
    return *suffix == '\0';
}

static int sample_entropy(counter_fn counter, unsigned char *seed,
                          int count_both_delays)
{
    struct legacy_sha256 hash;
    struct {
        LARGE_INTEGER before, after;
        unsigned long long distinct[RANDOM_DISTINCT], delta;
        long long previous;
    } sample;
    unsigned i, j, count = 0;
    int result = -1;

    memset(&sample, 0, sizeof(sample));
    legacy_sha256_init(&hash);
    for (i = 0; i < RANDOM_SAMPLES; ++i) {
        DWORD delay = i % 64 == 0;
        if (!counter(&sample.before) || (i && sample.before.QuadPart < sample.previous))
            goto done;
        Sleep(delay);
        if (!counter(&sample.after) || sample.after.QuadPart < sample.before.QuadPart)
            goto done;
        sample.previous = sample.after.QuadPart;
        if (legacy_sha256_add(&hash, &sample.before.QuadPart, sizeof(sample.before.QuadPart)) ||
            legacy_sha256_add(&hash, &sample.after.QuadPart, sizeof(sample.after.QuadPart)))
            goto done;
        sample.delta = (unsigned long long) sample.after.QuadPart -
                       (unsigned long long) sample.before.QuadPart;
        /* On 95 RTM this is a gross-failure check across both delays. */
        if ((!delay || count_both_delays) && sample.delta && count < RANDOM_DISTINCT) {
            for (j = 0; j < count && sample.distinct[j] != sample.delta; ++j)
                ;
            if (j == count)
                sample.distinct[count++] = sample.delta;
        }
    }
    if (count >= RANDOM_DISTINCT)
        result = legacy_sha256_finish(&hash, seed);
done:
    forced_memzero(&hash, sizeof(hash));
    forced_memzero(&sample, sizeof(sample));
    return result;
}

/* RFC 2104 with the DRBG's fixed 32-byte key. Consume the input before
 * writing the MAC so the caller can use V as both input and output. */
static int legacy_hmac(const unsigned char *key, const unsigned char *parts[],
                       const size_t *sizes, unsigned count, unsigned char *out)
{
    struct {
        struct legacy_sha256 hash;
        unsigned char pad[64], inner[SHA256_MAC_LEN];
    } scratch;
    unsigned i;
    int result = -1;

    for (i = 0; i < sizeof(scratch.pad); ++i)
        scratch.pad[i] = (i < SHA256_MAC_LEN ? key[i] : 0) ^ 0x36;
    legacy_sha256_init(&scratch.hash);
    if (legacy_sha256_add(&scratch.hash, scratch.pad, sizeof(scratch.pad)))
        goto done;
    for (i = 0; i < count; ++i)
        if (legacy_sha256_add(&scratch.hash, parts[i], sizes[i]))
            goto done;
    if (legacy_sha256_finish(&scratch.hash, scratch.inner))
        goto done;

    for (i = 0; i < sizeof(scratch.pad); ++i)
        scratch.pad[i] ^= 0x36 ^ 0x5c;
    legacy_sha256_init(&scratch.hash);
    if (legacy_sha256_add(&scratch.hash, scratch.pad, sizeof(scratch.pad)) ||
        legacy_sha256_add(&scratch.hash, scratch.inner, sizeof(scratch.inner)))
        goto done;
    result = legacy_sha256_finish(&scratch.hash, out);
done:
    forced_memzero(&scratch, sizeof(scratch));
    return result;
}

static int drbg_advance(void)
{
    const unsigned char *value = drbg.value;
    const size_t size = sizeof(drbg.value);

    return legacy_hmac(drbg.key, &value, &size, 1, drbg.value);
}

/* One round of SP 800-90A HMAC_DRBG_Update. */
static int drbg_update(unsigned char separator, const unsigned char *seed)
{
    const unsigned char *parts[] = { drbg.value, &separator, seed };
    const size_t sizes[] = { sizeof(drbg.value), 1, SHA256_MAC_LEN };
    int result;

    result = legacy_hmac(drbg.key, parts, sizes, seed ? 3 : 2, drbg.key);
    if (!result)
        result = drbg_advance();
    return result;
}

static int fallback_random(unsigned char *buf, size_t len)
{
    HMODULE kernel = LoadLibraryA("KERNEL32.DLL");
    counter_fn counter;
    FARPROC proc;
    unsigned char seed[SHA256_MAC_LEN];
    int result = -1;

    if (!kernel)
        goto done;
    proc = GetProcAddress(kernel, "QueryPerformanceCounter");
    memcpy(&counter, &proc, sizeof(counter));
    if (!counter || sample_entropy(counter, seed, is_win95_rtm(kernel)))
        goto done;
    if (!drbg.seeded) {
        memset(drbg.value, 1, sizeof(drbg.value));
        drbg.seeded = 1;
    }
    if (drbg_update(0, seed) || drbg_update(1, seed))
        goto done;
    while (len) {
        size_t n = len < sizeof(drbg.value) ? len : sizeof(drbg.value);
        if (drbg_advance())
            goto done;
        memcpy(buf, drbg.value, n);
        buf += n;
        len -= n;
    }
    result = drbg_update(0, NULL);
done:
    if (kernel)
        FreeLibrary(kernel);
    forced_memzero(seed, sizeof(seed));
    if (result)
        forced_memzero(&drbg, sizeof(drbg));
    return result;
}

static int random_bytes(unsigned char *buf, size_t len, const char **source)
{
    int result = -1;

    if (!len)
        return 0;
    if ((size_t) (DWORD) len != len)
        return -1;
    while (InterlockedExchange(&random_lock, 1))
        Sleep(0);
    if (!provider && !crypto_absent && open_provider())
        goto done;
    if (crypto_absent) {
        result = fallback_random(buf, len);
        if (!result && source)
            *source = "legacy timing fallback";
    } else if (generate(provider, (DWORD) len, buf)) {
        result = 0;
        if (source)
            *source = "CryptoAPI";
    } else {
        close_provider();
    }
done:
    if (result) {
        forced_memzero(buf, len);
        WkWpaPortInfo(WKWPA_INFO_NO_RANDOM, 0);
    } else {
        WkWpaPortInfo(0, WKWPA_INFO_NO_RANDOM);
    }
    InterlockedExchange(&random_lock, 0);
    return result;
}

int os_get_random(unsigned char *buf, size_t len)
{
    return random_bytes(buf, len, NULL);
}

unsigned long os_random(void)
{
    unsigned long value;
    /* Scheduling jitter only; upstream never uses os_random for key material. */
    if (os_get_random((unsigned char *) &value, sizeof(value)))
        value = GetTickCount();
    return value;
}
int os_program_init(void)
{
    unsigned char probe;
    const char *source = "unavailable";

    /* Open and WEP networks can still run if the probe fails. */
    random_bytes(&probe, sizeof(probe), &source);
    forced_memzero(&probe, sizeof(probe));
    WkWpaTrace("random source", source, 0, 0, 0);
    return 0;
}
void os_program_deinit(void)
{
    while (InterlockedExchange(&random_lock, 1))
        Sleep(0);
    close_provider();
    crypto_absent = 0;
    forced_memzero(&drbg, sizeof(drbg));
    InterlockedExchange(&random_lock, 0);
}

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
