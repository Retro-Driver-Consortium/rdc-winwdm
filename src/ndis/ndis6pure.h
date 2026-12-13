/* Pure NDIS 6 to NDIS 5 translation, design record 0085.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WKN6_PURE_H
#define WKN6_PURE_H

#include "ndis6abi.h"

#define WKN6_LEVEL_60  0x0600U
#define WKN6_LEVEL_61  0x0601U
#define WKN6_LEVEL_620 0x0614U

/* Read the Setup setting on demand. The caller supplies the registry
 * result or SYSTEM.INI text from its own backend. */
unsigned WkN6ReportedLevel(int found, WKN6_U32 type, WKN6_U32 bytes,
    WKN6_U32 value, unsigned *notes);
unsigned WkN6ReportedLevelIni(const char *text, unsigned *notes);
WKN6_U32 WkN6GetVersion(unsigned level);
size_t WkN6CharacteristicsSize(unsigned revision);
void WkN6SetOidRequestRevision(WKN6_OID_REQUEST *request, unsigned minor);
WKN6_STATUS WkN6CheckCharacteristics(const WKN6_MINIPORT_DRIVER_CHARACTERISTICS *chars,
    WKN6_U8 *effectiveMinor);

enum WKN6_PNP_IRP_ACTION { WKN6_PNP_IRP_REJECT, WKN6_PNP_IRP_SKIP, WKN6_PNP_IRP_CALL };
/* A non-null startSeen belongs to the current PnP start cycle.
 * Filtering can run once for each separate filter IRP. */
enum WKN6_PNP_IRP_ACTION WkN6PnpIrpAction(int closing, int ready, int present,
    int *startSeen);
WKN6_STATUS WkN6PnpIrpStatus(WKN6_STATUS status);
/* Failure at either stage, or a stop, opens a new start cycle. */
void WkN6PnpStartResult(int *startSeen, int succeeded);

enum WKN6_STATE {
    WKN6_INITIALIZING, WKN6_PAUSED, WKN6_RESTARTING,
    WKN6_RUNNING, WKN6_PAUSING, WKN6_HALTING
};
enum WKN6_BENEATH_HALT {
    WKN6_STOP_DISABLED, WKN6_STOP_DEINITIALIZED, WKN6_STOP_SURPRISE,
    WKN6_STOP_INIT_FAILED
};
enum WKN6_RECEIVE_ACTION { WKN6_RX_REFUSE, WKN6_RX_INDICATE, WKN6_RX_HOLD };

/* Caller serializes the state, pool and OID records. Publish state before
 * calling either stack, and run callbacks outside the caller's lock. */
typedef struct WKN6_ADAPTER_STATE {
    enum WKN6_STATE State;
    unsigned PauseDone, ResetPending, HaltPausePending, HaltRestartPending;
    WKN6_U32 Sends, Receives;
    const WKN6_OID_REQUEST *ActiveOid;
} WKN6_ADAPTER_STATE;

void WkN6StateInit(WKN6_ADAPTER_STATE *adapter);
int WkN6InitDone(WKN6_ADAPTER_STATE *adapter);
int WkN6RestartBegin(WKN6_ADAPTER_STATE *adapter);
int WkN6RestartComplete(WKN6_ADAPTER_STATE *adapter, WKN6_STATUS status);
int WkN6PauseBegin(WKN6_ADAPTER_STATE *adapter);
int WkN6PauseComplete(WKN6_ADAPTER_STATE *adapter);
int WkN6Halt(WKN6_ADAPTER_STATE *adapter, enum WKN6_BENEATH_HALT reason,
    WKN6_U32 *action);
int WkN6HaltDrained(const WKN6_ADAPTER_STATE *adapter);
WKN6_STATUS WkN6ResetBegin(WKN6_ADAPTER_STATE *adapter);
int WkN6ResetComplete(WKN6_ADAPTER_STATE *adapter, WKN6_STATUS status,
    int addressingReset, int *notifyAddressingReset);
WKN6_STATUS WkN6SendAcquire(WKN6_ADAPTER_STATE *adapter);
int WkN6SendRelease(WKN6_ADAPTER_STATE *adapter);
enum WKN6_RECEIVE_ACTION WkN6ReceiveAcquire(WKN6_ADAPTER_STATE *adapter);
int WkN6ReceiveRelease(WKN6_ADAPTER_STATE *adapter);
WKN6_STATUS WkN6OidBegin(WKN6_ADAPTER_STATE *adapter, const WKN6_OID_REQUEST *request);
int WkN6OidComplete(WKN6_ADAPTER_STATE *adapter, const WKN6_OID_REQUEST *request,
    WKN6_STATUS status);

