/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WK_WDM_RANGE_H
#define WK_WDM_RANGE_H

#include "wdmrtl.h"

/* XP DDK ntddk.h:4197 leaves the conflict callback to the x86 /Gz default. */
#if defined(_MSC_VER)
typedef unsigned __int64 WK_RANGE_BOUND;
#define WK_RANGE_CALL __stdcall
#define WK_RANGE_CALLBACK __stdcall
#elif defined(__i386__)
typedef unsigned long long WK_RANGE_BOUND;
#define WK_RANGE_CALL __attribute__((stdcall))
#define WK_RANGE_CALLBACK __attribute__((stdcall))
#else
typedef unsigned long long WK_RANGE_BOUND;
#define WK_RANGE_CALL
#define WK_RANGE_CALLBACK
#endif

/* XP DDK 5.1.2600.1106, ntddk.h:4061-4289. The private names avoid
 * collisions with the DDK declarations when linking into a driver. */
typedef struct WK_RANGE_LINK {
    struct WK_RANGE_LINK *Next, *Previous;
} WK_RANGE_LINK;

typedef struct {
    WK_RANGE_BOUND Start, End;
    void *UserData, *Owner;
    unsigned char Attributes, Flags;
} WK_RANGE;

typedef struct {
    WK_RANGE_LINK Head;
    unsigned int Flags, Count, Stamp;
} WK_RANGE_LIST;

typedef struct {
    WK_RANGE_LINK *Head, *MergedHead;
    void *Current;
    unsigned int Stamp;
} WK_RANGE_ITERATOR;

typedef unsigned char (WK_RANGE_CALLBACK *WK_RANGE_CHECK)(void *, WK_RANGE *);

#define WK_RANGE_SHARED 1
#define WK_RANGE_CONFLICT 2
#define WK_RANGE_ADD_IF_CONFLICT 1
#define WK_RANGE_ADD_SHARED 2
#define WK_RANGE_SHARED_OK 1
#define WK_RANGE_NULL_CONFLICT_OK 2

extern const WK_RTL_EXPORT WkRangeExports[];

#endif
