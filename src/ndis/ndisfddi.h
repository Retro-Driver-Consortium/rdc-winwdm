/* The FDDI filter library of NDIS (the 18 Fddi* names) for Windows Me,
 * whose NDIS.VXD has none of them (design record 0044, section 3.3.4).
 * Plain C over the caller's memory routines, with no kernel call, so that
 * the build host's test (qa/ndisfddi_test.c) reads the code the 98-family
 * layer runs. The caller holds the filter's own spin lock around every
 * call, as the DDK's ffilter.h says of the native library.
 *
 * The first fields of WKFD_FILTER and WKFD_BINDING are the ones ffilter.h's
 * macros read (FDDI_QUERY_FILTER_CLASSES, FDDI_QUERY_PACKET_FILTER and the
 * global address counts); on x86 they sit at the header's offsets.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_NDISFDDI_H
#define WINWDM_NDISFDDI_H

#if defined(_MSC_VER) && defined(_M_IX86)
#define WKFD_CALL __stdcall
#else
#define WKFD_CALL
#endif

#define WKFD_LONG 6u                    /* FDDI_LENGTH_OF_LONG_ADDRESS */
#define WKFD_SHORT 2u                   /* FDDI_LENGTH_OF_SHORT_ADDRESS */

/* ndis.h packet filter classes and status values the library uses. */
#define WKFD_DIRECTED 0x01u
#define WKFD_MULTICAST 0x02u
#define WKFD_ALL_MULTICAST 0x04u
#define WKFD_BROADCAST 0x08u
#define WKFD_PROMISCUOUS 0x20u
#define WKFD_SMT 0x40u
#define WKFD_ALL_LOCAL 0x80u
#define WKFD_SUCCESS 0UL
#define WKFD_PENDING 0x103UL
#define WKFD_FAILURE 0xC0000001UL
#define WKFD_RESOURCES 0xC000009AUL
#define WKFD_MULTICAST_FULL 0xC0010009UL
#define WKFD_CLOSING_INDICATING 0xC001000EUL

/* The open block the binding context names: the protocol's context and its
 * receive and receive-complete handlers, by pointer slot (bytes 0x24, 0x4C
 * and 0x50 on x86; Me's own Ethernet filter library reads the same). */
#define WKFD_OPEN_CONTEXT 9
#define WKFD_OPEN_RECEIVE 19
#define WKFD_OPEN_COMPLETE 20

typedef unsigned long (WKFD_CALL *WKFD_ADDRESS_CHANGE)(
    unsigned oldLongCount, unsigned char *oldLong, unsigned newLongCount, unsigned char *newLong,
    unsigned oldShortCount, unsigned char *oldShort, unsigned newShortCount, unsigned char *newShort,
    void *macBindingHandle, void *request, unsigned char set);
typedef unsigned long (WKFD_CALL *WKFD_FILTER_CHANGE)(
    unsigned oldClasses, unsigned newClasses, void *macBindingHandle, void *request, unsigned char set);
typedef void (WKFD_CALL *WKFD_DEFERRED_CLOSE)(void *macBindingHandle);
typedef unsigned long (WKFD_CALL *WKFD_RECEIVE)(void *context, void *macReceiveContext,
    void *header, unsigned headerSize, void *lookahead, unsigned lookaheadSize, unsigned packetSize);
typedef void (WKFD_CALL *WKFD_RECEIVE_COMPLETE)(void *context);

typedef struct WKFD_BINDING {
    void *MacBindingHandle;
    void *NdisBindingContext;
    unsigned PacketFilters;
    unsigned References;
    unsigned char ReceivedAPacket;
    struct WKFD_BINDING *NextOpen;
    /* Not read by the header's macros; the binding's own sorted lists. */
    unsigned char *LongList;
    unsigned NumLong;
    unsigned char *ShortList;
    unsigned NumShort;
    unsigned LongRoom, ShortRoom;       /* entries each list's block holds */
} WKFD_BINDING;

typedef struct WKFD_FILTER {
    void *Lock;
    unsigned char *LongList;            /* the global sorted lists */
    unsigned char *ShortList;
    unsigned CombinedPacketFilter;
    WKFD_BINDING *OpenList;
    WKFD_ADDRESS_CHANGE AddressChangeAction;
    WKFD_FILTER_CHANGE FilterChangeAction;
    WKFD_DEFERRED_CLOSE CloseAction;
    unsigned MaxLong, MaxShort;
    unsigned NumLong, NumShort;
    unsigned char AdapterLong[WKFD_LONG];
    unsigned char AdapterShort[WKFD_SHORT];
    /* Private from here. */
    unsigned LongRoom, ShortRoom;       /* entries each global list's block holds */
} WKFD_FILTER;

/* The caller's memory: the library zeroes what it needs zeroed and gives
 * back each block with the size it asked for. */
typedef struct WKFD_OPS {
    void *(*Allocate)(unsigned long bytes);
    void (*Release)(void *block, unsigned long bytes);
} WKFD_OPS;

unsigned char WkFdCreate(const WKFD_OPS *ops, unsigned maxLong, unsigned maxShort,
    WKFD_ADDRESS_CHANGE addressChange, WKFD_FILTER_CHANGE filterChange, WKFD_DEFERRED_CLOSE close,
    const unsigned char *adapterLong, const unsigned char *adapterShort, void *lock, WKFD_FILTER **filter);
void WkFdDelete(const WKFD_OPS *ops, WKFD_FILTER *filter);
unsigned char WkFdNoteOpen(const WKFD_OPS *ops, WKFD_FILTER *filter, void *macBindingHandle,
    void *ndisBindingContext, WKFD_BINDING **handle);
unsigned long WkFdDeleteOpen(const WKFD_OPS *ops, WKFD_FILTER *filter, WKFD_BINDING *binding, void *request);
unsigned long WkFdAdjust(WKFD_FILTER *filter, WKFD_BINDING *binding, void *request, unsigned classes,
    unsigned char set);
/* length is WKFD_LONG or WKFD_SHORT. */
unsigned long WkFdChange(const WKFD_OPS *ops, WKFD_FILTER *filter, WKFD_BINDING *binding, void *request,
    unsigned count, const unsigned char *addresses, unsigned char set, unsigned length);
unsigned WkFdOpenCount(const WKFD_BINDING *binding, unsigned length);
void WkFdQueryGlobal(unsigned long *status, const WKFD_FILTER *filter, unsigned bytes, unsigned *count,
    unsigned char *out, unsigned length);
void WkFdQueryOpen(unsigned long *status, const WKFD_BINDING *binding, unsigned bytes, unsigned *count,
    unsigned char *out, unsigned length);
unsigned char WkFdLoopBack(const WKFD_FILTER *filter, const unsigned char *address, unsigned length);
void WkFdIndicate(const WKFD_OPS *ops, WKFD_FILTER *filter, void *macReceiveContext,
    const unsigned char *address, unsigned addressLength, void *header, unsigned headerSize,
    void *lookahead, unsigned lookaheadSize, unsigned packetSize);
void WkFdIndicateComplete(const WKFD_OPS *ops, WKFD_FILTER *filter);

#endif
