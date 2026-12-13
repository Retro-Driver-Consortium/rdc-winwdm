/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * The block cipher and the hash behind RDCCNG.SYS (design record 0116):
 * AES from FIPS-197 and SHA-1 from FIPS 180-4, written from the
 * published specifications. No table indexed by secret data is used:
 * the S-box is computed from its definition (FIPS-197, section 5.1.1),
 * the multiplicative inverse in GF(2^8) followed by the affine map, so
 * the time of a block does not depend on the key or the data.
 */
#ifndef WKCNGALG_H
#define WKCNGALG_H

#define WK_AES_BLOCK 16
#define WK_AES_MAX_ROUNDS 14
#define WK_SHA1_DIGEST 20
#define WK_SHA1_BLOCK 64

typedef struct WK_AES {
    unsigned char RoundKeys[(WK_AES_MAX_ROUNDS + 1) * WK_AES_BLOCK];
    unsigned Rounds;                    /* 10, 12 or 14 */
} WK_AES;

typedef struct WK_SHA1 {
    unsigned long H[5];
    unsigned long LengthLow, LengthHigh;    /* bytes hashed, 64 bits */
    unsigned char Block[WK_SHA1_BLOCK];
    unsigned Used;
} WK_SHA1;

/* 16, 24 or 32 key bytes; returns 0 for any other length. */
int WkAesSetKey(WK_AES *aes, const unsigned char *key, unsigned bytes);
/* One block; in and out may be the same buffer. */
void WkAesEncryptBlock(const WK_AES *aes, const unsigned char *in, unsigned char *out);
void WkAesDecryptBlock(const WK_AES *aes, const unsigned char *in, unsigned char *out);

void WkSha1Init(WK_SHA1 *sha);
void WkSha1Update(WK_SHA1 *sha, const unsigned char *data, unsigned long bytes);
void WkSha1Final(WK_SHA1 *sha, unsigned char digest[WK_SHA1_DIGEST]);

/* Overwrites bytes so that the compiler keeps the stores. */
void WkCngWipe(void *block, unsigned long bytes);

#endif
