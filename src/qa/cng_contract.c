/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * The BCrypt contract of design record 0116 as a driver sees it, through the
 * names cng.sys exports: the calls of section 2, the chaining value, padding,
 * the size query, the AES and SHA-1 answers and the HMAC flag. Each expected
 * answer is Microsoft's documentation or a reading of
 * docs/testing/cng-contract.md; the vectors are NIST SP 800-38A's, FIPS
 * 180-4's and RFC 2202's. Only calls that are safe on Windows' own cng.sys
 * are made: it checks no handle, so no stale or foreign one is passed.
 */
#include <ntddk.h>
#include "../kernel/wkcng.h"
#include "cng_contract.h"

#define OBJECT_BYTES 4096

/* Nonpaged in the driver, and kept off the stack. */
static UCHAR keyObject[OBJECT_BYTES], hashObject[OBJECT_BYTES];
static UCHAR in[64], out[80], again[80], iv[32], want[32], digest[24];
static ULONG checks, failed;
static char line[128];

/* SP 800-38A, appendix F: the AES-128 key, the IV of F.2 and the plaintext. */
static const UCHAR key128[16] = {
    0x2b,0x7e,0x15,0x16,0x28,0xae,0xd2,0xa6,0xab,0xf7,0x15,0x88,0x09,0xcf,0x4f,0x3c };
static const UCHAR iv38a[16] = { 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15 };
static const UCHAR plain38a[32] = {
    0x6b,0xc1,0xbe,0xe2,0x2e,0x40,0x9f,0x96,0xe9,0x3d,0x7e,0x11,0x73,0x93,0x17,0x2a,
    0xae,0x2d,0x8a,0x57,0x1e,0x03,0xac,0x9c,0x9e,0xb7,0x6f,0xac,0x45,0xaf,0x8e,0x51 };
static const UCHAR cbc38a[32] = {
    0x76,0x49,0xab,0xac,0x81,0x19,0xb2,0x46,0xce,0xe9,0x8e,0x9b,0x12,0xe9,0x19,0x7d,
    0x50,0x86,0xcb,0x9b,0x50,0x72,0x19,0xee,0x95,0xdb,0x11,0x3a,0x91,0x76,0x78,0xb2 };
static const UCHAR ecb38a[32] = {
    0x3a,0xd7,0x7b,0xb4,0x0d,0x7a,0x36,0x60,0xa8,0x9e,0xca,0xf3,0x24,0x66,0xef,0x97,
    0xf5,0xd3,0xd5,0x85,0x03,0xb9,0x69,0x9d,0xe7,0x85,0x89,0x5a,0x96,0xfd,0xba,0xaf };
static const UCHAR sha1Abc[20] = {
    0xa9,0x99,0x3e,0x36,0x47,0x06,0x81,0x6a,0xba,0x3e,0x25,0x71,0x78,0x50,0xc2,0x6c,0x9c,0xd0,0xd8,0x9d };
static const UCHAR hmacJefe[20] = {     /* RFC 2202, case 2 */
    0xef,0xfc,0xdf,0x6a,0xe5,0xeb,0x2f,0xa2,0xd2,0x74,0x16,0xd5,0xf1,0x84,0xdf,0x9c,0x25,0x9a,0x7c,0x79 };
static const UCHAR hmacLong[20] = {     /* RFC 2202, case 6 */
    0xaa,0x4a,0xe5,0xe1,0x52,0x72,0xd0,0x0e,0x95,0x70,0x56,0x37,0xce,0x8a,0x3b,0x55,0xed,0x40,0x21,0x12 };
static const UCHAR sha1Two[20] = {      /* FIPS 180-4's message of two blocks */
    0x84,0x98,0x3e,0x44,0x1c,0x3b,0xd2,0x6e,0xba,0xae,0x4a,0xa1,0xf9,0x51,0x29,0xe5,0xe5,0x46,0x70,0xf1 };
static const UCHAR fips192[16] = {      /* FIPS-197, C.2 and C.3 */
    0xdd,0xa9,0x7c,0xa4,0x86,0x4c,0xdf,0xe0,0x6e,0xaf,0x70,0xa0,0xec,0x0d,0x71,0x91 };
static const UCHAR fips256[16] = {
    0x8e,0xa2,0xb7,0xca,0x51,0x67,0x45,0xbf,0xea,0xfc,0x49,0x90,0x4b,0x49,0x60,0x89 };
/* netr28u.sys's own use: AES-128 under SHA-1("MEDI"), the bytes 0 to 31 read
 * as one CBC stream under a zero IV. */
