/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * RDCCNG.SYS: the BCrypt functions of kernel-mode CNG for systems that have
 * no cng.sys (design record 0116). Served: AES with the ECB and CBC
 * chaining modes, and SHA-1, plain and HMAC. The contract (statuses, the
 * size query, padding, the chaining value a key keeps) follows Microsoft's
 * BCrypt documentation and, where it is silent, the readings recorded in
 * docs/testing/cng-contract.md.
 *
 * The image's own entry points (DriverEntry, DllInitialize, DllUnload) are in
 * wkcngsys.c, so that a loader stub can link this file with wkcngtab.c.
 *
 * IRQL: nothing here pages, waits or takes a lock, so every function runs
 * at IRQL <= DISPATCH_LEVEL whether or not BCRYPT_PROV_DISPATCH was given.
 * Memory RDCCNG.SYS allocates is non-paged. A key or hash handle must not be
 * used by two threads at once, as the CNG documentation says.
 */
#include <ntddk.h>
#ifndef NTDDI_VERSION                   /* the WDK 7.1 builds (WKN6.SYS for XP) declare these themselves */
#include "wkddk.h"
#endif
#include "wkcng.h"
#include "wkcngalg.h"

#ifdef WK_HOST_TEST
PVOID WkCngTestAllocate(ULONG bytes);
VOID WkCngTestFree(PVOID block);
#define cngAllocate(bytes) WkCngTestAllocate(bytes)
#define cngFree(block) WkCngTestFree(block)
#else
#define cngAllocate(bytes) ExAllocatePool(NonPagedPool, bytes)
#define cngFree(block) ExFreePool(block)
#endif

#define MAGIC_ALG 0x67416b57UL          /* "WkAg" */
#define MAGIC_KEY 0x794b6b57UL          /* "WkKy" */
#define MAGIC_HASH 0x73486b57UL         /* "WkHs" */
#define MAGIC_HASH_DONE 0x64486b57UL    /* "WkHd": finished, only destroy accepted */

/* No object lives in the lowest 64 KB of kernel space, and the pseudo
 * handles of later Windows (BCRYPT_AES_ECB_ALG_HANDLE and its kin) are
 * small numbers there; such a handle is refused without being read. */
#define LOWEST_OBJECT 0x10000UL
#define ALIGNMENT 8

enum { ALG_AES = 1, ALG_SHA1 = 2 };
enum { MODE_ECB = 1, MODE_CBC = 2 };

typedef struct CNG_ALG {
    ULONG Magic;
    ULONG Algorithm;
    ULONG Flags;
    ULONG Mode;                         /* AES: the mode a new key takes */
} CNG_ALG;

typedef struct CNG_KEY {
    ULONG Magic;
    ULONG Mode;
    ULONG KeyBytes;
    PVOID Allocation;                   /* non-NULL when RDCCNG.SYS allocated the object */
    UCHAR Chain[WK_AES_BLOCK];          /* the key's own chaining value, zero at creation */
    WK_AES Aes;
} CNG_KEY;

typedef struct CNG_HASH {
    ULONG Magic;
    ULONG Hmac;
    PVOID Allocation;
    WK_SHA1 Inner;
    UCHAR Outer[WK_SHA1_BLOCK];         /* HMAC: the key XOR opad */
} CNG_HASH;

