/* The Windows 95 native NDIS loader stub (design record 0151).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKN95T_H
#define WINWDM_WKN95T_H

#ifndef WKN95T_HOST_TEST
#include <ntddk.h>
#endif
#include "wkn95.h"
#include "../kernel/pebind.h"

typedef unsigned int W95T_U32;
#if defined(_MSC_VER)
typedef unsigned __int64 W95T_U64;
#else
typedef unsigned long long W95T_U64;
#endif

typedef struct {
    char Tag[16];
    char Image[16];
} W95T_TARGET;

extern W95T_TARGET Wk95tTarget;
extern WKPB_ENTRY Wk95tSystemNdis[];
void Wk95tInitSystemNdis(void);
extern const unsigned long Wk95tSystemNdisCount;

W95STATUS W95API DriverEntry(void *driver, void *registryPath);
#ifdef WKN95T_HOST_TEST
typedef union { long long QuadPart; } LARGE_INTEGER, *PLARGE_INTEGER;
#endif
void W95API NdisGetCurrentSystemTime(PLARGE_INTEGER time);

void W95CDECL Wk95tDebugPort(const char *text);
unsigned W95CDECL Wk95tVmmVersion(void);
W95T_U32 W95CDECL Wk95tMilliseconds(void);
W95T_U32 W95CDECL Wk95tSystemInitState(void);
W95T_U32 W95CDECL Wk95tRegOpenKey(W95T_U32 root, const char *path, W95T_U32 *key);
W95T_U32 W95CDECL Wk95tRegQueryValueEx(W95T_U32 key, const char *name, void *reserved,
                                      W95T_U32 *type, void *data, W95T_U32 *bytes);
W95T_U32 W95CDECL Wk95tRegCloseKey(W95T_U32 key);
unsigned W95CDECL Wk95tCmos(unsigned index);
unsigned W95CDECL Wk95tLock(void);
void W95CDECL Wk95tUnlock(unsigned flags);
W95T_U64 W95CDECL Wk95tMultiply32(W95T_U32 a, W95T_U32 b);

unsigned W95CDECL Wk95tOpenFile(const char *name, char *path260, W95T_U32 *handle);
unsigned W95CDECL Wk95tDosSeek(W95T_U32 handle, unsigned method, W95T_U32 *position);
void W95CDECL Wk95tDosClose(W95T_U32 handle);
/* 1 means the temporary V86 area is unavailable. 2 means a read failed. */
unsigned W95CDECL Wk95tReadNested(W95T_U32 handle, void *dest, W95T_U32 size);
unsigned W95CDECL Wk95tReadVxdInt(W95T_U32 handle, void *dest, W95T_U32 size);

#ifdef WKN95T_HOST_TEST
W95STATUS Wk95tCallEntry(unsigned char *entry, void *driver, void *registryPath);
#endif

#endif
