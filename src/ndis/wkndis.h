/* WKNDIS.SYS, the NDIS 5 miniport host (design record 0030): its records.
 * Built with the DDK declarations of the NT images; the NDIS structures a
 * miniport reaches are this repository's own (wkndisabi.h). The host test
 * builds the same file over its stand-in declarations (qa/wkndis_host).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKNDIS_H
#define WINWDM_WKNDIS_H

#include <ntddk.h>
#include "wkndisabi.h"
#include "ndispure.h"
#include "wkndisif.h"

/* The level this host reports, NdisGetVersion's, and the highest a miniport
 * may register, in the compact form (0x501): WKN_NDIS_IMPLEMENTED (ndispure.h)
 * lowered by NdisMaxLevel (record 0006, section 13), applied at DllInitialize.
 * NdisGetVersion answers WkVerCapNdisApi (wkvercap.h) of it. */
unsigned WkNdisReported(void);
unsigned WkNdisAccepted(void);

/* As kernel/wkddk.h has it for the other images: the Windows 2000 DDK
 * imports KeInitializeSpinLock, which the import list does not hold; a zero
 * lock is unlocked. */
#if defined(_MSC_VER)
#undef KeInitializeSpinLock
#define KeInitializeSpinLock(lock) ((void)(*(lock) = 0))
#endif

typedef unsigned int UINT, *PUINT;
typedef ULONG WKN_STATUS;

/* NDIS 5.1's miniport characteristics on x86 (record 0030, sections 3.4 and
 * 3.4e): 5.0's, then 5.1's three handlers and four reserved pointers. The
 * host's copy of a 5.0 miniport's holds 5.0's part, the rest zero. */
typedef struct {
    UCHAR MajorNdisVersion, MinorNdisVersion;
    USHORT Filler;
    UINT Reserved;
    PVOID CheckForHangHandler, DisableInterruptHandler, EnableInterruptHandler, HaltHandler,
        HandleInterruptHandler, InitializeHandler, ISRHandler, QueryInformationHandler,
        ReconfigureHandler, ResetHandler, SendHandler, SetInformationHandler, TransferDataHandler;
    PVOID ReturnPacketHandler, SendPacketsHandler, AllocateCompleteHandler;
    PVOID CoCreateVcHandler, CoDeleteVcHandler, CoActivateVcHandler, CoDeactivateVcHandler,
        CoSendPacketsHandler, CoRequestHandler;
    PVOID CancelSendPacketsHandler, PnPEventNotifyHandler, AdapterShutdownHandler;
    PVOID Reserved51[4];
} WKN_CHARS;

typedef struct _WKN_DRIVER {
    struct _WKN_DRIVER *Next;
    PDRIVER_OBJECT DriverObject;
    WKN_CHARS Chars;
    BOOLEAN Registered;
    PVOID Unload;                        /* NdisMRegisterUnloadHandler's, never called (question 345) */
} WKN_DRIVER;

#define WKN_FRAME_MAX 1536
#define WKN_LIVE_MAX 16                  /* adapters whose miniport handles are valid */
#define WKN_TIMER_INLINE 16              /* miniport timers kept in the adapter record */
#define WKN_MULTICAST_MAX 32             /* addresses of a multicast list kept for a replay */

struct _WKN_ADAPTER;

/* One piece of work for an adapter's loop (record 0030, section 3.4). Each
 * record that can be queued carries its own, so that queuing never fails;
 * Queued says it is in the loop's list. */
typedef struct _WKN_WORK {
    struct _WKN_WORK *Next;
    UCHAR Kind;
    BOOLEAN Queued;
} WKN_WORK;

enum {
    WKN_W_SEND_DONE = 1, WKN_W_REQUEST_DONE, WKN_W_RESET_DONE, WKN_W_RESOURCES, WKN_W_RECEIVE,
    WKN_W_TRANSFER_DONE, WKN_W_STATUS, WKN_W_STATUS_DONE, WKN_W_RETURNS, WKN_W_TIMER, WKN_W_HANG,
    WKN_W_WITHDRAW, WKN_W_RETURNED, WKN_W_SHUTDOWN, WKN_W_CANCEL_SEND, WKN_W_ABORT_SEND, WKN_W_CANCEL_DRAIN
};

