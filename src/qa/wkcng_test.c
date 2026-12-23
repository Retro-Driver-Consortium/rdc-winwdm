/* Host test of RDCCNG.SYS (src/kernel/wkcng.c and wkcngalg.c, design record
 * 0116): the known-answer vectors of FIPS-197 (appendix C), NIST SP
 * 800-38A (appendix F.1 and F.2), FIPS 180-4's SHA-1 examples and RFC
 * 2202's HMAC-SHA-1 cases; the call sequence of MT7612U's netr28u.sys
 * 5.01.29.0; and the contract of each name: handles, buffer sizes, the
 * pbOutput NULL size query, padding, chaining values and property names,
 * with the readings of docs/testing/cng-contract.md as the expected
 * answers where Microsoft's documentation is silent.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ntddk.h>
#include "wkcng.h"
#include "wkcngalg.h"
#include "pebind.h"

extern const WKPB_ENTRY WkCngExports[];
extern const unsigned long WkCngExportCount;

static int checks, failures;
static int allocations, failNext;

#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
#define CHECKS(call, want) do { NTSTATUS got_ = (call); ++checks; if (got_ != (NTSTATUS)(want)) { ++failures; \
    printf("FAIL %s:%d: %s = 0x%08lx, want 0x%08lx\n", __FILE__, __LINE__, #call, (unsigned long)(ULONG)got_, (unsigned long)(ULONG)(want)); } } while (0)

PVOID WkCngTestAllocate(ULONG bytes)
{
    if (failNext) { failNext = 0; return NULL; }
    ++allocations;
    return malloc(bytes);
}

VOID WkCngTestFree(PVOID block)
{
    --allocations;
    free(block);
}

static void hex(const char *text, UCHAR *out, size_t bytes)
{
    size_t i;
    for (i = 0; i < bytes; ++i) {
        unsigned v;
        sscanf(text + 2 * i, "%2x", &v);
        out[i] = (UCHAR)v;
    }
}

static int same(const UCHAR *a, const char *text, size_t bytes)
{
    UCHAR want[256];
    hex(text, want, bytes);
    return memcmp(a, want, bytes) == 0;
}

/* SP 800-38A, appendix F: the four plaintext blocks every example uses. */
static const char *const plain38a =
    "6bc1bee22e409f96e93d7e117393172aae2d8a571e03ac9c9eb76fac45af8e51"
    "30c81c46a35ce411e5fbc1191a0a52eff69f2445df4f9b17ad2b417be66c3710";

struct vector38a { const char *key; ULONG bytes; const char *ecb, *cbc; };
static const struct vector38a vectors38a[] = {
    { "2b7e151628aed2a6abf7158809cf4f3c", 16,      /* F.1.1, F.1.2; F.2.1, F.2.2 */
      "3ad77bb40d7a3660a89ecaf32466ef97f5d3d58503b9699de785895a96fdbaaf"
      "43b1cd7f598ece23881b00e3ed0306887b0c785e27e8ad3f8223207104725dd4",
      "7649abac8119b246cee98e9b12e9197d5086cb9b507219ee95db113a917678b2"
      "73bed6b8e3c1743b7116e69e222295163ff1caa1681fac09120eca307586e1a7" },
    { "8e73b0f7da0e6452c810f32b809079e562f8ead2522c6b7b", 24,   /* F.1.3, F.1.4; F.2.3, F.2.4 */
      "bd334f1d6e45f25ff712a214571fa5cc974104846d0ad3ad7734ecb3ecee4eef"
      "ef7afd2270e2e60adce0ba2face6444e9a4b41ba738d6c72fb16691603c18e0e",
      "4f021db243bc633d7178183a9fa071e8b4d9ada9ad7dedf4e5e738763f69145a"
      "571b242012fb7ae07fa9baac3df102e008b0e27988598881d920a9e64f5615cd" },
    { "603deb1015ca71be2b73aef0857d77811f352c073b6108d72d9810a30914dff4", 32,   /* F.1.5, F.1.6; F.2.5, F.2.6 */
      "f3eed1bdb5d2a03c064b5a7e3db181f8591ccb10d410ed26dc5ba74a31362870"
      "b6ed21b99ca6f4f9f153e7b1beafed1d23304b7a39f9f3ff067d8d8f9e24ecc7",
      "f58c4c04d6e5f1ba779eabfb5f7bfbd69cfc4e967edb808d679f777bc6702c7d"
      "39f23369a9d9bacfa530e26304231461b2eb05e2c39be9fcda6c19078c6a9d1b" },
};

/* With the NUL; the C library's wcslen assumes its own wchar_t width. */
static ULONG wideBytes(const WCHAR *s)
{
    ULONG n = 0;
    while (s[n]) ++n;
    return (n + 1) * sizeof(WCHAR);
}

static BCRYPT_ALG_HANDLE openAes(const WCHAR *mode)
{
    BCRYPT_ALG_HANDLE alg = NULL;
    CHECKS(BCryptOpenAlgorithmProvider(&alg, L"AES", NULL, 0), STATUS_SUCCESS);
    if (mode) CHECKS(BCryptSetProperty(alg, L"ChainingMode", (PUCHAR)mode, wideBytes(mode), 0), STATUS_SUCCESS);
    return alg;
}

static ULONG objectLength(BCRYPT_ALG_HANDLE alg)
{
    ULONG length = 0, got = 0;
    CHECKS(BCryptGetProperty(alg, L"ObjectLength", (PUCHAR)&length, sizeof(length), &got, 0), STATUS_SUCCESS);
    CHECK(got == sizeof(ULONG));
    return length;
}

static void testFips197(void)
{
    static const char *const keys[] = {
        "000102030405060708090a0b0c0d0e0f",
        "000102030405060708090a0b0c0d0e0f1011121314151617",
        "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f" };
    static const char *const out[] = {   /* appendix C.1, C.2, C.3 */
        "69c4e0d86a7b0430d8cdb78070b4c55a", "dda97ca4864cdfe06eaf70a0ec0d7191",
        "8ea2b7ca516745bfeafc49904b496089" };
    unsigned i;
    for (i = 0; i < 3; ++i) {
        WK_AES aes;
        UCHAR key[32], block[16];
        hex(keys[i], key, 16 + 8 * i);
        CHECK(WkAesSetKey(&aes, key, 16 + 8 * i));
        CHECK(aes.Rounds == 10 + 2 * i);
        hex("00112233445566778899aabbccddeeff", block, 16);
        WkAesEncryptBlock(&aes, block, block);
        CHECK(same(block, out[i], 16));
        WkAesDecryptBlock(&aes, block, block);
        CHECK(same(block, "00112233445566778899aabbccddeeff", 16));
    }
    {
        WK_AES aes;
        UCHAR key[33] = { 0 };
        CHECK(!WkAesSetKey(&aes, key, 15));
        CHECK(!WkAesSetKey(&aes, key, 33));
        CHECK(!WkAesSetKey(&aes, key, 0));
    }
}

static void test38a(void)
{
    unsigned v, mode;
    for (v = 0; v < 3; ++v)
        for (mode = 0; mode < 2; ++mode) {
            BCRYPT_ALG_HANDLE alg = openAes(mode ? L"ChainingModeCBC" : L"ChainingModeECB");
            BCRYPT_KEY_HANDLE key = NULL;
            UCHAR secret[32], in[64], out[64], back[64], iv[16], object[1024];
            ULONG got = 0, length = objectLength(alg), i;
            const char *expect = mode ? vectors38a[v].cbc : vectors38a[v].ecb;
            CHECK(length <= sizeof(object));
            hex(vectors38a[v].key, secret, vectors38a[v].bytes);
            hex(plain38a, in, 64);
            CHECKS(BCryptGenerateSymmetricKey(alg, &key, object, length, secret, vectors38a[v].bytes, 0), STATUS_SUCCESS);
            for (i = 0; i < 16; ++i) iv[i] = (UCHAR)i;
            CHECKS(BCryptEncrypt(key, in, 64, NULL, mode ? iv : NULL, mode ? 16 : 0, out, 64, &got, 0), STATUS_SUCCESS);
            CHECK(got == 64 && same(out, expect, 64));
            if (mode) CHECK(memcmp(iv, out + 48, 16) == 0);    /* the IV buffer ends as the last block */
            for (i = 0; i < 16; ++i) iv[i] = (UCHAR)i;
            CHECKS(BCryptDecrypt(key, out, 64, NULL, mode ? iv : NULL, mode ? 16 : 0, back, 64, &got, 0), STATUS_SUCCESS);
            CHECK(got == 64 && same(back, plain38a, 64));
            /* The same, one block a call: CBC carries the chain in the IV buffer. */
            for (i = 0; i < 16; ++i) iv[i] = (UCHAR)i;
            for (i = 0; i < 4; ++i)
                CHECKS(BCryptEncrypt(key, in + 16 * i, 16, NULL, mode ? iv : NULL, mode ? 16 : 0, out + 16 * i, 16, &got, 0), STATUS_SUCCESS);
            CHECK(same(out, expect, 64));
            CHECKS(BCryptDestroyKey(key), STATUS_SUCCESS);
            CHECKS(BCryptCloseAlgorithmProvider(alg, 0), STATUS_SUCCESS);
        }
    CHECK(allocations == 0);
}

