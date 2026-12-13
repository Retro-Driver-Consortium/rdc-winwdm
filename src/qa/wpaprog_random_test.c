/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;
#include "crypto/sha256.h"
#include "wkwpa.h"

#define WINAPI
#define PROV_RSA_FULL 1
#define VER_PLATFORM_WIN32_WINDOWS 1
#define VER_PLATFORM_WIN32_NT 2
#define LOWORD(value) ((uint16_t) (value))
#define CRYPT_VERIFYCONTEXT UINT32_C(0xf0000000)

typedef int BOOL;
typedef int32_t LONG;
typedef uint32_t DWORD;
typedef unsigned char BYTE;
typedef const char *LPCSTR;
typedef unsigned HCRYPTPROV;
typedef void (*FARPROC)(void);
typedef char *HMODULE;
typedef struct { long long QuadPart; } LARGE_INTEGER;
typedef struct {
    DWORD dwOSVersionInfoSize, dwMajorVersion, dwMinorVersion;
    DWORD dwBuildNumber, dwPlatformId;
    char szCSDVersion[128];
} OSVERSIONINFOA;

static char advapi_handle, kernel_handle;
#define ADVAPI (&advapi_handle)
#define KERNEL (&kernel_handle)

enum clock_mode { JITTER, FROZEN, FIXED_DELTA, THREE_DELTAS, SHORT_FIXED, BACKWARD, FAILED };
static enum clock_mode clock_mode;
/* Each entry counts one Sleep(1) interval. Null uses the clock mode above. */
static const unsigned *long_deltas;
static int version_export, fail_version;
static unsigned version_queries;
static OSVERSIONINFOA host_version;
static int advapi, acquire_export, generate_export, release_export, counter_export;
static int fail_acquire, fail_generate;
static unsigned advapi_refs, kernel_refs, acquisitions, generations, releases;
static unsigned counters, sleeps, long_sleeps, traces;
static unsigned long info;
static unsigned thread_reads, tick_reads, hash_finishes, fail_finish;
static unsigned hmac_wipes, compression_wipes, sampler_wipes, hash_wipes, seed_wipes;
static size_t hmac_size, compression_size, sampler_size, hash_size;
static unsigned char *in_flight;
static FILE *trace_sink;

void wpaprog_capture_log(FILE *file);
void wpa_printf(int level, const char *fmt, ...);
void wpa_hexdump(int level, const char *title, const void *buf, size_t len);
void wpa_hexdump_key(int level, const char *title, const void *buf, size_t len);
void wpa_hexdump_ascii(int level, const char *title, const void *buf, size_t len);
void wpa_hexdump_ascii_key(int level, const char *title, const void *buf, size_t len);
extern int wpa_debug_level, wpa_debug_show_keys;
enum { DEBUG_LEVEL = 2 };
static const char *trace = "";
static long long clock_value;
static DWORD delay;