static const WCHAR algAes[] = L"AES";
static const WCHAR algSha1[] = L"SHA1";
static const WCHAR providerName[] = L"Microsoft Primitive Provider";
static const WCHAR propObjectLength[] = L"ObjectLength";
static const WCHAR propBlockLength[] = L"BlockLength";
static const WCHAR propChainingMode[] = L"ChainingMode";
static const WCHAR propKeyLengths[] = L"KeyLengths";
static const WCHAR propAlgorithmName[] = L"AlgorithmName";
static const WCHAR propBlockSizeList[] = L"BlockSizeList";
static const WCHAR propHashLength[] = L"HashDigestLength";
static const WCHAR propHashBlockLength[] = L"HashBlockLength";
static const WCHAR propKeyLength[] = L"KeyLength";
static const WCHAR propKeyStrength[] = L"KeyStrength";
static const WCHAR propIv[] = L"IV";
static const WCHAR modeEcb[] = L"ChainingModeECB";
static const WCHAR modeCbc[] = L"ChainingModeCBC";
/* Documented modes that RDCCNG.SYS does not serve (record 0116, section 4). */
static const WCHAR *const modesRefused[] = {
    L"ChainingModeCFB", L"ChainingModeCCM", L"ChainingModeGCM", L"ChainingModeN/A"
};

static ULONG wideLength(const WCHAR *s)
{
    ULONG n = 0;
    while (s[n]) ++n;
    return n;
}