static void sha1(const UCHAR *data, ULONG bytes, UCHAR *digest, ULONG split)
{
    WK_SHA1 sha;
    WkSha1Init(&sha);
    if (split && split < bytes) {
        WkSha1Update(&sha, data, split);
        WkSha1Update(&sha, data + split, bytes - split);
    } else {
        WkSha1Update(&sha, data, bytes);
    }
    WkSha1Final(&sha, digest);
}

static void testSha1(void)
{
    static const char abc[] = "abc";
    static const char two[] = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    UCHAR digest[20];
    UCHAR *million = malloc(1000000);
    ULONG split;
    for (split = 0; split < 64; split += 7) {
        sha1((const UCHAR *)abc, 3, digest, split);
        CHECK(same(digest, "a9993e364706816aba3e25717850c26c9cd0d89d", 20));
        sha1((const UCHAR *)two, 56, digest, split);
        CHECK(same(digest, "84983e441c3bd26ebaae4aa1f95129e5e54670f1", 20));
    }
    sha1((const UCHAR *)"", 0, digest, 0);
    CHECK(same(digest, "da39a3ee5e6b4b0d3255bfef95601890afd80709", 20));
    memset(million, 'a', 1000000);
    sha1(million, 1000000, digest, 333333);
    CHECK(same(digest, "34aa973cd4c4daa4f61eeb2bdbad27316534016f", 20));
    free(million);
}

static void hmacCase(const UCHAR *secret, ULONG secretBytes, const char *data, const char *want)
{
    BCRYPT_ALG_HANDLE alg = NULL;
    BCRYPT_HASH_HANDLE hash = NULL;
    UCHAR digest[20];
    CHECKS(BCryptOpenAlgorithmProvider(&alg, L"SHA1", NULL, WKCNG_HMAC_FLAG), STATUS_SUCCESS);
    CHECKS(BCryptCreateHash(alg, &hash, NULL, 0, (PUCHAR)secret, secretBytes, 0), STATUS_SUCCESS);
    CHECK(allocations == 2);
    CHECKS(BCryptHashData(hash, (PUCHAR)data, (ULONG)strlen(data), 0), STATUS_SUCCESS);
    CHECKS(BCryptFinishHash(hash, digest, 20, 0), STATUS_SUCCESS);
    CHECK(same(digest, want, 20));
    CHECKS(BCryptDestroyHash(hash), STATUS_SUCCESS);
    CHECKS(BCryptCloseAlgorithmProvider(alg, 0), STATUS_SUCCESS);
    CHECK(allocations == 0);
}

static void testHmac(void)
{
    UCHAR key[80];
    memset(key, 0x0b, 20);      /* RFC 2202, section 3, test case 1 */
    hmacCase(key, 20, "Hi There", "b617318655057264e28bc0b6fb378c8ef146be00");
    hmacCase((const UCHAR *)"Jefe", 4, "what do ya want for nothing?",      /* case 2 */
             "effcdf6ae5eb2fa2d27416d5f184df9c259a7c79");
    memset(key, 0xaa, 80);      /* case 6: a key longer than the block */
    hmacCase(key, 80, "Test Using Larger Than Block-Size Key - Hash Key First",
             "aa4ae5e15272d00e95705637ce8a3b55ed402112");
}

/* netr28u.sys 5.01.29.0, DecryptDATfile: its calls in its order, its
 * arguments as read from the image (record 0116, section 2): no
 * implementation name and no flags at open, the block length and both
 * object lengths queried with 4-byte buffers, objects in its own pool,
 * SHA-1 of the first four bytes of "MEDIATEK", the first 16 bytes of the
 * digest as an AES key, then one block a call with no IV and no padding.
 * It destroys neither the hash nor the key (it imports neither name) and
 * frees their memory itself, so RDCCNG.SYS may hold nothing for them. */
static void testNetr28u(void)
{
    BCRYPT_ALG_HANDLE aes = NULL, sha = NULL;
    BCRYPT_HASH_HANDLE hash = NULL;
    BCRYPT_KEY_HANDLE key = NULL;
    ULONG block = 0, aesObject = 0, shaObject = 0, got = 0, i;
    UCHAR digest[20], cipher[32], plain[32];
    UCHAR *keyMemory, *hashMemory;
    CHECKS(BCryptOpenAlgorithmProvider(&aes, L"AES", NULL, 0), STATUS_SUCCESS);
    CHECKS(BCryptOpenAlgorithmProvider(&sha, L"SHA1", NULL, 0), STATUS_SUCCESS);
    CHECKS(BCryptGetProperty(aes, L"BlockLength", (PUCHAR)&block, 4, &got, 0), STATUS_SUCCESS);
    CHECK(block == 16 && got == 4);
    CHECKS(BCryptGetProperty(aes, L"ObjectLength", (PUCHAR)&aesObject, 4, &got, 0), STATUS_SUCCESS);
    CHECKS(BCryptGetProperty(sha, L"ObjectLength", (PUCHAR)&shaObject, 4, &got, 0), STATUS_SUCCESS);
    CHECK(allocations == 2);
    keyMemory = calloc(1, aesObject);
    hashMemory = calloc(1, shaObject);
    CHECKS(BCryptCreateHash(sha, &hash, hashMemory, shaObject, NULL, 0, 0), STATUS_SUCCESS);
    CHECKS(BCryptHashData(hash, (PUCHAR)"MEDIATEK", 4, 0), STATUS_SUCCESS);
    CHECKS(BCryptFinishHash(hash, digest, 20, 0), STATUS_SUCCESS);
    CHECK(same(digest, "376659e833048f5426732c5d314c5fe9193ef2c6", 20));
    CHECKS(BCryptGenerateSymmetricKey(aes, &key, keyMemory, aesObject, digest, 16, 0), STATUS_SUCCESS);
    for (i = 0; i < 32; ++i) cipher[i] = (UCHAR)i;
    CHECKS(BCryptDecrypt(key, cipher, 16, NULL, NULL, 0, plain, block, &got, 0), STATUS_SUCCESS);
    CHECK(got == 16);
    CHECKS(BCryptDecrypt(key, cipher + 16, 16, NULL, NULL, 0, plain + 16, block, &got, 0), STATUS_SUCCESS);
    /* CBC under a zero IV, chained across the calls through the key. */
    CHECK(same(plain, "5c196dda6ee09cfe854992d8d0d901ac577747b1d4e3ba97bfefca6fe1198f69", 32));
    CHECK(allocations == 2);   /* nothing held for the hash or the key */
    free(keyMemory);
    free(hashMemory);
    CHECKS(BCryptCloseAlgorithmProvider(sha, 0), STATUS_SUCCESS);
    CHECKS(BCryptCloseAlgorithmProvider(aes, 0), STATUS_SUCCESS);
    CHECK(allocations == 0);
}