static HMODULE LoadLibraryA(const char *name)
{
    if (!strcmp(name, "ADVAPI32.DLL")) {
        if (!advapi)
            return NULL;
        ++advapi_refs;
        return ADVAPI;
    }
    assert(!strcmp(name, "KERNEL32.DLL"));
    ++kernel_refs;
    return KERNEL;
}
static void FreeLibrary(HMODULE module)
{
    unsigned *refs = module == ADVAPI ? &advapi_refs : &kernel_refs;
    assert(module && *refs);
    --*refs;
}
static BOOL acquire_context(HCRYPTPROV *p, LPCSTR name, LPCSTR service, DWORD type, DWORD flags)
{
    assert(advapi_refs && !name && !service && type == PROV_RSA_FULL && flags == CRYPT_VERIFYCONTEXT);
    ++acquisitions;
    if (fail_acquire)
        return 0;
    *p = 1;
    return 1;
}
static BOOL gen_random(HCRYPTPROV p, DWORD len, BYTE *out)
{
    assert(advapi_refs && p == 1);
    ++generations;
    memset(out, 0x37, len);
    return !fail_generate;
}
static BOOL release_context(HCRYPTPROV p, DWORD flags)
{
    assert(advapi_refs && p == 1 && !flags);
    ++releases;
    return 1;
}
static BOOL performance_counter(LARGE_INTEGER *value)
{
    unsigned n = counters++;
    if (clock_mode == FAILED && n == 7)
        return 0;
    if (clock_mode == BACKWARD && n == 7)
        clock_value -= 10;
    else if (clock_mode == FIXED_DELTA)
        clock_value += 2;
    else if (clock_mode == THREE_DELTAS)
        clock_value += (n & 1) ? 2 + sleeps % 3 : 1;
    else if (clock_mode == SHORT_FIXED)
        clock_value += 2 + ((n & 1) && delay ? sleeps % 7 : 0);
    else if (long_deltas) {
        if (!(n & 1))
            ++clock_value;
        else if (delay)
            clock_value += long_deltas[long_sleeps - 1];
        else
            clock_value += 1 + (sleeps - long_sleeps) % 2;
    } else if (clock_mode != FROZEN)
        clock_value += (n & 1) ? 2 + sleeps % 7 : 1;
    value->QuadPart = clock_value;
    return 1;
}
static BOOL version_info(OSVERSIONINFOA *version)
{
    assert(kernel_refs && version->dwOSVersionInfoSize == sizeof(*version));
    ++version_queries;
    if (fail_version)
        return 0;
    *version = host_version;
    return 1;
}

static FARPROC GetProcAddress(HMODULE module, const char *name)
{
    if (module == KERNEL) {
        assert(kernel_refs);
        if (!strcmp(name, "GetVersionExA"))
            return version_export ? (FARPROC) version_info : NULL;
        assert(!strcmp(name, "QueryPerformanceCounter"));
        return counter_export ? (FARPROC) performance_counter : NULL;
    }
    assert(module == ADVAPI && advapi_refs);
    if (!strcmp(name, "CryptAcquireContextA"))
        return acquire_export ? (FARPROC) acquire_context : NULL;
    if (!strcmp(name, "CryptGenRandom"))
        return generate_export ? (FARPROC) gen_random : NULL;
    assert(!strcmp(name, "CryptReleaseContext"));
    return release_export ? (FARPROC) release_context : NULL;
}
static void Sleep(DWORD ms)
{
    assert(ms <= 1);
    delay = ms;
    ++sleeps;
    long_sleeps += ms;
}
static DWORD GetTickCount(void) { ++tick_reads; return sleeps + 1; }
static DWORD GetCurrentThreadId(void) { ++thread_reads; return 17; }
static LONG InterlockedExchange(LONG *value, LONG next)
{
    LONG previous = *value;
    *value = next;
    return previous;
}
static void WkWpaPortInfo(unsigned long set, unsigned long clear)
{
    info = (info & ~clear) | set;
}
void WKWPA_CALL WkWpaTrace(const char *message, const char *detail,
                          unsigned long a, unsigned long b, unsigned long c)
{
    assert(!strcmp(message, "random source") && !a && !b && !c);
    ++traces;
    trace = detail;
    if (trace_sink)
        fprintf(trace_sink, "%s %s %08lx %08lx %08lx\n", message, detail, a, b, c);
}
void forced_memzero(void *ptr, size_t len)
{
    volatile unsigned char *bytes = ptr;

    if (len == hmac_size)
        ++hmac_wipes;
    if (len == compression_size)
        ++compression_wipes;
    if (len == sampler_size)
        ++sampler_wipes;
    if (len == hash_size)
        ++hash_wipes;
    if (len == SHA256_MAC_LEN)
        ++seed_wipes;
    while (len--)
        *bytes++ = 0;
}

static int fail_hash_finish(void)
{
    unsigned char sentinel[40];

    if (++hash_finishes != fail_finish)
        return 0;
    memset(sentinel, 0xa5, sizeof(sentinel));
    if (fail_finish == 1)
        assert(!memcmp(in_flight, sentinel, sizeof(sentinel)));
    else
        assert(memcmp(in_flight, sentinel, 32));
    assert(!memcmp(in_flight + 32, sentinel + 32, sizeof(sentinel) - 32));
    return 1;
}

