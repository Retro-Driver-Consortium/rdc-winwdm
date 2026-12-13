/* Routed NDIS 5.1 buffer ABI, design record 0129.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKN51MDL_H
#define WINWDM_WKN51MDL_H

#include "wkn51.h"

/* Included by the routed 98 SE/Me stub and its host fixture. */
#ifndef WK51_ENABLE_MDL
#define WK51_ENABLE_MDL 1
#endif

#define WK51_MDL_MAX_CHAIN 4096u

#define WK51_SG_PACKET_INFO 5
#define WK51_SG_MAXIMUM 0x1000UL

typedef struct WK51_MDL_SG_POOL WK51_MDL_SG_POOL;
typedef struct WK51_MDL_SG_SEND WK51_MDL_SG_SEND;
VOID Wk51MdlAllocateShared(PVOID, ULONG, PVOID *, PHYSICAL_ADDRESS *);
VOID Wk51MdlFreeShared(PVOID, ULONG, PVOID, PHYSICAL_ADDRESS);
ULONG Wk51MdlCreateSg(PVOID, ULONG, WK51_MDL_SG_POOL **);
VOID Wk51MdlDestroySg(WK51_MDL_SG_POOL *);
VOID Wk51MdlReleaseSg(WK51_MDL_SG_SEND *);

typedef VOID (WK51_API *WK51_COPY_SEND_INFO)(WKN_PACKET *, WKN_PACKET *);
VOID Wk51MdlCopySendInfo(WKN_PACKET *, WKN_PACKET *, WK51_COPY_SEND_INFO);

enum WK51_MDL_FORM {
    WK51_MDL_NATIVE, WK51_MDL_NT, WK51_MDL_AMBIGUOUS, WK51_MDL_BAD_IMAGE
};

enum WK51_MDL_FORM Wk51MdlClassify(const UCHAR *, ULONG);
BOOLEAN Wk51MdlRefuse(enum WK51_MDL_FORM, BOOLEAN enabled, BOOLEAN qualified);

typedef PVOID (WK51_API *WK51_MAP_MDL)(PMDL, KPROCESSOR_MODE);
typedef PVOID (WK51_API *WK51_MAP_CACHE)(PMDL, KPROCESSOR_MODE, int, PVOID, ULONG, ULONG);
typedef struct {
    VOID (WK51_API *AllocateBuffer)(PULONG, PMDL *, PVOID, PVOID, unsigned);
    VOID (WK51_API *FreeBuffer)(PMDL);
    VOID (WK51_API *FreeBufferPool)(PVOID);
    VOID (WK51_API *AdjustLength)(PMDL, unsigned);
    VOID (WK51_API *QueryBuffer)(PMDL, PVOID *, unsigned *);
    VOID (WK51_API *QuerySafe)(PMDL, PVOID *, unsigned *, unsigned);
    VOID (WK51_API *QueryOffset)(PMDL, unsigned *, unsigned *);
    PMDL (WK51_API *AllocateMdl)(PVOID, ULONG, BOOLEAN, BOOLEAN, PIRP);
    VOID (WK51_API *BuildMdl)(PMDL);
    VOID (WK51_API *FreeMdl)(PMDL);
    WK51_MAP_MDL Map;
    WK51_MAP_CACHE MapSpecifyCache;
    VOID (WK51_API *Unmap)(PVOID, PMDL);
    VOID (WK51_API *StartDma)(PVOID, PMDL, ULONG, BOOLEAN, PVOID, unsigned *);
    VOID (WK51_API *CompleteDma)(PVOID, PMDL, ULONG);
    VOID (WK51_API *AllocateBufferPool)(PULONG, PVOID *, unsigned);
    VOID (WK51_API *FreeMapRegisters)(PVOID);
} WK51_MDL_OPS;

typedef struct WK51_MDL_BUFFER WK51_MDL_BUFFER;
typedef struct WK51_MDL_POOL WK51_MDL_POOL;
typedef struct WK51_MDL_DMA WK51_MDL_DMA;
typedef VOID (WK51_API *WK51_FREE_POOL)(PVOID);
typedef struct {
    KSPIN_LOCK Lock;
    WK51_MDL_OPS Ops;
    WK51_MDL_BUFFER *Buckets[64];
    WK51_MDL_POOL *Pools;
    WK51_MDL_DMA *Dma;
} WK51_MDL_REGISTRY;

typedef struct {
    PMDL Head, Tail;
    WK51_MDL_BUFFER *Records;
    unsigned Length;
} WK51_MDL_VIEW;