static void testOpenClose(void)
{
    BCRYPT_ALG_HANDLE alg = NULL;
    PVOID object = NULL;
    ULONG fake[16];
    memset(fake, 0x11, sizeof(fake));
    CHECKS(BCryptOpenAlgorithmProvider(NULL, L"AES", NULL, 0), STATUS_INVALID_PARAMETER);
    CHECKS(BCryptOpenAlgorithmProvider(&alg, NULL, NULL, 0), STATUS_INVALID_PARAMETER);
    CHECKS(BCryptOpenAlgorithmProvider(&alg, L"XYZ", NULL, 0), STATUS_NOT_FOUND);
    CHECKS(BCryptOpenAlgorithmProvider(&alg, L"SHA256", NULL, 0), STATUS_NOT_FOUND);
    CHECKS(BCryptOpenAlgorithmProvider(&alg, L"AES", L"Bogus", 0), STATUS_NOT_FOUND);
    CHECKS(BCryptOpenAlgorithmProvider(&alg, L"AES", NULL, 0x100), STATUS_INVALID_PARAMETER);
    CHECKS(BCryptOpenAlgorithmProvider(&alg, L"SHA1", NULL, 0x20), STATUS_INVALID_PARAMETER);  /* reusable: Windows 8 */
    CHECK(allocations == 0);
    failNext = 1;
    CHECKS(BCryptOpenAlgorithmProvider(&alg, L"AES", NULL, 0), STATUS_NO_MEMORY);
    CHECK(allocations == 0);
    CHECKS(BCryptOpenAlgorithmProvider(&alg, L"AES", L"Microsoft Primitive Provider", WKCNG_PROV_DISPATCH), STATUS_SUCCESS);
    CHECKS(BCryptCloseAlgorithmProvider(alg, 1), STATUS_SUCCESS);      /* reserved flags not refused */
    CHECK(allocations == 0);
    /* The HMAC flag with AES is taken and means nothing: no hash, a key as ever. */
    CHECKS(BCryptOpenAlgorithmProvider(&alg, L"AES", NULL, WKCNG_HMAC_FLAG | WKCNG_PROV_DISPATCH), STATUS_SUCCESS);
    CHECKS(BCryptCreateHash(alg, &object, NULL, 0, NULL, 0, 0), STATUS_NOT_SUPPORTED);
    CHECKS(BCryptCreateHash(alg, &object, NULL, 0, (PUCHAR)"key", 3, 0), STATUS_NOT_SUPPORTED);
    CHECKS(BCryptGenerateSymmetricKey(alg, &object, NULL, 0, (PUCHAR)fake, 16, 0), STATUS_SUCCESS);
    CHECKS(BCryptDestroyKey(object), STATUS_SUCCESS);
    CHECKS(BCryptCloseAlgorithmProvider(alg, 0), STATUS_SUCCESS);
    CHECK(allocations == 0);
    CHECKS(BCryptCloseAlgorithmProvider(NULL, 0), STATUS_INVALID_HANDLE);
    CHECKS(BCryptCloseAlgorithmProvider((BCRYPT_ALG_HANDLE)(ULONG_PTR)0x1b1, 0), STATUS_INVALID_HANDLE);   /* a later pseudo handle */
    CHECKS(BCryptCloseAlgorithmProvider(fake, 0), STATUS_INVALID_HANDLE);
    CHECKS(BCryptCloseAlgorithmProvider((PUCHAR)fake + 1, 0), STATUS_INVALID_HANDLE);
}

static void testProperties(void)
{
    BCRYPT_ALG_HANDLE aes = openAes(NULL), sha = NULL;
    BCRYPT_KEY_HANDLE key = NULL;
    BCRYPT_HASH_HANDLE hash = NULL;
    UCHAR out[64];
    ULONG got = 0, value = 0;
    UCHAR secret[16] = { 0 };
    CHECKS(BCryptOpenAlgorithmProvider(&sha, L"SHA1", NULL, 0), STATUS_SUCCESS);
    /* The size query: pbOutput NULL answers the size, whatever cbOutput says. */
    got = 0xdead;
    CHECKS(BCryptGetProperty(aes, L"ChainingMode", NULL, 0, &got, 0), STATUS_SUCCESS);
    CHECK(got == 32);
    CHECKS(BCryptGetProperty(aes, L"ChainingMode", out, sizeof(out), &got, 0), STATUS_SUCCESS);
    CHECK(got == 32 && !memcmp(out, L"ChainingModeCBC", 32));       /* CBC by default */
    CHECKS(BCryptGetProperty(aes, L"ChainingMode", out, 31, &got, 0), STATUS_BUFFER_TOO_SMALL);
    CHECK(got == 32);
    CHECKS(BCryptGetProperty(aes, L"ObjectLength", (PUCHAR)&value, 3, &got, 0), STATUS_BUFFER_TOO_SMALL);
    CHECK(got == 4);
    CHECKS(BCryptGetProperty(aes, L"AlgorithmName", out, sizeof(out), &got, 0), STATUS_SUCCESS);
    CHECK(got == 8 && !memcmp(out, L"AES", 8));
    CHECKS(BCryptGetProperty(aes, L"KeyLengths", out, sizeof(out), &got, 0), STATUS_SUCCESS);
    CHECK(got == 12 && same(out, "800000000001000040000000", 12));
    CHECKS(BCryptGetProperty(aes, L"BlockSizeList", (PUCHAR)&value, 4, &got, 0), STATUS_SUCCESS);
    CHECK(value == 16);
    CHECKS(BCryptGetProperty(aes, L"HashDigestLength", out, sizeof(out), &got, 0), STATUS_NOT_SUPPORTED);
    CHECKS(BCryptGetProperty(aes, L"Bogus", out, sizeof(out), &got, 0), STATUS_NOT_SUPPORTED);
    CHECKS(BCryptGetProperty(aes, L"objectlength", out, sizeof(out), &got, 0), STATUS_NOT_SUPPORTED);
    CHECKS(BCryptGetProperty(aes, L"ObjectLength", out, sizeof(out), NULL, 0), STATUS_INVALID_PARAMETER);
    CHECKS(BCryptGetProperty(aes, NULL, out, sizeof(out), &got, 0), STATUS_INVALID_PARAMETER);
    CHECKS(BCryptGetProperty(aes, L"ObjectLength", out, sizeof(out), &got, 1), STATUS_INVALID_PARAMETER);
    CHECKS(BCryptGetProperty(NULL, L"ObjectLength", out, sizeof(out), &got, 0), STATUS_INVALID_HANDLE);
    CHECKS(BCryptGetProperty(sha, L"HashDigestLength", (PUCHAR)&value, 4, &got, 0), STATUS_SUCCESS);
    CHECK(value == 20);
    CHECKS(BCryptGetProperty(sha, L"HashBlockLength", (PUCHAR)&value, 4, &got, 0), STATUS_SUCCESS);
    CHECK(value == 64);
    CHECKS(BCryptGetProperty(sha, L"AlgorithmName", out, sizeof(out), &got, 0), STATUS_SUCCESS);
    CHECK(got == 10 && !memcmp(out, L"SHA1", 10));
    CHECKS(BCryptGetProperty(sha, L"BlockLength", out, sizeof(out), &got, 0), STATUS_NOT_SUPPORTED);
    CHECKS(BCryptGetProperty(sha, L"ChainingMode", out, sizeof(out), &got, 0), STATUS_NOT_SUPPORTED);

    /* SetProperty: ChainingMode on AES only, with or without the NUL. */
    CHECKS(BCryptSetProperty(aes, L"ChainingMode", (PUCHAR)L"ChainingModeECB", 30, 0), STATUS_SUCCESS);
    CHECKS(BCryptGetProperty(aes, L"ChainingMode", out, sizeof(out), &got, 0), STATUS_SUCCESS);
    CHECK(!memcmp(out, L"ChainingModeECB", 32));
    CHECKS(BCryptSetProperty(aes, L"ChainingMode", (PUCHAR)L"ChainingModeCCM", 32, 0), STATUS_NOT_SUPPORTED);
    CHECKS(BCryptSetProperty(aes, L"ChainingMode", (PUCHAR)L"ChainingModeGCM", 32, 0), STATUS_NOT_SUPPORTED);
    CHECKS(BCryptSetProperty(aes, L"ChainingMode", (PUCHAR)L"ChainingModeCFB", 32, 0), STATUS_NOT_SUPPORTED);
    CHECKS(BCryptSetProperty(aes, L"ChainingMode", (PUCHAR)L"ChainingModeN/A", 32, 0), STATUS_NOT_SUPPORTED);
    CHECKS(BCryptSetProperty(aes, L"ChainingMode", (PUCHAR)L"Bogus", 12, 0), STATUS_INVALID_PARAMETER);
    /* The value is read as a NUL-terminated name, whatever cbInput says. */
    CHECKS(BCryptSetProperty(aes, L"ChainingMode", (PUCHAR)L"ChainingModeCBC", 0, 0), STATUS_SUCCESS);
    CHECKS(BCryptGetProperty(aes, L"ChainingMode", out, sizeof(out), &got, 0), STATUS_SUCCESS);
    CHECK(!memcmp(out, L"ChainingModeCBC", 32));
    CHECKS(BCryptSetProperty(aes, L"ChainingMode", (PUCHAR)L"ChainingModeECB", 31, 0), STATUS_SUCCESS);
    CHECKS(BCryptSetProperty(aes, L"ChainingMode", (PUCHAR)L"ChainingModeECB", 80, 0), STATUS_SUCCESS);
    CHECKS(BCryptSetProperty(aes, L"ChainingMode", (PUCHAR)L"ChainingModeECBx", 30, 0), STATUS_INVALID_PARAMETER);
    CHECKS(BCryptSetProperty(aes, L"ChainingMode", (PUCHAR)L"ChainingMode", 24, 0), STATUS_INVALID_PARAMETER);
    CHECKS(BCryptGetProperty(aes, L"ChainingMode", out, sizeof(out), &got, 0), STATUS_SUCCESS);
    CHECK(!memcmp(out, L"ChainingModeECB", 32));
    CHECKS(BCryptSetProperty(aes, L"IV", out, 16, 0), STATUS_NOT_SUPPORTED);   /* IV is a key's */
    CHECKS(BCryptSetProperty(aes, L"ChainingMode", NULL, 32, 0), STATUS_INVALID_PARAMETER);
    CHECKS(BCryptSetProperty(aes, L"ChainingMode", (PUCHAR)L"ChainingModeECB", 32, 1), STATUS_INVALID_PARAMETER);
    CHECKS(BCryptSetProperty(aes, L"ObjectLength", (PUCHAR)&value, 4, 0), STATUS_NOT_SUPPORTED);
    CHECKS(BCryptSetProperty(sha, L"ChainingMode", (PUCHAR)L"ChainingModeECB", 32, 0), STATUS_NOT_SUPPORTED);
    CHECKS(BCryptSetProperty(NULL, L"ChainingMode", (PUCHAR)L"ChainingModeECB", 32, 0), STATUS_INVALID_HANDLE);
    CHECK(allocations == 2);   /* a refused setting allocates nothing */

    /* A key takes the mode its algorithm had at creation, and keeps it. */
    CHECKS(BCryptGenerateSymmetricKey(aes, &key, NULL, 0, secret, 16, 0), STATUS_SUCCESS);
    CHECKS(BCryptSetProperty(aes, L"ChainingMode", (PUCHAR)L"ChainingModeCBC", 32, 0), STATUS_SUCCESS);
    CHECKS(BCryptGetProperty(key, L"ChainingMode", out, sizeof(out), &got, 0), STATUS_SUCCESS);
    CHECK(!memcmp(out, L"ChainingModeECB", 32));
    CHECKS(BCryptGetProperty(key, L"KeyLength", (PUCHAR)&value, 4, &got, 0), STATUS_SUCCESS);
    CHECK(value == 128);
    CHECKS(BCryptGetProperty(key, L"KeyStrength", (PUCHAR)&value, 4, &got, 0), STATUS_SUCCESS);
    CHECK(value == 128);
    CHECKS(BCryptGetProperty(key, L"BlockLength", (PUCHAR)&value, 4, &got, 0), STATUS_SUCCESS);
    CHECK(value == 16);
    CHECKS(BCryptGetProperty(key, L"IV", out, sizeof(out), &got, 0), STATUS_SUCCESS);
    CHECK(got == 16 && same(out, "00000000000000000000000000000000", 16));
    CHECKS(BCryptGetProperty(key, L"ObjectLength", out, sizeof(out), &got, 0), STATUS_NOT_SUPPORTED);
    CHECKS(BCryptSetProperty(key, L"ChainingMode", (PUCHAR)L"ChainingModeCBC", 32, 0), STATUS_SUCCESS);
    CHECKS(BCryptGetProperty(key, L"ChainingMode", out, sizeof(out), &got, 0), STATUS_SUCCESS);
    CHECK(!memcmp(out, L"ChainingModeCBC", 32));
    CHECKS(BCryptCreateHash(sha, &hash, NULL, 0, NULL, 0, 0), STATUS_SUCCESS);
    CHECKS(BCryptGetProperty(hash, L"HashDigestLength", (PUCHAR)&value, 4, &got, 0), STATUS_SUCCESS);
    CHECK(value == 20);
    CHECKS(BCryptGetProperty(hash, L"ObjectLength", out, sizeof(out), &got, 0), STATUS_NOT_SUPPORTED);
    CHECKS(BCryptGetProperty(hash, L"HashBlockLength", out, sizeof(out), &got, 0), STATUS_NOT_SUPPORTED);
    CHECKS(BCryptSetProperty(hash, L"IV", out, 16, 0), STATUS_NOT_SUPPORTED);
    CHECKS(BCryptSetProperty(hash, L"ChainingMode", (PUCHAR)L"ChainingModeECB", 32, 0), STATUS_NOT_SUPPORTED);
    CHECKS(BCryptDestroyHash(hash), STATUS_SUCCESS);
    CHECKS(BCryptDestroyKey(key), STATUS_SUCCESS);
    CHECKS(BCryptCloseAlgorithmProvider(aes, 0), STATUS_SUCCESS);
    CHECKS(BCryptCloseAlgorithmProvider(sha, 0), STATUS_SUCCESS);
    CHECK(allocations == 0);
}