/* The owner of an operation: the instance (its index + 1) and the
 * generation of the claim that gave it. */
typedef struct { int Instance; ULONG Generation; } WKN_OWNER;

enum { WKN_OP_QUEUED, WKN_OP_IN_HANDLER, WKN_OP_IN_MINIPORT, WKN_OP_DONE, WKN_OP_ABANDONED };

/* One send of a translator: the host's packet over a copy of the frame. */
typedef struct _WKN_SEND {
    WKN_WORK Item;                       /* its completion */
    WKN_NODE Node;                       /* in the pure send queue */
    struct _WKN_SEND *Next;              /* in the miniport, or abandoned */
    UCHAR State;
    BOOLEAN Completed;                   /* Item queued by the miniport's completion */
    BOOLEAN CancelRequested, CancelIssued;
    WKN_STATUS CompleteStatus;
    ULONG ResetGeneration;               /* the adapter's when given to the miniport */
    ULONG GivenTick;                     /* the adapter's hang tick when given */
    WKN_OWNER Owner;
    PVOID Cookie, Binding;
    PMDL Mdl;
    WKN_PACKET *Packet;
    UCHAR Frame[WKN_FRAME_MAX];
} WKN_SEND;

enum { WKN_RQ_TRANSLATOR, WKN_RQ_ADDRESS, WKN_RQ_REPLAY };

/* One request: a translator's, the host's own read of the address, or a
 * replay of an addressing setting after a reset. The miniport is given the
 * host's copy of the buffer; a translator's buffer is written only when its
 * completion is delivered to it. */
typedef struct _WKN_REQUEST {
    WKN_WORK Item;                       /* its completion */
    struct _WKN_REQUEST *Next;
    UCHAR State, Kind;
    BOOLEAN Set, Completed;
    WKN_STATUS Status;
    ULONG Oid, Length, Done, Needed;
    ULONG ResetGeneration;
    ULONG GivenTick;                     /* the adapter's hang tick when given */
    WKN_OWNER Owner;
    PVOID Cookie;
    PVOID UserBuffer;
    PKEVENT Event;                       /* the address read's */
    UCHAR Data[1];                       /* Length bytes */
} WKN_REQUEST;

/* A translator waiting for the reset it asked for. */
typedef struct _WKN_RESET_WAITER {
    struct _WKN_RESET_WAITER *Next;
    WKN_OWNER Owner;
} WKN_RESET_WAITER;

enum { WKN_RX_WHOLE, WKN_RX_TRANSFER };

/* One received frame: whole, or being made whole by the miniport's
 * transfer handler, each with storage of its own. */
typedef struct _WKN_RX {
    WKN_WORK Item;
    struct _WKN_RX *Next;                /* the transfers pending */
    UCHAR State;
    BOOLEAN InHandler;                   /* the transfer handler not yet returned */
    WKN_STATUS TransferStatus;
    ULONG Transferred;
    WKN_PACKET *Packet;
    PMDL Mdl;
    ULONG Length, Expect;
    UCHAR Frame[WKN_FRAME_MAX];
} WKN_RX;

/* One status indication, its buffer copied. */
typedef struct {
    WKN_WORK Item;
    WKN_STATUS Status;
    ULONG Length;
    UCHAR Data[1];
} WKN_STATUS_ITEM;

/* A miniport timer's state on the host's side, apart from the miniport's
 * own storage (NDIS_MINIPORT_TIMER), so that a firing is queued to the loop
 * and a cancel can take it out again. */
typedef struct _WKN_TIMER {
    WKN_WORK Item;
    struct _WKN_TIMER *Next;             /* those past the inline ones */
    WKN_MINIPORT_TIMER *Timer;
    BOOLEAN Pool;
} WKN_TIMER;