#ifndef WK51_TEST
VOID WK51_API NdisAllocateBuffer(PULONG, PMDL *, PVOID, PVOID, unsigned);
VOID WK51_API NdisFreeBuffer(PMDL);
VOID WK51_API NdisAdjustBufferLength(PMDL, unsigned);
VOID WK51_API NdisAllocateBufferPool(PULONG, PVOID *, unsigned);
VOID WK51_API NdisFreeBufferPool(PVOID);
VOID WK51_API NdisMStartBufferPhysicalMapping(PVOID, PMDL, ULONG, BOOLEAN, PVOID, unsigned *);
VOID WK51_API NdisMCompleteBufferPhysicalMapping(PVOID, PMDL, ULONG);
ULONG WK51_API NdisMAllocateMapRegisters(PVOID, unsigned, UCHAR, ULONG, ULONG);
VOID WK51_API NdisMFreeMapRegisters(PVOID);
VOID WK51_API NdisMAllocateSharedMemory(PVOID, ULONG, BOOLEAN, PVOID *, PHYSICAL_ADDRESS *);
VOID WK51_API NdisMFreeSharedMemory(PVOID, ULONG, BOOLEAN, PVOID, PHYSICAL_ADDRESS);
VOID WK51_API NdisAllocatePacketPool(PULONG, PVOID *, unsigned, unsigned);
VOID WK51_API NdisDprAllocatePacket(PULONG, WKN_PACKET **, PVOID);
VOID WK51_API NdisDprAllocatePacketNonInterlocked(PULONG, WKN_PACKET **, PVOID);
VOID WK51_API NdisDprFreePacket(WKN_PACKET *);
VOID WK51_API NdisDprFreePacketNonInterlocked(WKN_PACKET *);
#endif

BOOLEAN Wk51MdlInit(WK51_MDL_REGISTRY *, const WK51_MDL_OPS *);
WK51_MDL_POOL *Wk51MdlNewPool(VOID);
VOID Wk51MdlPublishPool(WK51_MDL_REGISTRY *, WK51_MDL_POOL *, PVOID, WK51_FREE_POOL);
BOOLEAN Wk51MdlHoldPool(WK51_MDL_REGISTRY *, PVOID, WK51_FREE_POOL, WK51_MDL_POOL **);
VOID Wk51MdlPutPool(WK51_MDL_REGISTRY *, WK51_MDL_POOL *);
VOID Wk51MdlFreePool(WK51_MDL_REGISTRY *, PVOID, WK51_FREE_POOL);
VOID Wk51MdlRundown(WK51_MDL_REGISTRY *);
VOID Wk51MdlAllocateBuffer(WK51_MDL_REGISTRY *, PULONG, PMDL *, PVOID, PVOID, unsigned);
VOID Wk51MdlFreeBuffer(WK51_MDL_REGISTRY *, PMDL);
VOID Wk51MdlIoFree(WK51_MDL_REGISTRY *, PMDL);
VOID Wk51MdlAdjustLength(WK51_MDL_REGISTRY *, PMDL, unsigned);
BOOLEAN Wk51MdlQuery(WK51_MDL_REGISTRY *, PMDL, PVOID *, unsigned *);
VOID Wk51MdlQueryOffset(WK51_MDL_REGISTRY *, PMDL, unsigned *, unsigned *);
PVOID Wk51MdlMap(WK51_MDL_REGISTRY *, PMDL, KPROCESSOR_MODE);
PVOID Wk51MdlMapSpecifyCache(WK51_MDL_REGISTRY *, PMDL, KPROCESSOR_MODE, int, PVOID, ULONG, ULONG);
VOID Wk51MdlUnmap(WK51_MDL_REGISTRY *, PVOID, PMDL);
VOID Wk51MdlStartDma(WK51_MDL_REGISTRY *, PVOID, PMDL, ULONG, BOOLEAN, PVOID, unsigned *);
VOID Wk51MdlCompleteDma(WK51_MDL_REGISTRY *, PVOID, PMDL, ULONG);
VOID Wk51MdlDrainDma(WK51_MDL_REGISTRY *, PVOID);
BOOLEAN Wk51MdlBuildView(WK51_MDL_REGISTRY *, PMDL head, PMDL tail, WK51_MDL_VIEW *);
PVOID Wk51MdlMapSg(WK51_MDL_REGISTRY *, const WK51_MDL_VIEW *, WK51_MDL_SG_POOL *, WK51_MDL_SG_SEND **);
VOID Wk51MdlDetachView(WK51_MDL_REGISTRY *, WK51_MDL_VIEW *);
BOOLEAN Wk51MdlPrepareReceive(WK51_MDL_REGISTRY *, PMDL, PMDL, WK51_MDL_VIEW *);
VOID Wk51MdlFinishReceive(WK51_MDL_REGISTRY *, WK51_MDL_VIEW *);

#endif