static void testKeys(void)
{
    BCRYPT_ALG_HANDLE aes = openAes(NULL), sha = NULL;
    BCRYPT_KEY_HANDLE key = NULL;
    UCHAR secret[40] = { 0 }, object[1024], out[16];
    ULONG length = objectLength(aes), got;
    CHECKS(BCryptOpenAlgorithmProvider(&sha, L"SHA1", NULL, 0), STATUS_SUCCESS);
    CHECKS(BCryptGenerateSymmetricKey(aes, &key, object, length, secret, 15, 0), STATUS_INVALID_PARAMETER);
    CHECKS(BCryptGenerateSymmetricKey(aes, &key, object, length, secret, 17, 0), STATUS_INVALID_PARAMETER);
    CHECKS(BCryptGenerateSymmetricKey(aes, &key, object, length, secret, 31, 0), STATUS_INVALID_PARAMETER);
    {   /* Bytes past 32 are ignored: 33 or 40 bytes give the 256-bit key of the first 32. */
        WK_AES ref;
        UCHAR block[16] = { 0 }, want[16], got16[16];
        ULONG n = 0, i;
        BCRYPT_KEY_HANDLE k;
        for (i = 0; i < 40; ++i) secret[i] = (UCHAR)(i + 1);
        WkAesSetKey(&ref, secret, 32);
        WkAesEncryptBlock(&ref, block, want);
        for (i = 33; i <= 40; i += 7) {
            CHECKS(BCryptGenerateSymmetricKey(aes, &k, NULL, 0, secret, i, 0), STATUS_SUCCESS);
            CHECKS(BCryptGetProperty(k, L"KeyLength", got16, 4, &n, 0), STATUS_SUCCESS);
            CHECK(*(ULONG *)got16 == 256);
            CHECKS(BCryptSetProperty(k, L"ChainingMode", (PUCHAR)L"ChainingModeECB", 32, 0), STATUS_SUCCESS);
            CHECKS(BCryptEncrypt(k, block, 16, NULL, NULL, 0, got16, 16, &n, 0), STATUS_SUCCESS);
            CHECK(!memcmp(got16, want, 16));
            CHECKS(BCryptDestroyKey(k), STATUS_SUCCESS);
        }
    }
    CHECKS(BCryptGenerateSymmetricKey(aes, &key, object, length, secret, 0, 0), STATUS_INVALID_PARAMETER);
    CHECKS(BCryptGenerateSymmetricKey(aes, &key, object, length - 1, secret, 16, 0), STATUS_BUFFER_TOO_SMALL);
    CHECKS(BCryptGenerateSymmetricKey(aes, &key, NULL, 5, secret, 16, 0), STATUS_INVALID_PARAMETER);
    CHECKS(BCryptGenerateSymmetricKey(aes, &key, object, length, secret, 16, 1), STATUS_INVALID_PARAMETER);
    CHECKS(BCryptGenerateSymmetricKey(aes, NULL, object, length, secret, 16, 0), STATUS_INVALID_PARAMETER);
    CHECKS(BCryptGenerateSymmetricKey(aes, &key, object, length, NULL, 16, 0), STATUS_INVALID_PARAMETER);
    CHECKS(BCryptGenerateSymmetricKey(sha, &key, object, length, secret, 16, 0), STATUS_NOT_SUPPORTED);
    CHECKS(BCryptGenerateSymmetricKey(NULL, &key, object, length, secret, 16, 0), STATUS_INVALID_HANDLE);
    CHECK(allocations == 2);
    failNext = 1;
    CHECKS(BCryptGenerateSymmetricKey(aes, &key, NULL, 0, secret, 16, 0), STATUS_NO_MEMORY);
    CHECK(allocations == 2);
    /* An unaligned caller buffer is used from its first aligned byte. */
    CHECKS(BCryptGenerateSymmetricKey(aes, &key, object + 3, length, secret, 24, 0), STATUS_SUCCESS);
    CHECK(((ULONG_PTR)key & 7) == 0 && (PUCHAR)key >= object + 3 && (PUCHAR)key < object + 11);
    CHECKS(BCryptDestroyKey(key), STATUS_SUCCESS);
    /* Destroyed: every name refuses the handle, and a second destroy too. */
    CHECKS(BCryptDestroyKey(key), STATUS_INVALID_HANDLE);
    CHECKS(BCryptEncrypt(key, secret, 16, NULL, NULL, 0, out, 16, &got, 0), STATUS_INVALID_HANDLE);
    CHECKS(BCryptGetProperty(key, L"KeyLength", out, 16, &got, 0), STATUS_INVALID_HANDLE);
    CHECKS(BCryptDestroyKey(aes), STATUS_INVALID_HANDLE);
    CHECKS(BCryptDestroyKey((BCRYPT_KEY_HANDLE)(ULONG_PTR)0x21), STATUS_INVALID_HANDLE);
    CHECKS(BCryptDestroyKey(NULL), STATUS_INVALID_HANDLE);
    CHECKS(BCryptCloseAlgorithmProvider(aes, 0), STATUS_SUCCESS);
    CHECKS(BCryptCloseAlgorithmProvider(sha, 0), STATUS_SUCCESS);
    CHECK(allocations == 0);
}

