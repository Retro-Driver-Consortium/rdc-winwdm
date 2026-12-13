/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * AES (FIPS-197) and SHA-1 (FIPS 180-4) for RDCCNG.SYS (design record 0116).
 * Written from the specifications; section numbers below are theirs.
 */
#include "wkcngalg.h"

void WkCngWipe(void *block, unsigned long bytes)
{
    volatile unsigned char *p = (volatile unsigned char *)block;
    while (bytes--) *p++ = 0;
}

/* FIPS-197, section 4.2.1: multiplication by x, reduced by m(x) = 0x11b. */
static unsigned char xtime(unsigned char x)
{
    return (unsigned char)((x << 1) ^ (0x1b & (unsigned char)(0 - (x >> 7))));
}

/* Section 4.2: multiplication in GF(2^8), the same steps for every input. */
static unsigned char gmul(unsigned char a, unsigned char b)
{
    unsigned char p = 0;
    unsigned i;
    for (i = 0; i < 8; ++i) {
        p ^= (unsigned char)(a & (unsigned char)(0 - (b & 1)));
        a = xtime(a);
        b >>= 1;
    }
    return p;
}

/* The multiplicative inverse as x^254 (x^255 = 1 for x != 0; 0 maps to 0,
 * as section 5.1.1 requires), by a fixed chain of eleven products. */
static unsigned char ginv(unsigned char x)
{
    unsigned char x2 = gmul(x, x), x3 = gmul(x2, x), x6 = gmul(x3, x3);
    unsigned char x12 = gmul(x6, x6), x15 = gmul(x12, x3), x30 = gmul(x15, x15);
    unsigned char x60 = gmul(x30, x30), x120 = gmul(x60, x60), x240 = gmul(x120, x120);
    unsigned char x252 = gmul(x240, x12);
    return gmul(x252, x2);
}

static unsigned char rotl8(unsigned char x, unsigned n)
{
    return (unsigned char)((x << n) | (x >> (8 - n)));
}

/* Section 5.1.1: the inverse, then the affine transformation (5.1). */
static unsigned char sbox(unsigned char x)
{
    unsigned char b = ginv(x);
    return (unsigned char)(b ^ rotl8(b, 1) ^ rotl8(b, 2) ^ rotl8(b, 3) ^ rotl8(b, 4) ^ 0x63);
}

/* Section 5.3.2: the inverse of the affine map, then the inverse. */
static unsigned char invSbox(unsigned char y)
{
    return ginv((unsigned char)(rotl8(y, 1) ^ rotl8(y, 3) ^ rotl8(y, 6) ^ 0x05));
}

/* Section 5.2, KeyExpansion, on bytes; Nk = bytes / 4, Nr = Nk + 6. */
int WkAesSetKey(WK_AES *aes, const unsigned char *key, unsigned bytes)
{
    unsigned nk = bytes / 4, total, i;
    unsigned char rcon = 1, t[4], u = 0;
    if (bytes != 16 && bytes != 24 && bytes != 32) return 0;
    aes->Rounds = nk + 6;
    total = 4 * (aes->Rounds + 1);
    for (i = 0; i < bytes; ++i) aes->RoundKeys[i] = key[i];
    for (i = nk; i < total; ++i) {
        t[0] = aes->RoundKeys[4 * i - 4]; t[1] = aes->RoundKeys[4 * i - 3];
        t[2] = aes->RoundKeys[4 * i - 2]; t[3] = aes->RoundKeys[4 * i - 1];
        if (i % nk == 0) {
            u = t[0];
            t[0] = (unsigned char)(sbox(t[1]) ^ rcon);
            t[1] = sbox(t[2]); t[2] = sbox(t[3]); t[3] = sbox(u);
            rcon = xtime(rcon);
        } else if (nk > 6 && i % nk == 4) {
            t[0] = sbox(t[0]); t[1] = sbox(t[1]); t[2] = sbox(t[2]); t[3] = sbox(t[3]);
        }
        aes->RoundKeys[4 * i] = (unsigned char)(aes->RoundKeys[4 * (i - nk)] ^ t[0]);
        aes->RoundKeys[4 * i + 1] = (unsigned char)(aes->RoundKeys[4 * (i - nk) + 1] ^ t[1]);
        aes->RoundKeys[4 * i + 2] = (unsigned char)(aes->RoundKeys[4 * (i - nk) + 2] ^ t[2]);
        aes->RoundKeys[4 * i + 3] = (unsigned char)(aes->RoundKeys[4 * (i - nk) + 3] ^ t[3]);
    }
    for (i = total * 4; i < sizeof(aes->RoundKeys); ++i) aes->RoundKeys[i] = 0;
    WkCngWipe(t, sizeof(t));
    WkCngWipe(&u, sizeof(u));
    return 1;
}