#include "wpaprog_random_under_test.h"

static void reset_clock(void)
{
    counters = sleeps = long_sleeps = delay = 0;
    clock_mode = JITTER;
    clock_value = (1LL << 32) - 63;
}

static void no_crypto_exports(void)
{
    acquire_export = generate_export = release_export = 0;
}

static void expect_wiped_state(void)
{
    const unsigned char zero[sizeof(drbg)] = {0};
    assert(!memcmp(&drbg, zero, sizeof(drbg)));
}

static void reset(void)
{
    os_program_deinit();
    assert(!advapi_refs && !kernel_refs);
    advapi = acquire_export = generate_export = release_export = counter_export = 1;
    fail_acquire = fail_generate = 0;
    long_deltas = NULL;
    version_export = 1;
    fail_version = version_queries = 0;
    memset(&host_version, 0, sizeof(host_version));
    host_version.dwMajorVersion = 4;
    host_version.dwBuildNumber = 0x040003b6;
    host_version.dwPlatformId = VER_PLATFORM_WIN32_NT;
    acquisitions = generations = releases = 0;
    reset_clock();
    traces = thread_reads = tick_reads = hash_finishes = fail_finish = 0;
    hmac_wipes = compression_wipes = sampler_wipes = hash_wipes = seed_wipes = 0;
    hmac_size = sizeof(struct legacy_sha256) + 64 + SHA256_MAC_LEN;
    compression_size = (64 + 8 + 4) * sizeof(u32);
    sampler_size = 2 * sizeof(LARGE_INTEGER) + (RANDOM_DISTINCT + 2) * sizeof(u64);
    hash_size = sizeof(struct legacy_sha256);
    trace = "";
    info = 0;
}
static void expect_failed_output(void)
{
    unsigned char buf[40], zero[sizeof(buf)] = {0};

    memset(buf, 0xa5, sizeof(buf));
    in_flight = buf;
    assert(os_get_random(buf, sizeof(buf)) == -1);
    in_flight = NULL;
    assert(!memcmp(buf, zero, sizeof(buf)));
    assert(info & WKWPA_INFO_NO_RANDOM);
    assert(!kernel_refs);
}
static void test_crypto(void)
{
    unsigned char buf[40], expected[sizeof(buf)];
    unsigned mask;

    reset();
    assert(!os_program_init());
    assert(traces == 1 && !strcmp(trace, "CryptoAPI"));
    assert(!os_get_random(buf, sizeof(buf)));
    memset(expected, 0x37, sizeof(expected));
    assert(!memcmp(buf, expected, sizeof(buf)));
    assert(acquisitions == 1 && generations == 2 && !sleeps && !counters && traces == 1);
    fail_generate = 1;
    expect_failed_output();
    assert(releases == 1 && !advapi_refs && !sleeps && !counters);
    fail_generate = 0;
    assert(!os_get_random(buf, sizeof(buf)) && !(info & WKWPA_INFO_NO_RANDOM));
    assert(acquisitions == 2 && !sleeps && !counters);
    os_program_deinit();
    assert(releases == 2 && !advapi_refs);

    reset();
    fail_acquire = 1;
    assert(!os_program_init());
    assert(traces == 1 && !strcmp(trace, "unavailable"));
    expect_failed_output();
    assert(acquisitions == 2 && !generations && !advapi_refs && !counters && !sleeps);

    for (mask = 1; mask < 7; ++mask) {
        reset();
        acquire_export = !!(mask & 1);
        generate_export = !!(mask & 2);
        release_export = !!(mask & 4);
        expect_failed_output();
        assert(!crypto_absent && !acquisitions && !counters && !sleeps && !advapi_refs);
        acquire_export = generate_export = release_export = 1;
        assert(!os_get_random(buf, sizeof(buf)) && !memcmp(buf, expected, sizeof(buf)));
        assert(acquisitions == 1 && !counters && !sleeps);
    }

    reset();
    advapi = 0;
    expect_failed_output();
    assert(!crypto_absent && !acquisitions && !counters && !sleeps);
    advapi = 1;
    no_crypto_exports();
    assert(!os_get_random(buf, sizeof(buf)) && crypto_absent && counters == 1024);
}