static void testCrypt(void)
{
    BCRYPT_ALG_HANDLE aes = openAes(NULL), ecb = openAes(L"ChainingModeECB");
    BCRYPT_KEY_HANDLE key = NULL, other = NULL, k2 = NULL, k3 = NULL, ek = NULL;
    UCHAR secret[32], data[64], out[64], back[64], iv[17], o1[16], o2[16], o3[16];
    ULONG got, i;
    WK_AES ref;
    memset(secret, 'k', 32);
    for (i = 0; i < 64; ++i) data[i] = (UCHAR)(i * 7 + 1);
    WkAesSetKey(&ref, secret, 16);
    CHECKS(BCryptGenerateSymmetricKey(aes, &key, NULL, 0, secret, 16, 0), STATUS_SUCCESS);
    CHECKS(BCryptGenerateSymmetricKey(ecb, &ek, NULL, 0, secret, 16, 0), STATUS_SUCCESS);

    /* Size queries (pbOutput NULL) and size refusals. */
    got = 0; CHECKS(BCryptEncrypt(key, data, 16, NULL, NULL, 0, NULL, 0, &got, 0), STATUS_SUCCESS); CHECK(got == 16);
    got = 0; CHECKS(BCryptEncrypt(key, data, 16, NULL, NULL, 0, NULL, 0, &got, 1), STATUS_SUCCESS); CHECK(got == 32);
    got = 0; CHECKS(BCryptEncrypt(key, data, 15, NULL, NULL, 0, NULL, 0, &got, 1), STATUS_SUCCESS); CHECK(got == 16);
    got = 0; CHECKS(BCryptEncrypt(key, data, 0, NULL, NULL, 0, NULL, 0, &got, 1), STATUS_SUCCESS); CHECK(got == 16);
    got = 0; CHECKS(BCryptDecrypt(key, data, 16, NULL, NULL, 0, NULL, 0, &got, 1), STATUS_SUCCESS); CHECK(got == 16);
    got = 0; CHECKS(BCryptDecrypt(key, data, 0, NULL, NULL, 0, NULL, 0, &got, 0), STATUS_SUCCESS); CHECK(got == 0);
    got = 0; CHECKS(BCryptEncrypt(key, data, 15, NULL, NULL, 0, NULL, 0, &got, 0), STATUS_INVALID_BUFFER_SIZE); CHECK(got == 15);
    got = 0; CHECKS(BCryptDecrypt(key, data, 15, NULL, NULL, 0, out, 64, &got, 1), STATUS_INVALID_BUFFER_SIZE); CHECK(got == 15);
    got = 0; CHECKS(BCryptEncrypt(key, data, 32, NULL, NULL, 0, out, 16, &got, 0), STATUS_BUFFER_TOO_SMALL); CHECK(got == 32);
    got = 0; CHECKS(BCryptEncrypt(key, data, 16, NULL, NULL, 0, out, 16, &got, 1), STATUS_BUFFER_TOO_SMALL); CHECK(got == 32);
    got = 0; CHECKS(BCryptDecrypt(key, NULL, 0, NULL, NULL, 0, out, 64, &got, 0), STATUS_SUCCESS); CHECK(got == 0);
    got = 0; CHECKS(BCryptEncrypt(key, NULL, 0, NULL, NULL, 0, out, 64, &got, 1), STATUS_INVALID_PARAMETER); CHECK(got == 16);
    CHECKS(BCryptDecrypt(key, NULL, 16, NULL, NULL, 0, out, 64, &got, 0), STATUS_INVALID_PARAMETER);
    /* A padded size that would wrap past 4 GB is refused, not wrapped (the
     * input is not read on this path). */
    got = 0; CHECKS(BCryptEncrypt(key, data, 0xFFFFFFFFUL, NULL, NULL, 0, NULL, 0, &got, 1), STATUS_INVALID_PARAMETER);
    got = 0; CHECKS(BCryptEncrypt(key, data, 0xFFFFFFF0UL, NULL, NULL, 0, out, 64, &got, 1), STATUS_INVALID_PARAMETER);
    CHECKS(BCryptDecrypt(key, data, 16, (PVOID)data, NULL, 0, out, 64, &got, 0), STATUS_INVALID_PARAMETER);
    CHECKS(BCryptDecrypt(key, data, 16, NULL, NULL, 0, out, 64, NULL, 0), STATUS_INVALID_PARAMETER);
    CHECKS(BCryptDecrypt(key, data, 16, NULL, iv, 15, out, 64, &got, 0), STATUS_INVALID_BUFFER_SIZE);
    CHECKS(BCryptEncrypt(ek, data, 16, NULL, iv, 16, out, 64, &got, 0), STATUS_INVALID_PARAMETER);   /* ECB takes no IV */
    /* The size query answers before the IV is looked at; the size check comes first. */
    got = 0; CHECKS(BCryptDecrypt(key, data, 16, NULL, iv, 15, NULL, 0, &got, 0), STATUS_SUCCESS); CHECK(got == 16);
    got = 0; CHECKS(BCryptEncrypt(ek, data, 16, NULL, iv, 16, NULL, 0, &got, 0), STATUS_SUCCESS); CHECK(got == 16);
    got = 0; CHECKS(BCryptEncrypt(key, data, 15, NULL, iv, 15, NULL, 0, &got, 0), STATUS_INVALID_BUFFER_SIZE); CHECK(got == 15);
    /* A short output is refused before the IV is looked at, in every mode;
     * an IV refusal gives the size the call would write (for padded
     * decryption, all but the last block). */
    {
        UCHAR msg[32];
        memset(iv, 0x11, 16);
        CHECKS(BCryptEncrypt(key, data, 20, NULL, iv, 16, msg, 32, &got, 1), STATUS_SUCCESS);
        got = 0; CHECKS(BCryptEncrypt(key, data, 32, NULL, iv, 15, out, 8, &got, 0), STATUS_BUFFER_TOO_SMALL); CHECK(got == 32);
        got = 0; CHECKS(BCryptEncrypt(key, data, 32, NULL, iv, 15, out, 8, &got, 1), STATUS_BUFFER_TOO_SMALL); CHECK(got == 48);
        got = 0; CHECKS(BCryptDecrypt(key, data, 32, NULL, iv, 15, out, 8, &got, 0), STATUS_BUFFER_TOO_SMALL); CHECK(got == 32);
        got = 0; CHECKS(BCryptDecrypt(key, msg, 32, NULL, iv, 15, out, 8, &got, 1), STATUS_BUFFER_TOO_SMALL); CHECK(got == 32);
        got = 0; CHECKS(BCryptEncrypt(ek, data, 32, NULL, iv, 16, out, 8, &got, 0), STATUS_BUFFER_TOO_SMALL); CHECK(got == 32);
        got = 0; CHECKS(BCryptDecrypt(ek, msg, 32, NULL, iv, 16, out, 8, &got, 1), STATUS_BUFFER_TOO_SMALL); CHECK(got == 32);
        got = 0; CHECKS(BCryptEncrypt(key, data, 32, NULL, iv, 15, out, 64, &got, 0), STATUS_INVALID_BUFFER_SIZE); CHECK(got == 32);
        got = 0; CHECKS(BCryptEncrypt(key, data, 32, NULL, iv, 15, out, 64, &got, 1), STATUS_INVALID_BUFFER_SIZE); CHECK(got == 48);
        got = 0; CHECKS(BCryptDecrypt(key, data, 32, NULL, iv, 15, out, 64, &got, 0), STATUS_INVALID_BUFFER_SIZE); CHECK(got == 32);
        got = 0; CHECKS(BCryptDecrypt(key, msg, 32, NULL, iv, 15, out, 64, &got, 1), STATUS_INVALID_BUFFER_SIZE); CHECK(got == 16);
        got = 0; CHECKS(BCryptDecrypt(key, msg, 32, NULL, iv, 15, out, 16, &got, 1), STATUS_INVALID_BUFFER_SIZE); CHECK(got == 16);
        got = 0; CHECKS(BCryptEncrypt(ek, data, 32, NULL, iv, 16, out, 64, &got, 0), STATUS_INVALID_PARAMETER); CHECK(got == 32);
        /* ECB given an IV shorter than a block: refused for the IV's size,
         * after the output's size, as Windows was read to do. */
        got = 0; CHECKS(BCryptEncrypt(ek, data, 32, NULL, iv, 15, out, 8, &got, 0), STATUS_BUFFER_TOO_SMALL); CHECK(got == 32);
        got = 0; CHECKS(BCryptEncrypt(ek, data, 32, NULL, iv, 15, out, 64, &got, 0), STATUS_INVALID_BUFFER_SIZE); CHECK(got == 32);
        got = 0; CHECKS(BCryptEncrypt(ek, data, 32, NULL, iv, 15, out, 64, &got, 1), STATUS_INVALID_BUFFER_SIZE); CHECK(got == 48);
        got = 0; CHECKS(BCryptDecrypt(ek, data, 32, NULL, iv, 15, out, 64, &got, 0), STATUS_INVALID_BUFFER_SIZE); CHECK(got == 32);
    }
    CHECKS(BCryptDecrypt(aes, data, 16, NULL, NULL, 0, out, 64, &got, 0), STATUS_INVALID_HANDLE);
    CHECKS(BCryptDecrypt(NULL, data, 16, NULL, NULL, 0, out, 64, &got, 0), STATUS_INVALID_HANDLE);
    /* Flag bits other than BCRYPT_BLOCK_PADDING are not read. */
    CHECKS(BCryptEncrypt(ek, data, 16, NULL, NULL, 0, out, 16, &got, 2), STATUS_SUCCESS);
    WkAesEncryptBlock(&ref, data, o1);
    CHECK(!memcmp(out, o1, 16));

    /* Padding: round trip at every length, the IV given; in place too. */
    for (i = 0; i <= 33; ++i) {
        ULONG n = 0, m = 0;
        memset(iv, 0x5a, 17);
        CHECKS(BCryptEncrypt(key, data, i, NULL, iv, 17, out, 64, &n, 1), STATUS_SUCCESS);   /* a longer IV: its first 16 bytes */
        CHECK(n == (i / 16 + 1) * 16);
        memset(iv, 0x5a, 17);
        CHECKS(BCryptDecrypt(key, out, n, NULL, iv, 16, back, i, &m, 1), STATUS_SUCCESS);
        CHECK(m == i && !memcmp(back, data, i));
        if (i % 16 == 0 && i) {
            memset(iv, 0x5a, 17);
            CHECKS(BCryptDecrypt(key, out, n, NULL, iv, 16, back, i - 1, &m, 1), STATUS_BUFFER_TOO_SMALL);
            CHECK(m == n && iv[0] == 0x5a && iv[15] == 0x5a);   /* refused before decrypting: the input's length */
        }
        memset(iv, 0x5a, 17);
        CHECKS(BCryptDecrypt(key, out, n, NULL, iv, 16, out, n, &m, 1), STATUS_SUCCESS);
        CHECK(m == i && !memcmp(out, data, i));
    }
    /* A padded ciphertext with bad padding: STATUS_DATA_ERROR after the
     * message has been decrypted, so pbIV holds its last block and the key's
     * value is zero, as on Windows. An output too small for all but the last
     * block is refused first, nothing changed. */
    memset(iv, 0, 16);
    CHECKS(BCryptDecrypt(key, data, 32, NULL, iv, 16, out, 15, &got, 1), STATUS_BUFFER_TOO_SMALL);
    CHECK(got == 32 && same(iv, "00000000000000000000000000000000", 16));
    CHECKS(BCryptSetProperty(key, L"IV", data + 32, 16, 0), STATUS_SUCCESS);
    CHECKS(BCryptDecrypt(key, data, 16, NULL, iv, 16, out, 64, &got, 1), STATUS_DATA_ERROR);
    CHECK(!memcmp(iv, data, 16));
    CHECKS(BCryptGetProperty(key, L"IV", back, 16, &got, 0), STATUS_SUCCESS);
    CHECK(same(back, "00000000000000000000000000000000", 16));
    {   /* The sizes of a short output, a 20-byte message in 32 bytes. */
        UCHAR msg[32], small[32];
        ULONG cb, want;
        memset(iv, 0x11, 16);
        CHECKS(BCryptEncrypt(key, data, 20, NULL, iv, 16, msg, 32, &got, 1), STATUS_SUCCESS);
        for (cb = 0; cb <= 32; ++cb) {
            NTSTATUS expect = cb < 16 ? STATUS_BUFFER_TOO_SMALL : cb < 20 ? STATUS_BUFFER_TOO_SMALL : STATUS_SUCCESS;
            want = cb < 16 ? 32 : 20;
            CHECKS(BCryptSetProperty(key, L"IV", data + 40, 16, 0), STATUS_SUCCESS);
            memset(iv, 0x11, 16);
            got = 0;
            CHECKS(BCryptDecrypt(key, msg, 32, NULL, iv, 16, small, cb, &got, 1), expect);
            CHECK(got == want);
            /* Below 16 nothing moved; from 16 the message was decrypted and ended. */
            CHECK(cb < 16 ? iv[0] == 0x11 && !memcmp(iv + 1, iv, 15) : !memcmp(iv, msg + 16, 16));
            CHECKS(BCryptGetProperty(key, L"IV", back, 16, &got, 0), STATUS_SUCCESS);
            CHECK(cb < 16 ? !memcmp(back, data + 40, 16) : same(back, "00000000000000000000000000000000", 16));
            if (cb >= 20) CHECK(!memcmp(small, data, 20));
        }
        /* A retry with the IV buffer the refused call left starts elsewhere: the
         * caller keeps its own copy, as with Windows. */
        memset(iv, 0x11, 16);
        CHECKS(BCryptDecrypt(key, msg, 32, NULL, iv, 16, small, 19, &got, 1), STATUS_BUFFER_TOO_SMALL);
        memset(iv, 0x11, 16);
        CHECKS(BCryptDecrypt(key, msg, 32, NULL, iv, 16, small, 20, &got, 1), STATUS_SUCCESS);
        CHECK(got == 20 && !memcmp(small, data, 20));
        /* ECB keeps the same sizes. */
        CHECKS(BCryptEncrypt(ek, data, 20, NULL, NULL, 0, msg, 32, &got, 1), STATUS_SUCCESS);
        CHECKS(BCryptDecrypt(ek, msg, 32, NULL, NULL, 0, small, 15, &got, 1), STATUS_BUFFER_TOO_SMALL);
        CHECK(got == 32);
        CHECKS(BCryptDecrypt(ek, msg, 32, NULL, NULL, 0, small, 19, &got, 1), STATUS_BUFFER_TOO_SMALL);
        CHECK(got == 20);
        CHECKS(BCryptDecrypt(ek, msg, 32, NULL, NULL, 0, small, 20, &got, 1), STATUS_SUCCESS);
        CHECK(got == 20 && !memcmp(small, data, 20));
    }
    /* No input: encryption refuses a NULL pointer even of no bytes, with the
     * size; an empty input it takes; decryption takes both; the size query
     * answers first. */
    got = 0xdead; CHECKS(BCryptEncrypt(key, NULL, 0, NULL, NULL, 0, out, 16, &got, 0), STATUS_INVALID_PARAMETER); CHECK(got == 0);
    got = 0xdead; CHECKS(BCryptEncrypt(key, NULL, 0, NULL, NULL, 0, NULL, 0, &got, 0), STATUS_SUCCESS); CHECK(got == 0);
    got = 0xdead; CHECKS(BCryptEncrypt(key, data, 0, NULL, NULL, 0, out, 16, &got, 0), STATUS_SUCCESS); CHECK(got == 0);
    got = 0xdead; CHECKS(BCryptDecrypt(key, NULL, 0, NULL, NULL, 0, out, 16, &got, 0), STATUS_SUCCESS); CHECK(got == 0);
    got = 0xdead; CHECKS(BCryptDecrypt(key, NULL, 0, NULL, NULL, 0, out, 16, &got, 1), STATUS_SUCCESS); CHECK(got == 0);
    got = 0xdead; CHECKS(BCryptEncrypt(key, data, 0, NULL, NULL, 0, out, 16, &got, 1), STATUS_SUCCESS); CHECK(got == 16);
    {   /* A last block whose padding byte is right but an earlier pad byte is not. */
        UCHAR p[16], c[16];
        memset(p, 3, 16); p[13] = 2;
        WkAesEncryptBlock(&ref, p, c);
        CHECKS(BCryptDecrypt(ek, c, 16, NULL, NULL, 0, out, 64, &got, 1), STATUS_DATA_ERROR);
        p[13] = 3;
        WkAesEncryptBlock(&ref, p, c);
        CHECKS(BCryptDecrypt(ek, c, 16, NULL, NULL, 0, out, 64, &got, 1), STATUS_SUCCESS);
        CHECK(got == 13);
        memset(p, 0, 16);
        WkAesEncryptBlock(&ref, p, c);
        CHECKS(BCryptDecrypt(ek, c, 16, NULL, NULL, 0, out, 64, &got, 1), STATUS_DATA_ERROR);   /* pad 0 */
        memset(p, 17, 16);
        WkAesEncryptBlock(&ref, p, c);
        CHECKS(BCryptDecrypt(ek, c, 16, NULL, NULL, 0, out, 64, &got, 1), STATUS_DATA_ERROR);   /* pad 17 */
    }
    /* CBC decrypt in place with no padding, the IV buffer advanced. */
    memset(iv, 0, 16);
    CHECKS(BCryptEncrypt(key, data, 64, NULL, iv, 16, out, 64, &got, 0), STATUS_SUCCESS);
    memcpy(back, out, 64);
    memset(iv, 0, 16);
    CHECKS(BCryptDecrypt(key, back, 64, NULL, iv, 16, back, 64, &got, 0), STATUS_SUCCESS);
    CHECK(!memcmp(back, data, 64) && !memcmp(iv, out + 48, 16));

    /* The key's own chaining value (docs/testing/cng-contract.md): zero at
     * creation, carried across calls with no IV, set by a call with an IV,
     * untouched by a refused call. */
    CHECKS(BCryptGenerateSymmetricKey(aes, &k2, NULL, 0, secret, 16, 0), STATUS_SUCCESS);
    CHECKS(BCryptEncrypt(k2, data, 16, NULL, NULL, 0, o1, 16, &got, 0), STATUS_SUCCESS);
    WkAesEncryptBlock(&ref, data, o2);
    CHECK(!memcmp(o1, o2, 16));                         /* zero IV */
    CHECKS(BCryptEncrypt(k2, data, 15, NULL, NULL, 0, o3, 16, &got, 0), STATUS_INVALID_BUFFER_SIZE);
    CHECKS(BCryptEncrypt(k2, data, 16, NULL, NULL, 0, o2, 16, &got, 0), STATUS_SUCCESS);
    for (i = 0; i < 16; ++i) o3[i] = (UCHAR)(data[i] ^ o1[i]);
    WkAesEncryptBlock(&ref, o3, o3);
    CHECK(!memcmp(o2, o3, 16));                         /* chained from the first call */
    CHECKS(BCryptGetProperty(k2, L"IV", out, 16, &got, 0), STATUS_SUCCESS);
    CHECK(!memcmp(out, o2, 16));
    memset(iv, 0x55, 16);
    CHECKS(BCryptEncrypt(k2, data, 16, NULL, iv, 16, o1, 16, &got, 0), STATUS_SUCCESS);
    CHECKS(BCryptEncrypt(k2, data, 16, NULL, NULL, 0, o2, 16, &got, 0), STATUS_SUCCESS);
    for (i = 0; i < 16; ++i) o3[i] = (UCHAR)(data[i] ^ o1[i]);
    WkAesEncryptBlock(&ref, o3, o3);
    CHECK(!memcmp(o2, o3, 16));                         /* the explicit call set the key's value */
    /* A second key from the same secret has its own value. */
    CHECKS(BCryptGenerateSymmetricKey(aes, &k3, NULL, 0, secret, 16, 0), STATUS_SUCCESS);
    CHECKS(BCryptEncrypt(k3, data, 16, NULL, NULL, 0, o3, 16, &got, 0), STATUS_SUCCESS);
    WkAesEncryptBlock(&ref, data, o2);
    CHECK(!memcmp(o3, o2, 16));
    /* IV set on a key: exactly one block, the start of the next call with no IV. */
    CHECKS(BCryptSetProperty(k2, L"IV", iv, 15, 0), STATUS_INVALID_PARAMETER);
    CHECKS(BCryptSetProperty(k2, L"IV", iv, 17, 0), STATUS_INVALID_PARAMETER);
    CHECKS(BCryptSetProperty(k2, L"IV", NULL, 16, 0), STATUS_INVALID_PARAMETER);
    memset(iv, 0x22, 16);
    CHECKS(BCryptSetProperty(k2, L"IV", iv, 16, 0), STATUS_SUCCESS);
    CHECKS(BCryptEncrypt(k2, data, 16, NULL, NULL, 0, o1, 16, &got, 0), STATUS_SUCCESS);
    for (i = 0; i < 16; ++i) o3[i] = (UCHAR)(data[i] ^ 0x22);
    WkAesEncryptBlock(&ref, o3, o3);
    CHECK(!memcmp(o1, o3, 16));
    CHECKS(BCryptSetProperty(ek, L"IV", iv, 16, 0), STATUS_SUCCESS);   /* an ECB key accepts it, as on Windows */
    /* A call of no block keeps the key's value and pbIV. */
    memset(iv, 0x69, 16);
    CHECKS(BCryptEncrypt(k2, data, 0, NULL, iv, 16, out, 16, &got, 0), STATUS_SUCCESS);
    CHECK(got == 0 && iv[0] == 0x69 && iv[15] == 0x69);
    CHECKS(BCryptEncrypt(k2, data, 0, NULL, iv, 15, out, 16, &got, 0), STATUS_SUCCESS);   /* an IV it would not use */
    CHECKS(BCryptEncrypt(ek, data, 0, NULL, iv, 16, out, 16, &got, 0), STATUS_SUCCESS);
    CHECKS(BCryptDecrypt(k2, data, 0, NULL, iv, 16, out, 16, &got, 0), STATUS_SUCCESS);
    CHECKS(BCryptEncrypt(k2, data, 16, NULL, NULL, 0, o2, 16, &got, 0), STATUS_SUCCESS);
    for (i = 0; i < 16; ++i) o3[i] = (UCHAR)(data[i] ^ o1[i]);
    WkAesEncryptBlock(&ref, o3, o3);
    CHECK(!memcmp(o2, o3, 16));                         /* chained from o1, not from the IV given */
    /* A padded call starts from the key's value, ends the message: the key's
     * value goes back to zero and the last block goes to pbIV alone. */
    CHECKS(BCryptEncrypt(k2, data, 20, NULL, NULL, 0, out, 64, &got, 1), STATUS_SUCCESS);
    CHECK(got == 32);
    for (i = 0; i < 16; ++i) o3[i] = (UCHAR)(data[i] ^ o2[i]);
    WkAesEncryptBlock(&ref, o3, o3);
    CHECK(!memcmp(out, o3, 16));
    CHECKS(BCryptGetProperty(k2, L"IV", back, 16, &got, 0), STATUS_SUCCESS);
    CHECK(same(back, "00000000000000000000000000000000", 16));
    {   /* Two padded messages in a row with no IV: each from zero, so equal. */
        UCHAR m1[32], m2[32];
        CHECKS(BCryptEncrypt(k2, data, 20, NULL, NULL, 0, m1, 32, &got, 1), STATUS_SUCCESS);
        CHECKS(BCryptEncrypt(k2, data, 20, NULL, NULL, 0, m2, 32, &got, 1), STATUS_SUCCESS);
        CHECK(!memcmp(m1, m2, 32));
        memset(iv, 0x33, 16);
        CHECKS(BCryptEncrypt(k2, data, 20, NULL, iv, 16, m1, 32, &got, 1), STATUS_SUCCESS);
        CHECK(!memcmp(iv, m1 + 16, 16));
        CHECKS(BCryptGetProperty(k2, L"IV", back, 16, &got, 0), STATUS_SUCCESS);
        CHECK(same(back, "00000000000000000000000000000000", 16));
        CHECKS(BCryptDecrypt(k2, m2, 32, NULL, NULL, 0, back, 32, &got, 1), STATUS_SUCCESS);
        CHECK(got == 20 && !memcmp(back, data, 20));
        CHECKS(BCryptDecrypt(k2, m2, 32, NULL, NULL, 0, back, 32, &got, 1), STATUS_SUCCESS);   /* again from zero */
        CHECK(got == 20 && !memcmp(back, data, 20));
    }
    /* ECB keeps no value: the same block gives the same answer. */
    CHECKS(BCryptEncrypt(ek, data, 16, NULL, NULL, 0, o1, 16, &got, 0), STATUS_SUCCESS);
    CHECKS(BCryptEncrypt(ek, data, 16, NULL, NULL, 0, o2, 16, &got, 0), STATUS_SUCCESS);
    CHECK(!memcmp(o1, o2, 16));
    CHECKS(BCryptGenerateSymmetricKey(ecb, &other, NULL, 0, secret, 32, 0), STATUS_SUCCESS);
    CHECKS(BCryptDestroyKey(other), STATUS_SUCCESS);
    CHECKS(BCryptDestroyKey(k3), STATUS_SUCCESS);
    CHECKS(BCryptDestroyKey(k2), STATUS_SUCCESS);
    CHECKS(BCryptDestroyKey(ek), STATUS_SUCCESS);
    CHECKS(BCryptDestroyKey(key), STATUS_SUCCESS);
    CHECKS(BCryptCloseAlgorithmProvider(aes, 0), STATUS_SUCCESS);
    CHECKS(BCryptCloseAlgorithmProvider(ecb, 0), STATUS_SUCCESS);
    CHECK(allocations == 0);
}

