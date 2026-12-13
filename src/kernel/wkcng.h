/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * RDCCNG.SYS, the kernel-mode CNG for systems with no cng.sys; the loaders
 * of this project give it for an import of cng.sys
 * (design record 0116). The calling forms, flag values and statuses are
 * those of Microsoft's kernel-mode CNG documentation of the BCrypt
 * functions, checked against WDK 7.1's inc/api/bcrypt.h (SHA-256
 * 0aa055aa5bee3aaa5779bfbd67e7216833b68404f3016dfe3fecc55b836fa44b),
 * written as facts, nothing copied. Include <ntddk.h> first.
 */
#ifndef WKCNG_H
#define WKCNG_H

typedef PVOID BCRYPT_HANDLE;
typedef PVOID BCRYPT_ALG_HANDLE;
typedef PVOID BCRYPT_KEY_HANDLE;
typedef PVOID BCRYPT_HASH_HANDLE;

/* The documented flag values. */
#define WKCNG_PROV_DISPATCH 0x00000001UL         /* BCRYPT_PROV_DISPATCH */
#define WKCNG_HMAC_FLAG 0x00000008UL             /* BCRYPT_ALG_HANDLE_HMAC_FLAG */
#define WKCNG_BLOCK_PADDING 0x00000001UL         /* BCRYPT_BLOCK_PADDING */

/* BCRYPT_KEY_LENGTHS_STRUCT. */
typedef struct WKCNG_KEY_LENGTHS {
    ULONG MinLength, MaxLength, Increment;
} WKCNG_KEY_LENGTHS;

#ifndef STATUS_NOT_FOUND
#define STATUS_NOT_FOUND ((NTSTATUS)0xC0000225L)
#endif
#ifndef STATUS_INVALID_BUFFER_SIZE
#define STATUS_INVALID_BUFFER_SIZE ((NTSTATUS)0xC0000206L)
#endif

NTSTATUS NTAPI BCryptOpenAlgorithmProvider(BCRYPT_ALG_HANDLE *phAlgorithm, const WCHAR *pszAlgId,
    const WCHAR *pszImplementation, ULONG dwFlags);
NTSTATUS NTAPI BCryptCloseAlgorithmProvider(BCRYPT_ALG_HANDLE hAlgorithm, ULONG dwFlags);
NTSTATUS NTAPI BCryptGetProperty(BCRYPT_HANDLE hObject, const WCHAR *pszProperty, PUCHAR pbOutput,
    ULONG cbOutput, ULONG *pcbResult, ULONG dwFlags);
NTSTATUS NTAPI BCryptSetProperty(BCRYPT_HANDLE hObject, const WCHAR *pszProperty, PUCHAR pbInput,
    ULONG cbInput, ULONG dwFlags);
NTSTATUS NTAPI BCryptGenerateSymmetricKey(BCRYPT_ALG_HANDLE hAlgorithm, BCRYPT_KEY_HANDLE *phKey,
    PUCHAR pbKeyObject, ULONG cbKeyObject, PUCHAR pbSecret, ULONG cbSecret, ULONG dwFlags);
NTSTATUS NTAPI BCryptDestroyKey(BCRYPT_KEY_HANDLE hKey);
NTSTATUS NTAPI BCryptEncrypt(BCRYPT_KEY_HANDLE hKey, PUCHAR pbInput, ULONG cbInput, PVOID pPaddingInfo,
    PUCHAR pbIV, ULONG cbIV, PUCHAR pbOutput, ULONG cbOutput, ULONG *pcbResult, ULONG dwFlags);
NTSTATUS NTAPI BCryptDecrypt(BCRYPT_KEY_HANDLE hKey, PUCHAR pbInput, ULONG cbInput, PVOID pPaddingInfo,
    PUCHAR pbIV, ULONG cbIV, PUCHAR pbOutput, ULONG cbOutput, ULONG *pcbResult, ULONG dwFlags);
NTSTATUS NTAPI BCryptCreateHash(BCRYPT_ALG_HANDLE hAlgorithm, BCRYPT_HASH_HANDLE *phHash,
    PUCHAR pbHashObject, ULONG cbHashObject, PUCHAR pbSecret, ULONG cbSecret, ULONG dwFlags);
NTSTATUS NTAPI BCryptHashData(BCRYPT_HASH_HANDLE hHash, PUCHAR pbInput, ULONG cbInput, ULONG dwFlags);
NTSTATUS NTAPI BCryptFinishHash(BCRYPT_HASH_HANDLE hHash, PUCHAR pbOutput, ULONG cbOutput, ULONG dwFlags);
NTSTATUS NTAPI BCryptDestroyHash(BCRYPT_HASH_HANDLE hHash);

#endif
