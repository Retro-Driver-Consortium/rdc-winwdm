/* The pure parts of the NDIS 5 miniport host and its translators (design
 * record 0030): the version check of a miniport's characteristics, the claim
 * of hosted adapters by translator instances, the serialized send queue,
 * the one-at-a-time request queue, which status indications a system's NDIS
 * is given, and the copy of a frame. Plain C over the caller's records and
 * nodes, with no kernel call, so that the build host's test reads the same
 * code (qa/ndis_pure_test.c) as WKNDIS.SYS and the translators run under
 * their own locks: every routine here expects the caller to hold the lock
 * that guards the record it is given.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_NDISPURE_H
#define WINWDM_NDISPURE_H

/* NDIS status values, from the Windows 2000 DDK's ndis.h (docs/references/README.md,
 * "NDIS"), as unsigned long so that a build host's long of 64 bits reads them the same. */
#define WKN_SUCCESS              0x00000000UL
#define WKN_PENDING              0x00000103UL
#define WKN_FAILURE              0xC0000001UL
#define WKN_RESOURCES            0xC000009AUL
#define WKN_NOT_SUPPORTED        0xC00000BBUL
#define WKN_BAD_VERSION          0xC0010004UL
#define WKN_BAD_CHARACTERISTICS  0xC0010005UL
#define WKN_ADAPTER_NOT_FOUND    0xC0010006UL
#define WKN_MULTICAST_FULL       0xC0010009UL
#define WKN_REQUEST_ABORTED      0xC001000CUL
#define WKN_RESET_IN_PROGRESS    0xC001000DUL
#define WKN_ADAPTER_REMOVED      0xC0010018UL
#define WKN_FILE_NOT_FOUND       0xC001001BUL
#define WKN_ERROR_READING_FILE   0xC001001CUL
#define WKN_ALREADY_MAPPED       0xC001001DUL
#define WKN_RESET_START          0x40010004UL
#define WKN_RESET_END            0x40010005UL
#define WKN_MEDIA_CONNECT        0x4001000BUL
#define WKN_MEDIA_DISCONNECT     0x4001000CUL

/* The sizes of the miniport characteristics on x86 (record 0030, section
 * 3.4): NDIS 3.0's two version bytes, a filler, a reserved UINT and 13
 * handlers; 4.0 adds 3 handlers, 5.0 adds 6; 5.1 adds 3 handlers and 4
 * reserved pointers (the Windows XP DDK's ndis.h; record 0030, section 3.4e). */
#define WKN_CHARS30_SIZE 0x3CU
#define WKN_CHARS40_SIZE 0x48U
#define WKN_CHARS50_SIZE 0x60U
#define WKN_CHARS51_SIZE 0x7CU

/* What NdisMRegisterMiniport answers for characteristics of this version and
 * length (record 0030, sections 3.4 and 3.4e; questions 204 and 360): NDIS
 * 5.0 with at least 5.0's length, and 5.1 with at least 5.1's, are taken;
 * every other version is refused as a bad version; 5.0 or 5.1 shorter than
 * its structure is refused as bad characteristics. */
unsigned long WkNdisCheckCharacteristics(unsigned major, unsigned minor, unsigned length);

/* ------------------------------------------------------------ the claim */

/* Hosted adapters and the translator instances that claim them (record
 * 0030, section 3.8; questions 207 and 208). An adapter is numbered from 0
 * in the order adapters became ready; an instance claims the adapter its
 * AdapterNumber names, else the first ready adapter no instance holds. A
 * withdrawn adapter leaves its instance holding the adapter's permanent
 * address, and the next adapter to become ready with that address goes back
 * to that instance before any claim. Instance ids are nonzero. */
#define WKN_MAX_ADAPTERS  8
#define WKN_MAX_INSTANCES 8
#define WKN_NONE          (-1)

typedef struct {
    int Ready;
    unsigned Number;
    unsigned char Address[6];
    int Holder;                          /* instance id, 0 when free */
} WKN_ADAPTER_SLOT;

typedef struct {
    int Id;                              /* 0 when the record is unused */
    int Slot;                            /* the adapter held, or WKN_NONE */
    int Orphan;                          /* its adapter withdrawn: Address kept */
    int Exact;                           /* a Windows 95 node's: its number only, never given back by address */
    unsigned char Address[6];
} WKN_INSTANCE;

typedef struct {
    WKN_ADAPTER_SLOT Adapter[WKN_MAX_ADAPTERS];
    WKN_INSTANCE Instance[WKN_MAX_INSTANCES];
    unsigned NextNumber;
} WKN_CLAIMS;

void WkNdisClaimsInit(WKN_CLAIMS *c);
/* An adapter became ready with its permanent address: its slot, or WKN_NONE
 * when the table is full. *returnedTo is the instance it went back to by
 * address, or 0. */
int WkNdisAdapterReady(WKN_CLAIMS *c, const unsigned char address[6], int *returnedTo);
/* An adapter withdrawn: its holder, now an orphan keeping the address, or 0. */
int WkNdisAdapterWithdrawn(WKN_CLAIMS *c, int slot);
/* An instance claims: by number when hasNumber, else the first free ready
 * adapter. The slot, or WKN_NONE (nothing to claim yet, or the instance
 * table full). An instance that holds an adapter gets it again, if it is the
 * number asked for. An exact claim (a Windows 95 node's, record 0030,
 * section 3.8) takes the numbered adapter only: its instance is never given
 * an adapter back by address, and its adapter's withdrawal leaves it holding
 * nothing until its halt. */
