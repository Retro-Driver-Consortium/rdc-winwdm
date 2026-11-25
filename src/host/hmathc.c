/* 64-bit division for the Microsoft C helper entry points in hmath.S and
 * hmath.asm. Its shifts are written on 32-bit halves, so that MSVC calls none
 * of those helpers from here (design record 0028, section 4.5); the 64-bit
 * compare, add, subtract and negate it keeps are inline in both compilers.
 * The routines are cdecl, as the assembly calls them. */
#include "../kernel/wkcc.h"

typedef WK_S64 s64;
typedef WK_U64 u64;
typedef union { u64 v; struct { unsigned int lo, hi; } h; } halves;

static u64 udivmod(u64 n, u64 d, u64 *rem)
{
    halves num, den, q, r;
    int i;
    num.v = n;
    den.v = d;
    q.h.lo = q.h.hi = 0;
    r.h.lo = r.h.hi = 0;
    if (!den.h.lo && !den.h.hi) { *rem = 0; q.h.lo = q.h.hi = ~0u; return q.v; }
    if (!den.h.hi && !num.h.hi) {
        r.h.lo = num.h.lo % den.h.lo;
        q.h.lo = num.h.lo / den.h.lo;
        *rem = r.v;
        return q.v;
    }
    for (i = 63; i >= 0; --i) {
        unsigned int bit = i >= 32 ? (num.h.hi >> (i - 32)) & 1 : (num.h.lo >> i) & 1;
        r.h.hi = (r.h.hi << 1) | (r.h.lo >> 31);
        r.h.lo = (r.h.lo << 1) | bit;
        if (r.v >= den.v) {
            r.v -= den.v;
            if (i >= 32) q.h.hi |= 1u << (i - 32);
            else q.h.lo |= 1u << i;
        }
    }
    *rem = r.v;
    return q.v;
}

u64 WK_CDECL WhUnsignedDiv(u64 n, u64 d) { u64 r; return udivmod(n, d, &r); }
u64 WK_CDECL WhUnsignedRem(u64 n, u64 d) { u64 r; udivmod(n, d, &r); return r; }
u64 WK_CDECL WhUnsignedDivRem(u64 n, u64 d, u64 *rem) { return udivmod(n, d, rem); }

s64 WK_CDECL WhSignedDivRem(s64 n, s64 d, s64 *rem)
{
    int nn = n < 0, nd = d < 0;
    u64 r, q = udivmod(nn ? (u64)0 - (u64)n : (u64)n, nd ? (u64)0 - (u64)d : (u64)d, &r);
    *rem = nn ? -(s64)r : (s64)r;
    return nn != nd ? -(s64)q : (s64)q;
}

s64 WK_CDECL WhSignedDiv(s64 n, s64 d) { s64 r; return WhSignedDivRem(n, d, &r); }
s64 WK_CDECL WhSignedRem(s64 n, s64 d) { s64 r; WhSignedDivRem(n, d, &r); return r; }