static const UCHAR mediPlain[32] = {
    0x5c,0x19,0x6d,0xda,0x6e,0xe0,0x9c,0xfe,0x85,0x49,0x92,0xd8,0xd0,0xd9,0x01,0xac,
    0x57,0x77,0x47,0xb1,0xd4,0xe3,0xba,0x97,0xbf,0xef,0xca,0x6f,0xe1,0x19,0x8f,0x69 };

static char *text(char *to, const char *s)
{
    while (*s) *to++ = *s++;
    *to = 0;
    return to;
}

static char *hex(char *to, ULONG value)
{
    int shift;
    for (shift = 28; shift >= 0; shift -= 4) *to++ = "0123456789abcdef"[value >> shift & 15];
    *to = 0;
    return to;
}

static char *decimal(char *to, ULONG value)
{
    char digits[10];
    int n = 0;
    do digits[n++] = (char)('0' + value % 10); while (value /= 10);
    while (n) *to++ = digits[--n];
    *to = 0;
    return to;
}

static VOID is(const char *name, ULONG got, ULONG expected)
{
    char *p = text(line, name);
    ++checks;
    if (got == expected) {
        text(p, " ok");
    } else {
        ++failed;
        text(hex(text(hex(text(p, " FAILED "), got), " want "), expected), "");
    }
    CngSay(line);
}

static VOID st(const char *name, NTSTATUS got, NTSTATUS expected)
{
    is(name, (ULONG)got, (ULONG)expected);
}

/* The bytes that differ, 0 wanted. */
static VOID bytes(const char *name, const UCHAR *got, const UCHAR *expected, ULONG count)
{
    ULONG i, wrong = 0;
    for (i = 0; i < count; ++i) wrong += got[i] != expected[i];
    is(name, wrong, 0);
}

static VOID value(const char *name, ULONG got)
{
    hex(text(text(text(line, "value "), name), " "), got);
    CngSay(line);
}

static VOID copy(UCHAR *to, const UCHAR *from, ULONG count)
{
    ULONG i;
    for (i = 0; i < count; ++i) to[i] = from[i];
}

static VOID fill(UCHAR *to, UCHAR with, ULONG count)
{
    ULONG i;
    for (i = 0; i < count; ++i) to[i] = with;
}

static BCRYPT_ALG_HANDLE aes;

static BCRYPT_KEY_HANDLE newKey(const UCHAR *secret, ULONG count)
{
    BCRYPT_KEY_HANDLE key = NULL;
    NTSTATUS status = BCryptGenerateSymmetricKey(aes, &key, NULL, 0, (PUCHAR)secret, count, 0);
    if (!NT_SUCCESS(status)) st("a key for the next checks", status, STATUS_SUCCESS);
    return NT_SUCCESS(status) ? key : NULL;
}

/* The key's chaining value. A decrypted block is its ECB decryption XOR the
 * value the call starts from: the same block decrypted without an IV and then
 * under a zero IV differs by the value. It leaves the key's value changed. */
static NTSTATUS readChain(BCRYPT_KEY_HANDLE key, UCHAR *chain)
{
    ULONG got = 0, i;
    NTSTATUS status;
    fill(in, 0x5a, 16);
    status = BCryptDecrypt(key, in, 16, NULL, NULL, 0, out, 16, &got, 0);
    if (!NT_SUCCESS(status)) return status;
    fill(iv, 0, 16);
    status = BCryptDecrypt(key, in, 16, NULL, iv, 16, again, 16, &got, 0);
    for (i = 0; i < 16; ++i) chain[i] = (UCHAR)(out[i] ^ again[i]);
    return status;
}

static VOID chainIs(const char *name, BCRYPT_KEY_HANDLE key, const UCHAR *expected)
{
    static UCHAR zero[16], chain[16];
    NTSTATUS status = readChain(key, chain);
    if (!NT_SUCCESS(status)) st(name, status, STATUS_SUCCESS);
    else bytes(name, chain, expected ? expected : zero, 16);
}

/* Which of the candidates the key's value is, not judged: 0 zero, 1 to 4 the
 * blocks given, ffffffff none of them. */
static VOID chainWhich(const char *name, BCRYPT_KEY_HANDLE key, const UCHAR *one, const UCHAR *two,
    const UCHAR *three, const UCHAR *four)
{
    static UCHAR zero[16], chain[16];
    const UCHAR *candidate[5];
    ULONG i, k;
    candidate[0] = zero; candidate[1] = one; candidate[2] = two; candidate[3] = three; candidate[4] = four;
    {
        NTSTATUS status = readChain(key, chain);
        if (!NT_SUCCESS(status)) { st(name, status, STATUS_SUCCESS); return; }
    }
    for (k = 0; k < 5; ++k) {
        for (i = 0; i < 16 && chain[i] == candidate[k][i]; ++i) ;
        if (i == 16) break;
    }
    value(name, k < 5 ? k : 0xffffffffUL);
    if (k == 5)
        for (i = 0; i < 16; i += 4)
            value("  its bytes", (ULONG)chain[i] << 24 | (ULONG)chain[i + 1] << 16 | (ULONG)chain[i + 2] << 8 | chain[i + 3]);
}