int WkNdisClaim(WKN_CLAIMS *c, int instance, int hasNumber, unsigned number, int exact);
/* An instance goes (its halt): its adapter, if any, is free again. */
void WkNdisRelease(WKN_CLAIMS *c, int instance);
/* The slot an instance holds, or WKN_NONE. */
int WkNdisHeld(const WKN_CLAIMS *c, int instance);
/* The ready adapter of this permanent address, for a Windows 95 node named
 * by it (record 0030, section 3.8; question 266): the first one no instance
 * holds, else the first one held, with its number in *number; WKN_NONE (and
 * *number untouched) when no ready adapter has the address. */
int WkNdisFindAddress(const WKN_CLAIMS *c, const unsigned char address[6], unsigned *number);

/* ------------------------------------------------------------ the queues */

typedef struct WKN_NODE {
    struct WKN_NODE *Next;
} WKN_NODE;

/* Sends to one adapter (record 0030, section 3.4). For a serialized
 * miniport one send is in its handler at a time; a send it refuses for
 * resources goes back to the head and stops the queue until a completion or
 * NdisMSendResourcesAvailable. A deserialized miniport takes each send as it
 * comes. After the withdrawal nothing more is taken, and the halt waits
 * until the queue is idle. */
typedef struct {
    WKN_NODE *Head, *Tail;
    unsigned Queued;
    unsigned Outstanding;                /* pending in the miniport */
    int Busy;                            /* a send in the miniport's handler */
    int Stopped;                         /* refused for resources */
    int Withdrawn;
    int Deserialized;
} WKN_SENDQ;

void WkNdisSendInit(WKN_SENDQ *q, int deserialized);
/* Queues a send; nonzero when taken, 0 when refused (withdrawn). */
int WkNdisSendPut(WKN_SENDQ *q, WKN_NODE *n);
/* The next send to give the miniport's handler now, or 0. */
WKN_NODE *WkNdisSendTake(WKN_SENDQ *q);
/* What the handler answered for n: WKN_PENDING (the miniport completes it
 * later), WKN_RESOURCES (back to the head, stopped) or a final status (the
 * caller completes it now). Returns the status as given. */
unsigned long WkNdisSendResult(WKN_SENDQ *q, WKN_NODE *n, unsigned long status);
/* A pending send completed by the miniport. */
void WkNdisSendCompleted(WKN_SENDQ *q);
void WkNdisSendResources(WKN_SENDQ *q);
/* The withdrawal: the queued sends, in order, for the caller to fail. */
WKN_NODE *WkNdisSendWithdraw(WKN_SENDQ *q);
/* Nonzero when no send is queued, in a handler or pending. */
int WkNdisSendIdle(const WKN_SENDQ *q);

/* Requests to one adapter: one in the miniport at a time, the others queued
 * in order. */
typedef struct {
    WKN_NODE *Head, *Tail;
    WKN_NODE *Active;
    int Withdrawn;
} WKN_REQQ;

void WkNdisRequestInit(WKN_REQQ *q);
/* Queues a request: the request to start now (the one given, when nothing is
 * active), 0 when it waits; *refused nonzero when withdrawn. */
WKN_NODE *WkNdisRequestPut(WKN_REQQ *q, WKN_NODE *n, int *refused);
/* The active request finished: the next to start, or 0. */
WKN_NODE *WkNdisRequestDone(WKN_REQQ *q);
/* The withdrawal: the waiting requests (not the active one) to fail. */
WKN_NODE *WkNdisRequestWithdraw(WKN_REQQ *q);

/* ------------------------------------------------------------ the rest */

/* Whether a status the miniport indicates is passed to a system whose NDIS
 * reports this version (record 0030, section 3.9; question 210): the reset
 * start and end everywhere, media connect and disconnect from 4.0, nothing
 * else. */
int WkNdisPassStatus(unsigned long status, unsigned systemMajor, unsigned systemMinor);

/* The check-for-hang period in seconds: 2 by default, else as the miniport
 * set it. */
unsigned WkNdisHangSeconds(unsigned fromAttributes);

/* Copies the pieces of a frame into out, at most capacity bytes: the count
 * copied, or 0 when the frame is longer than capacity (nothing is cut short). */
typedef struct {
    const unsigned char *Data;
    unsigned Length;
} WKN_PIECE;
unsigned WkNdisCopyFrame(unsigned char *out, unsigned capacity, const WKN_PIECE *pieces, unsigned count);

/* The highest NDIS level this host implements, as the version is written:
 * 5.0 is 0x500, 5.1 is 0x501. A host reports a level only once implemented
 * (AGENTS.md, "Purpose"); the lane that adds 5.1 raises this. */
#define WKN_NDIS_IMPLEMENTED 0x500u
/* The highest version a miniport may register, which is the level reported (NdisGetVersion's) until
 * a level is taken in part: the lane that takes 5.1 characteristics while NdisGetVersion still
 * answers 5.0 raises this to 0x501 and leaves WKN_NDIS_IMPLEMENTED at 0x500. NdisMaxLevel lowers
 * each of the two (WkVerCapApply), so that a cap of 5.0 makes registration refuse 5.1. */
#define WKN_NDIS_ACCEPTED WKN_NDIS_IMPLEMENTED

/* The registration check with the maximum reported level (record 0006, section
 * 13): what WkNdisCheckCharacteristics answers, and a version above reported
 * (0x500 for 5.0, 0x501 for 5.1, the compact form of src/include/wkvercap.h:
 * the host's highest lowered by NdisMaxLevel) is a bad version too.
 * NdisGetVersion's own UINT, 0x00050000 for 5.0, is WkVerCapNdisApi of it. */
unsigned long WkNdisCheckCharacteristicsCapped(unsigned major, unsigned minor, unsigned length, unsigned reported);

#endif
