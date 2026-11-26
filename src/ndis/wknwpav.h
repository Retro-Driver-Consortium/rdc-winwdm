/* WKNWPA.VXD, the supplicant's door on Windows 98 first edition, SE and ME
 * (design record 0036, sections 3.2 and 3.3, "The VxD transport" and "The
 * protocol's contract"; questions 480 and 492): what wknwpav.c needs of the
 * system and what it gives the VxD's assembly, ndis/wknwpavx.asm. The
 * system's side is NDIS.VXD's services and the VMM's, each reached by the
 * assembly's int 20h; the build host's test (qa/wknwpav_test.c) gives a model
 * of each instead, so that it reads the same C.
 *
 * Layouts and numbers are from the Windows 98 DDK (record 0036, section 2),
 * read for facts only: inc/win98/NDIS.H (NDIS_PROTOCOL_CHARACTERISTICS,
 * NDIS_REQUEST, NDIS_STRING, NDIS_PACKET_PRIVATE), inc/win98/NDIS.INC (the
 * order of NDIS.VXD's service table), inc/win98/VWIN32.H (DIOCParams),
 * inc/win98/VMM.INC (the heap's flags, DIOC_OPEN and DIOC_CLOSEHANDLE).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKNWPAV_H
#define WINWDM_WKNWPAV_H

#include "wknwpa.h"

/* NDIS.VXD's services and the protocol's handlers are stdcall (the DDK's
 * ndis.mk builds with NDIS_STDCALL, NDIS.H's NDIS_API); the VMM's services
 * the assembly gives are cdecl. The build host's test calls them plainly. */
#ifdef _MSC_VER
#define WKV_API __stdcall
#define WKV_CDECL __cdecl
#else
#define WKV_API
#define WKV_CDECL
#endif

typedef void *WKV_HANDLE;
typedef unsigned long WKV_STATUS;

/* NDIS_STRING on these systems: an ANSI STRING (NDIS.H). */
typedef struct {
    unsigned short Length;
    unsigned short MaximumLength;
    char *Buffer;
} WKV_STRING;

/* NDIS_REQUEST (NDIS.H): its query and set forms share one layout. */
#define WKV_REQUEST_QUERY 0UL                /* NdisRequestQueryInformation */
#define WKV_REQUEST_SET   1UL                /* NdisRequestSetInformation */
typedef struct {
    unsigned char MacReserved[16];
    unsigned long RequestType;
    unsigned long Oid;
    void *InformationBuffer;
    unsigned long InformationBufferLength;
    unsigned long BytesDone;                 /* BytesWritten, or a set's BytesRead */
    unsigned long BytesNeeded;
} WKV_REQUEST;

/* NDIS_PROTOCOL_CHARACTERISTICS of NDIS 3.1 (NDIS.H), packed to one byte as
 * the DDK's ndis.mk compiles the packet sample (CFLAGS -Zp), so that
 * Reserved is at offset 2 and the handlers follow it. */
#pragma pack(push, 1)
typedef struct {
    unsigned char MajorNdisVersion;
    unsigned char MinorNdisVersion;
    unsigned long Reserved;
    void (WKV_API *OpenAdapterComplete)(WKV_HANDLE context, WKV_STATUS status, WKV_STATUS error);
    void (WKV_API *CloseAdapterComplete)(WKV_HANDLE context, WKV_STATUS status);
    void (WKV_API *SendComplete)(WKV_HANDLE context, void *packet, WKV_STATUS status);
    void (WKV_API *TransferDataComplete)(WKV_HANDLE context, void *packet, WKV_STATUS status, unsigned bytes);
    void (WKV_API *ResetComplete)(WKV_HANDLE context, WKV_STATUS status);
    void (WKV_API *RequestComplete)(WKV_HANDLE context, WKV_REQUEST *request, WKV_STATUS status);
    WKV_STATUS (WKV_API *Receive)(WKV_HANDLE context, WKV_HANDLE receiveContext, void *header, unsigned headerSize,
        void *lookahead, unsigned lookaheadSize, unsigned packetSize);
    void (WKV_API *ReceiveComplete)(WKV_HANDLE context);
    void (WKV_API *Status)(WKV_HANDLE context, WKV_STATUS status, void *buffer, unsigned size);
    void (WKV_API *StatusComplete)(WKV_HANDLE context);
    void (WKV_API *BindAdapter)(WKV_STATUS *status, WKV_HANDLE bindContext, WKV_STRING *name, void *s1, void *s2);
    void (WKV_API *UnbindAdapter)(WKV_STATUS *status, WKV_HANDLE context, WKV_HANDLE unbindContext);
    void (WKV_API *UnloadProtocol)(void);
    WKV_STRING Name;
} WKV_PROTOCOL;
#pragma pack(pop)

/* NDIS_PACKET_PRIVATE.Flags (NDIS.H: PhysicalCount, TotalLength, Head,
 * Tail, Pool, Count, then Flags), the field NdisSetPacketFlags writes, and
 * NDIS_FLAGS_DONT_LOOPBACK as the Windows 2000 DDK's ndis.h gives it; the
 * Windows 98 DDK's NDIS 3.1 header names no such flag. */
#define WKV_PACKET_FLAGS_OFFSET 24
#define WKV_FLAGS_DONT_LOOPBACK 0x00000080UL

/* Statuses of NDIS.H not in ndispure.h. */
#define WKV_NOT_ACCEPTED 0x00010003UL        /* NDIS_STATUS_NOT_ACCEPTED */

