/* The verified private KMDF pair on the 98 family (record 0101, step 7).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_W120_COLD_H
#define WK_W120_COLD_H

#include "wkw120vxd.h"

#define WK_COLD_USE_PELDR 1L
#define WK_COLD_UNABLE ((long)(int)0xc000026cUL)
#define WK_COLD_PATH ((long)(int)0xc000003bUL)
#define WK_COLD_RESOURCES ((long)(int)0xc000009aUL)
#define WK_COLD_HASH ((long)(int)0xc0000428UL)
#define WK_COLD_EXPORT ((long)(int)0xc0000139UL)
#define WK_COLD_INTERNAL ((long)(int)0xc0000183UL)

#define WK_COLD_ALIGNMENT 0x10000UL
#define WK_COLD_LIMIT 0x200000UL

typedef struct {
    unsigned long Length;
    unsigned char Hash[32];
    WKW120_KMDF_IMAGE Image;
} WK_COLD_METADATA;

typedef struct WK_COLD_BUILD {
    const char *Build;
    WK_COLD_METADATA Images[2];
} WK_COLD_BUILD;

typedef struct {
    void *Allocation;
    unsigned char *Base;
    WKW120_KMDF_IMAGE Image;
} WK_COLD_MAP;

typedef struct {
    WK_COLD_MAP Maps[2];
    void *Lease;
} WK_COLD_PAIR;

typedef struct WK_COLD_IO {
    void *Context;
    void *(WK_CDECL *Allocate)(void *context, unsigned long bytes);
    void (WK_CDECL *Free)(void *context, void *allocation);
    long (WK_CDECL *Acquire)(void *context, const WK_COLD_BUILD *build, void **lease);
    void (WK_CDECL *Release)(void *context, void *lease);
    void *(WK_CDECL *Lookup)(void *lease, const char *module, const char *name, unsigned ordinal);
    long (WK_CDECL *Read)(void *context, const char *path, unsigned char *buffer,
                          unsigned long length);
    void (WK_CDECL *Trace)(const char *message, const char *detail, long value);
    void *CallDriver;
} WK_COLD_IO;

int WkColdEdition(unsigned long vmm, unsigned minor, unsigned long build);
int WkColdContext(unsigned long initState, int nativeEntry, int dosReady, int sameDosRoute);
const char *WkColdComponent(const char *path);
const WK_COLD_BUILD *WkColdSelect(const WK_COLD_BUILD *builds, const char *active);
int WkColdPaths(const char *folder, const char *build, char paths[2][WKW120_KMDF_PATH]);
int WkColdBudget(const WK_COLD_BUILD *build);
void *WkColdExport(const WK_COLD_MAP *map, const char *name);
long WkColdPrepare(const WK_COLD_IO *io, const WK_COLD_BUILD *build,
                   const char paths[2][WKW120_KMDF_PATH], const char *const *exports,
                   unsigned count, void **targets, WK_COLD_PAIR *pair);
void WkColdRelease(const WK_COLD_IO *io, WK_COLD_PAIR *pair);

#endif