static void test_fallback(void)
{
    unsigned char first[49], second[49], zero[sizeof(first)] = {0};

    reset();
    no_crypto_exports();
    assert(!os_program_init());
    assert(traces == 1 && !strcmp(trace, "legacy timing fallback"));
    assert(counters == 1024 && sleeps == 512 && long_sleeps == 8);
    assert(!os_get_random(first, sizeof(first)));
    assert(counters == 2048 && sleeps == 1024 && long_sleeps == 16);
    assert(!os_get_random(second, sizeof(second)));
    assert(counters == 3072 && sleeps == 1536 && long_sleeps == 24);
    assert(!acquisitions && !generations && !advapi_refs && !kernel_refs && traces == 1);
    assert(memcmp(first, zero, sizeof(first)) && memcmp(second, zero, sizeof(second)));
    assert(memcmp(first, second, 32) && memcmp(first + 32, second + 32, 17));

    clock_mode = FROZEN;
    expect_failed_output();
    expect_wiped_state();
    clock_mode = JITTER;
    assert(!os_get_random(first, sizeof(first)) && !(info & WKWPA_INFO_NO_RANDOM));

}

static void test_bad_clocks(void)
{
    enum clock_mode mode;
    for (mode = FROZEN; mode <= FAILED; ++mode) {
        reset();
        no_crypto_exports();
        clock_mode = mode;
        expect_failed_output();
    }
    reset();
    no_crypto_exports();
    counter_export = 0;
    expect_failed_output();
    assert(!counters && !sleeps);
}

static void expect_full_batch(void)
{
    assert(counters == 1024 && sleeps == 512 && long_sleeps == 8);
}

static void reset_rtm_clock(const unsigned *series)
{
    reset();
    no_crypto_exports();
    host_version.dwPlatformId = VER_PLATFORM_WIN32_WINDOWS;
    long_deltas = series;
}

static void expect_rtm_failure(unsigned finishes)
{
    expect_failed_output();
    expect_wiped_state();
    assert(hash_finishes == finishes);
    assert(sampler_wipes == 1 && hash_wipes == 1 && seed_wipes == 1);
}

static void test_rtm_union(void)
{
    static const unsigned measured_shape[] = { 100, 101, 102, 103, 104, 105, 106, 107 };
    static const unsigned exactly_four[] = { 1, 0, 100, 100, 100, 100, 100, 101 };
    static const unsigned exactly_three[] = { 1, 0, 100, 100, 100, 100, 100, 100 };
    unsigned char buf[40], zero[sizeof(buf)] = {0};

    reset_rtm_clock(measured_shape);
    assert(!os_get_random(buf, sizeof(buf)) && memcmp(buf, zero, sizeof(buf)));
    expect_full_batch();
    assert(version_queries == 1 && !kernel_refs);

    reset_rtm_clock(exactly_four);
    strcpy(host_version.szCSDVersion, " ");
    assert(!os_get_random(buf, sizeof(buf)) && memcmp(buf, zero, sizeof(buf)));
    expect_full_batch();

    reset_rtm_clock(exactly_three);
    expect_rtm_failure(0);
    expect_full_batch();

    reset_rtm_clock(NULL);
    clock_mode = FROZEN;
    expect_rtm_failure(0);
    expect_full_batch();

    reset_rtm_clock(measured_shape);
    clock_mode = BACKWARD;
    expect_rtm_failure(0);
    assert(counters == 8 && sleeps == 4 && long_sleeps == 1);

    reset_rtm_clock(exactly_four);
    fail_finish = 1;
    expect_rtm_failure(1);
    expect_full_batch();
    assert(!hmac_wipes);

    reset_rtm_clock(measured_shape);
    host_version.dwPlatformId = VER_PLATFORM_WIN32_NT;
    expect_rtm_failure(0);
    expect_full_batch();

    reset_rtm_clock(measured_shape);
    host_version.dwMajorVersion = 5;
    expect_rtm_failure(0);
    expect_full_batch();

    reset_rtm_clock(measured_shape);
    host_version.dwBuildNumber = 0x04000457;
    expect_rtm_failure(0);
    expect_full_batch();

    reset_rtm_clock(measured_shape);
    host_version.dwMinorVersion = 10;
    expect_rtm_failure(0);
    expect_full_batch();

    reset_rtm_clock(measured_shape);
    strcpy(host_version.szCSDVersion, " A ");
    expect_rtm_failure(0);
    expect_full_batch();

    reset_rtm_clock(measured_shape);
    fail_version = 1;
    expect_rtm_failure(0);
    expect_full_batch();

    reset_rtm_clock(measured_shape);
    version_export = 0;
    expect_rtm_failure(0);
    expect_full_batch();

    reset_rtm_clock(measured_shape);
    acquire_export = generate_export = release_export = 1;
    assert(!os_get_random(buf, sizeof(buf)) && buf[0] == 0x37);
    assert(!version_queries && !counters && !sleeps);
}

