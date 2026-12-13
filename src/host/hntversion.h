/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WINWDM_HNTVERSION_H
#define WINWDM_HNTVERSION_H

#include "../kernel/wdxpversion.h"

/* Match the PE identity used by the host's other legacy kernel tables.
 * Record 0107 derives the build from the kernel, including where the file
 * version resource differs from the running build. */
static unsigned int WhVersionImageBuild(unsigned long stamp, unsigned long size,
                                        unsigned long checksum)
{
    static const struct { unsigned long Stamp, Size, Checksum; unsigned int Build; } images[] = {
        { 0x2c51c0e8, 0x000c2000, 0x000c967a, 511 },
        { 0x2c921d20, 0x000c2000, 0x000c519c, 528 },
        { 0x2c51c08a, 0x000c5000, 0x000ca3d3, 511 },
        { 0x2e6a07f7, 0x000be000, 0x000bcfce, 807 },
        { 0x2e6a0826, 0x000bf000, 0x000bc81d, 807 },
        { 0x2fc653bc, 0x000bbb80, 0x000cec3e, 1057 },
        { 0x2fc653e6, 0x000be800, 0x000cb271, 1057 },
        { 0x3255a915, 0x000d3fc0, 0x000d90d0, 1381 },
        { 0x3255a937, 0x000d80c0, 0x000e76ab, 1381 },
        { 0x337546bf, 0x000df500, 0x000e92eb, 1381 },
        { 0x337546ef, 0x000e4080, 0x000eabe4, 1381 },
        { 0x37e8005b, 0x000e3700, 0x000e5e5d, 1381 },
        { 0x37e80077, 0x000e8600, 0x000f52df, 1381 }
    };
    unsigned int i;
    for (i = 0; i < sizeof(images) / sizeof(images[0]); ++i)
        if (images[i].Stamp == stamp && images[i].Size == size && images[i].Checksum == checksum)
            return images[i].Build;
    return 0;
}

static unsigned int WhVersionResolveBuild(unsigned int cached, unsigned int image,
                                           unsigned int (*queryRegistry)(void))
{
    unsigned int registry;
    if (cached) return cached;
    registry = queryRegistry ? queryRegistry() : 0;
    return image ? image : registry;
}

static unsigned short WhVersionUpper(unsigned short c)
{
    return c >= 'a' && c <= 'z' ? c - ('a' - 'A') : c;
}

static unsigned int WhVersionPrefix(const unsigned short *text, unsigned int units,
                                    const char *prefix)
{
    unsigned int n = 0;
    while (*prefix) {
        if (n == units || WhVersionUpper(text[n]) != (unsigned char)*prefix++)
            return 0;
        ++n;
    }
    return n;
}

static unsigned int WhVersionProduct(const unsigned short *text, unsigned int units)
{
    if (units == 5 && WhVersionPrefix(text, units, "WINNT")) return 1;
    if (units == 8 && WhVersionPrefix(text, units, "LANMANNT")) return 2;
    if (units == 8 && WhVersionPrefix(text, units, "SERVERNT")) return 3;
    return 0;
}

static unsigned int WhVersionNumber(const unsigned short *text, unsigned int units,
                                    unsigned int *number)
{
    unsigned int i, value = 0;
    for (i = 0; i < units && text[i] >= '0' && text[i] <= '9'; ++i) {
        value = value * 10 + text[i] - '0';
        if (value > 0xffffU) return 0;
    }
    *number = value;
    return i;
}

static unsigned int WhVersionBuild(const unsigned short *text, unsigned int units)
{
    unsigned int number = 0;
    return WhVersionNumber(text, units, &number) == units ? number : 0;
}

/* NT 3.1 writes CurrentBuild as "%d.%d.%d (%s) (%s)" with the
 * running build in the middle, for example "1.528.1 () (...)". */