enum { WKN_PHASE_NEW, WKN_PHASE_INITIALIZING, WKN_PHASE_READY, WKN_PHASE_WITHDRAWN, WKN_PHASE_HALTING, WKN_PHASE_HALTED };
enum { WKN_RESET_IDLE, WKN_RESET_WANTED, WKN_RESET_RUNNING, WKN_RESET_REPLAYING };

/* The functional device object's extension. The miniport block is first:
 * its address is the adapter handle the miniport is given.
 *
 * Except for initialize, halt, transfer, PnP event and shutdown (records
 * 0030 and 0043), the adapter's loop makes the miniport calls: one processor runs
 * it (Running), from the loop's DPC, taking the work items queued to it and
 * then the next send, request, reset or hang check the queues allow. The
 * miniport's completions, indications and timers and the translators' calls
 * only queue work and wake the loop. Lock is the adapter's; the host's lock
 * may be held when it is taken, never the other way round. */
typedef struct _WKN_ADAPTER {
    WKN_MINIPORT_BLOCK Block;
    WKN_DRIVER *Driver;
    PDEVICE_OBJECT Fdo, Pdo, Lower;
    KSPIN_LOCK Lock;
    UCHAR Phase;
    BOOLEAN Admit;                       /* translators' calls taken (the host's lock) */
    BOOLEAN Live;                        /* in the registry of miniport handles (the host's lock) */
    BOOLEAN Running, DpcQueued;
    LONG Calls;                          /* translators' calls in progress */
    LONG Entries;                        /* the miniport's calls into the host in progress */
    LONG OpsOpen;                        /* translators' sends, requests and resets taken and not yet told */
    KDPC LoopDpc;
    WKN_WORK *WorkHead, *WorkTail;
    ULONG Attributes;
    unsigned HangSeconds;
    /* sends */
    WKN_SENDQ Sends;
    WKN_SEND *InMiniport;                /* given and not completed */
    WKN_SEND *Abandoned;                 /* settled at a reset, kept until the halt */
    WKN_WORK ResourcesItem, CancelSendItem;
    /* requests */
    WKN_REQUEST *RequestHead, *RequestTail;
    WKN_REQUEST *ReplayHead, *ReplayTail;
    WKN_REQUEST *RequestInMiniport;
    /* resets */
    UCHAR ResetState;
    BOOLEAN ResetCompleted, ResetAddressing;
    WKN_STATUS ResetStatus;
    ULONG ResetGeneration;
    ULONG HangTick;                      /* hang timer firings taken by the loop */
    WKN_RESET_WAITER *ResetWaiters, *ResetServing;
    WKN_WORK ResetItem;
    BOOLEAN FilterSaved, LookaheadSaved;
    ULONG Filter, Lookahead, MulticastLength;
    UCHAR Multicast[WKN_MULTICAST_MAX * 6];
    BOOLEAN MulticastSaved;
    /* receives */
    WKN_RX *Transfers;
    ULONG RxPending;                     /* frames and transfers not yet settled */
    WKN_PACKET *ReturnReady;             /* deserialized packets to give back, linked by WrapperReserved */
    ULONG ReturnsOut;
    WKN_WORK ReturnsItem;
    /* timers */
    KTIMER HangTimer;
    KDPC HangDpc;
    BOOLEAN HangSet;
    WKN_WORK HangItem;
    WKN_TIMER TimerInline[WKN_TIMER_INLINE];
    WKN_TIMER *TimerPool;
    WKN_WORK WithdrawItem;
    WKN_WORK ShutdownItem;
    BOOLEAN Shutdown, ShutdownTaken;     /* IRP marked once; loop has fenced traffic (record 0043, section 3.2) */
    PVOID ShutdownHandler, ShutdownContext;
    /* Returned for an instance given this adapter back by its address,
     * delivered by the loop (question 262); ReturnPending until then. */
    WKN_WORK ReturnedItem;
    int ReturnIndex;
    ULONG ReturnGeneration;
    BOOLEAN ReturnPending;
    int Slot;                            /* in the claims, or WKN_NONE */
    int Bound;                           /* the instance (index + 1) holding it, 0 when none (the host's lock) */
    UCHAR Address[6];
} WKN_ADAPTER;

#endif
