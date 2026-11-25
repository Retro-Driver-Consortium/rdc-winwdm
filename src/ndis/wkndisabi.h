/* The NDIS 5.0 structures an x86 miniport reaches without a call (design
 * record 0030, section 3.4), declared here for WKNDIS.SYS: the part of
 * NDIS_MINIPORT_BLOCK that the DDK's macros reach, the packet and its
 * private part, the NDIS spin lock and the miniport timer. Facts of layout
 * taken from the Windows 2000 DDK's ndis.h (docs/references/README.md,
 * "NDIS"); nothing of it is copied. The offsets are checked when the host is
 * built (ndislayout.c). For the i386 images only: every pointer is 4 bytes.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKNDISABI_H
#define WINWDM_WKNDISABI_H

typedef unsigned char WKN_U8;
typedef unsigned short WKN_U16;
typedef unsigned long WKN_U32;
typedef void *WKN_PTR;

typedef struct { WKN_U16 Length, MaximumLength; WKN_PTR Buffer; } WKN_USTRING;
typedef struct { WKN_PTR Flink, Blink; } WKN_LIST;

/* KTIMER (a dispatcher header of 10h bytes, the due time, a list entry, the
 * DPC and the period) and KDPC, as the DDK's ntddk.h has them on x86. */
typedef struct { WKN_U8 Header[0x10]; WKN_U32 DueLow, DueHigh; WKN_LIST TimerListEntry; WKN_PTR Dpc; long Period; } WKN_KTIMER;
typedef struct { WKN_U16 Type; WKN_U8 Number, Importance; WKN_LIST DpcListEntry; WKN_PTR DeferredRoutine, DeferredContext,
    SystemArgument1, SystemArgument2; WKN_PTR Lock; } WKN_KDPC;

typedef struct { WKN_KTIMER Timer; WKN_KDPC Dpc; } WKN_NDIS_TIMER;

/* NDIS_MINIPORT_TIMER: the timer, the miniport's function and context, the
 * miniport and the next timer. */
typedef struct _WKN_MINIPORT_TIMER {
    WKN_KTIMER Timer;
    WKN_KDPC Dpc;
    WKN_PTR MiniportTimerFunction;
    WKN_PTR MiniportTimerContext;
    WKN_PTR Miniport;
    struct _WKN_MINIPORT_TIMER *NextTimer;
} WKN_MINIPORT_TIMER;

/* NDIS_SPIN_LOCK: a spin lock and the IRQL saved at its acquisition. */
typedef struct { WKN_U32 SpinLock; WKN_U8 OldIrql; } WKN_SPIN_LOCK;

/* NDIS_PACKET_PRIVATE and NDIS_PACKET up to its protocol area. The
 * packet's out-of-band block is found by NdisPacketOobOffset from the start
 * of the packet. */
typedef struct {
    unsigned PhysicalCount;
    unsigned TotalLength;
    WKN_PTR Head;
    WKN_PTR Tail;
    WKN_PTR Pool;
    unsigned Count;
    WKN_U32 Flags;
    WKN_U8 ValidCounts;
    WKN_U8 NdisPacketFlags;
    WKN_U16 NdisPacketOobOffset;
} WKN_PACKET_PRIVATE;

typedef struct {
    WKN_PACKET_PRIVATE Private;
    WKN_U8 MiniportReserved[8];          /* or 12 bytes MiniportReservedEx and 4 WrapperReservedEx */
    WKN_U8 WrapperReserved[8];
    WKN_U32 Reserved[2];
    WKN_U8 ProtocolReserved[1];
} WKN_PACKET;

/* NDIS_PACKET_OOB_DATA: the time to send (or sent) and the time received,
 * each 64 bits, the header size, the size and address of the media specific
 * information, and the status. */
typedef struct {
    WKN_U32 TimeToSendLow, TimeToSendHigh;
    WKN_U32 TimeReceivedLow, TimeReceivedHigh;
    unsigned HeaderSize;
    unsigned SizeMediaSpecificInfo;
    WKN_PTR MediaSpecificInformation;
    long Status;
} WKN_PACKET_OOB;

/* The part of NDIS_MINIPORT_BLOCK the DDK marks as reached by macros, to
 * WanRcvCompleteHandler. Fields the host never reads are kept as their
 * sizes so that the offsets stay. */