static int wideEqual(const WCHAR *a, const WCHAR *b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

static void copyBytes(PUCHAR to, const UCHAR *from, ULONG bytes)
{
    while (bytes--) *to++ = *from++;
}

static PUCHAR aligned(PUCHAR p)
{
    return (PUCHAR)(((ULONG_PTR)p + (ALIGNMENT - 1)) & ~(ULONG_PTR)(ALIGNMENT - 1));
}

static int isObject(PVOID handle, ULONG magic)
{
    if ((ULONG_PTR)handle < LOWEST_OBJECT || (ULONG_PTR)handle % ALIGNMENT) return 0;
    return *(const ULONG *)handle == magic;
}

/* Places an object in the caller's buffer, or allocates it when the caller
 * gives none (Windows 7 accepts a NULL buffer of length 0; CNG then owns the
 * memory). The caller's buffer is used from its first aligned byte. */
static NTSTATUS placeObject(PUCHAR buffer, ULONG bytes, ULONG size, PUCHAR *object, PVOID *allocation)
{
    ULONG need = size + ALIGNMENT - 1, i;
    *allocation = NULL;
    if (!buffer) {
        if (bytes) return STATUS_INVALID_PARAMETER;
        buffer = (PUCHAR)cngAllocate(need);
        if (!buffer) return STATUS_NO_MEMORY;
        *allocation = buffer;
    } else if (bytes < need) {
        return STATUS_BUFFER_TOO_SMALL;
    }
    *object = aligned(buffer);
    for (i = 0; i < size; ++i) (*object)[i] = 0;
    return STATUS_SUCCESS;
}

static VOID releaseObject(PVOID object, ULONG size, PVOID allocation)
{
    WkCngWipe(object, size);
    if (allocation) cngFree(allocation);
}

NTSTATUS NTAPI BCryptOpenAlgorithmProvider(BCRYPT_ALG_HANDLE *phAlgorithm, const WCHAR *pszAlgId,
    const WCHAR *pszImplementation, ULONG dwFlags)
{
    CNG_ALG *alg;
    ULONG algorithm;
    if (!phAlgorithm || !pszAlgId) return STATUS_INVALID_PARAMETER;
    if (dwFlags & ~(WKCNG_PROV_DISPATCH | WKCNG_HMAC_FLAG)) return STATUS_INVALID_PARAMETER;
    if (pszImplementation && !wideEqual(pszImplementation, providerName)) return STATUS_NOT_FOUND;
    if (wideEqual(pszAlgId, algAes)) algorithm = ALG_AES;
    else if (wideEqual(pszAlgId, algSha1)) algorithm = ALG_SHA1;
    else return STATUS_NOT_FOUND;
    alg = (CNG_ALG *)cngAllocate(sizeof(*alg));
    if (!alg) return STATUS_NO_MEMORY;
    alg->Magic = MAGIC_ALG;
    alg->Algorithm = algorithm;
    alg->Flags = dwFlags;
    alg->Mode = MODE_CBC;               /* CNG's default for AES */
    *phAlgorithm = alg;
    return STATUS_SUCCESS;
}

/* dwFlags is reserved; Windows does not refuse a value there, nor does this. */
NTSTATUS NTAPI BCryptCloseAlgorithmProvider(BCRYPT_ALG_HANDLE hAlgorithm, ULONG dwFlags)
{
    (void)dwFlags;
    if (!isObject(hAlgorithm, MAGIC_ALG)) return STATUS_INVALID_HANDLE;
    WkCngWipe(hAlgorithm, sizeof(CNG_ALG));
    cngFree(hAlgorithm);
    return STATUS_SUCCESS;
}

static NTSTATUS answer(const void *value, ULONG bytes, PUCHAR out, ULONG cbOut, ULONG *pcb)
{
    *pcb = bytes;
    if (!out) return STATUS_SUCCESS;
    if (cbOut < bytes) return STATUS_BUFFER_TOO_SMALL;
    copyBytes(out, (const UCHAR *)value, bytes);
    return STATUS_SUCCESS;
}

static NTSTATUS answerUlong(ULONG value, PUCHAR out, ULONG cbOut, ULONG *pcb)
{
    return answer(&value, sizeof(value), out, cbOut, pcb);
}

static NTSTATUS answerString(const WCHAR *s, PUCHAR out, ULONG cbOut, ULONG *pcb)
{
    return answer(s, (wideLength(s) + 1) * sizeof(WCHAR), out, cbOut, pcb);
}

static const WCHAR *modeName(ULONG mode)
{
    return mode == MODE_ECB ? modeEcb : modeCbc;
}

NTSTATUS NTAPI BCryptGetProperty(BCRYPT_HANDLE hObject, const WCHAR *pszProperty, PUCHAR pbOutput,
    ULONG cbOutput, ULONG *pcbResult, ULONG dwFlags)
{
    /* A finished hash still answers its metadata, as on Windows. */
    if (!isObject(hObject, MAGIC_ALG) && !isObject(hObject, MAGIC_KEY) && !isObject(hObject, MAGIC_HASH) &&
        !isObject(hObject, MAGIC_HASH_DONE))
        return STATUS_INVALID_HANDLE;
    if (!pszProperty || !pcbResult || dwFlags) return STATUS_INVALID_PARAMETER;
    if (isObject(hObject, MAGIC_ALG)) {
        const CNG_ALG *alg = (const CNG_ALG *)hObject;
        if (wideEqual(pszProperty, propAlgorithmName))
            return answerString(alg->Algorithm == ALG_AES ? algAes : algSha1, pbOutput, cbOutput, pcbResult);
        if (alg->Algorithm == ALG_AES) {
            if (wideEqual(pszProperty, propObjectLength))
                return answerUlong(sizeof(CNG_KEY) + ALIGNMENT - 1, pbOutput, cbOutput, pcbResult);
            if (wideEqual(pszProperty, propBlockLength) || wideEqual(pszProperty, propBlockSizeList))
                return answerUlong(WK_AES_BLOCK, pbOutput, cbOutput, pcbResult);
            if (wideEqual(pszProperty, propChainingMode))
                return answerString(modeName(alg->Mode), pbOutput, cbOutput, pcbResult);
            if (wideEqual(pszProperty, propKeyLengths)) {
                WKCNG_KEY_LENGTHS lengths;
                lengths.MinLength = 128; lengths.MaxLength = 256; lengths.Increment = 64;
                return answer(&lengths, sizeof(lengths), pbOutput, cbOutput, pcbResult);
            }
        } else {
            if (wideEqual(pszProperty, propObjectLength))
                return answerUlong(sizeof(CNG_HASH) + ALIGNMENT - 1, pbOutput, cbOutput, pcbResult);
            if (wideEqual(pszProperty, propHashLength))
                return answerUlong(WK_SHA1_DIGEST, pbOutput, cbOutput, pcbResult);
            if (wideEqual(pszProperty, propHashBlockLength))
                return answerUlong(WK_SHA1_BLOCK, pbOutput, cbOutput, pcbResult);
        }
    } else if (isObject(hObject, MAGIC_KEY)) {
        const CNG_KEY *key = (const CNG_KEY *)hObject;
        if (wideEqual(pszProperty, propAlgorithmName))
            return answerString(algAes, pbOutput, cbOutput, pcbResult);
        if (wideEqual(pszProperty, propChainingMode))
            return answerString(modeName(key->Mode), pbOutput, cbOutput, pcbResult);
        if (wideEqual(pszProperty, propBlockLength))
            return answerUlong(WK_AES_BLOCK, pbOutput, cbOutput, pcbResult);
        if (wideEqual(pszProperty, propKeyLength) || wideEqual(pszProperty, propKeyStrength))
            return answerUlong(key->KeyBytes * 8, pbOutput, cbOutput, pcbResult);
        if (wideEqual(pszProperty, propIv))
            return answer(key->Chain, WK_AES_BLOCK, pbOutput, cbOutput, pcbResult);
    } else {
        if (wideEqual(pszProperty, propAlgorithmName))
            return answerString(algSha1, pbOutput, cbOutput, pcbResult);
        if (wideEqual(pszProperty, propHashLength))
            return answerUlong(WK_SHA1_DIGEST, pbOutput, cbOutput, pcbResult);
        /* HashBlockLength is the provider's alone; a hash handle refuses it. */
    }
    return STATUS_NOT_SUPPORTED;
}

NTSTATUS NTAPI BCryptSetProperty(BCRYPT_HANDLE hObject, const WCHAR *pszProperty, PUCHAR pbInput,
    ULONG cbInput, ULONG dwFlags)
{
    ULONG *mode = NULL, i;
    CNG_KEY *key = NULL;
    const WCHAR *value = (const WCHAR *)pbInput;
    if (isObject(hObject, MAGIC_ALG)) {
        CNG_ALG *alg = (CNG_ALG *)hObject;
        if (alg->Algorithm == ALG_AES) mode = &alg->Mode;
    } else if (isObject(hObject, MAGIC_KEY)) {
        key = (CNG_KEY *)hObject;
        mode = &key->Mode;
    } else if (!isObject(hObject, MAGIC_HASH) && !isObject(hObject, MAGIC_HASH_DONE)) {
        return STATUS_INVALID_HANDLE;
    }
    if (!pszProperty || dwFlags) return STATUS_INVALID_PARAMETER;
    /* IV on a key, exactly one block: the value the next call with no
     * pbIV starts from. */
    if (key && wideEqual(pszProperty, propIv)) {
        if (!pbInput || cbInput != WK_AES_BLOCK) return STATUS_INVALID_PARAMETER;
        copyBytes(key->Chain, pbInput, WK_AES_BLOCK);
        return STATUS_SUCCESS;
    }
    if (!mode || !wideEqual(pszProperty, propChainingMode)) return STATUS_NOT_SUPPORTED;
    /* The mode is a NUL-terminated name, read as such whatever cbInput says,
     * as Windows reads it; no more than one character past the longest name
     * is read. */
    (void)cbInput;
    if (!pbInput) return STATUS_INVALID_PARAMETER;
    if (wideEqual(value, modeEcb)) { *mode = MODE_ECB; return STATUS_SUCCESS; }
    if (wideEqual(value, modeCbc)) { *mode = MODE_CBC; return STATUS_SUCCESS; }
    for (i = 0; i < sizeof(modesRefused) / sizeof(modesRefused[0]); ++i)
        if (wideEqual(value, modesRefused[i])) return STATUS_NOT_SUPPORTED;
    return STATUS_INVALID_PARAMETER;
}

NTSTATUS NTAPI BCryptGenerateSymmetricKey(BCRYPT_ALG_HANDLE hAlgorithm, BCRYPT_KEY_HANDLE *phKey,
    PUCHAR pbKeyObject, ULONG cbKeyObject, PUCHAR pbSecret, ULONG cbSecret, ULONG dwFlags)
{
    const CNG_ALG *alg = (const CNG_ALG *)hAlgorithm;
    CNG_KEY *key;
    PUCHAR object;
    PVOID allocation;
    NTSTATUS status;
    if (!isObject(hAlgorithm, MAGIC_ALG)) return STATUS_INVALID_HANDLE;
    if (alg->Algorithm != ALG_AES) return STATUS_NOT_SUPPORTED;
    if (!phKey || !pbSecret || dwFlags) return STATUS_INVALID_PARAMETER;
    /* Secret bytes past the largest key are ignored, as the documentation of
     * BCryptGenerateSymmetricKey says; a length between key sizes is refused. */
    if (cbSecret > 32) cbSecret = 32;
    if (cbSecret != 16 && cbSecret != 24 && cbSecret != 32) return STATUS_INVALID_PARAMETER;
    status = placeObject(pbKeyObject, cbKeyObject, sizeof(CNG_KEY), &object, &allocation);
    if (!NT_SUCCESS(status)) return status;
    key = (CNG_KEY *)object;
    key->Mode = alg->Mode;
    key->KeyBytes = cbSecret;
    key->Allocation = allocation;
    WkAesSetKey(&key->Aes, pbSecret, cbSecret);
    key->Magic = MAGIC_KEY;
    *phKey = key;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI BCryptDestroyKey(BCRYPT_KEY_HANDLE hKey)
{
    CNG_KEY *key = (CNG_KEY *)hKey;
    if (!isObject(hKey, MAGIC_KEY)) return STATUS_INVALID_HANDLE;
    releaseObject(key, sizeof(*key), key->Allocation);
    return STATUS_SUCCESS;
}

static VOID xorBlock(PUCHAR to, const UCHAR *with)
{
    ULONG i;
    for (i = 0; i < WK_AES_BLOCK; ++i) to[i] ^= with[i];
}

/* Whole blocks; in and out may be the same buffer. chain is the CBC
 * chaining value, updated to the last ciphertext block. */
static VOID runBlocks(CNG_KEY *key, int encrypt, const UCHAR *in, PUCHAR out, ULONG blocks, PUCHAR chain)
{
    UCHAR block[WK_AES_BLOCK], saved[WK_AES_BLOCK];
    ULONG b;
    for (b = 0; b < blocks; ++b, in += WK_AES_BLOCK, out += WK_AES_BLOCK) {
        copyBytes(block, in, WK_AES_BLOCK);
        if (encrypt) {
            if (key->Mode == MODE_CBC) xorBlock(block, chain);
            WkAesEncryptBlock(&key->Aes, block, block);
            if (key->Mode == MODE_CBC) copyBytes(chain, block, WK_AES_BLOCK);
        } else {
            copyBytes(saved, block, WK_AES_BLOCK);
            WkAesDecryptBlock(&key->Aes, block, block);
            if (key->Mode == MODE_CBC) {
                xorBlock(block, chain);
                copyBytes(chain, saved, WK_AES_BLOCK);
            }
        }
        copyBytes(out, block, WK_AES_BLOCK);
    }
    WkCngWipe(block, sizeof(block));
}

/* BCryptEncrypt and BCryptDecrypt for AES in ECB and CBC. In CBC a call
 * starts from pbIV when given, else from the key's chaining value. An
 * unpadded call's last block becomes the key's value and pbIV's; a padded
 * call's goes to pbIV alone and the key's value returns to zero; a call of
 * no block and a refused call change neither (the readings of
 * docs/testing/cng-contract.md). Bits of dwFlags other than
 * BCRYPT_BLOCK_PADDING are not read, as on Windows. */
static NTSTATUS crypt(BCRYPT_KEY_HANDLE hKey, int encrypt, PUCHAR pbInput, ULONG cbInput, PVOID pPaddingInfo,
    PUCHAR pbIV, ULONG cbIV, PUCHAR pbOutput, ULONG cbOutput, ULONG *pcbResult, ULONG dwFlags)
{
    CNG_KEY *key = (CNG_KEY *)hKey;
    int padding = (dwFlags & WKCNG_BLOCK_PADDING) != 0;
    ULONG need, blocks, partial;
    UCHAR chain[WK_AES_BLOCK], last[WK_AES_BLOCK];
    if (!isObject(hKey, MAGIC_KEY)) return STATUS_INVALID_HANDLE;
    if (pPaddingInfo || !pcbResult || (!pbInput && cbInput)) return STATUS_INVALID_PARAMETER;
    partial = cbInput % WK_AES_BLOCK;
    if (partial && !(encrypt && padding)) {
        *pcbResult = cbInput;
        return STATUS_INVALID_BUFFER_SIZE;
    }
    /* A padded length past 4 GB cannot be answered in a ULONG. */
    if (encrypt && padding && cbInput - partial > 0xFFFFFFFFUL - WK_AES_BLOCK) return STATUS_INVALID_PARAMETER;
    need = encrypt && padding ? cbInput - partial + WK_AES_BLOCK : cbInput;
    if (!pbOutput) {
        *pcbResult = need;
        return STATUS_SUCCESS;
    }
    /* Encryption takes no NULL input even of no bytes (decryption does), as on
     * Windows; the size query above answers first. */
    if (encrypt && !pbInput) {
        *pcbResult = need;
        return STATUS_INVALID_PARAMETER;
    }
    blocks = cbInput / WK_AES_BLOCK;
    if (!blocks && !(encrypt && padding)) {
        /* No block processed: the key's value and pbIV stay as they are,
         * and an IV it would not use is not looked at, as on Windows. */
        *pcbResult = 0;
        return STATUS_SUCCESS;
    }
    /* An output too small is refused before the IV is looked at, as on
     * Windows: for padded decryption, one too small for all but the last
     * block, with the input's length (the rest is judged after decrypting). */
    if (!encrypt && padding ? cbOutput < cbInput - WK_AES_BLOCK : cbOutput < need) {
        *pcbResult = need;
        return STATUS_BUFFER_TOO_SMALL;
    }
    /* Then the IV, for a call that uses it; Windows gives the size it would
     * write with the refusal (for padded decryption, all but the last block).
     * An IV shorter than a block is refused for its size first, in ECB too;
     * a full-sized IV given to ECB is refused as a parameter. */
    if (pbIV && (key->Mode == MODE_ECB || cbIV < WK_AES_BLOCK)) {
        *pcbResult = !encrypt && padding ? cbInput - WK_AES_BLOCK : need;
        return cbIV < WK_AES_BLOCK ? STATUS_INVALID_BUFFER_SIZE : STATUS_INVALID_PARAMETER;
    }
    copyBytes(chain, pbIV ? pbIV : key->Chain, WK_AES_BLOCK);
    if (!encrypt && padding) {
        /* Padded decryption, as Windows' BCrypt was read to do it: an output
         * too small for all but the last block is refused before anything
         * is decrypted, with the input's length and nothing changed; past
         * that the message is decrypted and ended (pbIV takes the last
         * block, the key's value returns to zero) before the padding and the
         * plaintext's length are judged, so a bad padding or an output too
         * small for the plaintext is refused after the state has moved. */
        ULONG pad, i, bad = 0;
        UCHAR cipher[WK_AES_BLOCK];
        const UCHAR *previous = blocks > 1 ? pbInput + cbInput - 2 * WK_AES_BLOCK : chain;
        copyBytes(cipher, pbInput + cbInput - WK_AES_BLOCK, WK_AES_BLOCK);
        WkAesDecryptBlock(&key->Aes, cipher, last);
        if (key->Mode == MODE_CBC) xorBlock(last, previous);
        runBlocks(key, 0, pbInput, pbOutput, blocks - 1, chain);
        if (key->Mode == MODE_CBC) {
            WkCngWipe(key->Chain, WK_AES_BLOCK);
            if (pbIV) copyBytes(pbIV, cipher, WK_AES_BLOCK);
        }
        pad = last[WK_AES_BLOCK - 1];
        if (pad == 0 || pad > WK_AES_BLOCK) bad = 1;
        for (i = 0; i < WK_AES_BLOCK; ++i)
            bad |= (i >= WK_AES_BLOCK - pad) & (last[i] != pad);
        if (bad) {
            WkCngWipe(last, sizeof(last));
            return STATUS_DATA_ERROR;
        }
        need = cbInput - pad;
        *pcbResult = need;
        if (cbOutput < need) {
            WkCngWipe(last, sizeof(last));
            return STATUS_BUFFER_TOO_SMALL;
        }
        copyBytes(pbOutput + (blocks - 1) * WK_AES_BLOCK, last, need - (blocks - 1) * WK_AES_BLOCK);
        WkCngWipe(last, sizeof(last));
        return STATUS_SUCCESS;
    }
    {
        runBlocks(key, encrypt, pbInput, pbOutput, blocks, chain);
        if (encrypt && padding) {
            ULONG i, pad = WK_AES_BLOCK - partial;
            for (i = 0; i < partial; ++i) last[i] = pbInput[blocks * WK_AES_BLOCK + i];
            for (; i < WK_AES_BLOCK; ++i) last[i] = (UCHAR)pad;
            runBlocks(key, 1, last, pbOutput + blocks * WK_AES_BLOCK, 1, chain);
        }
    }
    if (key->Mode == MODE_CBC) {
        /* A padded call ends a message: the key's value goes back to zero
         * and the last block goes to pbIV alone. */
        if (padding) WkCngWipe(key->Chain, WK_AES_BLOCK);
        else copyBytes(key->Chain, chain, WK_AES_BLOCK);
        if (pbIV) copyBytes(pbIV, chain, WK_AES_BLOCK);
    }
    *pcbResult = need;
    WkCngWipe(last, sizeof(last));
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI BCryptEncrypt(BCRYPT_KEY_HANDLE hKey, PUCHAR pbInput, ULONG cbInput, PVOID pPaddingInfo,
    PUCHAR pbIV, ULONG cbIV, PUCHAR pbOutput, ULONG cbOutput, ULONG *pcbResult, ULONG dwFlags)
{
    return crypt(hKey, 1, pbInput, cbInput, pPaddingInfo, pbIV, cbIV, pbOutput, cbOutput, pcbResult, dwFlags);
}

NTSTATUS NTAPI BCryptDecrypt(BCRYPT_KEY_HANDLE hKey, PUCHAR pbInput, ULONG cbInput, PVOID pPaddingInfo,
    PUCHAR pbIV, ULONG cbIV, PUCHAR pbOutput, ULONG cbOutput, ULONG *pcbResult, ULONG dwFlags)
{
    return crypt(hKey, 0, pbInput, cbInput, pPaddingInfo, pbIV, cbIV, pbOutput, cbOutput, pcbResult, dwFlags);
}

/* HMAC as FIPS 198-1, section 4: a key longer than the block is hashed. */
NTSTATUS NTAPI BCryptCreateHash(BCRYPT_ALG_HANDLE hAlgorithm, BCRYPT_HASH_HANDLE *phHash,
    PUCHAR pbHashObject, ULONG cbHashObject, PUCHAR pbSecret, ULONG cbSecret, ULONG dwFlags)
{
    const CNG_ALG *alg = (const CNG_ALG *)hAlgorithm;
    CNG_HASH *hash;
    PUCHAR object;
    PVOID allocation;
    NTSTATUS status;
    UCHAR k[WK_SHA1_BLOCK];
    ULONG i;
    int hmac;
    if (!isObject(hAlgorithm, MAGIC_ALG)) return STATUS_INVALID_HANDLE;
    if (alg->Algorithm != ALG_SHA1) return STATUS_NOT_SUPPORTED;
    hmac = (alg->Flags & WKCNG_HMAC_FLAG) != 0;
    if (!phHash || dwFlags) return STATUS_INVALID_PARAMETER;
    if (hmac ? (!pbSecret && cbSecret) : (pbSecret || cbSecret)) return STATUS_INVALID_PARAMETER;
    status = placeObject(pbHashObject, cbHashObject, sizeof(CNG_HASH), &object, &allocation);
    if (!NT_SUCCESS(status)) return status;
    hash = (CNG_HASH *)object;
    hash->Allocation = allocation;
    hash->Hmac = hmac;
    WkSha1Init(&hash->Inner);
    if (hmac) {
        for (i = 0; i < WK_SHA1_BLOCK; ++i) k[i] = 0;
        if (cbSecret > WK_SHA1_BLOCK) {
            WK_SHA1 shrink;
            WkSha1Init(&shrink);
            WkSha1Update(&shrink, pbSecret, cbSecret);
            WkSha1Final(&shrink, k);
        } else {
            copyBytes(k, pbSecret, cbSecret);
        }
        for (i = 0; i < WK_SHA1_BLOCK; ++i) {
            hash->Outer[i] = (UCHAR)(k[i] ^ 0x5c);
            k[i] ^= 0x36;
        }
        WkSha1Update(&hash->Inner, k, WK_SHA1_BLOCK);
        WkCngWipe(k, sizeof(k));
    }
    hash->Magic = MAGIC_HASH;
    *phHash = hash;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI BCryptHashData(BCRYPT_HASH_HANDLE hHash, PUCHAR pbInput, ULONG cbInput, ULONG dwFlags)
{
    CNG_HASH *hash = (CNG_HASH *)hHash;
    if (!isObject(hHash, MAGIC_HASH)) return STATUS_INVALID_HANDLE;
    if (dwFlags || (!pbInput && cbInput)) return STATUS_INVALID_PARAMETER;
    WkSha1Update(&hash->Inner, pbInput, cbInput);
    return STATUS_SUCCESS;
}

/* A finished hash object takes no more data on Windows 7 (reusable hash
 * objects are Windows 8's); only BCryptDestroyHash accepts it after. */
NTSTATUS NTAPI BCryptFinishHash(BCRYPT_HASH_HANDLE hHash, PUCHAR pbOutput, ULONG cbOutput, ULONG dwFlags)
{
    CNG_HASH *hash = (CNG_HASH *)hHash;
    UCHAR digest[WK_SHA1_DIGEST];
    if (!isObject(hHash, MAGIC_HASH)) return STATUS_INVALID_HANDLE;
    if (!pbOutput || cbOutput != WK_SHA1_DIGEST || dwFlags) return STATUS_INVALID_PARAMETER;
    WkSha1Final(&hash->Inner, digest);
    if (hash->Hmac) {
        WK_SHA1 outer;
        WkSha1Init(&outer);
        WkSha1Update(&outer, hash->Outer, WK_SHA1_BLOCK);
        WkSha1Update(&outer, digest, WK_SHA1_DIGEST);
        WkSha1Final(&outer, digest);
        WkCngWipe(hash->Outer, sizeof(hash->Outer));
    }
    copyBytes(pbOutput, digest, WK_SHA1_DIGEST);
    WkCngWipe(digest, sizeof(digest));
    hash->Magic = MAGIC_HASH_DONE;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI BCryptDestroyHash(BCRYPT_HASH_HANDLE hHash)
{
    CNG_HASH *hash = (CNG_HASH *)hHash;
    if (!isObject(hHash, MAGIC_HASH) && !isObject(hHash, MAGIC_HASH_DONE)) return STATUS_INVALID_HANDLE;
    releaseObject(hash, sizeof(*hash), hash->Allocation);
    return STATUS_SUCCESS;
}

