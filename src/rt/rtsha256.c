/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "rtsha256.h"
#include <limits.h>
#include <string.h>

#if UINT_MAX != 0xffffffffU
#error SHA-256 requires a 32-bit unsigned int
#endif

static const unsigned int constants[64] = {
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U,
    0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
    0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U,
    0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
    0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU,
    0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
    0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U,
    0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
    0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U,
    0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
    0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U,
    0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
    0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U,
    0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
    0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U,
    0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U
};

static unsigned int rotate(unsigned int word, unsigned shift)
{
    return (word >> shift) | (word << (32 - shift));
}

static void block(unsigned int state[8], const unsigned char data[64])
{
    unsigned int w[64], a, b, c, d, e, f, g, h, x, y, t1, t2;
    unsigned i;
    for (i = 0; i < 16; ++i, data += 4)
        w[i] = ((unsigned int)data[0] << 24) | ((unsigned int)data[1] << 16) |
               ((unsigned int)data[2] << 8) | data[3];
    for (; i < 64; ++i) {
        x = w[i - 15];
        y = w[i - 2];
        w[i] = w[i - 16] + (rotate(x, 7) ^ rotate(x, 18) ^ (x >> 3)) +
               w[i - 7] + (rotate(y, 17) ^ rotate(y, 19) ^ (y >> 10));
    }
    a = state[0]; b = state[1]; c = state[2]; d = state[3];
    e = state[4]; f = state[5]; g = state[6]; h = state[7];
    for (i = 0; i < 64; ++i) {
        t1 = h + (rotate(e, 6) ^ rotate(e, 11) ^ rotate(e, 25)) +
             ((e & f) ^ (~e & g)) + constants[i] + w[i];
        t2 = (rotate(a, 2) ^ rotate(a, 13) ^ rotate(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    state[0] += a; state[1] += b; state[2] += c; state[3] += d;
    state[4] += e; state[5] += f; state[6] += g; state[7] += h;
}

void WkSha256Start(WK_SHA256 *c)
{
    static const unsigned int initial[8] = {0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU,
                                            0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U};
    memcpy(c->state, initial, sizeof(initial));
    c->used = 0;
    c->size = 0;
}

void WkSha256Add(WK_SHA256 *c, const void *data, size_t size)
{
    const unsigned char *p = data;
    size_t take;
    c->size += size;
    while (size) {
        if (!c->used && size >= 64) {
            block(c->state, p);
            p += 64;
            size -= 64;
            continue;
        }
        take = 64 - c->used;
        if (take > size) take = size;
        memcpy(c->tail + c->used, p, take);
        c->used += take;
        p += take;
        size -= take;
        if (c->used == 64) {
            block(c->state, c->tail);
            c->used = 0;
        }
    }
}

void WkSha256End(WK_SHA256 *c, unsigned char digest[32])
{
    size_t size = c->size;
    unsigned i;
    memset(c->tail + c->used, 0, sizeof(c->tail) - c->used);
    c->tail[c->used] = 0x80;
    if (c->used >= 56) {
        block(c->state, c->tail);
        memset(c->tail, 0, sizeof(c->tail));
    }
    /* Use byte shifts so the runtime needs no 64-bit arithmetic helper. */
    c->tail[63] = (unsigned char)(size << 3);
    size >>= 5;
    for (i = 1; i < 8; ++i, size >>= 8) c->tail[63 - i] = (unsigned char)size;
    block(c->state, c->tail);
    for (i = 0; i < 32; ++i)
        digest[i] = (unsigned char)(c->state[i / 4] >> (24 - 8 * (i % 4)));
}

void WkSha256(const void *data, size_t size, unsigned char digest[32])
{
    WK_SHA256 c;
    WkSha256Start(&c);
    WkSha256Add(&c, data, size);
    WkSha256End(&c, digest);
}