static void testHashContract(void)
{
    BCRYPT_ALG_HANDLE sha = NULL, aes = openAes(NULL), hmac = NULL;
    BCRYPT_HASH_HANDLE hash = NULL;
    UCHAR object[1024], digest[21];
    ULONG length;
    CHECKS(BCryptOpenAlgorithmProvider(&sha, L"SHA1", NULL, 0), STATUS_SUCCESS);
    CHECKS(BCryptOpenAlgorithmProvider(&hmac, L"SHA1", NULL, WKCNG_HMAC_FLAG), STATUS_SUCCESS);
    length = objectLength(sha);
    CHECKS(BCryptCreateHash(sha, &hash, object, length - 1, NULL, 0, 0), STATUS_BUFFER_TOO_SMALL);
    CHECKS(BCryptCreateHash(sha, &hash, object, length, (PUCHAR)"abc", 3, 0), STATUS_INVALID_PARAMETER);
    CHECKS(BCryptCreateHash(sha, &hash, object, length, NULL, 0, 0x20), STATUS_INVALID_PARAMETER);
    CHECKS(BCryptCreateHash(sha, NULL, object, length, NULL, 0, 0), STATUS_INVALID_PARAMETER);
    CHECKS(BCryptCreateHash(sha, &hash, NULL, 3, NULL, 0, 0), STATUS_INVALID_PARAMETER);
    CHECKS(BCryptCreateHash(hmac, &hash, object, length, NULL, 3, 0), STATUS_INVALID_PARAMETER);
    CHECKS(BCryptCreateHash(aes, &hash, object, length, NULL, 0, 0), STATUS_NOT_SUPPORTED);
    CHECKS(BCryptCreateHash(NULL, &hash, object, length, NULL, 0, 0), STATUS_INVALID_HANDLE);
    failNext = 1;
    CHECKS(BCryptCreateHash(sha, &hash, NULL, 0, NULL, 0, 0), STATUS_NO_MEMORY);
    CHECK(allocations == 3);
    /* HMAC with an empty key is allowed. */
    CHECKS(BCryptCreateHash(hmac, &hash, object, length, NULL, 0, 0), STATUS_SUCCESS);
    CHECKS(BCryptFinishHash(hash, digest, 20, 0), STATUS_SUCCESS);
    CHECK(same(digest, "fbdb1d1b18aa6c08324b7d64b71fb76370690e1d", 20));    /* HMAC-SHA1("", "") */
    CHECKS(BCryptDestroyHash(hash), STATUS_SUCCESS);
    CHECKS(BCryptCreateHash(sha, &hash, object + 1, length, NULL, 0, 0), STATUS_SUCCESS);
    CHECKS(BCryptHashData(hash, NULL, 0, 0), STATUS_SUCCESS);
    CHECKS(BCryptHashData(hash, NULL, 3, 0), STATUS_INVALID_PARAMETER);
    CHECKS(BCryptHashData(hash, (PUCHAR)"abc", 3, 1), STATUS_INVALID_PARAMETER);
    CHECKS(BCryptHashData(aes, (PUCHAR)"abc", 3, 0), STATUS_INVALID_HANDLE);
    CHECKS(BCryptHashData(hash, (PUCHAR)"a", 1, 0), STATUS_SUCCESS);
    CHECKS(BCryptHashData(hash, (PUCHAR)"bc", 2, 0), STATUS_SUCCESS);
    CHECKS(BCryptFinishHash(hash, digest, 19, 0), STATUS_INVALID_PARAMETER);
    CHECKS(BCryptFinishHash(hash, digest, 21, 0), STATUS_INVALID_PARAMETER);
    CHECKS(BCryptFinishHash(hash, digest, 20, 1), STATUS_INVALID_PARAMETER);
    CHECKS(BCryptFinishHash(hash, NULL, 20, 0), STATUS_INVALID_PARAMETER);
    CHECKS(BCryptFinishHash(hash, digest, 20, 0), STATUS_SUCCESS);
    CHECK(same(digest, "a9993e364706816aba3e25717850c26c9cd0d89d", 20));
    /* Finished: no more data, no second finish; destroy still accepted. */
    CHECKS(BCryptHashData(hash, (PUCHAR)"abc", 3, 0), STATUS_INVALID_HANDLE);
    CHECKS(BCryptFinishHash(hash, digest, 20, 0), STATUS_INVALID_HANDLE);
    /* Its metadata still answers, as on Windows. */
    CHECKS(BCryptGetProperty(hash, L"HashDigestLength", digest, 4, &length, 0), STATUS_SUCCESS);
    CHECK(*(ULONG *)digest == 20);
    CHECKS(BCryptGetProperty(hash, L"AlgorithmName", digest, 10, &length, 0), STATUS_SUCCESS);
    CHECK(length == 10 && !memcmp(digest, L"SHA1", 10));
    CHECKS(BCryptGetProperty(hash, L"HashBlockLength", digest, 4, &length, 0), STATUS_NOT_SUPPORTED);
    CHECKS(BCryptSetProperty(hash, L"ChainingMode", (PUCHAR)L"ChainingModeECB", 32, 0), STATUS_NOT_SUPPORTED);
    CHECKS(BCryptDestroyHash(hash), STATUS_SUCCESS);
    CHECKS(BCryptDestroyHash(hash), STATUS_INVALID_HANDLE);
    CHECKS(BCryptDestroyHash(sha), STATUS_INVALID_HANDLE);
    CHECKS(BCryptDestroyHash(NULL), STATUS_INVALID_HANDLE);
    /* A hash destroyed unfinished, with memory RDCCNG.SYS allocated. */
    CHECKS(BCryptCreateHash(hmac, &hash, NULL, 0, (PUCHAR)"key", 3, 0), STATUS_SUCCESS);
    CHECK(allocations == 4);
    CHECKS(BCryptHashData(hash, (PUCHAR)"abc", 3, 0), STATUS_SUCCESS);
    CHECKS(BCryptDestroyHash(hash), STATUS_SUCCESS);
    CHECKS(BCryptCloseAlgorithmProvider(sha, 0), STATUS_SUCCESS);
    CHECKS(BCryptCloseAlgorithmProvider(hmac, 0), STATUS_SUCCESS);
    CHECKS(BCryptCloseAlgorithmProvider(aes, 0), STATUS_SUCCESS);
    CHECK(allocations == 0);
}