typedef struct {
    WKN_U32 NullValue;                   /* 00 */
    WKN_PTR NextMiniport;                /* 04 */
    WKN_PTR DriverHandle;                /* 08 */
    WKN_PTR MiniportAdapterContext;      /* 0C */
    WKN_USTRING MiniportName;            /* 10 */
    WKN_PTR BindPaths;                   /* 18 */
    WKN_PTR OpenQueue;                   /* 1C */
    struct { WKN_U32 SpinLock; WKN_U16 ReferenceCount; WKN_U8 Closing; } Ref; /* 20 */
    WKN_PTR DeviceContext;               /* 28 */
    WKN_U8 Padding1, LockAcquired, PmodeOpens, AssignedProcessor; /* 2C */
    WKN_U32 Lock;                        /* 30 */
    WKN_PTR MediaRequest;                /* 34 */
    WKN_PTR Interrupt;                   /* 38 */
    WKN_U32 Flags;                       /* 3C */
    WKN_U32 PnPFlags;                    /* 40 */
    WKN_LIST PacketList;                 /* 44 */
    WKN_PTR FirstPendingPacket;          /* 4C */
    WKN_PTR ReturnPacketsQueue;          /* 50 */
    WKN_U32 RequestBuffer;               /* 54 */
    WKN_PTR SetMCastBuffer;              /* 58 */
    WKN_PTR PrimaryMiniport;             /* 5C */
    WKN_PTR WrapperContext;              /* 60 */
    WKN_PTR BusDataContext;              /* 64 */
    WKN_U32 PnPCapabilities;             /* 68 */
    WKN_PTR Resources;                   /* 6C */
    WKN_NDIS_TIMER WakeUpDpcTimer;       /* 70 */
    WKN_USTRING BaseName;                /* B8 */
    WKN_USTRING SymbolicLinkName;        /* C0 */
    WKN_U32 CheckForHangSeconds;         /* C8 */
    WKN_U16 CFHangTicks, CFHangCurrentTick; /* CC */
    long ResetStatus;                    /* D0 */
    WKN_PTR ResetOpen;                   /* D4 */
    WKN_PTR EthDB;                       /* D8 (with NullDB) */
    WKN_PTR TrDB;                        /* DC */
    WKN_PTR FddiDB;                      /* E0 */
    WKN_PTR ArcDB;                       /* E4 */
    WKN_PTR PacketIndicateHandler;       /* E8 */
    WKN_PTR SendCompleteHandler;         /* EC */
    WKN_PTR SendResourcesHandler;        /* F0 */
    WKN_PTR ResetCompleteHandler;        /* F4 */
    int MediaType;                       /* F8 */
    WKN_U32 BusNumber;                   /* FC */
    int BusType;                         /* 100 */
    int AdapterType;                     /* 104 */
    WKN_PTR DeviceObject;                /* 108 */
    WKN_PTR PhysicalDeviceObject;        /* 10C */
    WKN_PTR NextDeviceObject;            /* 110 */
    WKN_PTR MapRegisters;                /* 114 */
    WKN_PTR CallMgrAfList;               /* 118 */
    WKN_PTR MiniportThread;              /* 11C */
    WKN_PTR SetInfoBuf;                  /* 120 */
    WKN_U16 SetInfoBufLen, MaxSendPackets; /* 124 */
    long FakeStatus;                     /* 128 */
    WKN_PTR LockHandler;                 /* 12C */
    WKN_PTR pAdapterInstanceName;        /* 130 */
    WKN_PTR SystemAdapterObject;         /* 134 */
    unsigned MacOptions;                 /* 138 */
    WKN_PTR PendingRequest;              /* 13C */
    unsigned MaximumLongAddresses;       /* 140 */
    unsigned MaximumShortAddresses;      /* 144 */
    unsigned CurrentLookahead;           /* 148 */
    unsigned MaximumLookahead;           /* 14C */
    WKN_PTR HandleInterruptHandler;      /* 150 */
    WKN_PTR DisableInterruptHandler;     /* 154 */
    WKN_PTR EnableInterruptHandler;      /* 158 */
    WKN_PTR SendPacketsHandler;          /* 15C */
    WKN_PTR DeferredSendHandler;         /* 160 */
    WKN_PTR EthRxIndicateHandler;        /* 164 */
    WKN_PTR TrRxIndicateHandler;         /* 168 */
    WKN_PTR FddiRxIndicateHandler;       /* 16C */
    WKN_PTR EthRxCompleteHandler;        /* 170 */
    WKN_PTR TrRxCompleteHandler;         /* 174 */
    WKN_PTR FddiRxCompleteHandler;       /* 178 */
    WKN_PTR StatusHandler;               /* 17C */
    WKN_PTR StatusCompleteHandler;       /* 180 */
    WKN_PTR TDCompleteHandler;           /* 184 */
    WKN_PTR QueryCompleteHandler;        /* 188 */
    WKN_PTR SetCompleteHandler;          /* 18C */
    WKN_PTR WanSendCompleteHandler;      /* 190 */
    WKN_PTR WanRcvHandler;               /* 194 */
    WKN_PTR WanRcvCompleteHandler;       /* 198 */
} WKN_MINIPORT_BLOCK;

#endif