/* DIOCParams (VWIN32.H): the W32_DEVICEIOCONTROL message's ESI. Each field
 * a DWORD on the VxD's build; unsigned long, pointer-wide on the build host. */
typedef struct {
    unsigned long Internal1;
    unsigned long VMHandle;
    unsigned long Internal2;
    unsigned long IoControlCode;
    unsigned long InBuffer;
    unsigned long InSize;
    unsigned long OutBuffer;
    unsigned long OutSize;
    unsigned long BytesReturned;
    unsigned long Overlapped;
    unsigned long Device;
    unsigned long Process;
} WKV_DIOC;

#define WKV_DIOC_OPEN        0UL             /* DIOC_OPEN */
#define WKV_DIOC_CLOSEHANDLE 0xFFFFFFFFUL    /* DIOC_CLOSEHANDLE */

/* Win32 errors a control answers with when the call itself fails. */
#define WKV_ERROR_NOT_ENOUGH_MEMORY 8UL
#define WKV_ERROR_INVALID_PARAMETER 87UL

#define WKV_HEAPZEROINIT 0x00000001UL        /* VMM.INC HEAPZEROINIT */

/* ------------------------------------------------------------ NDIS.VXD's services */

void WKV_API NdisRegisterProtocol(WKV_STATUS *status, WKV_HANDLE *protocol, WKV_PROTOCOL *characteristics,
    unsigned length);
void WKV_API NdisOpenAdapter(WKV_STATUS *status, WKV_STATUS *error, WKV_HANDLE *binding, unsigned *selected,
    unsigned long *media, unsigned count, WKV_HANDLE protocol, WKV_HANDLE context, WKV_STRING *name,
    unsigned options, void *addressing);
void WKV_API NdisCloseAdapter(WKV_STATUS *status, WKV_HANDLE binding);
void WKV_API NdisSend(WKV_STATUS *status, WKV_HANDLE binding, void *packet);
void WKV_API NdisRequest(WKV_STATUS *status, WKV_HANDLE binding, WKV_REQUEST *request);
void WKV_API NdisAllocatePacketPool(WKV_STATUS *status, WKV_HANDLE *pool, unsigned descriptors, unsigned reserved);
WKV_STATUS WKV_API NdisFreePacketPool(WKV_HANDLE pool);
WKV_STATUS WKV_API NdisFreeBufferPool(WKV_HANDLE pool);
void WKV_API NdisAllocatePacket(WKV_STATUS *status, void **packet, WKV_HANDLE pool);
void WKV_API NdisReinitializePacket(void *packet);
void WKV_API NdisFreePacket(void *packet);
void WKV_API NdisAllocateBufferPool(WKV_STATUS *status, WKV_HANDLE *pool, unsigned descriptors);
void WKV_API NdisAllocateBuffer(WKV_STATUS *status, void **buffer, WKV_HANDLE pool, void *address, unsigned length);
void WKV_API NdisFreeBuffer(void *buffer);
void WKV_API NdisChainBufferAtFront(void *packet, void *buffer);
void WKV_API NdisCompleteBindAdapter(WKV_HANDLE bindContext, WKV_STATUS status, WKV_STATUS error);
void WKV_API NdisCompleteUnbindAdapter(WKV_HANDLE unbindContext, WKV_STATUS status);

/* ------------------------------------------------------------ the VMM's, by the assembly */

/* The flags, then interrupts off: the door's one lock (one processor). */
unsigned long WKV_CDECL WkvLock(void);
void WKV_CDECL WkvUnlock(unsigned long flags);
/* _HeapAllocate and _HeapFree: locked memory, or 0. */
void *WKV_CDECL WkvHeapAllocate(unsigned long bytes, unsigned long flags);
void WKV_CDECL WkvHeapFree(void *address, unsigned long flags);
/* Create_Semaphore with no token (0 when refused), Destroy_Semaphore,
 * Wait_Semaphore (Block_Svc_Ints and Block_Enable_Ints), and
 * Signal_Semaphore_No_Switch, which never switches and keeps the interrupt
 * mask. */
unsigned long WKV_CDECL WkvCreateSemaphore(void);
void WKV_CDECL WkvDestroySemaphore(unsigned long semaphore);
void WKV_CDECL WkvWaitSemaphore(unsigned long semaphore);
void WKV_CDECL WkvSignalSemaphore(unsigned long semaphore);
/* Schedule_Global_Event of WkvOnEvent, an asynchronous service. */
void WKV_CDECL WkvScheduleEvent(void);
/* Set_Global_Time_Out of WkvOnTimeOut(reference) after milliseconds: the
 * handle, 0 when refused; Cancel_Time_Out of one not yet run. */
unsigned long WKV_CDECL WkvSetTimeOut(unsigned long milliseconds, void *reference);
void WKV_CDECL WkvCancelTimeOut(unsigned long handle);

/* ------------------------------------------------------------ wknwpav.c's, for the assembly */

/* Sys_Dynamic_Device_Init or Device_Init: the protocol registered with
 * NDIS.VXD; nonzero when the VxD may stay. Once only. */
int WKV_API WkvInit(void);
/* W32_DEVICEIOCONTROL: 0, or the Win32 error of a call that fails. */
unsigned long WKV_API WkvIoControl(WKV_DIOC *params);
/* The global event's callback, at event time. */
void WKV_API WkvOnEvent(void);
/* A time-out's callback (Set_Global_Time_Out: event time). */
void WKV_API WkvOnTimeOut(void *reference);

#endif
