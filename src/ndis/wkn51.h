/* Windows 2000 NDIS 5.1 loader stub (design record 0044, section 3.4).
 * Layouts and callback signatures: Windows 2000 DDK ndis.h; the appended
 * 5.1 callbacks: record 0030, section 3.4e and the XP DDK ndis.h.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKN51_H
#define WINWDM_WKN51_H
#if defined(WK51_WDF) && !defined(WK51_USBD)
#define WK51_USBD
#endif
#ifdef WK51_TEST
#include "../qa/wkn51_host.h"
#else
#include <ntddk.h>
#endif
#include "wkndisabi.h"
#include "ndis51.h"
#include "../kernel/pebind.h"
#define WK51_API __stdcall
#define WK51_OK 0UL
#define WK51_FAILURE 0xc0000001UL
#define WK51_RESOURCES 0xc000009aUL
#define WK51_BAD_VERSION 0xc0010004UL
#define WK51_BAD_CHARS 0xc0010005UL
#define WK51_ABORTED 0xc001000cUL
#define WK51_PENDING 0x103UL
#define WK51_DESERIALIZE 0x20UL
#define WK51_SURPRISE_OK 0x80UL
#define WK51_SURPRISE 2
#define WK51_PROFILE 5

typedef struct {
    UCHAR MajorNdisVersion, MinorNdisVersion;
    USHORT Filler;
    unsigned Reserved;
    BOOLEAN (WK51_API *CheckForHangHandler)(PVOID);
    VOID (WK51_API *DisableInterruptHandler)(PVOID);
    VOID (WK51_API *EnableInterruptHandler)(PVOID);
    VOID (WK51_API *HaltHandler)(PVOID);
    VOID (WK51_API *HandleInterruptHandler)(PVOID);
    ULONG (WK51_API *InitializeHandler)(PULONG, unsigned *, unsigned *, unsigned, PVOID, PVOID);
    VOID (WK51_API *ISRHandler)(PBOOLEAN, PBOOLEAN, PVOID);
    ULONG (WK51_API *QueryInformationHandler)(PVOID, ULONG, PVOID, unsigned, unsigned *, unsigned *);
    ULONG (WK51_API *ReconfigureHandler)(PULONG, PVOID, PVOID);
    ULONG (WK51_API *ResetHandler)(PBOOLEAN, PVOID);
    ULONG (WK51_API *SendHandler)(PVOID, WKN_PACKET *, unsigned);
    ULONG (WK51_API *SetInformationHandler)(PVOID, ULONG, PVOID, unsigned, unsigned *, unsigned *);
    ULONG (WK51_API *TransferDataHandler)(WKN_PACKET *, unsigned *, PVOID, PVOID, unsigned, unsigned);
    VOID (WK51_API *ReturnPacketHandler)(PVOID, WKN_PACKET *);
    VOID (WK51_API *SendPacketsHandler)(PVOID, WKN_PACKET **, unsigned);
    VOID (WK51_API *AllocateCompleteHandler)(PVOID, PVOID, PHYSICAL_ADDRESS *, ULONG, PVOID);
    PVOID CoCreateVcHandler, CoDeleteVcHandler, CoActivateVcHandler, CoDeactivateVcHandler,
        CoSendPacketsHandler, CoRequestHandler;
    VOID (WK51_API *CancelSendPacketsHandler)(PVOID, PVOID);
    VOID (WK51_API *PnPEventNotifyHandler)(PVOID, int, PVOID, ULONG);
    VOID (WK51_API *AdapterShutdownHandler)(PVOID);
    PVOID Reserved51[4];
} WK51_CHARS;
#define WK51_CHARS50 FIELD_OFFSET(WK51_CHARS, CancelSendPacketsHandler)
#ifndef WK51_TEST
typedef char WK51_chars50_layout[(WK51_CHARS50 == 0x60) ? 1 : -1];
typedef char WK51_chars51_layout[(sizeof(WK51_CHARS) == 0x7c) ? 1 : -1];
#endif

/* The system calls have separate C identifiers so that an override never
 * hides an import from the system table. */