/* The state is the input's byte order: s[r + 4c] (section 3.4). */
static void addRoundKey(unsigned char *s, const unsigned char *k)
{
    unsigned i;
    for (i = 0; i < 16; ++i) s[i] ^= k[i];
}

/* Row r of the state, one place left: s[r], s[r+4], s[r+8], s[r+12]. */
static void rotateRow(unsigned char *s, unsigned r)
{
    unsigned char first = s[r];
    s[r] = s[r + 4];
    s[r + 4] = s[r + 8];
    s[r + 8] = s[r + 12];
    s[r + 12] = first;
}

/* Sections 5.1.2 and 5.3.1: row r rotates left (right) by r. Done in place,
 * one byte held at a time, so that no copy of the state is left on the
 * stack (right by r is left by 4 - r). */
static void shiftRows(unsigned char *s, int inverse)
{
    unsigned r, n;
    for (r = 1; r < 4; ++r)
        for (n = inverse ? 4 - r : r; n; --n) rotateRow(s, r);
}

/* Section 5.1.3: each column times {03}x^3 + {01}x^2 + {01}x + {02}. */
static void mixColumns(unsigned char *s)
{
    unsigned c;
    for (c = 0; c < 4; ++c) {
        unsigned char *p = s + 4 * c;
        unsigned char a0 = p[0], a1 = p[1], a2 = p[2], a3 = p[3];
        unsigned char all = (unsigned char)(a0 ^ a1 ^ a2 ^ a3);
        p[0] = (unsigned char)(a0 ^ all ^ xtime((unsigned char)(a0 ^ a1)));
        p[1] = (unsigned char)(a1 ^ all ^ xtime((unsigned char)(a1 ^ a2)));
        p[2] = (unsigned char)(a2 ^ all ^ xtime((unsigned char)(a2 ^ a3)));
        p[3] = (unsigned char)(a3 ^ all ^ xtime((unsigned char)(a3 ^ a0)));
    }
}

/* Section 5.3.3: each column times {0b}x^3 + {0d}x^2 + {09}x + {0e}. */
static void invMixColumns(unsigned char *s)
{
    unsigned c;
    for (c = 0; c < 4; ++c) {
        unsigned char *p = s + 4 * c;
        unsigned char a0 = p[0], a1 = p[1], a2 = p[2], a3 = p[3];
        p[0] = (unsigned char)(gmul(a0, 14) ^ gmul(a1, 11) ^ gmul(a2, 13) ^ gmul(a3, 9));
        p[1] = (unsigned char)(gmul(a0, 9) ^ gmul(a1, 14) ^ gmul(a2, 11) ^ gmul(a3, 13));
        p[2] = (unsigned char)(gmul(a0, 13) ^ gmul(a1, 9) ^ gmul(a2, 14) ^ gmul(a3, 11));
        p[3] = (unsigned char)(gmul(a0, 11) ^ gmul(a1, 13) ^ gmul(a2, 9) ^ gmul(a3, 14));
    }
}

/* Section 5.1, Cipher. */
void WkAesEncryptBlock(const WK_AES *aes, const unsigned char *in, unsigned char *out)
{
    unsigned char s[16];
    unsigned i, round;
    for (i = 0; i < 16; ++i) s[i] = in[i];
    addRoundKey(s, aes->RoundKeys);
    for (round = 1; round <= aes->Rounds; ++round) {
        for (i = 0; i < 16; ++i) s[i] = sbox(s[i]);
        shiftRows(s, 0);
        if (round != aes->Rounds) mixColumns(s);
        addRoundKey(s, aes->RoundKeys + 16 * round);
    }
    for (i = 0; i < 16; ++i) out[i] = s[i];
    WkCngWipe(s, sizeof(s));
}

/* Section 5.3, InvCipher. */
void WkAesDecryptBlock(const WK_AES *aes, const unsigned char *in, unsigned char *out)
{
    unsigned char s[16];
    unsigned i, round;
    for (i = 0; i < 16; ++i) s[i] = in[i];
    addRoundKey(s, aes->RoundKeys + 16 * aes->Rounds);
    for (round = aes->Rounds; round-- > 0;) {
        shiftRows(s, 1);
        for (i = 0; i < 16; ++i) s[i] = invSbox(s[i]);
        addRoundKey(s, aes->RoundKeys + 16 * round);
        if (round) invMixColumns(s);
    }
    for (i = 0; i < 16; ++i) out[i] = s[i];
    WkCngWipe(s, sizeof(s));
}

/* FIPS 180-4, section 6.1. */
#define ROTL32(x, n) ((((x) << (n)) | ((x) >> (32 - (n)))) & 0xffffffffUL)