static VOID vendorDriver(VOID)
{
    BCRYPT_ALG_HANDLE sha = NULL;
    BCRYPT_KEY_HANDLE key = NULL;
    BCRYPT_HASH_HANDLE hash = NULL;
    ULONG block = 0, aesBytes = 0, shaBytes = 0, got = 0, i;
    st("open SHA1", BCryptOpenAlgorithmProvider(&sha, L"SHA1", NULL, 0), STATUS_SUCCESS);
    if (!sha) return;
    st("BlockLength", BCryptGetProperty(aes, L"BlockLength", (PUCHAR)&block, 4, &got, 0), STATUS_SUCCESS);
    is("BlockLength is 16", block, 16);
    st("AES ObjectLength", BCryptGetProperty(aes, L"ObjectLength", (PUCHAR)&aesBytes, 4, &got, 0), STATUS_SUCCESS);
    st("SHA1 ObjectLength", BCryptGetProperty(sha, L"ObjectLength", (PUCHAR)&shaBytes, 4, &got, 0), STATUS_SUCCESS);
    value("AES ObjectLength", aesBytes);
    value("SHA1 ObjectLength", shaBytes);
    is("the objects fit this reading's buffers", aesBytes > OBJECT_BYTES || shaBytes > OBJECT_BYTES, 0);
    if (aesBytes > OBJECT_BYTES || shaBytes > OBJECT_BYTES) return;
    st("hash in the caller's object", BCryptCreateHash(sha, &hash, hashObject, shaBytes, NULL, 0, 0), STATUS_SUCCESS);
    if (!hash) return;
    st("hash MEDI", BCryptHashData(hash, (PUCHAR)"MEDIATEK", 4, 0), STATUS_SUCCESS);
    st("finish MEDI", BCryptFinishHash(hash, digest, 20, 0), STATUS_SUCCESS);
    st("key in the caller's object", BCryptGenerateSymmetricKey(aes, &key, keyObject, aesBytes, digest, 16, 0), STATUS_SUCCESS);
    if (!key) return;
    for (i = 0; i < 32; ++i) in[i] = (UCHAR)i;
    st("first block without an IV", BCryptDecrypt(key, in, 16, NULL, NULL, 0, out, block, &got, 0), STATUS_SUCCESS);
    is("first block's size", got, 16);
    st("second block without an IV", BCryptDecrypt(key, in + 16, 16, NULL, NULL, 0, out + 16, block, &got, 0), STATUS_SUCCESS);
    bytes("the blocks are one CBC stream under a zero IV", out, mediPlain, 32);
    /* The driver destroys neither object; this reading does, to leave none. */
    st("destroy the caller's key", BCryptDestroyKey(key), STATUS_SUCCESS);
    st("destroy the caller's hash", BCryptDestroyHash(hash), STATUS_SUCCESS);
    /* Windows takes a key object a byte short of ObjectLength, against its
     * documentation, which RDCCNG.SYS follows: read, not judged. */
    key = NULL;
    value("status of a key object one byte short", (ULONG)BCryptGenerateSymmetricKey(aes, &key, keyObject, aesBytes - 1, digest, 16, 0));
    if (key) BCryptDestroyKey(key);
    st("close SHA1", BCryptCloseAlgorithmProvider(sha, 0), STATUS_SUCCESS);
}

