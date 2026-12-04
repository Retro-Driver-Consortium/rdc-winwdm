/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WK_XP_VERSION_H
#define WK_XP_VERSION_H

/* XP DDK 5.1.2600.1106, inc/ddk/wxp/ntddk.h:4362-4369,4393-4405.
 * Both buffer shapes use 32-bit numbers and 16-bit characters on x86. */
typedef struct {
    unsigned int Size;
    unsigned int Major;
    unsigned int Minor;
    unsigned int Build;
    unsigned int Platform;
    unsigned short Csd[128];
} WK_XP_VERSION;

typedef struct {
    WK_XP_VERSION Basic;
    unsigned short ServicePackMajor;
    unsigned short ServicePackMinor;
    unsigned short SuiteMask;
    unsigned char ProductType;
    unsigned char Reserved;
} WK_XP_VERSION_EX;

/* Facts obtained by the backend from the running system. CsdUnits counts
 * UTF-16 code units in the provider's buffer, excluding its terminator.
 * An unverified extended provider can supply the basic shape alone. */
typedef struct {
    unsigned int Major;
    unsigned int Minor;
    unsigned int Build;
    unsigned int Platform;
    const unsigned short *Csd;
    unsigned int CsdUnits;
    unsigned short ServicePackMajor;
    unsigned short ServicePackMinor;
    unsigned short SuiteMask;
    unsigned char ProductType;
    unsigned char ExtendedAvailable;
} WK_XP_VERSION_FACTS;

int WkXpGetVersion(const WK_XP_VERSION_FACTS *facts, WK_XP_VERSION *version);

/* XP DDK ntddk.h:4475-4500. Each condition occupies three bits.
 * Keep the native C ABI in the backend adapters. */
#if defined(_MSC_VER)
typedef unsigned __int64 WK_XP_CONDITIONS;
#else
typedef unsigned long long WK_XP_CONDITIONS;
#endif

WK_XP_CONDITIONS WkXpSetCondition(WK_XP_CONDITIONS mask, unsigned int type,
                                 unsigned char condition);
int WkXpVerifyBasicVersion(const WK_XP_VERSION *current, const WK_XP_VERSION_EX *wanted,
                           unsigned int types, WK_XP_CONDITIONS mask);

#endif