/* MDLs are opaque to the core. Describe supplies the next MDL, the byte
 * count and (when mapped) the address of byte zero. Partial describes
 * exactly the supplied window. Make wraps caller-owned copy storage.
 * Prepend allocates both backing bytes and the MDL for a retreat.
 * IsRetreated identifies those allocations so an advance can release
 * them without freeing any original MDL. */
typedef struct WKN6_MDL_OPS {
    void *Context;
    int (*Describe)(void *, WKN6_PTR, WKN6_PTR *, const WKN6_U8 **, WKN6_U32 *);
    WKN6_PTR (*Make)(void *, WKN6_U8 *, WKN6_U32);
    WKN6_PTR (*Partial)(void *, WKN6_PTR, WKN6_U32, WKN6_U32);
    WKN6_PTR (*Prepend)(void *, WKN6_U32, WKN6_PTR);
    int (*IsRetreated)(void *, WKN6_PTR);
    void (*Free)(void *, WKN6_PTR);
} WKN6_MDL_OPS;

int WkN6NetBufferWindow(WKN6_NET_BUFFER *buffer, const WKN6_MDL_OPS *ops,
    WKN6_PTR chain, WKN6_U32 offset, WKN6_U32 length);
WKN6_STATUS WkN6AdvanceNetBufferDataStart(WKN6_NET_BUFFER *buffer,
    const WKN6_MDL_OPS *ops, WKN6_U32 bytes, int freeMdls);
WKN6_STATUS WkN6RetreatNetBufferDataStart(WKN6_NET_BUFFER *buffer,
    const WKN6_MDL_OPS *ops, WKN6_U32 bytes, WKN6_U32 backfill);

typedef struct WKN6_BLOCK {
    WKN6_NET_BUFFER_LIST List;
    WKN6_NET_BUFFER Buffer;
    struct WKN6_BLOCK *NextFree;
    WKN6_PTR Packet, OwnedMdl;
    int InUse, Sending;
} WKN6_BLOCK;

typedef struct WKN6_POOL {
    WKN6_BLOCK *Blocks, *Free;
    unsigned Capacity, Live, Peak;
    WKN6_U32 Allocations, Frees, Misses;
} WKN6_POOL;

void WkN6PoolInit(WKN6_POOL *pool, WKN6_BLOCK *blocks, unsigned count);
WKN6_BLOCK *WkN6PoolAlloc(WKN6_POOL *pool, WKN6_PTR context);
int WkN6PoolFree(WKN6_POOL *pool, WKN6_NET_BUFFER_LIST *list);
unsigned WkN6PoolLeaks(const WKN6_POOL *pool);

typedef struct WKN6_PIECE {
    const WKN6_U8 *Data;
    WKN6_U32 Length;
} WKN6_PIECE;

typedef struct WKN6_SEND_PACKET {
    const WKN6_PIECE *Pieces;
    unsigned PieceCount;
    WKN6_PTR MdlChain, Packet, Context, CancelId;
    WKN6_U32 DataOffset, DataLength;
    WKN6_U8 *CopyBuffer;
    WKN6_U32 CopyCapacity;
    WKN6_STATUS Status;
} WKN6_SEND_PACKET;

/* Successful entries are chained in array order. Rejected entries carry
 * their individual status and never own a block. Detach the next pointer
 * before handing a list to CompleteSend, which retires one list. */
WKN6_NET_BUFFER_LIST *WkN6TranslateSends(WKN6_POOL *pool, const WKN6_MDL_OPS *ops,
    WKN6_SEND_PACKET *packets, unsigned count, WKN6_PTR source, int copy);
WKN6_STATUS WkN6SendStatus(WKN6_STATUS status);
int WkN6CompleteSend(WKN6_POOL *pool, const WKN6_MDL_OPS *ops,
    WKN6_NET_BUFFER_LIST *list, WKN6_PTR *packet, WKN6_STATUS *status);

typedef struct WKN6_RX_OPS {
    const WKN6_MDL_OPS *Mdl;
    void *Context;
    /* Add returns the new value. Claim atomically replaces 1 with 0. */
    WKN6_I32 (*Add)(void *, volatile WKN6_I32 *, WKN6_I32);
    int (*Claim)(void *, volatile WKN6_I32 *);
    void (*ReturnList)(void *, WKN6_NET_BUFFER_LIST *, WKN6_U32);
} WKN6_RX_OPS;

typedef struct WKN6_RX_LIST {
    const WKN6_RX_OPS *Ops;
    WKN6_NET_BUFFER_LIST *List;
    volatile WKN6_I32 References;
    int Resources;
    struct WKN6_RX_PACKET *Packets;
    unsigned PacketCount;
    volatile WKN6_I32 Publishing;
} WKN6_RX_LIST;

typedef struct WKN6_RX_PACKET {
    WKN6_U8 *CopyBuffer;
    WKN6_U32 CopyCapacity;
    WKN6_RX_LIST *Owner;
    const WKN6_RX_OPS *Ops;
    WKN6_PTR Mdl;
    WKN6_U32 Length;
    WKN6_STATUS Status;
    volatile WKN6_I32 Live;
} WKN6_RX_PACKET;