static VOID chaining(VOID)
{
    BCRYPT_KEY_HANDLE key = newKey(key128, 16);
    ULONG got = 0;
    if (!key) return;
    chainIs("a new key's chaining value is zero", key, NULL);
    copy(iv, iv38a, 16);
    copy(in, plain38a, 32);
    st("CBC block 1 with an IV", BCryptEncrypt(key, in, 16, NULL, iv, 16, out, 16, &got, 0), STATUS_SUCCESS);
    bytes("the IV buffer holds the last block", iv, cbc38a, 16);
    st("CBC block 2 without an IV", BCryptEncrypt(key, in + 16, 16, NULL, NULL, 0, out + 16, 16, &got, 0), STATUS_SUCCESS);
    bytes("SP 800-38A F.2.1 across the two calls", out, cbc38a, 32);
    st("CBC decrypt block 1 with an IV", (copy(iv, iv38a, 16), copy(in, cbc38a, 32),
        BCryptDecrypt(key, in, 16, NULL, iv, 16, out, 16, &got, 0)), STATUS_SUCCESS);
    st("CBC decrypt block 2 without an IV", BCryptDecrypt(key, in + 16, 16, NULL, NULL, 0, out + 16, 16, &got, 0), STATUS_SUCCESS);
    bytes("SP 800-38A F.2.2 across the two calls", out, plain38a, 32);
    chainIs("the last ciphertext block is the key's value", key, cbc38a + 16);
    /* A refused call and a call of no block change nothing. */
    copy(iv, iv38a, 16);
    st("a full call sets the value", BCryptEncrypt(key, in, 16, NULL, iv, 16, want, 16, &got, 0), STATUS_SUCCESS);
    st("a partial block refused", BCryptEncrypt(key, in, 15, NULL, NULL, 0, out, 16, &got, 0), STATUS_INVALID_BUFFER_SIZE);
    st("no block with an IV", (copy(iv, iv38a, 16), BCryptEncrypt(key, in, 0, NULL, iv, 16, out, 16, &got, 0)), STATUS_SUCCESS);
    bytes("no block leaves the IV buffer", iv, iv38a, 16);
    chainIs("the refused and the empty call kept the value", key, want);
    st("IV property of 15 bytes", BCryptSetProperty(key, L"IV", (PUCHAR)iv38a, 15, 0), STATUS_INVALID_PARAMETER);
    st("IV property", BCryptSetProperty(key, L"IV", (PUCHAR)iv38a, 16, 0), STATUS_SUCCESS);
    chainIs("the IV property is the key's value", key, iv38a);
    st("destroy the chaining key", BCryptDestroyKey(key), STATUS_SUCCESS);
}

/* The key's value set before a reading of what a call leaves in it. */
static VOID setChain(BCRYPT_KEY_HANDLE key, const UCHAR *start)
{
    st("the key's value set for the next reading", BCryptSetProperty(key, L"IV", (PUCHAR)start, 16, 0), STATUS_SUCCESS);
}