/* The stubs' table and RDCCNG.SYS's exports name the same functions. */
static void testTable(void)
{
    FILE *f = fopen("kernel/rdccng.def", "r");
    char line[256], seen[32] = { 0 };
    unsigned long i, rows = 0;
    CHECK(f != NULL);
    while (f && fgets(line, sizeof(line), f)) {
        char name[128];
        if (line[0] != ' ' || sscanf(line, " %127[^=]=", name) != 1) continue;
        if (!strncmp(name, "Dll", 3)) continue;     /* the image's own, wkcngsys.c */
        ++rows;
        for (i = 0; i < WkCngExportCount; ++i)
            if (!strcmp(WkCngExports[i].Name, name)) { ++seen[i]; break; }
        CHECK(i < WkCngExportCount);
    }
    if (f) fclose(f);
    CHECK(rows == WkCngExportCount && WkCngExportCount == 12);
    for (i = 0; i < WkCngExportCount; ++i) CHECK(seen[i] == 1);
    for (i = 0; i < WkCngExportCount; ++i) {
        if (!strcmp(WkCngExports[i].Name, "BCryptOpenAlgorithmProvider"))
            CHECK(WkCngExports[i].Address == (void *)BCryptOpenAlgorithmProvider);
        if (!strcmp(WkCngExports[i].Name, "BCryptDecrypt"))
            CHECK(WkCngExports[i].Address == (void *)BCryptDecrypt);
    }
}

int main(void)
{
    testTable();
    testFips197();
    test38a();
    testSha1();
    testHmac();
    testNetr28u();
    testOpenClose();
    testProperties();
    testKeys();
    testCrypt();
    testHashContract();
    printf("wkcng_test: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