/* Translate one detached NBL. Keep the producer reference until all
 * indications have been issued, including inline returns. For RESOURCES,
 * retire after the synchronous indication. Keep descriptors alive until
 * their final return, and do not reuse them for an earlier indication. */
unsigned WkN6TranslateReceive(WKN6_RX_LIST *owner, const WKN6_RX_OPS *ops,
    WKN6_NET_BUFFER_LIST *list, WKN6_U32 flags, int copy, WKN6_U32 frameLimit,
    WKN6_RX_PACKET *packets, unsigned capacity);
void WkN6FinishReceive(WKN6_RX_LIST *owner, WKN6_U32 returnFlags);
int WkN6ReturnPacket(WKN6_RX_PACKET *packet, WKN6_U32 returnFlags);

#define WKN6_ETHERNET_ADDRESS 6U
#define WKN6_ETHERNET_HEADER 14U

typedef struct WKN6_LINK {
    WKN6_U32 Connect, Duplex;
    WKN6_U64 XmitSpeed, RcvSpeed;
    WKN6_U32 PauseFunctions, AutoNegotiationFlags;
    WKN6_U32 OperStatus, OperStatusFlags, IndicatedFilter;
    /* NDIS 5 only has connected and disconnected. */
    WKN6_U32 MediaStatus;
} WKN6_LINK;

typedef struct WKN6_OID_ATTRIBUTES {
    WKN6_U32 Medium, Mtu, Lookahead, MaxMulticast, MacOptions, SupportedFilters;
    WKN6_U32 TxSpace, RxSpace, DriverVersion;
    WKN6_U64 MaxXmitSpeed;
    WKN6_U8 Permanent[WKN6_ETHERNET_ADDRESS], Current[WKN6_ETHERNET_ADDRESS];
    const char *Description;
    const WKN6_U32 *ImageOids;
    unsigned ImageOidCount;
} WKN6_OID_ATTRIBUTES;

typedef struct WKN6_OID_VALUES {
    WKN6_U32 Filter, Lookahead, MulticastBytes;
    WKN6_U8 *Multicast;
    WKN6_U32 MulticastCapacity;
} WKN6_OID_VALUES;

typedef struct WKN6_OID_TRANSACTION {
    WKN6_OID_REQUEST ImageRequest;
    WKN6_STATISTICS_INFO Statistics;
    WKN6_U32 CounterOid;
} WKN6_OID_TRANSACTION;

void WkN6OidValuesInit(WKN6_OID_VALUES *values, const WKN6_OID_ATTRIBUTES *attrs,
    WKN6_U8 *multicast, WKN6_U32 capacity);
/* A true forward result means the caller invokes ImageRequest and calls
 * Finish with the final status, keeping both request records and their
 * information buffers live. Serialize cache updates and local answers
 * with the same OID admission used for forwarded OIDs. */
int WkN6OidAnswer(const WKN6_OID_ATTRIBUTES *attrs, const WKN6_LINK *link,
    const WKN6_OID_VALUES *values, enum WKN6_STATE state, WKN6_OID_REQUEST *request,
    WKN6_OID_TRANSACTION *transaction, WKN6_STATUS *status);
WKN6_STATUS WkN6OidFinish(WKN6_OID_VALUES *values, WKN6_OID_REQUEST *request,
    const WKN6_OID_TRANSACTION *transaction, WKN6_STATUS status);

typedef struct WKN6_REPLAY {
    unsigned Step;
    WKN6_U32 Filter, Lookahead;
    WKN6_LINK_PARAMETERS Link;
    WKN6_INTERRUPT_MODERATION_PARAMETERS Moderation;
} WKN6_REPLAY;

/* Zero the cursor before use. A returned request is valid until completion.
 * Serialize these requests with ordinary OIDs and the cached settings. */
int WkN6ReplayNext(WKN6_REPLAY *replay, const WKN6_OID_ATTRIBUTES *attrs,
    const WKN6_OID_VALUES *values, const WKN6_LINK *link, int first,
    WKN6_OID_REQUEST *request);

enum WKN6_STATUS_ACTION { WKN6_STATUS_DROP, WKN6_STATUS_RECORD, WKN6_STATUS_PASS };
typedef struct WKN6_STATUS_RESULT {
    enum WKN6_STATUS_ACTION Action;
    WKN6_STATUS Code;
    int Complete;
    WKN6_U32 Speed100;
} WKN6_STATUS_RESULT;

int WkN6LinkInit(WKN6_LINK *link, const WKN6_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES *attrs);
WKN6_STATUS_RESULT WkN6MapStatus(WKN6_LINK *link, const WKN6_STATUS_INDICATION *indication);

#endif