static void sha1Block(WK_SHA1 *sha, const unsigned char *block)
{
    /* The working variables a to e, f, k and t live in v, wiped with w at
     * the end, so that no state derived from the message or an HMAC key is
     * left on the stack once the block is done. */
    unsigned long w[80], v[8];
    unsigned i;
#define A v[0]
#define B v[1]
#define C v[2]
#define D v[3]
#define E v[4]
#define F v[5]
#define K v[6]
#define T v[7]
    for (i = 0; i < 16; ++i)
        w[i] = (unsigned long)block[4 * i] << 24 | (unsigned long)block[4 * i + 1] << 16 |
               (unsigned long)block[4 * i + 2] << 8 | block[4 * i + 3];
    for (i = 16; i < 80; ++i) w[i] = ROTL32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    A = sha->H[0]; B = sha->H[1]; C = sha->H[2]; D = sha->H[3]; E = sha->H[4];
    for (i = 0; i < 80; ++i) {
        /* Section 4.1.1 and 4.2.1: Ch, Parity, Maj, Parity. */
        if (i < 20) { F = (B & C) | (~B & D); K = 0x5a827999UL; }
        else if (i < 40) { F = B ^ C ^ D; K = 0x6ed9eba1UL; }
        else if (i < 60) { F = (B & C) | (B & D) | (C & D); K = 0x8f1bbcdcUL; }
        else { F = B ^ C ^ D; K = 0xca62c1d6UL; }
        T = (ROTL32(A, 5) + (F & 0xffffffffUL) + E + K + w[i]) & 0xffffffffUL;
        E = D; D = C; C = ROTL32(B, 30); B = A; A = T;
    }
    sha->H[0] = (sha->H[0] + A) & 0xffffffffUL;
    sha->H[1] = (sha->H[1] + B) & 0xffffffffUL;
    sha->H[2] = (sha->H[2] + C) & 0xffffffffUL;
    sha->H[3] = (sha->H[3] + D) & 0xffffffffUL;
    sha->H[4] = (sha->H[4] + E) & 0xffffffffUL;
#undef A
#undef B
#undef C
#undef D
#undef E
#undef F
#undef K
#undef T
    WkCngWipe(w, sizeof(w));
    WkCngWipe(v, sizeof(v));
}

/* Section 5.3.1. */
void WkSha1Init(WK_SHA1 *sha)
{
    sha->H[0] = 0x67452301UL; sha->H[1] = 0xefcdab89UL; sha->H[2] = 0x98badcfeUL;
    sha->H[3] = 0x10325476UL; sha->H[4] = 0xc3d2e1f0UL;
    sha->LengthLow = sha->LengthHigh = 0;
    sha->Used = 0;
}

void WkSha1Update(WK_SHA1 *sha, const unsigned char *data, unsigned long bytes)
{
    /* unsigned long is 64 bits on an LP64 host build; the count is 64 bits either way. */
    unsigned long addHigh = bytes / 0x10000UL / 0x10000UL;
    unsigned long low = (sha->LengthLow + (bytes & 0xffffffffUL)) & 0xffffffffUL;
    unsigned long carry = low < sha->LengthLow;
    sha->LengthHigh = (sha->LengthHigh + addHigh + carry) & 0xffffffffUL;
    sha->LengthLow = low;
    while (bytes) {
        unsigned take = WK_SHA1_BLOCK - sha->Used;
        if (take > bytes) take = (unsigned)bytes;
        {
            unsigned i;
            for (i = 0; i < take; ++i) sha->Block[sha->Used + i] = data[i];
        }
        sha->Used += take;
        data += take;
        bytes -= take;
        if (sha->Used == WK_SHA1_BLOCK) {
            sha1Block(sha, sha->Block);
            sha->Used = 0;
        }
    }
}

/* Section 5.1.1: a 1 bit, zeros, and the length in bits, big-endian. */
void WkSha1Final(WK_SHA1 *sha, unsigned char digest[WK_SHA1_DIGEST])
{
    unsigned long bitsHigh = ((sha->LengthHigh << 3) | (sha->LengthLow >> 29)) & 0xffffffffUL;
    unsigned long bitsLow = (sha->LengthLow << 3) & 0xffffffffUL;
    unsigned i;
    sha->Block[sha->Used++] = 0x80;
    if (sha->Used > 56) {
        while (sha->Used < WK_SHA1_BLOCK) sha->Block[sha->Used++] = 0;
        sha1Block(sha, sha->Block);
        sha->Used = 0;
    }
    while (sha->Used < 56) sha->Block[sha->Used++] = 0;
    for (i = 0; i < 4; ++i) {
        sha->Block[56 + i] = (unsigned char)(bitsHigh >> (24 - 8 * i));
        sha->Block[60 + i] = (unsigned char)(bitsLow >> (24 - 8 * i));
    }
    sha1Block(sha, sha->Block);
    for (i = 0; i < 20; ++i) digest[i] = (unsigned char)(sha->H[i / 4] >> (24 - 8 * (i % 4)));
    WkCngWipe(sha, sizeof(*sha));
}