static unsigned int WhVersionBuildLabel(const unsigned short *text, unsigned int units)
{
    unsigned int at = 0, used, number, build = 0, field;
    for (field = 0; field < 3; ++field) {
        used = WhVersionNumber(text + at, units - at, &number);
        if (!used) return 0;
        if (field == 1) build = number;
        at += used;
        if (field < 2 && (at == units || text[at++] != '.')) return 0;
    }
    for (field = 0; field < 2; ++field) {
        if (units - at < 3 || text[at] != ' ' || text[at + 1] != '(') return 0;
        at += 2;
        while (at < units && text[at] != ')' && text[at] != '(') ++at;
        if (at == units || text[at++] != ')') return 0;
    }
    return at == units ? build : 0;
}

static void WhVersionServicePack(const unsigned short *text, unsigned int units,
                                 int hasNumber, unsigned int packed,
                                 unsigned short *major, unsigned short *minor)
{
    unsigned int start, used, high = 0, low = 0;
    *major = *minor = 0;
    if (hasNumber && packed <= 0xffffU) {
        *major = (unsigned short)(packed >> 8);
        *minor = (unsigned short)(packed & 0xff);
        return;
    }
    start = WhVersionPrefix(text, units, "SERVICE PACK ");
    if (!start) return;
    used = WhVersionNumber(text + start, units - start, &high);
    if (!used) return;
    start += used;
    if (start < units && text[start] == '.') {
        ++start;
        used = WhVersionNumber(text + start, units - start, &low);
        if (!used) return;
        start += used;
    }
    /* The letter in Service Pack 6a is a release label. */
    if (start < units && WhVersionUpper(text[start]) >= 'A' &&
        WhVersionUpper(text[start]) <= 'Z') ++start;
    while (start < units && text[start] == ' ') ++start;
    if (start == units) {
        *major = (unsigned short)high;
        *minor = (unsigned short)low;
    }
}

/* Slots follow the VER_* bit order (XP DDK ntddk.h:4475-4500). */
enum {
    WhVerMinor, WhVerMajor, WhVerBuild, WhVerPlatform,
    WhVerSpMinor, WhVerSpMajor, WhVerSuite, WhVerProduct, WhVerCount
};
enum {
    WhVerEqual = 1, WhVerGreater, WhVerGreaterEqual, WhVerLess,
    WhVerLessEqual, WhVerAnd, WhVerOr
};

#define WH_VER_NEW_STYLE ((WK_XP_CONDITIONS)1 << 63)
enum { WhVerSuccess = 0, WhVerInvalid = (int)0xc000000dU, WhVerMismatch = (int)0xc0000059U };

static unsigned int WhVersionConditionShift(unsigned int type)
{
    unsigned int shift = 0;
    while (type >>= 1) shift += 3;
    return shift;
}

/* XP uses the highest set bit and sign-extends a 32-bit x86 shift. */
static WK_XP_CONDITIONS WhVersionSetCondition(WK_XP_CONDITIONS mask, unsigned int type,
                                               unsigned int condition)
{
    unsigned int bits;
    if (!type) return 0;
    bits = (condition & 7U) << (WhVersionConditionShift(type) & 31U);
    return mask | (WK_XP_CONDITIONS)(int)bits | WH_VER_NEW_STYLE;
}

static unsigned int WhVersionCondition(WK_XP_CONDITIONS mask, unsigned int type)
{
    unsigned int shift = WhVersionConditionShift(type);
    return type && shift < 64 ? (unsigned int)(mask >> shift) & 7 : 0;
}

static unsigned int WhVersionOperation(WK_XP_CONDITIONS mask, unsigned int field,
                                        unsigned int oldOperation)
{
    return (mask & WH_VER_NEW_STYLE) ? WhVersionCondition(mask, 1U << field) : oldOperation;
}

/* The minor fields use the order of signed decimal strings on XP. */
static const char *WhVersionDecimal(unsigned int value, char text[12])
{
    char *digit = text + 11;
    unsigned int negative = value >> 31;
    if (negative) value = 0U - value;
    *digit = 0;
    do {
        *--digit = (char)('0' + value % 10);
        value /= 10;
    } while (value);
    if (negative) *--digit = '-';
    return digit;
}

