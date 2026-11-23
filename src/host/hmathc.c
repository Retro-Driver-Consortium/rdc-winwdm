/* 64-bit division for the Microsoft C helper entry points in hmath.S. */
typedef long long s64;
typedef unsigned long long u64;

static u64 udivmod(u64 n, u64 d, u64 *rem)
{
    u64 q = 0, r = 0;
    int i;
    if (!d) { *rem = 0; return ~0ULL; }
    if (!(d >> 32) && !(n >> 32)) {
        *rem = (unsigned)n % (unsigned)d;
        return (unsigned)n / (unsigned)d;
    }
    for (i = 63; i >= 0; --i) {
        r = (r << 1) | ((n >> i) & 1);
        if (r >= d) { r -= d; q |= 1ULL << i; }
    }
    *rem = r;
    return q;
}

u64 WhUnsignedDiv(u64 n, u64 d) { u64 r; return udivmod(n, d, &r); }
u64 WhUnsignedRem(u64 n, u64 d) { u64 r; udivmod(n, d, &r); return r; }
u64 WhUnsignedDivRem(u64 n, u64 d, u64 *rem) { return udivmod(n, d, rem); }

s64 WhSignedDivRem(s64 n, s64 d, s64 *rem)
{
    int nn = n < 0, nd = d < 0;
    u64 r, q = udivmod(nn ? -(u64)n : (u64)n, nd ? -(u64)d : (u64)d, &r);
    *rem = nn ? -(s64)r : (s64)r;
    return nn != nd ? -(s64)q : (s64)q;
}

s64 WhSignedDiv(s64 n, s64 d) { s64 r; return WhSignedDivRem(n, d, &r); }
s64 WhSignedRem(s64 n, s64 d) { s64 r; WhSignedDivRem(n, d, &r); return r; }