static VOID padding(VOID)
{
    BCRYPT_KEY_HANDLE key = newKey(key128, 16);
    ULONG got = 0, i;
    static UCHAR message[32], start[16];
    if (!key) return;
    fill(start, 0x77, 16);
    copy(in, plain38a, 20);
    st("padded size query", BCryptEncrypt(key, in, 20, NULL, NULL, 0, NULL, 0, &got, WKCNG_BLOCK_PADDING), STATUS_SUCCESS);
    is("padded size of 20 bytes", got, 32);
    st("size query with a short IV", BCryptEncrypt(key, in, 16, NULL, iv, 15, NULL, 0, &got, 0), STATUS_SUCCESS);
    copy(iv, iv38a, 16);
    st("padded encryption", BCryptEncrypt(key, in, 20, NULL, iv, 16, message, 32, &got, WKCNG_BLOCK_PADDING), STATUS_SUCCESS);
    is("padded encryption's size", got, 32);
    bytes("its first block is F.2.1's", message, cbc38a, 16);
    bytes("its last block is in the IV buffer", iv, message + 16, 16);
    chainIs("padded encryption leaves the key's value zero", key, NULL);
    st("padded decryption", (copy(iv, iv38a, 16), BCryptDecrypt(key, message, 32, NULL, iv, 16, out, 32, &got, WKCNG_BLOCK_PADDING)), STATUS_SUCCESS);
    is("padded decryption's size", got, 20);
    bytes("padded decryption's bytes", out, plain38a, 20);
    chainIs("padded decryption leaves the key's value zero", key, NULL);
    st("padded decryption into 15 bytes", (copy(iv, iv38a, 16), BCryptDecrypt(key, message, 32, NULL, iv, 16, out, 15, &got, WKCNG_BLOCK_PADDING)), STATUS_BUFFER_TOO_SMALL);
    is("its size is the input's", got, 32);
    bytes("its IV buffer is kept", iv, iv38a, 16);
    st("padded decryption into 19 bytes", BCryptDecrypt(key, message, 32, NULL, iv, 16, out, 19, &got, WKCNG_BLOCK_PADDING), STATUS_BUFFER_TOO_SMALL);
    is("its size is the plaintext's", got, 20);
    bytes("its IV buffer holds the last block", iv, message + 16, 16);
    /* Bad padding: the unpadded F.2.1 ciphertext ends in 0x51. */
    setChain(key, start);
    copy(iv, iv38a, 16);
    copy(in, cbc38a, 32);
    got = 0xaaaaaaaaUL;
    fill(out, 0xee, 48);
    st("bad padding", BCryptDecrypt(key, in, 32, NULL, iv, 16, out, 32, &got, WKCNG_BLOCK_PADDING), STATUS_DATA_ERROR);
    value("size after bad padding, 32 bytes ending in 51", got);
    for (i = 32; i && out[i - 1] == 0xee; --i) ;
    value("output bytes changed by it", i);
    bytes("bad padding leaves the last block in the IV buffer", iv, cbc38a + 16, 16);
    chainWhich("bad padding, IV given", key, cbc38a + 16, cbc38a, iv38a, start);
    setChain(key, start);
    copy(in, cbc38a, 32);
    st("its status, no IV", BCryptDecrypt(key, in, 32, NULL, NULL, 0, out, 32, &got, WKCNG_BLOCK_PADDING), STATUS_DATA_ERROR);
    chainWhich("bad padding, no IV", key, cbc38a + 16, cbc38a, iv38a, start);
    setChain(key, start);
    copy(iv, iv38a, 16);
    copy(in, cbc38a, 16);
    st("its status, one block", BCryptDecrypt(key, in, 16, NULL, iv, 16, out, 16, &got, WKCNG_BLOCK_PADDING), STATUS_DATA_ERROR);
    chainWhich("bad padding, one block", key, cbc38a, cbc38a + 16, iv38a, start);
    setChain(key, start);
    copy(iv, iv38a, 16);
    st("19 bytes of output again", BCryptDecrypt(key, message, 32, NULL, iv, 16, out, 19, &got, WKCNG_BLOCK_PADDING), STATUS_BUFFER_TOO_SMALL);
    chainWhich("output too short for the plaintext", key, message + 16, message, iv38a, start);
    setChain(key, start);
    copy(iv, iv38a, 16);
    st("15 bytes of output again", BCryptDecrypt(key, message, 32, NULL, iv, 16, out, 15, &got, WKCNG_BLOCK_PADDING), STATUS_BUFFER_TOO_SMALL);
    chainWhich("output too short for all but the last block", key, message + 16, message, iv38a, start);
    /* One block whose plaintext ends in 0x00: made by CBC of a block of our own. */
    copy(iv, iv38a, 16);
    fill(in, 0, 16);
    st("a block ending in 00", BCryptEncrypt(key, in, 16, NULL, iv, 16, want, 16, &got, 0), STATUS_SUCCESS);
    copy(iv, iv38a, 16);
    got = 0xaaaaaaaaUL;
    st("padding of 00", BCryptDecrypt(key, want, 16, NULL, iv, 16, out, 16, &got, WKCNG_BLOCK_PADDING), STATUS_DATA_ERROR);
    value("size after padding of 00, 16 bytes", got);
    /* A last byte in range, one of the bytes before it wrong. */
    copy(iv, iv38a, 16);
    fill(in, 4, 16);
    in[12] = 5;
    st("a block ending in 05 04 04 04", BCryptEncrypt(key, in, 16, NULL, iv, 16, want, 16, &got, 0), STATUS_SUCCESS);
    copy(iv, iv38a, 16);
    got = 0xaaaaaaaaUL;
    st("padding of 05 04 04 04", BCryptDecrypt(key, want, 16, NULL, iv, 16, out, 16, &got, WKCNG_BLOCK_PADDING), STATUS_DATA_ERROR);
    value("size after padding of 05 04 04 04, 16 bytes", got);
    st("destroy the padding key", BCryptDestroyKey(key), STATUS_SUCCESS);
}