static void test_sha256(void)
{
    /* The 56-byte test message requires a second padding block. */
    static const char message[] =
        "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    static const unsigned char expected[] =
        "\x24\x8d\x6a\x61\xd2\x06\x38\xb8\xe5\xc0\x26\x93\x0c\x3e\x60\x39"
        "\xa3\x3c\xe4\x59\x64\xff\x21\x67\xf6\xec\xed\xd4\x19\xdb\x06\xc1";
    struct legacy_sha256 hash;
    unsigned char out[SHA256_MAC_LEN];

    reset();
    legacy_sha256_init(&hash);
    assert(!legacy_sha256_add(&hash, message, sizeof(message) - 1));
    assert(!legacy_sha256_finish(&hash, out));
    assert(!memcmp(out, expected, sizeof(out)));
    forced_memzero(&hash, sizeof(hash));
}

static void test_drbg_update(void)
{
    /* Independent HMAC calculation for K=00..., V=01..., seed=00..1f. */
    static const unsigned char block[] =
        "\x32\x26\x43\x7d\xd9\xf9\x8b\x17\x59\x1a\xad\x73\x13\x83\x30\x32"
        "\x13\x43\x9f\x64\xd0\x29\xa5\x76\x4e\x84\xe3\x62\x56\xdd\xeb\x79";
    static const unsigned char updated[] =
        "\x73\x01\x21\xc2\x34\x1f\x0c\xca\xd2\x56\xc4\x15\x71\x0f\x1a\xc0"
        "\x02\xcb\xdc\x6f\xb6\x02\xfb\xc4\x8c\x49\x9f\x91\xf8\x3c\x2e\xbc";
    unsigned char seed[SHA256_MAC_LEN];
    unsigned i;

    reset();
    for (i = 0; i < sizeof(seed); ++i)
        seed[i] = i;
    memset(drbg.value, 1, sizeof(drbg.value));
    assert(!drbg_update(0, seed) && !drbg_update(1, seed));
    assert(!drbg_advance());
    assert(!memcmp(drbg.value, block, SHA256_MAC_LEN));
    assert(!drbg_update(0, NULL));
    assert(!memcmp(drbg.value, updated, SHA256_MAC_LEN));
}