ULONG WK51_API NdisMRegisterMiniport(PVOID, WK51_CHARS *, unsigned);
VOID WK51_API NdisMSetAttributes(PVOID, PVOID, BOOLEAN, int);
VOID WK51_API NdisMSetAttributesEx(PVOID, PVOID, unsigned, ULONG, int);
VOID WK51_API NdisMRegisterAdapterShutdownHandler(PVOID, PVOID, PVOID);
VOID WK51_API NdisMDeregisterAdapterShutdownHandler(PVOID);
VOID WK51_API NdisMInitializeTimer(WKN_MINIPORT_TIMER *, PVOID, PVOID, PVOID);
VOID WK51_API NdisMSetTimer(WKN_MINIPORT_TIMER *, unsigned);
VOID WK51_API NdisSetTimer(WKN_NDIS_TIMER *, unsigned);
VOID WK51_API NdisSend(PULONG, PVOID, WKN_PACKET *);
VOID WK51_API NdisMSendComplete(PVOID, WKN_PACKET *, ULONG);
VOID WK51_API NdisMGetDeviceProperty(PVOID, PDEVICE_OBJECT *, PDEVICE_OBJECT *, PDEVICE_OBJECT *, PVOID, PVOID);
ULONG WK51_API NdisAllocateMemoryWithTag(PVOID *, unsigned, ULONG);
VOID WK51_API NdisFreeMemory(PVOID, unsigned, unsigned);
VOID WK51_API NdisAllocatePacketPoolEx(PULONG, PVOID *, unsigned, unsigned, unsigned);
VOID WK51_API NdisAllocatePacket(PULONG, WKN_PACKET **, PVOID);
VOID WK51_API NdisFreePacket(WKN_PACKET *);
VOID WK51_API NdisFreePacketPool(PVOID);
LONG WK51_API NdisInterlockedIncrement(PLONG);
VOID WK51_API NdisQueryBuffer(PMDL, PVOID *, unsigned *);
VOID WK51_API NdisQueryBufferSafe(PMDL, PVOID *, unsigned *, unsigned);
#ifdef WK51_ROUTE_9X
PVOID WK51_API WkN51NativeProbe(unsigned, PVOID, const char *);
#endif

extern const WKPB_ENTRY Wk51SystemNdis[];
extern const unsigned long Wk51SystemNdisCount;
#ifdef WK51_USBD
extern const WKPB_ENTRY Wk51SystemUsbd[];
extern const unsigned long Wk51SystemUsbdCount;
#endif
#ifdef WK51_WDF
extern const WKPB_ENTRY Wk51SystemWdf[];
extern const unsigned long Wk51SystemWdfCount;
#endif
#define WK51_RESOLVER_CAP 6
extern const WKPB_ENTRY Wk51Overrides[], Wk51Supplement[];
extern const unsigned long Wk51OverrideCount, Wk51SupplementCount;
ULONG WK51_API Wk51Register(PVOID, WK51_CHARS *, unsigned);
VOID WK51_API Wk51AttributesLegacy(PVOID, PVOID, BOOLEAN, int);
VOID WK51_API Wk51Attributes(PVOID, PVOID, unsigned, ULONG, int);
VOID WK51_API Wk51RegisterShutdown(PVOID, PVOID, PVOID);
VOID WK51_API Wk51DeregisterShutdown(PVOID);
VOID WK51_API Wk51InitializeTimer(WKN_MINIPORT_TIMER *, PVOID, PVOID, PVOID);
VOID WK51_API Wk51SetTimerEx(WKN_NDIS_TIMER *, unsigned, PVOID);
unsigned Wk51Resolvers(WKPB_RESOLVER *);
VOID Wk51WrapDriver(PDRIVER_OBJECT);
VOID Wk51Start(PDRIVER_OBJECT);
NTSTATUS DriverEntry(PDRIVER_OBJECT, PUNICODE_STRING);
#endif