static VOID modesAndKeys(VOID)
{
    BCRYPT_ALG_HANDLE ecb = NULL, none = NULL;
    BCRYPT_KEY_HANDLE key = NULL;
    static UCHAR longKey[33];
    ULONG got = 0, i;
    WKCNG_KEY_LENGTHS lengths;
    st("open XYZ", BCryptOpenAlgorithmProvider(&none, L"XYZ", NULL, 0), STATUS_NOT_FOUND);
    st("open with a bogus provider", BCryptOpenAlgorithmProvider(&none, L"AES", L"Bogus", 0), STATUS_NOT_FOUND);
    st("KeyLengths", BCryptGetProperty(aes, L"KeyLengths", (PUCHAR)&lengths, sizeof(lengths), &got, 0), STATUS_SUCCESS);
    is("KeyLengths are 128 to 256 by 64", lengths.MinLength == 128 && lengths.MaxLength == 256 && lengths.Increment == 64, 1);
    st("open AES for ECB", BCryptOpenAlgorithmProvider(&ecb, L"AES", L"Microsoft Primitive Provider", 0), STATUS_SUCCESS);
    if (!ecb) return;
    /* The mode is read to its NUL, whatever the length given. */
    st("ChainingModeECB with length 0", BCryptSetProperty(ecb, L"ChainingMode", (PUCHAR)L"ChainingModeECB", 0, 0), STATUS_SUCCESS);
    st("ChainingModeN/A", BCryptSetProperty(ecb, L"ChainingMode", (PUCHAR)L"ChainingModeN/A", 32, 0), STATUS_NOT_SUPPORTED);
    st("an unknown mode", BCryptSetProperty(ecb, L"ChainingMode", (PUCHAR)L"ChainingModeXYZ", 32, 0), STATUS_INVALID_PARAMETER);
    st("ECB key", BCryptGenerateSymmetricKey(ecb, &key, NULL, 0, (PUCHAR)key128, 16, 0), STATUS_SUCCESS);
    if (key) {
        copy(in, plain38a, 32);
        st("ECB encryption", BCryptEncrypt(key, in, 32, NULL, NULL, 0, out, 32, &got, 0), STATUS_SUCCESS);
        bytes("SP 800-38A F.1.1", out, ecb38a, 32);
        copy(iv, iv38a, 16);
        st("an IV with ECB", BCryptEncrypt(key, in, 16, NULL, iv, 16, out, 16, &got, 0), STATUS_INVALID_PARAMETER);
        st("destroy the ECB key", BCryptDestroyKey(key), STATUS_SUCCESS);
    }
    st("close AES for ECB", BCryptCloseAlgorithmProvider(ecb, 0), STATUS_SUCCESS);
    st("a secret of 17 bytes", BCryptGenerateSymmetricKey(aes, &key, NULL, 0, (PUCHAR)plain38a, 17, 0), STATUS_INVALID_PARAMETER);
    /* FIPS-197, C.2 and C.3, each way: one block under a new key's zero value. */
    for (i = 0; i < 32; ++i) longKey[i] = (UCHAR)i;
    for (i = 0; i < 16; ++i) in[i] = (UCHAR)(i * 0x11);
    key = newKey(longKey, 24);
    if (key) {
        st("AES-192 encryption", BCryptEncrypt(key, in, 16, NULL, NULL, 0, out, 16, &got, 0), STATUS_SUCCESS);
        bytes("FIPS-197 C.2", out, fips192, 16);
        fill(iv, 0, 16);
        st("AES-192 decryption", BCryptDecrypt(key, (PUCHAR)fips192, 16, NULL, iv, 16, out, 16, &got, 0), STATUS_SUCCESS);
        bytes("FIPS-197 C.2 back", out, in, 16);
        BCryptDestroyKey(key);
    }
    key = newKey(longKey, 32);
    if (key) {
        st("AES-256 encryption", BCryptEncrypt(key, in, 16, NULL, NULL, 0, out, 16, &got, 0), STATUS_SUCCESS);
        bytes("FIPS-197 C.3", out, fips256, 16);
        fill(iv, 0, 16);
        st("AES-256 decryption", BCryptDecrypt(key, (PUCHAR)fips256, 16, NULL, iv, 16, out, 16, &got, 0), STATUS_SUCCESS);
        bytes("FIPS-197 C.3 back", out, in, 16);
        BCryptDestroyKey(key);
    }
    /* 33 bytes give the 256-bit key of the first 32. */
    for (i = 0; i < 33; ++i) longKey[i] = (UCHAR)(i * 7);
    key = newKey(longKey, 32);
    if (key) {
        BCryptEncrypt(key, in, 16, NULL, NULL, 0, want, 16, &got, 0);
        BCryptDestroyKey(key);
        key = newKey(longKey, 33);
    }
    if (key) {
        st("KeyLength", BCryptGetProperty(key, L"KeyLength", (PUCHAR)&i, 4, &got, 0), STATUS_SUCCESS);
        is("a secret of 33 bytes is a 256-bit key", i, 256);
        BCryptEncrypt(key, in, 16, NULL, NULL, 0, out, 16, &got, 0);
        bytes("its bytes past 32 are ignored", out, want, 16);
        st("encryption of a NULL input", BCryptEncrypt(key, NULL, 0, NULL, NULL, 0, out, 16, &got, 0), STATUS_INVALID_PARAMETER);
        BCryptDestroyKey(key);
    }
}

