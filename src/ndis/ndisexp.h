/* Reading loaded NDIS.VXD export registrations (design record 0070).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_NDISEXP_H
#define WK_NDISEXP_H

/* Addresses, lengths and ordinals are 32-bit. Objects must be disjoint.
 * The caller identifies the code objects from the LE object flags. */
typedef struct {
    unsigned Start;
    unsigned Length;
    int Code;
} WKN_EXP_OBJECT;

/* Map a checked range to stable, read-only bytes, or return null if it cannot
 * be read. A successful name borrows its string from this mapping. Keep the
 * mapped image stable while decoding and for as long as the names are used. */
typedef const unsigned char *(*WKN_EXP_READ)(void *context, unsigned address,
    unsigned length);

typedef struct {
    const char *Name;
    unsigned Ordinal;
    unsigned Address;
} WKN_EXP_ENTRY;

typedef struct {
    unsigned Count;
    unsigned HighestOrdinal;
    unsigned LayerBase;
    unsigned ScanHits;
    unsigned AcceptedCalls;
    unsigned Hash;
} WKN_EXP_RESULT;

typedef enum {
    WKN_EXP_OK,
    WKN_EXP_NO_EXPORTS,
    WKN_EXP_OBJECTS,
    WKN_EXP_UNREADABLE,
    WKN_EXP_PUSHES,
    WKN_EXP_POINTER,
    WKN_EXP_TABLE,
    WKN_EXP_ORDINAL,
    WKN_EXP_DUPLICATE,
    WKN_EXP_CAPACITY
} WKN_EXP_STATUS;

/* The caller supplies non-null read and result. When objectCount > 0,
 * objects points to objectCount objects. When capacity > 0, entries
 * points to space for capacity entries.
 * On success result gives the named entry count, highest named ordinal,
 * and layer base (the largest base plus function count of any accepted
 * ndis.sys table, including unnamed slots). Hash is FNV-1a over each sorted
 * name with its NUL and its public ordinal as four little-endian bytes.
 * ScanHits counts signatures seen before the scan stops. AcceptedCalls
 * counts calls read successfully, including calls for other modules.
 * On refusal only these two counters are reported, and any entries written
 * during the scan must be discarded. */
WKN_EXP_STATUS WkNdisReadExports(const WKN_EXP_OBJECT *objects, unsigned objectCount,
    WKN_EXP_READ read, void *context, WKN_EXP_ENTRY *entries, unsigned capacity,
    WKN_EXP_RESULT *result);

/* Diagnostic readers for a single service invocation. Keep the mapping
 * stable for the duration of either call. The nine arguments are in
 * VXDLDR.H order. An undecoded argument list has a null module and zero
 * arguments. A decoded module is reported even if its table is refused.
 * The site passed to WkNdisInspectCall is an already matched signature. */
enum {
    WKN_EXP_HANDLE, WKN_EXP_MODULE, WKN_EXP_FUNCTIONS, WKN_EXP_NAMES,
    WKN_EXP_BASE, WKN_EXP_NAME_ARRAY, WKN_EXP_ORDINAL_ARRAY,
    WKN_EXP_ADDRESS_ARRAY, WKN_EXP_LIST, WKN_EXP_ARGUMENTS
};
typedef struct {
    unsigned Args[WKN_EXP_ARGUMENTS];
    const char *Module;
    int Ndis;
    WKN_EXP_RESULT Table;
} WKN_EXP_CALL_REPORT;

WKN_EXP_STATUS WkNdisInspectCall(const WKN_EXP_OBJECT *object, unsigned site,
    WKN_EXP_READ read, void *context, WKN_EXP_ENTRY *entries, unsigned capacity,
    WKN_EXP_CALL_REPORT *report);
WKN_EXP_STATUS WkNdisInspectArgs(const unsigned *args, WKN_EXP_READ read,
    void *context, WKN_EXP_ENTRY *entries, unsigned capacity, WKN_EXP_CALL_REPORT *report);

#endif