static int WhVersionCompare(unsigned int actual, unsigned int wanted, unsigned int op, int text)
{
    int order;
    if (text) {
        char actualText[12], wantedText[12];
        const char *a = WhVersionDecimal(actual, actualText);
        const char *b = WhVersionDecimal(wanted, wantedText);
        while (*a && *a == *b) { ++a; ++b; }
        order = *a - *b;
    } else {
        order = ((int)actual > (int)wanted) - ((int)actual < (int)wanted);
    }
    switch (op) {
    case WhVerEqual: return order == 0;
    case WhVerGreater: return order > 0;
    case WhVerGreaterEqual: return order >= 0;
    case WhVerLess: return order < 0;
    case WhVerLessEqual: return order <= 0;
    default: return 0;
    }
}

static int WhVersionCheck(const WK_XP_VERSION_EX *current, const WK_XP_VERSION_EX *wanted,
                          unsigned int types, WK_XP_CONDITIONS mask)
{
    unsigned int old = (unsigned int)mask, op = WhVerEqual;
    if (!types) return WhVerInvalid;
    if ((types & (1U << WhVerSuite)) && wanted->SuiteMask) {
        unsigned int present = current->SuiteMask & wanted->SuiteMask;
        unsigned int suiteOp = WhVersionOperation(mask, WhVerSuite, old & 0xff);
        if (suiteOp != WhVerAnd && suiteOp != WhVerOr) return WhVerInvalid;
        if (suiteOp == WhVerAnd && present != wanted->SuiteMask) return WhVerMismatch;
        /* The final OR test always reads the packed slot, even on an old mask. */
        if (WhVersionCondition(mask, 1U << WhVerSuite) == WhVerOr &&
            (suiteOp != WhVerOr || !present)) return WhVerMismatch;
    }

    /* Equality in the first three hierarchy fields defers the decision.
     * A differing field settles the hierarchy, then independent fields run. */
    if (types & (1U << WhVerMajor)) {
        op = WhVersionOperation(mask, WhVerMajor, (old >> 4) & 0xff);
        if (current->Basic.Major != wanted->Basic.Major) {
            if (!WhVersionCompare(current->Basic.Major, wanted->Basic.Major, op, 0)) return WhVerMismatch;
            goto independent;
        }
    }
    if (types & (1U << WhVerMinor)) {
        if (op == WhVerEqual) op = WhVersionOperation(mask, WhVerMinor, (old >> 2) & 0xff);
        if (current->Basic.Minor != wanted->Basic.Minor) {
            if (!WhVersionCompare(current->Basic.Minor, wanted->Basic.Minor, op, 1)) return WhVerMismatch;
            goto independent;
        }
    }
    if (types & (1U << WhVerSpMajor)) {
        if (op == WhVerEqual) op = WhVersionOperation(mask, WhVerSpMajor, old & 0xff);
        if (current->ServicePackMajor != wanted->ServicePackMajor) {
            if (!WhVersionCompare(current->ServicePackMajor, wanted->ServicePackMajor, op, 0)) return WhVerMismatch;
            goto independent;
        }
    }
    if (types & (1U << WhVerSpMinor)) {
        if (op == WhVerEqual) op = WhVersionOperation(mask, WhVerSpMinor, 0);
        if (!WhVersionCompare(current->ServicePackMinor, wanted->ServicePackMinor, op, 1)) return WhVerMismatch;
    }

independent:
    if ((types & (1U << WhVerBuild)) &&
        !WhVersionCompare(current->Basic.Build, wanted->Basic.Build,
                          WhVersionOperation(mask, WhVerBuild, (old >> 16) & 0xff), 0)) return WhVerMismatch;
    if ((types & (1U << WhVerPlatform)) &&
        !WhVersionCompare(current->Basic.Platform, wanted->Basic.Platform,
                          WhVersionOperation(mask, WhVerPlatform, 0), 0)) return WhVerMismatch;
    if ((types & (1U << WhVerProduct)) &&
        !WhVersionCompare(current->ProductType, wanted->ProductType,
                          WhVersionOperation(mask, WhVerProduct, old & 0xff), 0)) return WhVerMismatch;
    return WhVerSuccess;
}

#endif