static VOID hashes(VOID)
{
    BCRYPT_ALG_HANDLE sha = NULL, hmac = NULL;
    BCRYPT_HASH_HANDLE hash = NULL;
    ULONG got = 0, length = 0;
    st("open SHA1 for abc", BCryptOpenAlgorithmProvider(&sha, L"SHA1", NULL, 0), STATUS_SUCCESS);
    if (!sha) return;
    st("a secret on a plain hash", BCryptCreateHash(sha, &hash, NULL, 0, (PUCHAR)"Jefe", 4, 0), STATUS_INVALID_PARAMETER);
    st("hash in CNG's memory", BCryptCreateHash(sha, &hash, NULL, 0, NULL, 0, 0), STATUS_SUCCESS);
    if (hash) {
        BCryptHashData(hash, (PUCHAR)"a", 1, 0);
        BCryptHashData(hash, (PUCHAR)"bc", 2, 0);
        st("finish into 19 bytes", BCryptFinishHash(hash, digest, 19, 0), STATUS_INVALID_PARAMETER);
        st("finish abc", BCryptFinishHash(hash, digest, 20, 0), STATUS_SUCCESS);
        bytes("SHA-1 of abc", digest, sha1Abc, 20);
        st("a finished hash's length", BCryptGetProperty(hash, L"HashDigestLength", (PUCHAR)&length, 4, &got, 0), STATUS_SUCCESS);
        is("a finished hash's length is 20", length, 20);
        st("data after the finish", BCryptHashData(hash, (PUCHAR)"a", 1, 0), STATUS_INVALID_HANDLE);
        st("destroy the finished hash", BCryptDestroyHash(hash), STATUS_SUCCESS);
        hash = NULL;
    }
    hash = NULL;
    st("hash two blocks", BCryptCreateHash(sha, &hash, NULL, 0, NULL, 0, 0), STATUS_SUCCESS);
    if (hash) {
        BCryptHashData(hash, (PUCHAR)"abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56, 0);
        st("finish two blocks", BCryptFinishHash(hash, digest, 20, 0), STATUS_SUCCESS);
        bytes("SHA-1 of two blocks", digest, sha1Two, 20);
        BCryptDestroyHash(hash);
        hash = NULL;
    }
    st("close SHA1 for abc", BCryptCloseAlgorithmProvider(sha, 0), STATUS_SUCCESS);
    st("open SHA1 with the HMAC flag", BCryptOpenAlgorithmProvider(&hmac, L"SHA1", NULL, WKCNG_HMAC_FLAG), STATUS_SUCCESS);
    if (!hmac) return;
    st("HMAC hash", BCryptCreateHash(hmac, &hash, NULL, 0, (PUCHAR)"Jefe", 4, 0), STATUS_SUCCESS);
    if (hash) {
        BCryptHashData(hash, (PUCHAR)"what do ya want for nothing?", 28, 0);
        st("finish HMAC", BCryptFinishHash(hash, digest, 20, 0), STATUS_SUCCESS);
        bytes("RFC 2202 case 2", digest, hmacJefe, 20);
        st("destroy the HMAC hash", BCryptDestroyHash(hash), STATUS_SUCCESS);
    }
    hash = NULL;
    fill(out, 0xaa, 80);
    st("HMAC hash with 80 bytes of key", BCryptCreateHash(hmac, &hash, NULL, 0, out, 80, 0), STATUS_SUCCESS);
    if (hash) {
        BCryptHashData(hash, (PUCHAR)"Test Using Larger Than Block-Size Key - Hash Key First", 54, 0);
        st("finish HMAC with 80 bytes of key", BCryptFinishHash(hash, digest, 20, 0), STATUS_SUCCESS);
        bytes("RFC 2202 case 6", digest, hmacLong, 20);
        BCryptDestroyHash(hash);
    }
    st("close SHA1 with the HMAC flag", BCryptCloseAlgorithmProvider(hmac, 0), STATUS_SUCCESS);
}

/* AES opened with BCRYPT_ALG_HANDLE_HMAC_FLAG: opened, and the flag changes
 * nothing for AES, which stays no hash. */
static VOID aesHmacFlag(VOID)
{
    BCRYPT_ALG_HANDLE alg = NULL;
    BCRYPT_KEY_HANDLE key = NULL;
    BCRYPT_HASH_HANDLE hash = NULL;
    ULONG got = 0;
    st("open AES with the HMAC flag", BCryptOpenAlgorithmProvider(&alg, L"AES", NULL, WKCNG_HMAC_FLAG), STATUS_SUCCESS);
    if (!alg) return;
    st("a hash of it", BCryptCreateHash(alg, &hash, NULL, 0, NULL, 0, 0), STATUS_NOT_SUPPORTED);
    st("a hash of it with a secret", BCryptCreateHash(alg, &hash, NULL, 0, (PUCHAR)"Jefe", 4, 0), STATUS_NOT_SUPPORTED);
    st("HashDigestLength of it", BCryptGetProperty(alg, L"HashDigestLength", (PUCHAR)&got, 4, &got, 0), STATUS_NOT_SUPPORTED);
    st("a key of it", BCryptGenerateSymmetricKey(alg, &key, NULL, 0, (PUCHAR)key128, 16, 0), STATUS_SUCCESS);
    if (key) {
        copy(iv, iv38a, 16);
        copy(in, plain38a, 32);
        st("CBC with that key", BCryptEncrypt(key, in, 32, NULL, iv, 16, out, 32, &got, 0), STATUS_SUCCESS);
        bytes("F.2.1 with that key", out, cbc38a, 32);
        st("destroy that key", BCryptDestroyKey(key), STATUS_SUCCESS);
    }
    st("close AES with the HMAC flag", BCryptCloseAlgorithmProvider(alg, 0), STATUS_SUCCESS);
}

/* With BCRYPT_PROV_DISPATCH the objects may be used at DISPATCH_LEVEL. */
static VOID atDispatch(VOID)
{
    BCRYPT_ALG_HANDLE alg = NULL, sha = NULL;
    BCRYPT_KEY_HANDLE key = NULL;
    BCRYPT_HASH_HANDLE hash = NULL;
    ULONG got = 0, aesBytes = 0, shaBytes = 0;
    NTSTATUS made, crypted, hashed, fed, finished;
    st("open AES for DISPATCH_LEVEL", BCryptOpenAlgorithmProvider(&alg, L"AES", NULL, WKCNG_PROV_DISPATCH), STATUS_SUCCESS);
    st("open SHA1 for DISPATCH_LEVEL", BCryptOpenAlgorithmProvider(&sha, L"SHA1", NULL, WKCNG_PROV_DISPATCH), STATUS_SUCCESS);
    if (!alg || !sha) return;
    st("its AES ObjectLength", BCryptGetProperty(alg, L"ObjectLength", (PUCHAR)&aesBytes, 4, &got, 0), STATUS_SUCCESS);
    is("the size of that", got, 4);
    got = 0;
    st("its SHA1 ObjectLength", BCryptGetProperty(sha, L"ObjectLength", (PUCHAR)&shaBytes, 4, &got, 0), STATUS_SUCCESS);
    is("the size of that too", got, 4);
    value("AES ObjectLength for DISPATCH_LEVEL", aesBytes);
    value("SHA1 ObjectLength for DISPATCH_LEVEL", shaBytes);
    is("those objects fit", !aesBytes || aesBytes > OBJECT_BYTES || !shaBytes || shaBytes > OBJECT_BYTES, 0);
    if (!aesBytes || aesBytes > OBJECT_BYTES || !shaBytes || shaBytes > OBJECT_BYTES) return;
    copy(iv, iv38a, 16);
    copy(in, plain38a, 32);
    /* Nothing of the calls before is left where these must write. */
    fill(out, 0xee, 48);
    fill(digest, 0xee, 20);
    got = 0;
    crypted = hashed = fed = finished = STATUS_INVALID_HANDLE;
    CngRaise();
    made = BCryptGenerateSymmetricKey(alg, &key, keyObject, aesBytes, (PUCHAR)key128, 16, 0);
    if (NT_SUCCESS(made)) crypted = BCryptEncrypt(key, in, 32, NULL, iv, 16, out, 32, &got, 0);
    hashed = BCryptCreateHash(sha, &hash, hashObject, shaBytes, NULL, 0, 0);
    if (NT_SUCCESS(hashed)) {
        fed = BCryptHashData(hash, (PUCHAR)"abc", 3, 0);
        finished = BCryptFinishHash(hash, digest, 20, 0);
    }
    CngLower();
    st("a key at DISPATCH_LEVEL", made, STATUS_SUCCESS);
    st("CBC at DISPATCH_LEVEL", crypted, STATUS_SUCCESS);
    if (NT_SUCCESS(crypted)) {
        is("its size", got, 32);
        bytes("F.2.1 at DISPATCH_LEVEL", out, cbc38a, 32);
    }
    st("a hash at DISPATCH_LEVEL", hashed, STATUS_SUCCESS);
    st("its data", fed, STATUS_SUCCESS);
    st("its finish", finished, STATUS_SUCCESS);
    if (NT_SUCCESS(finished)) bytes("abc at DISPATCH_LEVEL", digest, sha1Abc, 20);
    if (NT_SUCCESS(made)) BCryptDestroyKey(key);
    if (NT_SUCCESS(hashed)) BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(alg, 0);
    BCryptCloseAlgorithmProvider(sha, 0);
}

ULONG CngContract(VOID)
{
    checks = failed = 0;
    aes = NULL;
    st("open AES", BCryptOpenAlgorithmProvider(&aes, L"AES", NULL, 0), STATUS_SUCCESS);
    if (aes) {
        vendorDriver();
        chaining();
        padding();
        modesAndKeys();
        hashes();
        aesHmacFlag();
        atDispatch();
        st("close AES", BCryptCloseAlgorithmProvider(aes, 0), STATUS_SUCCESS);
        st("close a NULL handle", BCryptCloseAlgorithmProvider(NULL, 0), STATUS_INVALID_HANDLE);
    }
    text(decimal(text(decimal(line, checks), " checks, "), failed), " failed");
    CngSay(line);
    return failed;
}