static void test_repeated_seed(void)
{
    /* Independent SHA-256/HMAC calculation with the fake clock's readings. */
    static const unsigned char expected[][50] = {
        "\x27\xbb\x50\x74\xd1\x49\x85\xe5\x87\xc0\x5c\x54\x00\x97\x6f\x19"
        "\xe6\xbb\x36\x08\x81\xa0\xff\xbb\x40\xdc\xa1\x08\xf4\xde\x4d\x1a"
        "\x39\xc2\xa6\x75\x77\xd2\x5c\xa1\x93\x5b\xb6\x17\xd0\xfe\x86\xd7"
        "\x27",
        "\xc6\xd1\x20\xd1\x2a\x2c\xdb\xdf\x04\xf6\x7d\x6f\x34\xad\xde\x6c"
        "\xe9\x62\x8d\x9c\x55\x64\x19\x68\x1d\x54\x8a\x68\x35\x7a\xb4\xa6"
        "\x89\xe7\x80\xd4\x5e\x72\xe2\x0d\xc4\xcf\x89\x10\xe8\xf8\x00\x5d"
        "\x81"
    };
    unsigned char first[49], second[49];

    reset();
    no_crypto_exports();
    assert(!os_get_random(first, sizeof(first)));
    reset_clock();
    assert(!os_get_random(second, sizeof(second)));
    assert(!memcmp(first, expected[0], sizeof(first)));
    assert(!memcmp(second, expected[1], sizeof(second)));
    assert(memcmp(first, second, sizeof(first)));

    os_program_deinit();
    expect_wiped_state();
    assert(!crypto_absent);
    reset_clock();
    assert(!os_get_random(second, sizeof(second)));
    assert(!memcmp(first, second, sizeof(first)));
}

static void test_partial_failure(void)
{
    unsigned char buf[40];

    reset();
    no_crypto_exports();
    /* One seed hash, eight finishes in the two reseed rounds, two in the
     * first output block. Fail inside HMAC while generating the next block. */
    fail_finish = 12;
    expect_failed_output();
    assert(hash_finishes == fail_finish);
    expect_wiped_state();
    assert(hmac_wipes == 6 && sampler_wipes == 1 && hash_wipes == 1 && seed_wipes == 1);
    assert(compression_wipes > 128);

    assert(!os_get_random(buf, sizeof(buf)) && !(info & WKWPA_INFO_NO_RANDOM));
}

static void test_log_capture(void)
{
    unsigned char seed[SHA256_MAC_LEN], output[SHA256_MAC_LEN];
    const unsigned char sample[] = { 0xc2, 0xff, 0xff, 0xff, 0, 0, 0, 0 };
    static const char expected[] =
        "random source legacy timing fallback 00000000 00000000 00000000\n"
        "text diagnostic\n";
    char log[sizeof(expected)];
    FILE *file;

    reset();
    no_crypto_exports();
    file = tmpfile();
    assert(file);
    trace_sink = file;
    wpaprog_capture_log(file);
    wpa_debug_level = DEBUG_LEVEL;
    assert(!wpa_debug_show_keys);
    assert(GetCurrentThreadId() == 17);
    assert(!os_program_init());
    reset_clock();
    assert(!sample_entropy(performance_counter, seed, 0));
    reset_clock();
    assert(!os_get_random(output, sizeof(output)));
    assert(thread_reads == 1 && !tick_reads);
    wpa_hexdump(DEBUG_LEVEL, "WPA: Renewed SNonce", output, sizeof(output));
    wpa_hexdump(DEBUG_LEVEL, "RSN: KCK", drbg.key, sizeof(drbg.key));
    wpa_hexdump_key(DEBUG_LEVEL, "key", drbg.key, sizeof(drbg.key));
    wpa_hexdump_ascii(DEBUG_LEVEL, "sample", sample, sizeof(sample));
    wpa_hexdump_ascii_key(DEBUG_LEVEL, "seed", seed, sizeof(seed));
    wpa_printf(DEBUG_LEVEL, "text diagnostic");
    wpaprog_capture_log(NULL);
    trace_sink = NULL;

    /* An exact sink comparison rejects any added bytes in either log path. */
    rewind(file);
    assert(fread(log, 1, sizeof(log), file) == sizeof(expected) - 1);
    assert(!memcmp(log, expected, sizeof(expected) - 1));
    fclose(file);
}

int main(void)
{
    test_crypto();
    test_fallback();
    test_bad_clocks();
    test_rtm_union();
    test_sha256();
    test_drbg_update();
    test_repeated_seed();
    test_partial_failure();
    test_log_capture();
    reset();
    puts("wpaprog_random_test: source selection, clock rejection, DRBG, cleanup and log capture passed");
    return 0;
}
